/*
 * Auto-vSoC v1 secure debug / lifecycle controller
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#ifndef HW_MISC_AUTOVSOC_SECDEBUG_H
#define HW_MISC_AUTOVSOC_SECDEBUG_H

#include "hw/core/sysbus.h"
#include "hw/core/irq.h"
#include "qom/object.h"

#define TYPE_AUTOVSOC_SECDEBUG "autovsoc-secdebug"
OBJECT_DECLARE_SIMPLE_TYPE(AutoVSocSecdebugState, AUTOVSOC_SECDEBUG)

#define AUTOVSOC_LIFECYCLE_OPEN         0
#define AUTOVSOC_LIFECYCLE_PROVISIONED  1
#define AUTOVSOC_LIFECYCLE_LOCKED       2
#define AUTOVSOC_LIFECYCLE_RMA          3

struct AutoVSocSecdebugState {
    SysBusDevice parent_obj;

    MemoryRegion iomem;
    qemu_irq irq;
    uint32_t state;
    uint32_t debug_enable;
};

#endif /* HW_MISC_AUTOVSOC_SECDEBUG_H */
