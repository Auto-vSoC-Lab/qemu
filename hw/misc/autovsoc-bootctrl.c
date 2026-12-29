/*
 * Auto-vSoC v1 secure boot controller
 *
 * Verifies an image at IMAGE_ADDR/IMAGE_LEN followed by a 32-byte
 * HMAC-SHA256 tag over the image digest (HSM key slot 0), checks the
 * lifecycle state, key revocation OTP flag (word 14 bit 0) and a
 * monotonic rollback counter (OTP word 15, thermometer coded bits).
 *
 * MMIO layout (4 KiB @ 0x1000_8000):
 *   0x00 IMAGE_ADDR (RW)
 *   0x04 IMAGE_LEN  (RW)
 *   0x08 VERIFY_GO  (W: run verification)
 *   0x0C RESULT     (RO: 0 PASS, 1 SIG_FAIL, 2 ROLLBACK, 3 REVOKED,
 *                        4 LIFECYCLE_DENY, 5 BAD_ARG)
 *   0x10 RELEASE    (RO: bitmask A=1, R=2, SCP=4; set on PASS)
 *   0x14 ROLLBACK_COUNTER (RO: stored counter from OTP)
 *   0x18 IMAGE_COUNTER (RW: counter supplied with image)
 *   0x20..0x3C IMAGE_DIGEST[0..7] (RO: SHA-256 of last image)
 *   0x44 IRQ_STATUS (RO bit0 fail)
 *   0x48 IRQ_CLEAR  (W1C)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include "qemu/osdep.h"
#include "qapi/error.h"
#include "crypto/hash.h"
#include "hw/core/irq.h"
#include "hw/core/qdev-properties.h"
#include "hw/misc/autovsoc-bootctrl.h"
#include "system/address-spaces.h"
#include "system/memory.h"
#include "qom/object.h"

#define BOOTCTRL_MAX_IMAGE_LEN 65536
#define BOOTCTRL_OTP_ROLLBACK_WORD 15
#define BOOTCTRL_OTP_REVOKED_WORD  14
#define BOOTCTRL_MAX_ROLLBACK      24

void autovsoc_bootctrl_set_devices(AutoVSocBootctrlState *s,
                                   AutoVSocHsmState *hsm,
                                   AutoVSocOtpState *otp,
                                   AutoVSocSecdebugState *secdebug)
{
    s->hsm = hsm;
    s->otp = otp;
    s->secdebug = secdebug;
}

static int bootctrl_sha256(const uint8_t *msg, size_t len, uint8_t out[32])
{
    uint8_t res[32];
    uint8_t *rp = res;
    size_t rlen = sizeof(res);
    struct iovec iov = { .iov_base = (void *)msg, .iov_len = len };
    Error *err = NULL;

    if (qcrypto_hash_bytesv(QCRYPTO_HASH_ALGO_SHA256, &iov, 1,
                            &rp, &rlen, &err) < 0) {
        error_free(err);
        return -1;
    }
    memcpy(out, rp, 32);
    if (rp != res) {
        g_free(rp);
    }
    return 0;
}

static uint32_t bootctrl_rollback_stored(AutoVSocBootctrlState *s)
{
    uint32_t bits = s->otp->fuse[BOOTCTRL_OTP_ROLLBACK_WORD] & 0xffffffu;
    uint32_t n = 0;

    while (bits) {
        n += bits & 1u;
        bits >>= 1;
    }
    return n;
}

static void bootctrl_run(AutoVSocBootctrlState *s)
{
    uint8_t *buf = NULL;
    uint8_t tag[32], hmac[32];
    uint32_t stored;
    uint32_t res = AUTOVSOC_BOOT_RESULT_BAD_ARG;
    uint32_t i;

    s->release = 0;
    s->irq_status = 0;

    if (s->image_len == 0 || s->image_len > BOOTCTRL_MAX_IMAGE_LEN ||
        (uint64_t)s->image_addr + s->image_len + 32 > 0x100000000ULL) {
        goto done;
    }
    buf = g_malloc(s->image_len);
    if (address_space_rw(&address_space_memory, s->image_addr,
                         MEMTXATTRS_UNSPECIFIED, buf, s->image_len,
                         false) != MEMTX_OK ||
        address_space_rw(&address_space_memory,
                         s->image_addr + s->image_len,
                         MEMTXATTRS_UNSPECIFIED, tag, 32,
                         false) != MEMTX_OK) {
        goto done;
    }
    if (bootctrl_sha256(buf, s->image_len, s->digest) < 0) {
        goto done;
    }
    if (!s->hsm ||
        autovsoc_hsm_boot_hmac(s->hsm, 0, s->digest, 32, hmac) < 0 ||
        memcmp(tag, hmac, 32) != 0) {
        res = AUTOVSOC_BOOT_RESULT_SIG_FAIL;
        goto done;
    }
    if (s->otp->fuse[BOOTCTRL_OTP_REVOKED_WORD] & 1u) {
        res = AUTOVSOC_BOOT_RESULT_REVOKED;
        goto done;
    }
    if (s->secdebug &&
        s->secdebug->state == AUTOVSOC_LIFECYCLE_RMA) {
        res = AUTOVSOC_BOOT_RESULT_LIFECYCLE_DENY;
        goto done;
    }
    if (s->image_counter > BOOTCTRL_MAX_ROLLBACK) {
        goto done;
    }
    stored = bootctrl_rollback_stored(s);
    if (s->image_counter <= stored) {
        res = AUTOVSOC_BOOT_RESULT_ROLLBACK;
        goto done;
    }
    for (i = stored; i < s->image_counter; i++) {
        s->otp->fuse[BOOTCTRL_OTP_ROLLBACK_WORD] |= (1u << i);
    }
    s->release = 7;
    res = AUTOVSOC_BOOT_RESULT_PASS;

done:
    g_free(buf);
    s->result = res;
    if (res != AUTOVSOC_BOOT_RESULT_PASS) {
        s->irq_status |= 1u;
    }
    qemu_set_irq(s->irq, s->irq_status & 1u);
}

static uint64_t autovsoc_bootctrl_read(void *opaque, hwaddr offset,
                                       unsigned int size)
{
    AutoVSocBootctrlState *s = opaque;

    switch (offset) {
    case 0x00:
        return s->image_addr;
    case 0x04:
        return s->image_len;
    case 0x0c:
        return s->result;
    case 0x10:
        return s->release;
    case 0x14:
        return s->otp ? bootctrl_rollback_stored(s) : 0;
    case 0x18:
        return s->image_counter;
    case 0x44:
        return s->irq_status;
    default:
        if (offset >= 0x20 && offset < 0x40 && (offset & 3) == 0) {
            uint32_t idx = (offset - 0x20) / 4;

            return ldl_le_p(s->digest + idx * 4);
        }
        return 0;
    }
}

static void autovsoc_bootctrl_write(void *opaque, hwaddr offset,
                                    uint64_t value, unsigned int size)
{
    AutoVSocBootctrlState *s = opaque;
    uint32_t v = (uint32_t)value;

    switch (offset) {
    case 0x00:
        s->image_addr = v;
        return;
    case 0x04:
        s->image_len = v;
        return;
    case 0x08:
        bootctrl_run(s);
        return;
    case 0x18:
        s->image_counter = v;
        return;
    case 0x48:
        s->irq_status &= ~(v & 1u);
        qemu_set_irq(s->irq, s->irq_status & 1u);
        return;
    default:
        return;
    }
}

static const MemoryRegionOps autovsoc_bootctrl_ops = {
    .read = autovsoc_bootctrl_read,
    .write = autovsoc_bootctrl_write,
    .endianness = DEVICE_LITTLE_ENDIAN,
    .valid.min_access_size = 4,
    .valid.max_access_size = 4,
};

static void autovsoc_bootctrl_reset(DeviceState *dev)
{
    AutoVSocBootctrlState *s = AUTOVSOC_V1_BOOTCTRL(dev);

    s->image_addr = 0;
    s->image_len = 0;
    s->image_counter = 0;
    s->result = 0;
    s->release = 0;
    s->irq_status = 0;
    memset(s->digest, 0, sizeof(s->digest));
    qemu_set_irq(s->irq, 0);
}

static void autovsoc_bootctrl_realize(DeviceState *dev, Error **errp)
{
    AutoVSocBootctrlState *s = AUTOVSOC_V1_BOOTCTRL(dev);
    SysBusDevice *sbd = SYS_BUS_DEVICE(dev);

    memory_region_init_io(&s->iomem, OBJECT(s), &autovsoc_bootctrl_ops, s,
                          TYPE_AUTOVSOC_V1_BOOTCTRL, 0x1000);
    sysbus_init_mmio(sbd, &s->iomem);
    sysbus_init_irq(sbd, &s->irq);
}

static void autovsoc_bootctrl_class_init(ObjectClass *oc, const void *data)
{
    DeviceClass *dc = DEVICE_CLASS(oc);

    dc->realize = autovsoc_bootctrl_realize;
    device_class_set_legacy_reset(dc, autovsoc_bootctrl_reset);
    dc->user_creatable = false;
}

static const TypeInfo autovsoc_bootctrl_info = {
    .name = TYPE_AUTOVSOC_V1_BOOTCTRL,
    .parent = TYPE_SYS_BUS_DEVICE,
    .instance_size = sizeof(AutoVSocBootctrlState),
    .class_init = autovsoc_bootctrl_class_init,
};

static void autovsoc_bootctrl_register_types(void)
{
    type_register_static(&autovsoc_bootctrl_info);
}

type_init(autovsoc_bootctrl_register_types)
