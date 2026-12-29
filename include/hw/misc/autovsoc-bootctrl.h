/*
 * Auto-vSoC v1 secure boot controller
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#ifndef HW_MISC_AUTOVSOC_BOOTCTRL_H
#define HW_MISC_AUTOVSOC_BOOTCTRL_H

#include "hw/core/sysbus.h"
#include "hw/misc/autovsoc-hsm.h"
#include "hw/misc/autovsoc-otp.h"
#include "hw/misc/autovsoc-secdebug.h"
#include "qom/object.h"

#define TYPE_AUTOVSOC_V1_BOOTCTRL "autovsoc-v1-bootctrl"
OBJECT_DECLARE_SIMPLE_TYPE(AutoVSocBootctrlState, AUTOVSOC_V1_BOOTCTRL)

#define AUTOVSOC_BOOT_RESULT_PASS           0
#define AUTOVSOC_BOOT_RESULT_SIG_FAIL       1
#define AUTOVSOC_BOOT_RESULT_ROLLBACK       2
#define AUTOVSOC_BOOT_RESULT_REVOKED        3
#define AUTOVSOC_BOOT_RESULT_LIFECYCLE_DENY 4
#define AUTOVSOC_BOOT_RESULT_BAD_ARG        5

struct AutoVSocBootctrlState {
    SysBusDevice parent_obj;

    MemoryRegion iomem;
    qemu_irq irq;

    AutoVSocHsmState *hsm;
    AutoVSocOtpState *otp;
    AutoVSocSecdebugState *secdebug;

    uint32_t image_addr;
    uint32_t image_len;
    uint32_t image_counter;
    uint32_t result;
    uint32_t release;
    uint32_t irq_status;
    uint8_t digest[32];
};

void autovsoc_bootctrl_set_devices(AutoVSocBootctrlState *s,
                                   AutoVSocHsmState *hsm,
                                   AutoVSocOtpState *otp,
                                   AutoVSocSecdebugState *secdebug);

#endif /* HW_MISC_AUTOVSOC_BOOTCTRL_H */
