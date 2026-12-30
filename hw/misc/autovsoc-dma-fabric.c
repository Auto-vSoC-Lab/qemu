/*
 * Auto-vSoC v1 SoC internal DMA fabric abstraction
 *
 * MMIO config window (test/policy interface, 4 KiB):
 *   0x00 CFG_MASTER (RW)
 *   0x04 CFG_BASE   (RW)
 *   0x08 CFG_SIZE   (RW)
 *   0x0C CFG_APPLY  (WO: set deny range for CFG_MASTER)
 *   0x10 CFG_CLEAR  (WO: clear deny range for CFG_MASTER)
 *   0x14 DENY_MASK  (RO)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include "qemu/osdep.h"
#include "qemu/bswap.h"
#include "hw/core/qdev-properties.h"
#include "hw/misc/autovsoc-dma-fabric.h"
#include "system/address-spaces.h"
#include "system/memory.h"
#include "qom/object.h"

static bool fabric_is_denied(struct AutoVSocDmaFabricMaster *m, hwaddr addr)
{
    uint64_t end = (uint64_t)m->deny_base + m->deny_size;

    return m->deny && addr >= m->deny_base && addr < end;
}

static uint64_t fabric_relay_read(void *opaque, hwaddr addr, unsigned int size)
{
    struct AutoVSocDmaFabricMaster *m = opaque;
    uint64_t val = 0;

    if (fabric_is_denied(m, addr)) {
        return 0;
    }
    address_space_read(&address_space_memory, addr, MEMTXATTRS_UNSPECIFIED,
                       &val, size);
    return le64_to_cpu(val);
}

static void fabric_relay_write(void *opaque, hwaddr addr, uint64_t value,
                               unsigned int size)
{
    struct AutoVSocDmaFabricMaster *m = opaque;
    uint64_t val;

    if (fabric_is_denied(m, addr)) {
        return;
    }
    val = cpu_to_le64(value);
    address_space_rw(&address_space_memory, addr, MEMTXATTRS_UNSPECIFIED,
                     &val, size, true);
}

static const MemoryRegionOps fabric_relay_ops = {
    .read = fabric_relay_read,
    .write = fabric_relay_write,
    .endianness = DEVICE_LITTLE_ENDIAN,
    .valid.min_access_size = 1,
    .valid.max_access_size = 8,
};

static uint64_t fabric_cfg_read(void *opaque, hwaddr offset, unsigned int size)
{
    AutoVSocDmaFabric *s = opaque;
    uint32_t mask = 0;
    unsigned int i;

    switch (offset) {
    case 0x00:
        return s->cfg_master;
    case 0x04:
        return s->cfg_base;
    case 0x08:
        return s->cfg_size;
    case 0x14:
        for (i = 0; i < AUTOVSOC_DMA_NUM_MASTERS; i++) {
            if (s->masters[i].deny) {
                mask |= 1u << i;
            }
        }
        return mask;
    default:
        return 0;
    }
}

static void fabric_cfg_write(void *opaque, hwaddr offset, uint64_t value,
                             unsigned int size)
{
    AutoVSocDmaFabric *s = opaque;
    struct AutoVSocDmaFabricMaster *m;
    uint32_t v = (uint32_t)value;

    if (s->cfg_master >= AUTOVSOC_DMA_NUM_MASTERS &&
        (offset == 0x0c || offset == 0x10)) {
        return;
    }
    m = &s->masters[s->cfg_master];
    switch (offset) {
    case 0x00:
        s->cfg_master = v;
        break;
    case 0x04:
        s->cfg_base = v;
        break;
    case 0x08:
        s->cfg_size = v;
        break;
    case 0x0c:
        m->deny = true;
        m->deny_base = s->cfg_base;
        m->deny_size = s->cfg_size;
        break;
    case 0x10:
        m->deny = false;
        m->deny_base = 0;
        m->deny_size = 0;
        break;
    default:
        break;
    }
}

static const MemoryRegionOps fabric_cfg_ops = {
    .read = fabric_cfg_read,
    .write = fabric_cfg_write,
    .endianness = DEVICE_LITTLE_ENDIAN,
    .valid.min_access_size = 4,
    .valid.max_access_size = 4,
};

MemoryRegion *autovsoc_dma_fabric_master_mem(AutoVSocDmaFabric *s,
                                             unsigned int master)
{
    assert(master < AUTOVSOC_DMA_NUM_MASTERS);
    return &s->masters[master].relay;
}

AddressSpace *autovsoc_dma_fabric_master_as(AutoVSocDmaFabric *s,
                                            unsigned int master)
{
    assert(master < AUTOVSOC_DMA_NUM_MASTERS);
    return &s->masters[master].as;
}

static void autovsoc_dma_fabric_init(Object *obj)
{
    AutoVSocDmaFabric *s = AUTOVSOC_DMA_FABRIC(obj);
    unsigned int i;

    for (i = 0; i < AUTOVSOC_DMA_NUM_MASTERS; i++) {
        s->masters[i].fabric = s;
        s->masters[i].master_id = i;
    }
}

static void autovsoc_dma_fabric_realize(DeviceState *dev, Error **errp)
{
    AutoVSocDmaFabric *s = AUTOVSOC_DMA_FABRIC(dev);
    SysBusDevice *sbd = SYS_BUS_DEVICE(dev);
    unsigned int i;

    for (i = 0; i < AUTOVSOC_DMA_NUM_MASTERS; i++) {
        g_autofree char *name = g_strdup_printf("autovsoc-v1.dma-master-%u", i);
        g_autofree char *as_name = g_strdup_printf("autovsoc-v1.dma-as-%u", i);

        memory_region_init_io(&s->masters[i].relay, OBJECT(s),
                              &fabric_relay_ops, &s->masters[i], name,
                              UINT64_MAX);
        address_space_init(&s->masters[i].as, &s->masters[i].relay, as_name);
    }
    memory_region_init_io(&s->iomem, OBJECT(s), &fabric_cfg_ops, s,
                          TYPE_AUTOVSOC_DMA_FABRIC, 0x1000);
    sysbus_init_mmio(sbd, &s->iomem);
}

static void autovsoc_dma_fabric_reset(DeviceState *dev)
{
    AutoVSocDmaFabric *s = AUTOVSOC_DMA_FABRIC(dev);
    unsigned int i;

    s->cfg_master = 0;
    s->cfg_base = 0;
    s->cfg_size = 0;
    s->cfg_enable = 0;
    for (i = 0; i < AUTOVSOC_DMA_NUM_MASTERS; i++) {
        s->masters[i].deny = false;
        s->masters[i].deny_base = 0;
        s->masters[i].deny_size = 0;
    }
}

static void autovsoc_dma_fabric_class_init(ObjectClass *oc, const void *data)
{
    DeviceClass *dc = DEVICE_CLASS(oc);

    dc->realize = autovsoc_dma_fabric_realize;
    device_class_set_legacy_reset(dc, autovsoc_dma_fabric_reset);
    dc->user_creatable = false;
}

static const TypeInfo autovsoc_dma_fabric_info = {
    .name = TYPE_AUTOVSOC_DMA_FABRIC,
    .parent = TYPE_SYS_BUS_DEVICE,
    .instance_size = sizeof(AutoVSocDmaFabric),
    .instance_init = autovsoc_dma_fabric_init,
    .class_init = autovsoc_dma_fabric_class_init,
};

static void autovsoc_dma_fabric_register_types(void)
{
    type_register_static(&autovsoc_dma_fabric_info);
}

type_init(autovsoc_dma_fabric_register_types)
