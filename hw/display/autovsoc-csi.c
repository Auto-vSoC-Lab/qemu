/*
 * Auto-vSoC v1 CSI receiver with two virtual camera sources
 *
 * MMIO (4 KiB @ 0x2200_0000):
 *   0x00 CTL (bit0 enable)
 *   0x04 SRC_SEL (0/1)
 *   0x08 WIDTH, 0x0C HEIGHT, 0x10 FORMAT (0 RGB888)
 *   0x14 DEST_ADDR, 0x18 STRIDE
 *   0x1C GO (W1S)
 *   0x20 STATUS, 0x24 IRQ_ENABLE, 0x28 IRQ_STATUS, 0x2C IRQ_CLEAR
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include "qemu/osdep.h"
#include "hw/core/qdev-properties.h"
#include "hw/misc/autovsoc-video.h"
#include "system/address-spaces.h"
#include "system/memory.h"
#include "qom/object.h"

#define CSI_MAX_DIM 256

static void csi_update_irq(AutoVSocCsiState *s)
{
    qemu_set_irq(s->irq, (s->irq_status & s->irq_enable) != 0);
}

static void csi_run(AutoVSocCsiState *s)
{
    uint32_t w = s->width, h = s->height;
    uint8_t *row;
    uint32_t x, y;

    s->status = 0;
    if (!(s->ctl & 1u) || s->format != 0 || s->src_sel > 1 ||
        w == 0 || h == 0 || w > CSI_MAX_DIM || h > CSI_MAX_DIM ||
        s->stride < w * 3 ||
        (uint64_t)s->dest_addr + (uint64_t)s->stride * h > 0x100000000ULL) {
        s->irq_status |= 1u << AUTOVSOC_VIDEO_IRQ_ERR;
        s->status |= (1u << AUTOVSOC_VIDEO_IRQ_ERR);
        csi_update_irq(s);
        return;
    }
    row = g_malloc(s->stride);
    for (y = 0; y < h; y++) {
        memset(row, 0, s->stride);
        for (x = 0; x < w; x++) {
            row[x * 3 + 0] = (uint8_t)((x * 3 + y * 5 + s->src_sel * 17) & 0xff);
            row[x * 3 + 1] = (uint8_t)((x * 7 + y * 2 + s->src_sel * 31) & 0xff);
            row[x * 3 + 2] = (uint8_t)((x * 11 + y * 13 + s->src_sel * 7) & 0xff);
        }
        address_space_rw(s->dma_as,
                         s->dest_addr + y * s->stride,
                         MEMTXATTRS_UNSPECIFIED, row, s->stride, true);
    }
    g_free(row);
    s->irq_status |= 1u << AUTOVSOC_VIDEO_IRQ_DONE;
    s->status |= 1u << AUTOVSOC_VIDEO_IRQ_DONE;
    csi_update_irq(s);
}

static uint64_t csi_read(void *opaque, hwaddr offset, unsigned int size)
{
    AutoVSocCsiState *s = opaque;

    switch (offset) {
    case 0x00: return s->ctl;
    case 0x04: return s->src_sel;
    case 0x08: return s->width;
    case 0x0c: return s->height;
    case 0x10: return s->format;
    case 0x14: return s->dest_addr;
    case 0x18: return s->stride;
    case 0x20: return s->status;
    case 0x24: return s->irq_enable;
    case 0x28: return s->irq_status;
    default: return 0;
    }
}

static void csi_write(void *opaque, hwaddr offset, uint64_t value,
                      unsigned int size)
{
    AutoVSocCsiState *s = opaque;
    uint32_t v = (uint32_t)value;

    switch (offset) {
    case 0x00: s->ctl = v; break;
    case 0x04: s->src_sel = v; break;
    case 0x08: s->width = v; break;
    case 0x0c: s->height = v; break;
    case 0x10: s->format = v; break;
    case 0x14: s->dest_addr = v; break;
    case 0x18: s->stride = v; break;
    case 0x1c: csi_run(s); break;
    case 0x24: s->irq_enable = v & 3u; csi_update_irq(s); break;
    case 0x2c: s->irq_status &= ~(v & 3u); csi_update_irq(s); break;
    default: break;
    }
}

static const MemoryRegionOps csi_ops = {
    .read = csi_read,
    .write = csi_write,
    .endianness = DEVICE_LITTLE_ENDIAN,
    .valid.min_access_size = 4,
    .valid.max_access_size = 4,
};

static void csi_reset(DeviceState *dev)
{
    AutoVSocCsiState *s = AUTOVSOC_CSI(dev);

    s->ctl = 0;
    s->src_sel = 0;
    s->width = 0;
    s->height = 0;
    s->format = 0;
    s->dest_addr = 0;
    s->stride = 0;
    s->status = 0;
    s->irq_enable = 0;
    s->irq_status = 0;
    csi_update_irq(s);
}

static void csi_realize(DeviceState *dev, Error **errp)
{
    AutoVSocCsiState *s = AUTOVSOC_CSI(dev);
    SysBusDevice *sbd = SYS_BUS_DEVICE(dev);

    memory_region_init_io(&s->iomem, OBJECT(s), &csi_ops, s,
                          TYPE_AUTOVSOC_CSI, 0x1000);
    sysbus_init_mmio(sbd, &s->iomem);
    sysbus_init_irq(sbd, &s->irq);
    if (!s->dma_as) {
        s->dma_as = &address_space_memory;
    }
}

static void csi_class_init(ObjectClass *oc, const void *data)
{
    DeviceClass *dc = DEVICE_CLASS(oc);

    dc->realize = csi_realize;
    device_class_set_legacy_reset(dc, csi_reset);
    dc->user_creatable = false;
}

static const TypeInfo csi_info = {
    .name = TYPE_AUTOVSOC_CSI,
    .parent = TYPE_SYS_BUS_DEVICE,
    .instance_size = sizeof(AutoVSocCsiState),
    .class_init = csi_class_init,
};

static void csi_register_types(void)
{
    type_register_static(&csi_info);
}

type_init(csi_register_types)
