/*
 * Auto-vSoC v1 Cortex-M85 domain (SCP or Secure Island)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#ifndef HW_ARM_AUTOVSOC_M85_DOMAIN_H
#define HW_ARM_AUTOVSOC_M85_DOMAIN_H

#include "hw/core/sysbus.h"
#include "hw/arm/armv7m.h"
#include "qom/object.h"

#define TYPE_AUTOVSOC_M85_DOMAIN "autovsoc-m85-domain"
OBJECT_DECLARE_SIMPLE_TYPE(AutoVSocM85Domain, AUTOVSOC_M85_DOMAIN)

struct AutoVSocM85Domain {
    SysBusDevice parent_obj;

    ARMv7MState armv7m;
    MemoryRegion sram;
    MemoryRegion view;
    MemoryRegion sram_alias;
    MemoryRegion sys_alias;
    Clock *cpuclk;

    uint64_t sram_base;
    uint64_t sram_size;
    uint64_t init_svtor;
    uint32_t num_irq;
    bool secure;
};

ARMCPU *autovsoc_m85_domain_cpu(AutoVSocM85Domain *s);
qemu_irq autovsoc_m85_domain_irq(AutoVSocM85Domain *s, unsigned int irq);

#endif /* HW_ARM_AUTOVSOC_M85_DOMAIN_H */
