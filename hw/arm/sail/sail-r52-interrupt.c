/*
 * SAIL-R52 Safety Island interrupt subsystem
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include "qemu/osdep.h"
#include "qapi/error.h"
#include "hw/core/qdev-properties.h"
#include "hw/core/sysbus.h"
#include "hw/arm/bsa.h"
#include "hw/arm/sail/sail-r52-island.h"
#include "hw/intc/arm_gicv3.h"
#include "qobject/qlist.h"

void sail_r52_island_init_interrupt(SailR52Island *s)
{
    DeviceState *gicdev = DEVICE(&s->gic);
    SysBusDevice *gicsbd = SYS_BUS_DEVICE(&s->gic);
    QList *redist_region_count = qlist_new();
    unsigned int i;

    qdev_prop_set_uint32(gicdev, "num-cpu", SAIL_R52_NUM_CPUS);
    qdev_prop_set_uint32(gicdev, "num-irq",
                         SAIL_R52_NUM_SPIS + GIC_INTERNAL);
    qlist_append_int(redist_region_count, SAIL_R52_NUM_CPUS);
    qdev_prop_set_array(gicdev, "redist-region-count", redist_region_count);
    object_property_set_link(OBJECT(&s->gic), "sysmem",
                             OBJECT(s->memory_region), &error_fatal);
    sysbus_realize(gicsbd, &error_fatal);

    memory_region_add_subregion(s->memory_region, SAIL_R52_GICD_BASE,
                                sysbus_mmio_get_region(gicsbd, 0));
    memory_region_add_subregion(s->memory_region, SAIL_R52_GICR_BASE,
                                sysbus_mmio_get_region(gicsbd, 1));

    for (i = 0; i < SAIL_R52_NUM_CPUS; i++) {
        ARMCPU *cpu = sail_r52_cluster_get_cpu(&s->cluster, i);
        DeviceState *cpudev = DEVICE(cpu);
        int intidbase = SAIL_R52_NUM_SPIS + i * GIC_INTERNAL;
        const int timer_irq[] = {
            [GTIMER_PHYS] = ARCH_TIMER_NS_EL1_IRQ,
            [GTIMER_VIRT] = ARCH_TIMER_VIRT_IRQ,
            [GTIMER_HYP]  = ARCH_TIMER_NS_EL2_IRQ,
        };
        int irq;

        for (irq = 0; irq < ARRAY_SIZE(timer_irq); irq++) {
            qdev_connect_gpio_out(cpudev, irq,
                                  qdev_get_gpio_in(gicdev,
                                                   intidbase + timer_irq[irq]));
        }

        qdev_connect_gpio_out_named(cpudev, "gicv3-maintenance-interrupt", 0,
                                    qdev_get_gpio_in(gicdev,
                                                     intidbase +
                                                     ARCH_GIC_MAINT_IRQ));
        qdev_connect_gpio_out_named(cpudev, "pmu-interrupt", 0,
                                    qdev_get_gpio_in(gicdev,
                                                     intidbase +
                                                     VIRTUAL_PMU_IRQ));

        sysbus_connect_irq(gicsbd, i,
                           qdev_get_gpio_in(cpudev, ARM_CPU_IRQ));
        sysbus_connect_irq(gicsbd, i + SAIL_R52_NUM_CPUS,
                           qdev_get_gpio_in(cpudev, ARM_CPU_FIQ));
        sysbus_connect_irq(gicsbd, i + 2 * SAIL_R52_NUM_CPUS,
                           qdev_get_gpio_in(cpudev, ARM_CPU_VIRQ));
        sysbus_connect_irq(gicsbd, i + 3 * SAIL_R52_NUM_CPUS,
                           qdev_get_gpio_in(cpudev, ARM_CPU_VFIQ));
    }
}

qemu_irq sail_r52_island_spi_irq(SailR52Island *s, unsigned int spi)
{
    assert(spi < SAIL_R52_NUM_SPIS);
    return qdev_get_gpio_in(DEVICE(&s->gic), spi);
}
