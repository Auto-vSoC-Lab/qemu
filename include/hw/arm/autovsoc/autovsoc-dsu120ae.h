/*
 * Auto-vSoC v1 DSU-120AE application cluster (2x Cortex-A720AE)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#ifndef HW_ARM_AUTOVSOC_DSU120AE_H
#define HW_ARM_AUTOVSOC_DSU120AE_H

#include "hw/core/sysbus.h"
#include "hw/arm/autovsoc/autovsoc-v1.h"
#include "hw/intc/arm_gicv3.h"
#include "target/arm/cpu.h"
#include "qom/object.h"

#define TYPE_AUTOVSOC_DSU120AE "autovsoc-dsu120ae"
OBJECT_DECLARE_SIMPLE_TYPE(AutoVSocDsu120ae, AUTOVSOC_DSU120AE)

struct AutoVSocDsu120ae {
    SysBusDevice parent_obj;

    ARMCPU cpu[AUTOVSOC_V1_NUM_AP_CPUS];
    GICv3State gic;
    MemoryRegion app_sram;
    MemoryRegion view;
    MemoryRegion boot_alias;
    MemoryRegion sys_alias;
};

ARMCPU *autovsoc_dsu120ae_get_cpu(AutoVSocDsu120ae *s, unsigned int index);
qemu_irq autovsoc_dsu120ae_spi_irq(AutoVSocDsu120ae *s, unsigned int spi);

#endif /* HW_ARM_AUTOVSOC_DSU120AE_H */
