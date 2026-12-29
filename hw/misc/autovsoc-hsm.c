/*
 * Auto-vSoC v1 HSM crypto engine
 *
 * Functional crypto command engine with internal key slots and
 * completion/error/alert interrupts. Secret key material is never
 * readable through MMIO.
 *
 * AES-CTR: IV is 16 bytes at SOURCE_ADDR + LENGTH (immediately after the
 * input buffer). AES-CMAC follows RFC 4493. ECDSA P-256 is advertised only
 * when the QEMU crypto backend provides QCryptoAkCipher support.
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include "qemu/osdep.h"
#include "qapi/error.h"
#include "crypto/aes.h"
#include "crypto/hash.h"
#include "crypto/hmac.h"
#include "crypto/akcipher.h"
#include "hw/core/irq.h"
#include "hw/core/qdev-properties.h"
#include "hw/misc/autovsoc-hsm.h"
#include "system/address-spaces.h"
#include "system/memory.h"
#include "qom/object.h"

#define HSM_VERSION 0x00010000u

static bool autovsoc_hsm_ecdsa_supported(void)
{
    QCryptoAkCipherOptions opts = {
        .alg = QCRYPTO_AK_CIPHER_ALGO_ECDSA,
        .u.ecdsa = {
            .curve_id = QCRYPTO_CURVE_ID_PRIME256V1,
        },
    };

    return qcrypto_akcipher_supports(&opts);
}

static void autovsoc_hsm_update_irqs(AutoVSocHsmState *s)
{
    qemu_set_irq(s->irq[AUTOVSOC_HSM_IRQ_DONE],
                 (s->irq_status & 1u) && (s->irq_enable & 1u));
    qemu_set_irq(s->irq[AUTOVSOC_HSM_IRQ_ERR],
                 (s->irq_status & 2u) && (s->irq_enable & 2u));
    qemu_set_irq(s->irq[AUTOVSOC_HSM_IRQ_ALERT],
                 (s->irq_status & 4u) && (s->irq_enable & 4u));
}

static int hsm_guest_rw(uint32_t addr, void *buf, uint32_t len, bool write)
{
    MemTxResult r;

    if ((uint64_t)addr + len > 0x100000000ULL) {
        return -1;
    }
    r = address_space_rw(&address_space_memory, addr,
                         MEMTXATTRS_UNSPECIFIED, buf, len, write);
    return r == MEMTX_OK ? 0 : -1;
}

static int hsm_sha256(const uint8_t *msg, size_t len, uint8_t out[32])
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

static int hsm_hmac_sha256(const uint8_t *key, size_t klen,
                           const uint8_t *msg, size_t len, uint8_t out[32])
{
    uint8_t res[32];
    uint8_t *rp = res;
    size_t rlen = sizeof(res);
    struct iovec iov = { .iov_base = (void *)msg, .iov_len = len };
    Error *err = NULL;
    QCryptoHmac *hmac = qcrypto_hmac_new(QCRYPTO_HASH_ALGO_SHA256,
                                         key, klen, &err);

    if (!hmac) {
        error_free(err);
        return -1;
    }
    if (qcrypto_hmac_bytesv(hmac, &iov, 1, &rp, &rlen, &err) < 0) {
        error_free(err);
        qcrypto_hmac_free(hmac);
        return -1;
    }
    memcpy(out, rp, 32);
    if (rp != res) {
        g_free(rp);
    }
    qcrypto_hmac_free(hmac);
    return 0;
}

int autovsoc_hsm_boot_hmac(AutoVSocHsmState *s, unsigned int slot,
                           const uint8_t *msg, size_t len,
                           uint8_t out[32])
{
    if (slot >= AUTOVSOC_HSM_NUM_KEY_SLOTS || !s->key_valid[slot]) {
        return -1;
    }
    return hsm_hmac_sha256(s->keys[slot], s->key_len[slot], msg, len, out);
}

static int hsm_aes_ctr(const uint8_t *key, int bits, const uint8_t *in,
                       uint8_t *out, uint32_t len, const uint8_t iv[16])
{
    AES_KEY aes;
    uint8_t ctr[16], ks[16];
    uint32_t off;

    if (AES_set_encrypt_key(key, bits, &aes) < 0) {
        return -1;
    }
    memcpy(ctr, iv, 16);
    for (off = 0; off < len; off += 16) {
        uint32_t n = MIN(16u, len - off);
        uint32_t i;
        int j;

        AES_encrypt(ctr, ks, &aes);
        for (i = 0; i < n; i++) {
            out[off + i] = in[off + i] ^ ks[i];
        }
        for (j = 15; j >= 0; j--) {
            if (++ctr[j] != 0) {
                break;
            }
        }
    }
    return 0;
}

static void hsm_cmac_subkeys(const AES_KEY *aes, uint8_t k1[16], uint8_t k2[16])
{
    uint8_t l[16] = { 0 }, t[16];
    uint8_t carry = 0;
    int i;

    AES_encrypt(l, t, aes);
    memcpy(k1, t, 16);
    for (i = 15; i >= 0; i--) {
        uint8_t nc = k1[i] >> 7;

        k1[i] = (uint8_t)((k1[i] << 1) | carry);
        carry = nc;
    }
    if (t[0] & 0x80) {
        k1[15] ^= 0x87;
    }
    memcpy(k2, k1, 16);
    carry = 0;
    for (i = 15; i >= 0; i--) {
        uint8_t nc = k2[i] >> 7;

        k2[i] = (uint8_t)((k2[i] << 1) | carry);
        carry = nc;
    }
    if (k1[0] & 0x80) {
        k2[15] ^= 0x87;
    }
}

static int hsm_aes_cmac(const uint8_t *key, int bits, const uint8_t *msg,
                        uint32_t len, uint8_t tag[16])
{
    AES_KEY aes;
    uint8_t k1[16], k2[16], x[16] = { 0 }, y[16], blk[16];
    uint32_t n, i, last, rem;
    bool complete;
    int j;

    if (AES_set_encrypt_key(key, bits, &aes) < 0) {
        return -1;
    }
    hsm_cmac_subkeys(&aes, k1, k2);

    n = (len + 15) / 16;
    complete = (len > 0 && (len % 16) == 0);
    if (n == 0) {
        n = 1;
        complete = false;
    }
    for (i = 0; i < n - 1; i++) {
        for (j = 0; j < 16; j++) {
            y[j] = x[j] ^ msg[i * 16 + j];
        }
        AES_encrypt(y, x, &aes);
    }
    last = (n - 1) * 16;
    rem = len - last;
    if (complete) {
        for (j = 0; j < 16; j++) {
            blk[j] = msg[last + j] ^ k1[j];
        }
    } else {
        uint8_t padded[16] = { 0 };

        if (rem > 0) {
            memcpy(padded, msg + last, rem);
        }
        padded[rem] = 0x80;
        for (j = 0; j < 16; j++) {
            blk[j] = padded[j] ^ k2[j];
        }
    }
    for (j = 0; j < 16; j++) {
        y[j] = x[j] ^ blk[j];
    }
    AES_encrypt(y, tag, &aes);
    return 0;
}

static uint32_t hsm_ecdsa_verify(AutoVSocHsmState *s)
{
    QCryptoAkCipherOptions opts = {
        .alg = QCRYPTO_AK_CIPHER_ALGO_ECDSA,
        .u.ecdsa = {
            .curve_id = QCRYPTO_CURVE_ID_PRIME256V1,
        },
    };
    uint8_t buf[96];
    Error *err = NULL;
    QCryptoAkCipher *ak;
    uint32_t slot = s->key_slot;

    if (!autovsoc_hsm_ecdsa_supported()) {
        return AUTOVSOC_HSM_RES_UNSUPP;
    }
    if (slot >= AUTOVSOC_HSM_NUM_KEY_SLOTS || !s->key_valid[slot] ||
        s->key_len[slot] != 64) {
        return AUTOVSOC_HSM_RES_BAD_SLOT;
    }
    if (s->length != sizeof(buf)) {
        return AUTOVSOC_HSM_RES_BAD_LEN;
    }
    if (hsm_guest_rw(s->source_addr, buf, sizeof(buf), false) < 0) {
        return AUTOVSOC_HSM_RES_CRYPTO;
    }
    ak = qcrypto_akcipher_new(&opts, QCRYPTO_AK_CIPHER_KEY_TYPE_PUBLIC,
                              s->keys[slot], 64, &err);
    if (!ak) {
        error_free(err);
        return AUTOVSOC_HSM_RES_CRYPTO;
    }
    /* buf[0..31] = digest, buf[32..95] = raw signature r||s */
    if (qcrypto_akcipher_verify(ak, buf + 32, 64, buf, 32, &err) < 0) {
        error_free(err);
        qcrypto_akcipher_free(ak);
        return AUTOVSOC_HSM_RES_VERIFY;
    }
    qcrypto_akcipher_free(ak);
    return AUTOVSOC_HSM_RES_OK;
}

