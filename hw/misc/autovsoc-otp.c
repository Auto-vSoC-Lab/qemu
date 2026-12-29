/*
 * Auto-vSoC v1 OTP/eFuse model
 *
 * Write-once semantics: bits can only be programmed 0 -> 1. Attempts to
 * clear an already-programmed bit are rejected and set STATUS.ERROR.
 *
 * MMIO layout (4 KiB @ 0x2410_0000):
 *   0x00 DATA (R: fuse[ADDR], W: burn data latch)
 *   0x04 ADDR (RW, 8-bit word index)
 *   0x08 BURN (W: burn DATA bits into fuse[ADDR])
 *   0x0C STATUS (bit0 ERROR, W1C)
 *   0x10 LOCK (W1S: lock further burns; R: lock state)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include "qemu/osdep.h"
#include "hw/core/qdev-properties.h"
#include "hw/misc/autovsoc-otp.h"
#include "qom/object.h"

static uint64_t autovsoc_otp_read(void *opaque, hwaddr offset,
                                  unsigned int size)
{
    AutoVSocOtpState *s = opaque;

    switch (offset) {
    case 0x00:
        return s->fuse[s->addr & (AUTOVSOC_OTP_WORDS - 1)];
    case 0x04:
        return s->addr;
    case 0x0c:
        return s->status;
    case 0x10:
        return s->lock;
    default:
        return 0;
    }
}

static void autovsoc_otp_write(void *opaque, hwaddr offset,
                               uint64_t value, unsigned int size)
{
    AutoVSocOtpState *s = opaque;
    uint32_t v = (uint32_t)value;
    uint32_t idx = s->addr & (AUTOVSOC_OTP_WORDS - 1);

    switch (offset) {
    case 0x00:
        s->data = v;
        return;
    case 0x04:
        s->addr = v & (AUTOVSOC_OTP_WORDS - 1);
        return;
    case 0x08:
        if (s->lock) {
            s->status |= 1u;
            return;
        }
        /* Reject attempts to clear already-programmed 1 bits. */
        if (s->fuse[idx] & ~s->data) {
            s->status |= 1u;
        }
        s->fuse[idx] |= s->data;
        return;
    case 0x0c:
        s->status &= ~(v & 1u);
        return;
    case 0x10:
        if (v & 1u) {
            s->lock = 1;
        }
        return;
    default:
        return;
    }
}

static const MemoryRegionOps autovsoc_otp_ops = {
    .read = autovsoc_otp_read,
    .write = autovsoc_otp_write,
    .endianness = DEVICE_LITTLE_ENDIAN,
    .valid.min_access_size = 4,
    .valid.max_access_size = 4,
};

static void autovsoc_otp_reset(DeviceState *dev)
{
    AutoVSocOtpState *s = AUTOVSOC_OTP(dev);

    /* Programmed fuses and lock persist across reset. */
    s->addr = 0;
    s->data = 0;
    s->status = 0;
}

static void autovsoc_otp_realize(DeviceState *dev, Error **errp)
{
    AutoVSocOtpState *s = AUTOVSOC_OTP(dev);

    memory_region_init_io(&s->iomem, OBJECT(s), &autovsoc_otp_ops, s,
                          TYPE_AUTOVSOC_OTP, 0x1000);
    sysbus_init_mmio(SYS_BUS_DEVICE(dev), &s->iomem);
}

static void autovsoc_otp_class_init(ObjectClass *oc, const void *data)
{
    DeviceClass *dc = DEVICE_CLASS(oc);

    dc->realize = autovsoc_otp_realize;
    device_class_set_legacy_reset(dc, autovsoc_otp_reset);
    dc->user_creatable = false;
}

static const TypeInfo autovsoc_otp_info = {
    .name = TYPE_AUTOVSOC_OTP,
    .parent = TYPE_SYS_BUS_DEVICE,
    .instance_size = sizeof(AutoVSocOtpState),
    .class_init = autovsoc_otp_class_init,
};

static void autovsoc_otp_register_types(void)
{
    type_register_static(&autovsoc_otp_info);
}

type_init(autovsoc_otp_register_types)
