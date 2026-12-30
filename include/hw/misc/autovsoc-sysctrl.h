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

#define AUTOVSOC_SYSCTRL_NUM_POWER_DOMAINS 7
#define AUTOVSOC_POWER_APP       0
#define AUTOVSOC_POWER_SAFETY    1
#define AUTOVSOC_POWER_SCP       2
#define AUTOVSOC_POWER_SEC       3
#define AUTOVSOC_POWER_SEC_ENG   4
#define AUTOVSOC_POWER_VIDEO     5
#define AUTOVSOC_POWER_DMA_FAB   6

struct AutoVSocV1Sysctrl {
    SysBusDevice parent_obj;

    MemoryRegion iomem;
    qemu_irq reset_lines[AUTOVSOC_SYSCTRL_NUM_RESETS];
    uint32_t reset_status;
    uint32_t clock_enable;
    uint32_t power_enable;
    uint32_t power_status;
    uint32_t power_fault;
    bool strict_power;
};

#endif /* HW_MISC_AUTOVSOC_SYSCTRL_H */
