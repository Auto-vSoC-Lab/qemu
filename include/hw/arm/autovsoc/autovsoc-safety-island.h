/*
 * Auto-vSoC v1 Safety Island (2x Cortex-R52)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#ifndef HW_ARM_AUTOVSOC_SAFETY_ISLAND_H
#define HW_ARM_AUTOVSOC_SAFETY_ISLAND_H

#include "hw/core/sysbus.h"
#include "hw/arm/autovsoc/autovsoc-v1.h"
#include "hw/intc/arm_gicv3.h"
#include "target/arm/cpu.h"
#include "qom/object.h"

#define TYPE_AUTOVSOC_SAFETY_ISLAND "autovsoc-safety-island"
OBJECT_DECLARE_SIMPLE_TYPE(AutoVSocSafetyIsland, AUTOVSOC_SAFETY_ISLAND)

struct AutoVSocSafetyIsland {
    SysBusDevice parent_obj;

    ARMCPU cpu[AUTOVSOC_V1_NUM_R52_CPUS];
    GICv3State gic;
    MemoryRegion safety_sram;
    MemoryRegion view;
    MemoryRegion boot_alias;
    MemoryRegion sys_alias;
};

ARMCPU *autovsoc_safety_island_get_cpu(AutoVSocSafetyIsland *s,
                                       unsigned int index);
qemu_irq autovsoc_safety_island_spi_irq(AutoVSocSafetyIsland *s,
                                        unsigned int spi);

#endif /* HW_ARM_AUTOVSOC_SAFETY_ISLAND_H */
