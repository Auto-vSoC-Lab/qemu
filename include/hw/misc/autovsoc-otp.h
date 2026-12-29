/*
 * Auto-vSoC v1 OTP/eFuse model
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#ifndef HW_MISC_AUTOVSOC_OTP_H
#define HW_MISC_AUTOVSOC_OTP_H

#include "hw/core/sysbus.h"
#include "qom/object.h"

#define TYPE_AUTOVSOC_OTP "autovsoc-otp"
OBJECT_DECLARE_SIMPLE_TYPE(AutoVSocOtpState, AUTOVSOC_OTP)

#define AUTOVSOC_OTP_WORDS 256

struct AutoVSocOtpState {
    SysBusDevice parent_obj;

    MemoryRegion iomem;
    uint32_t fuse[AUTOVSOC_OTP_WORDS];
    uint32_t addr;
    uint32_t data;
    uint32_t status;
    uint32_t lock;
};

#endif /* HW_MISC_AUTOVSOC_OTP_H */