static void hsm_run_command(AutoVSocHsmState *s, uint32_t cmd)
{
    uint8_t *src = NULL, *dst = NULL;
    uint32_t rc = AUTOVSOC_HSM_RES_OK;
    uint32_t slot = s->key_slot;
    uint32_t bits;

    s->command = cmd;
    s->status |= 1u;

    switch (cmd) {
    case AUTOVSOC_HSM_CMD_LOAD_KEY:
        if (slot >= AUTOVSOC_HSM_NUM_KEY_SLOTS) {
            rc = AUTOVSOC_HSM_RES_BAD_SLOT;
            break;
        }
        if (s->length == 0 || s->length > AUTOVSOC_HSM_KEY_MAX) {
            rc = AUTOVSOC_HSM_RES_BAD_LEN;
            break;
        }
        if (hsm_guest_rw(s->source_addr, s->keys[slot], s->length,
                         false) < 0) {
            rc = AUTOVSOC_HSM_RES_CRYPTO;
            break;
        }
        s->key_len[slot] = s->length;
        s->key_valid[slot] = true;
        break;

    case AUTOVSOC_HSM_CMD_SHA256:
        if (s->length == 0 || s->length > AUTOVSOC_HSM_MAX_BUF) {
            rc = AUTOVSOC_HSM_RES_BAD_LEN;
            break;
        }
        src = g_malloc(s->length);
        dst = g_malloc(32);
        if (hsm_guest_rw(s->source_addr, src, s->length, false) < 0 ||
            hsm_sha256(src, s->length, dst) < 0 ||
            hsm_guest_rw(s->dest_addr, dst, 32, true) < 0) {
            rc = AUTOVSOC_HSM_RES_CRYPTO;
        }
        break;

    case AUTOVSOC_HSM_CMD_HMAC_SHA256:
        if (slot >= AUTOVSOC_HSM_NUM_KEY_SLOTS || !s->key_valid[slot]) {
            rc = AUTOVSOC_HSM_RES_BAD_SLOT;
            break;
        }
        if (s->length == 0 || s->length > AUTOVSOC_HSM_MAX_BUF) {
            rc = AUTOVSOC_HSM_RES_BAD_LEN;
            break;
        }
        src = g_malloc(s->length);
        dst = g_malloc(32);
        if (hsm_guest_rw(s->source_addr, src, s->length, false) < 0 ||
            hsm_hmac_sha256(s->keys[slot], s->key_len[slot], src, s->length,
                            dst) < 0 ||
            hsm_guest_rw(s->dest_addr, dst, 32, true) < 0) {
            rc = AUTOVSOC_HSM_RES_CRYPTO;
        }
        break;

    case AUTOVSOC_HSM_CMD_AES_CTR_ENC:
    case AUTOVSOC_HSM_CMD_AES_CTR_DEC:
        if (slot >= AUTOVSOC_HSM_NUM_KEY_SLOTS || !s->key_valid[slot]) {
            rc = AUTOVSOC_HSM_RES_BAD_SLOT;
            break;
        }
        if (s->key_len[slot] != 16 && s->key_len[slot] != 32) {
            rc = AUTOVSOC_HSM_RES_BAD_LEN;
            break;
        }
        if (s->length == 0 || s->length > AUTOVSOC_HSM_MAX_BUF) {
            rc = AUTOVSOC_HSM_RES_BAD_LEN;
            break;
        }
        src = g_malloc(s->length + 16);
        dst = g_malloc(s->length);
        if (hsm_guest_rw(s->source_addr, src, s->length, false) < 0 ||
            hsm_guest_rw(s->source_addr + s->length, src + s->length, 16,
                         false) < 0 ||
            hsm_aes_ctr(s->keys[slot], s->key_len[slot] * 8, src, dst,
                        s->length, src + s->length) < 0 ||
            hsm_guest_rw(s->dest_addr, dst, s->length, true) < 0) {
            rc = AUTOVSOC_HSM_RES_CRYPTO;
        }
        break;

    case AUTOVSOC_HSM_CMD_AES_CMAC:
        if (slot >= AUTOVSOC_HSM_NUM_KEY_SLOTS || !s->key_valid[slot]) {
            rc = AUTOVSOC_HSM_RES_BAD_SLOT;
            break;
        }
        bits = s->key_len[slot] * 8;
        if (bits != 128 && bits != 256) {
            rc = AUTOVSOC_HSM_RES_BAD_LEN;
            break;
        }
        if (s->length > AUTOVSOC_HSM_MAX_BUF) {
            rc = AUTOVSOC_HSM_RES_BAD_LEN;
            break;
        }
        src = g_malloc(MAX(s->length, 1u));
        dst = g_malloc(16);
        if (hsm_guest_rw(s->source_addr, src, s->length, false) < 0 ||
            hsm_aes_cmac(s->keys[slot], bits, src, s->length, dst) < 0 ||
            hsm_guest_rw(s->dest_addr, dst, 16, true) < 0) {
            rc = AUTOVSOC_HSM_RES_CRYPTO;
        }
        break;

    case AUTOVSOC_HSM_CMD_ECDSA_P256_VERIFY:
        rc = hsm_ecdsa_verify(s);
        break;

    default:
        rc = AUTOVSOC_HSM_RES_BAD_CMD;
        break;
    }

    g_free(src);
    g_free(dst);
    s->status &= ~1u;
    s->result_status = rc;
    s->irq_status |= (rc == AUTOVSOC_HSM_RES_OK) ? 1u : 2u;
    autovsoc_hsm_update_irqs(s);
}

