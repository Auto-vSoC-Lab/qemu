/*
 * Auto-vSoC v1 secure debug / lifecycle controller
 *
 * Lifecycle transitions: OPEN -> PROVISIONED -> LOCKED -> RMA only.
 * State and debug enable persist across non-system resets.
 *
 * MMIO layout (4 KiB @ 0x2430_0000):
 *   0x00 STATE      (RO: 0 OPEN, 1 PROVISIONED, 2 LOCKED, 3 RMA)
 *   0x04 ADVANCE    (W: advance to value if legal)
 *   0x08 DEBUG_CTRL (RW: bit0 secure debug enable, blocked when LOCKED+)
 *   0x0C STATUS     (RO: bit0 debug_enabled, bit1 locked, bit2 rma)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include "qemu/osdep.h"
#include "hw/core/qdev-properties.h"
#include "hw/misc/autovsoc-secdebug.h"
#include "qom/object.h"

static void autovsoc_secdebug_update_irq(AutoVSocSecdebugState *s)
{
    qemu_set_irq(s->irq, s->state >= AUTOVSOC_LIFECYCLE_LOCKED ? 1 : 0);
}

static uint64_t autovsoc_secdebug_read(void *opaque, hwaddr offset,
                                       unsigned int size)
{
    AutoVSocSecdebugState *s = opaque;

    switch (offset) {
    case 0x00:
        return s->state;
    case 0x08:
        return s->debug_enable;
    case 0x0c:
        return (s->debug_enable ? 1u : 0u) |
               ((s->state >= AUTOVSOC_LIFECYCLE_LOCKED) ? 2u : 0u) |
               ((s->state == AUTOVSOC_LIFECYCLE_RMA) ? 4u : 0u);
    default:
        return 0;
    }
}

static void autovsoc_secdebug_write(void *opaque, hwaddr offset,
                                    uint64_t value, unsigned int size)
{
    AutoVSocSecdebugState *s = opaque;

    switch (offset) {
    case 0x04:
        if ((uint32_t)value == s->state + 1 &&
            s->state < AUTOVSOC_LIFECYCLE_RMA) {
            s->state = (uint32_t)value;
            if (s->state >= AUTOVSOC_LIFECYCLE_LOCKED) {
                s->debug_enable = 0;
                autovsoc_secdebug_update_irq(s);
            }
        }
        return;
    case 0x08:
        if (s->state < AUTOVSOC_LIFECYCLE_LOCKED) {
            s->debug_enable = (uint32_t)value & 1u;
        }
        return;
    default:
        return;
    }
}

static const MemoryRegionOps autovsoc_secdebug_ops = {
    .read = autovsoc_secdebug_read,
    .write = autovsoc_secdebug_write,
    .endianness = DEVICE_LITTLE_ENDIAN,
    .valid.min_access_size = 4,
    .valid.max_access_size = 4,
};

static void autovsoc_secdebug_reset(DeviceState *dev)
{
    /*
     * Lifecycle state and secure-debug policy persist across non-system
     * resets; keep the IRQ derived from the persisted state.
     */
    autovsoc_secdebug_update_irq(AUTOVSOC_SECDEBUG(dev));
}

static void autovsoc_secdebug_realize(DeviceState *dev, Error **errp)
{
    AutoVSocSecdebugState *s = AUTOVSOC_SECDEBUG(dev);

    memory_region_init_io(&s->iomem, OBJECT(s), &autovsoc_secdebug_ops, s,
                          TYPE_AUTOVSOC_SECDEBUG, 0x1000);
    sysbus_init_mmio(SYS_BUS_DEVICE(dev), &s->iomem);
    sysbus_init_irq(SYS_BUS_DEVICE(dev), &s->irq);
}

static void autovsoc_secdebug_class_init(ObjectClass *oc, const void *data)
{
    DeviceClass *dc = DEVICE_CLASS(oc);

    dc->realize = autovsoc_secdebug_realize;
    device_class_set_legacy_reset(dc, autovsoc_secdebug_reset);
    dc->user_creatable = false;
}

static const TypeInfo autovsoc_secdebug_info = {
    .name = TYPE_AUTOVSOC_SECDEBUG,
    .parent = TYPE_SYS_BUS_DEVICE,
    .instance_size = sizeof(AutoVSocSecdebugState),
    .class_init = autovsoc_secdebug_class_init,
};

static void autovsoc_secdebug_register_types(void)
{
    type_register_static(&autovsoc_secdebug_info);
}

type_init(autovsoc_secdebug_register_types)
