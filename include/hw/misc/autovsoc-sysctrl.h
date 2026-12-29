/*
 * Auto-vSoC v1 system controller
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#ifndef HW_MISC_AUTOVSOC_SYSCTRL_H
#define HW_MISC_AUTOVSOC_SYSCTRL_H

#include "hw/core/sysbus.h"
#include "qom/object.h"

#define TYPE_AUTOVSOC_V1_SYSCTRL "autovsoc-v1-sysctrl"
OBJECT_DECLARE_SIMPLE_TYPE(AutoVSocV1Sysctrl, AUTOVSOC_V1_SYSCTRL)

#define AUTOVSOC_SYSCTRL_NUM_RESETS 6
#define AUTOVSOC_RESET_APP      0
#define AUTOVSOC_RESET_SAFETY   1
#define AUTOVSOC_RESET_SCP      2
#define AUTOVSOC_RESET_SEC      3
#define AUTOVSOC_RESET_SEC_ENG  4
#define AUTOVSOC_RESET_SYSTEM   5

struct AutoVSocV1Sysctrl {
    SysBusDevice parent_obj;

    MemoryRegion iomem;
    qemu_irq reset_lines[AUTOVSOC_SYSCTRL_NUM_RESETS];
    uint32_t reset_status;
    uint32_t clock_enable;
};

#endif /* HW_MISC_AUTOVSOC_SYSCTRL_H */