static uint64_t autovsoc_hsm_read(void *opaque, hwaddr offset,
                                  unsigned int size)
{
    AutoVSocHsmState *s = opaque;

    switch (offset) {
    case 0x00:
        return HSM_VERSION;
    case 0x04: {
        uint32_t cap = AUTOVSOC_HSM_CAP_SHA256 | AUTOVSOC_HSM_CAP_HMAC |
                       AUTOVSOC_HSM_CAP_AES128_CTR |
                       AUTOVSOC_HSM_CAP_AES256_CTR |
                       AUTOVSOC_HSM_CAP_AES_CMAC;

        if (autovsoc_hsm_ecdsa_supported()) {
            cap |= AUTOVSOC_HSM_CAP_ECDSA_P256;
        }
        return cap;
    }
    case 0x08:
        return s->control;
    case 0x0c:
        return s->status;
    case 0x10:
        return s->command;
    case 0x14:
        return s->source_addr;
    case 0x18:
        return s->dest_addr;
    case 0x1c:
        return s->length;
    case 0x20:
        return s->key_slot;
    case 0x24:
        return s->algorithm;
    case 0x28:
        return s->result_status;
    case 0x2c:
        return s->irq_status;
    case 0x30:
        return s->irq_enable;
    case 0x34:
        return 0;
    case 0x38:
        return s->security_event;
    default:
        return 0;
    }
}

