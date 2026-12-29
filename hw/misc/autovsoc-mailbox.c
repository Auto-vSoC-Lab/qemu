/*
 * Auto-vSoC v1 inter-domain mailbox
 *
 * MMIO layout (4 KiB):
 *   0x00 IRQ_PENDING (RO)   : bitmask of pending doorbells
 *   0x04 IRQ_CLEAR   (W1C)  : clear pending bits
 *   0x10..0x1C MSG[0..3]    : per-target message word
 *   0x20 IRQ_SET     (W1S)  : assert doorbell to target domain (bitmask)
 * Domains: 0 = AP, 1 = Safety Island, 2 = SCP, 3 = Secure Island.
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include "qemu/osdep.h"
#include "hw/core/irq.h"
#include "hw/core/qdev-properties.h"
#include "hw/misc/autovsoc-mailbox.h"
#include "qom/object.h"

static void autovsoc_mailbox_update_irqs(AutoVSocV1Mailbox *s)
{
    unsigned int i;

    for (i = 0; i < AUTOVSOC_MAILBOX_NUM_DOMAINS; i++) {
        qemu_set_irq(s->irq[i], (s->pending >> i) & 1);
    }
}

static uint64_t autovsoc_mailbox_read(void *opaque, hwaddr offset,
                                      unsigned int size)
{
    AutoVSocV1Mailbox *s = opaque;

    switch (offset) {
    case 0x00:
    case 0x20:
        return s->pending;
    default:
        if (offset >= 0x10 &&
            offset < 0x10 + 4 * AUTOVSOC_MAILBOX_NUM_DOMAINS &&
            (offset & 3) == 0) {
            return s->msg[(offset - 0x10) / 4];
        }
        return 0;
    }
}

static void autovsoc_mailbox_write(void *opaque, hwaddr offset,
                                   uint64_t value, unsigned int size)
{
    AutoVSocV1Mailbox *s = opaque;

    switch (offset) {
    case 0x04:
        s->pending &= ~((uint32_t)value &
                        ((1u << AUTOVSOC_MAILBOX_NUM_DOMAINS) - 1));
        autovsoc_mailbox_update_irqs(s);
        return;
    case 0x20:
        s->pending |= (uint32_t)value &
                      ((1u << AUTOVSOC_MAILBOX_NUM_DOMAINS) - 1);
        autovsoc_mailbox_update_irqs(s);
        return;
    default:
        if (offset >= 0x10 &&
            offset < 0x10 + 4 * AUTOVSOC_MAILBOX_NUM_DOMAINS &&
            (offset & 3) == 0) {
            s->msg[(offset - 0x10) / 4] = (uint32_t)value;
        }
        return;
    }
}

static const MemoryRegionOps autovsoc_mailbox_ops = {
    .read = autovsoc_mailbox_read,
    .write = autovsoc_mailbox_write,
    .endianness = DEVICE_LITTLE_ENDIAN,
    .valid.min_access_size = 4,
    .valid.max_access_size = 4,
};

static void autovsoc_mailbox_reset(DeviceState *dev)
{
    AutoVSocV1Mailbox *s = AUTOVSOC_V1_MAILBOX(dev);

    s->pending = 0;
    memset(s->msg, 0, sizeof(s->msg));
    autovsoc_mailbox_update_irqs(s);
}

qemu_irq autovsoc_mailbox_irq(AutoVSocV1Mailbox *s, unsigned int domain)
{
    assert(domain < AUTOVSOC_MAILBOX_NUM_DOMAINS);
    return s->irq[domain];
}

static void autovsoc_mailbox_realize(DeviceState *dev, Error **errp)
{
    AutoVSocV1Mailbox *s = AUTOVSOC_V1_MAILBOX(dev);
    SysBusDevice *sbd = SYS_BUS_DEVICE(dev);
    unsigned int i;

    memory_region_init_io(&s->iomem, OBJECT(s), &autovsoc_mailbox_ops, s,
                          TYPE_AUTOVSOC_V1_MAILBOX, 0x1000);
    sysbus_init_mmio(sbd, &s->iomem);
    for (i = 0; i < AUTOVSOC_MAILBOX_NUM_DOMAINS; i++) {
        sysbus_init_irq(sbd, &s->irq[i]);
    }
}

static void autovsoc_mailbox_class_init(ObjectClass *oc, const void *data)
{
    DeviceClass *dc = DEVICE_CLASS(oc);

    dc->realize = autovsoc_mailbox_realize;
    device_class_set_legacy_reset(dc, autovsoc_mailbox_reset);
    dc->user_creatable = false;
}

static const TypeInfo autovsoc_mailbox_info = {
    .name = TYPE_AUTOVSOC_V1_MAILBOX,
    .parent = TYPE_SYS_BUS_DEVICE,
    .instance_size = sizeof(AutoVSocV1Mailbox),
    .class_init = autovsoc_mailbox_class_init,
};

static void autovsoc_mailbox_register_types(void)
{
    type_register_static(&autovsoc_mailbox_info);
}

type_init(autovsoc_mailbox_register_types)
