/*
 * Auto-vSoC v1 TRNG model (deterministic test mode by default)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#ifndef HW_MISC_AUTOVSOC_TRNG_H
#define HW_MISC_AUTOVSOC_TRNG_H

#include "hw/core/sysbus.h"
#include "hw/core/irq.h"
#include "qom/object.h"

#define TYPE_AUTOVSOC_TRNG "autovsoc-trng"
OBJECT_DECLARE_SIMPLE_TYPE(AutoVSocTrngState, AUTOVSOC_TRNG)

struct AutoVSocTrngState {
    SysBusDevice parent_obj;

    MemoryRegion iomem;
    qemu_irq irq;
    uint64_t seed;
    bool deterministic;
    uint64_t state;
    uint32_t ctrl;
};

#endif /* HW_MISC_AUTOVSOC_TRNG_H */