static void autovsoc_hsm_write(void *opaque, hwaddr offset,
                               uint64_t value, unsigned int size)
{
    AutoVSocHsmState *s = opaque;
    uint32_t v = (uint32_t)value;

    switch (offset) {
    case 0x08:
        s->control = v;
        if (v & 2u) { /* FORCE_ALERT test/security-event injection */
            s->security_event |= 1u;
            s->irq_status |= 4u;
            autovsoc_hsm_update_irqs(s);
        }
        return;
    case 0x10:
        hsm_run_command(s, v);
        return;
    case 0x14:
        s->source_addr = v;
        return;
    case 0x18:
        s->dest_addr = v;
        return;
    case 0x1c:
        s->length = v;
        return;
    case 0x20:
        s->key_slot = v;
        return;
    case 0x24:
        s->algorithm = v;
        return;
    case 0x30:
        s->irq_enable = v & 7u;
        autovsoc_hsm_update_irqs(s);
        return;
    case 0x34:
        s->irq_status &= ~(v & 7u);
        if (v & 4u) {
            s->security_event &= ~1u;
        }
        autovsoc_hsm_update_irqs(s);
        return;
    default:
        return;
    }
}

static const MemoryRegionOps autovsoc_hsm_ops = {
    .read = autovsoc_hsm_read,
    .write = autovsoc_hsm_write,
    .endianness = DEVICE_LITTLE_ENDIAN,
    .valid.min_access_size = 4,
    .valid.max_access_size = 4,
};

