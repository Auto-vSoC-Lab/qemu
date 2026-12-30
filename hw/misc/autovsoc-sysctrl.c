/*
 * Auto-vSoC v1 system controller
 *
 * MMIO layout (4 KiB @ 0x1000_0000):
 *   0x00 DOMAIN_RESET  (W1S): bit0 APP, bit1 SAFETY, bit2 SCP, bit3 SEC,
 *                             bit4 SEC_ENGINE, bit5 SYSTEM
 *   0x04 RESET_STATUS  (RO) : sticky last reset trigger bitmask
 *   0x08 CLOCK_ENABLE  (RW)
 *   0x0C CLOCK_STATUS  (RO) : mirror of CLOCK_ENABLE
 *   0x10 POWER_ENABLE  (RW) : per-domain power request bits (0..6)
 *   0x14 POWER_STATUS  (RO) : POWER_ENABLE & CLOCK_ENABLE[6:0]
 *   0x18 POWER_FAULT   (RO) : sticky power/clock/reset sequencing faults
 *   0x1C POWER_FAULT_CLEAR (WO W1C)
 *
 * With strict-power=true (machine power-model=strict), DOMAIN_RESET bits
 * 0..4 are ignored and recorded in POWER_FAULT if the domain is not ready
 * (POWER_STATUS bit clear).
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include "qemu/osdep.h"
#include "hw/core/irq.h"
#include "hw/core/qdev-properties.h"
#include "hw/misc/autovsoc-sysctrl.h"
#include "qom/object.h"

#define SYSCTRL_POWER_MASK ((1u << AUTOVSOC_SYSCTRL_NUM_POWER_DOMAINS) - 1)

static void sysctrl_update_power_status(AutoVSocV1Sysctrl *s)
{
    s->power_status = s->power_enable & s->clock_enable & SYSCTRL_POWER_MASK;
}

static uint64_t autovsoc_sysctrl_read(void *opaque, hwaddr offset,
                                      unsigned int size)
{
    AutoVSocV1Sysctrl *s = opaque;

    switch (offset) {
    case 0x00:
        return 0;
    case 0x04:
        return s->reset_status;
    case 0x08:
    case 0x0c:
        return s->clock_enable;
    case 0x10:
        return s->power_enable;
    case 0x14:
        return s->power_status;
    case 0x18:
        return s->power_fault;
    default:
        return 0;
    }
}

static void autovsoc_sysctrl_write(void *opaque, hwaddr offset,
                                   uint64_t value, unsigned int size)
{
    AutoVSocV1Sysctrl *s = opaque;
    unsigned int i;

    switch (offset) {
    case 0x00: {
        uint32_t mask = (uint32_t)value &
                        ((1u << AUTOVSOC_SYSCTRL_NUM_RESETS) - 1);

        if (s->strict_power) {
            for (i = 0; i < AUTOVSOC_RESET_SYSTEM; i++) {
                uint32_t bit = 1u << i;

                if ((mask & bit) && !(s->power_status & bit)) {
                    s->power_fault |= bit;
                    mask &= ~bit;
                }
            }
        }
        s->reset_status |= mask;
        for (i = 0; i < AUTOVSOC_SYSCTRL_NUM_RESETS; i++) {
            if (mask & (1u << i)) {
                qemu_set_irq(s->reset_lines[i], 1);
                qemu_set_irq(s->reset_lines[i], 0);
            }
        }
        return;
    }
    case 0x08:
        s->clock_enable = (uint32_t)value;
        sysctrl_update_power_status(s);
        return;
    case 0x10: {
        uint32_t v = (uint32_t)value & SYSCTRL_POWER_MASK;

        s->power_fault |= v & ~(s->clock_enable & SYSCTRL_POWER_MASK);
        s->power_enable = v;
        sysctrl_update_power_status(s);
        return;
    }
    case 0x1c:
        s->power_fault &= ~((uint32_t)value & SYSCTRL_POWER_MASK);
        return;
    default:
        return;
    }
}

static const MemoryRegionOps autovsoc_sysctrl_ops = {
    .read = autovsoc_sysctrl_read,
    .write = autovsoc_sysctrl_write,
    .endianness = DEVICE_LITTLE_ENDIAN,
    .valid.min_access_size = 4,
    .valid.max_access_size = 4,
};

static void autovsoc_sysctrl_reset(DeviceState *dev)
{
    AutoVSocV1Sysctrl *s = AUTOVSOC_V1_SYSCTRL(dev);
    unsigned int i;

    s->reset_status = 0;
    s->clock_enable = 0;
    s->power_enable = 0;
    s->power_status = 0;
    s->power_fault = 0;
    for (i = 0; i < AUTOVSOC_SYSCTRL_NUM_RESETS; i++) {
        qemu_set_irq(s->reset_lines[i], 0);
    }
}

static void autovsoc_sysctrl_realize(DeviceState *dev, Error **errp)
{
    AutoVSocV1Sysctrl *s = AUTOVSOC_V1_SYSCTRL(dev);
    SysBusDevice *sbd = SYS_BUS_DEVICE(dev);

    memory_region_init_io(&s->iomem, OBJECT(s), &autovsoc_sysctrl_ops, s,
                          TYPE_AUTOVSOC_V1_SYSCTRL, 0x1000);
    sysbus_init_mmio(sbd, &s->iomem);
    qdev_init_gpio_out(dev, s->reset_lines, AUTOVSOC_SYSCTRL_NUM_RESETS);
}

static const Property autovsoc_sysctrl_properties[] = {
    DEFINE_PROP_BOOL("strict-power", AutoVSocV1Sysctrl, strict_power, false),
};

static void autovsoc_sysctrl_class_init(ObjectClass *oc, const void *data)
{
    DeviceClass *dc = DEVICE_CLASS(oc);

    dc->realize = autovsoc_sysctrl_realize;
    device_class_set_legacy_reset(dc, autovsoc_sysctrl_reset);
    device_class_set_props(dc, autovsoc_sysctrl_properties);
    dc->user_creatable = false;
}

static const TypeInfo autovsoc_sysctrl_info = {
    .name = TYPE_AUTOVSOC_V1_SYSCTRL,
    .parent = TYPE_SYS_BUS_DEVICE,
    .instance_size = sizeof(AutoVSocV1Sysctrl),
    .class_init = autovsoc_sysctrl_class_init,
};

static void autovsoc_sysctrl_register_types(void)
{
    type_register_static(&autovsoc_sysctrl_info);
}

type_init(autovsoc_sysctrl_register_types)
