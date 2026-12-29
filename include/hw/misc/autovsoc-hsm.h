/*
 * Auto-vSoC v1 HSM crypto engine
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#ifndef HW_MISC_AUTOVSOC_HSM_H
#define HW_MISC_AUTOVSOC_HSM_H

#include "hw/core/sysbus.h"
#include "qom/object.h"

#define TYPE_AUTOVSOC_HSM "autovsoc-hsm"
OBJECT_DECLARE_SIMPLE_TYPE(AutoVSocHsmState, AUTOVSOC_HSM)

#define AUTOVSOC_HSM_NUM_KEY_SLOTS 16
#define AUTOVSOC_HSM_KEY_MAX       64
#define AUTOVSOC_HSM_MAX_BUF       4096

#define AUTOVSOC_HSM_IRQ_DONE  0
#define AUTOVSOC_HSM_IRQ_ERR   1
#define AUTOVSOC_HSM_IRQ_ALERT 2

/* Command opcodes (write to COMMAND register) */
#define AUTOVSOC_HSM_CMD_SHA256            1
#define AUTOVSOC_HSM_CMD_HMAC_SHA256       2
#define AUTOVSOC_HSM_CMD_AES_CTR_ENC       3
#define AUTOVSOC_HSM_CMD_AES_CTR_DEC       4
#define AUTOVSOC_HSM_CMD_AES_CMAC          5
#define AUTOVSOC_HSM_CMD_ECDSA_P256_VERIFY 6
#define AUTOVSOC_HSM_CMD_LOAD_KEY          7

/* RESULT_STATUS codes */
#define AUTOVSOC_HSM_RES_OK        0
#define AUTOVSOC_HSM_RES_BAD_CMD   1
#define AUTOVSOC_HSM_RES_BAD_SLOT  2
#define AUTOVSOC_HSM_RES_BAD_LEN   3
#define AUTOVSOC_HSM_RES_CRYPTO    4
#define AUTOVSOC_HSM_RES_VERIFY    5
#define AUTOVSOC_HSM_RES_UNSUPP    6

/* CAPABILITY bits */
#define AUTOVSOC_HSM_CAP_SHA256      (1u << 0)
#define AUTOVSOC_HSM_CAP_HMAC        (1u << 1)
#define AUTOVSOC_HSM_CAP_AES128_CTR  (1u << 2)
#define AUTOVSOC_HSM_CAP_AES256_CTR  (1u << 3)
#define AUTOVSOC_HSM_CAP_AES_CMAC    (1u << 4)
#define AUTOVSOC_HSM_CAP_ECDSA_P256  (1u << 5)

struct AutoVSocHsmState {
    SysBusDevice parent_obj;

    MemoryRegion iomem;
    qemu_irq irq[3];

    uint32_t control;
    uint32_t status;
    uint32_t command;
    uint32_t source_addr;
    uint32_t dest_addr;
    uint32_t length;
    uint32_t key_slot;
    uint32_t algorithm;
    uint32_t result_status;
    uint32_t irq_status;
    uint32_t irq_enable;
    uint32_t security_event;

    uint8_t keys[AUTOVSOC_HSM_NUM_KEY_SLOTS][AUTOVSOC_HSM_KEY_MAX];
    uint32_t key_len[AUTOVSOC_HSM_NUM_KEY_SLOTS];
    bool key_valid[AUTOVSOC_HSM_NUM_KEY_SLOTS];
};

int autovsoc_hsm_boot_hmac(AutoVSocHsmState *s, unsigned int slot,
                           const uint8_t *msg, size_t len,
                           uint8_t out[32]);

#endif /* HW_MISC_AUTOVSOC_HSM_H */