static void autovsoc_hsm_reset(DeviceState *dev)
{
    AutoVSocHsmState *s = AUTOVSOC_HSM(dev);
    unsigned int i;

    s->control = 0;
    s->status = 0;
    s->command = 0;
    s->source_addr = 0;
    s->dest_addr = 0;
    s->length = 0;
    s->key_slot = 0;
    s->algorithm = 0;
    s->result_status = 0;
    s->irq_status = 0;
    s->irq_enable = 0;
    s->security_event = 0;
    memset(s->keys, 0, sizeof(s->keys));
    for (i = 0; i < AUTOVSOC_HSM_NUM_KEY_SLOTS; i++) {
        s->key_len[i] = 0;
        s->key_valid[i] = false;
    }
    autovsoc_hsm_update_irqs(s);
}

static void autovsoc_hsm_realize(DeviceState *dev, Error **errp)
{
    AutoVSocHsmState *s = AUTOVSOC_HSM(dev);
    SysBusDevice *sbd = SYS_BUS_DEVICE(dev);
    unsigned int i;

    memory_region_init_io(&s->iomem, OBJECT(s), &autovsoc_hsm_ops, s,
                          TYPE_AUTOVSOC_HSM, 0x1000);
    sysbus_init_mmio(sbd, &s->iomem);
    for (i = 0; i < 3; i++) {
        sysbus_init_irq(sbd, &s->irq[i]);
    }
}

static void autovsoc_hsm_class_init(ObjectClass *oc, const void *data)
{
    DeviceClass *dc = DEVICE_CLASS(oc);

    dc->realize = autovsoc_hsm_realize;
    device_class_set_legacy_reset(dc, autovsoc_hsm_reset);
    dc->user_creatable = false;
}

static const TypeInfo autovsoc_hsm_info = {
    .name = TYPE_AUTOVSOC_HSM,
    .parent = TYPE_SYS_BUS_DEVICE,
    .instance_size = sizeof(AutoVSocHsmState),
    .class_init = autovsoc_hsm_class_init,
};

static void autovsoc_hsm_register_types(void)
{
    type_register_static(&autovsoc_hsm_info);
}

type_init(autovsoc_hsm_register_types)
