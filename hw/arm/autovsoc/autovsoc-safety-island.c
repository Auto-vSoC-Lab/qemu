/*
 * Auto-vSoC v1 Safety Island (2x Cortex-R52)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include "qemu/osdep.h"
#include "qapi/error.h"
#include "hw/core/cpu.h"
#include "hw/core/qdev-properties.h"
#include "hw/arm/autovsoc/autovsoc-safety-island.h"
#include "hw/arm/bsa.h"
#include "hw/intc/arm_gicv3.h"
#include "system/address-spaces.h"
#include "system/memory.h"
#include "system/reset.h"
#include "qobject/qlist.h"
#include "qom/object.h"

static void autovsoc_safety_island_init(Object *obj)
{
    AutoVSocSafetyIsland *s = AUTOVSOC_SAFETY_ISLAND(obj);
    unsigned int i;

    for (i = 0; i < AUTOVSOC_V1_NUM_R52_CPUS; i++) {
        g_autofree char *name = g_strdup_printf("cpu%u", i);

        object_initialize_child(obj, name, &s->cpu[i],
                                ARM_CPU_TYPE_NAME("cortex-r52"));
    }
    object_initialize_child(obj, "gic", &s->gic, TYPE_ARM_GICV3);
}

static void autovsoc_safety_island_init_gic(AutoVSocSafetyIsland *s)
{
    DeviceState *gicdev = DEVICE(&s->gic);
    SysBusDevice *gicsbd = SYS_BUS_DEVICE(&s->gic);
    QList *redist_region_count = qlist_new();
    unsigned int i;

    qdev_prop_set_uint32(gicdev, "num-cpu", AUTOVSOC_V1_NUM_R52_CPUS);
    qdev_prop_set_uint32(gicdev, "num-irq",
                         AUTOVSOC_V1_NUM_SPIS + GIC_INTERNAL);
    qlist_append_int(redist_region_count, AUTOVSOC_V1_NUM_R52_CPUS);
    qdev_prop_set_array(gicdev, "redist-region-count", redist_region_count);
    qdev_prop_set_uint32(gicdev, "first-cpu-index", AUTOVSOC_V1_NUM_AP_CPUS);
    object_property_set_link(OBJECT(&s->gic), "sysmem",
                             OBJECT(get_system_memory()), &error_fatal);
    sysbus_realize(gicsbd, &error_fatal);
    sysbus_mmio_map(gicsbd, 0, AUTOVSOC_V1_SAFETY_GICD_BASE);
    sysbus_mmio_map(gicsbd, 1, AUTOVSOC_V1_SAFETY_GICR_BASE);

    for (i = 0; i < AUTOVSOC_V1_NUM_R52_CPUS; i++) {
        DeviceState *cpudev = DEVICE(&s->cpu[i]);
        int intidbase = AUTOVSOC_V1_NUM_SPIS + i * GIC_INTERNAL;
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
                                    qdev_get_gpio_in(gicdev, intidbase +
                                                     ARCH_GIC_MAINT_IRQ));
        qdev_connect_gpio_out_named(cpudev, "pmu-interrupt", 0,
                                    qdev_get_gpio_in(gicdev, intidbase +
                                                     VIRTUAL_PMU_IRQ));
        sysbus_connect_irq(gicsbd, i,
                           qdev_get_gpio_in(cpudev, ARM_CPU_IRQ));
        sysbus_connect_irq(gicsbd, i + AUTOVSOC_V1_NUM_R52_CPUS,
                           qdev_get_gpio_in(cpudev, ARM_CPU_FIQ));
        sysbus_connect_irq(gicsbd, i + 2 * AUTOVSOC_V1_NUM_R52_CPUS,
                           qdev_get_gpio_in(cpudev, ARM_CPU_VIRQ));
        sysbus_connect_irq(gicsbd, i + 3 * AUTOVSOC_V1_NUM_R52_CPUS,
                           qdev_get_gpio_in(cpudev, ARM_CPU_VFIQ));
    }
}

static void autovsoc_safety_island_realize(DeviceState *dev, Error **errp)
{
    AutoVSocSafetyIsland *s = AUTOVSOC_SAFETY_ISLAND(dev);
    MemoryRegion *sysmem = get_system_memory();
    Error *local_err = NULL;
    unsigned int i;

    memory_region_init_ram(&s->safety_sram, OBJECT(s),
                           "autovsoc-v1.safety-sram",
                           AUTOVSOC_V1_SAFETY_SRAM_SIZE, &error_fatal);
    memory_region_add_subregion(sysmem, AUTOVSOC_V1_SAFETY_SRAM_BASE,
                                &s->safety_sram);

    memory_region_init(&s->view, OBJECT(s), "autovsoc-v1.safety-view",
                       UINT64_MAX);
    memory_region_init_alias(&s->sys_alias, OBJECT(s),
                             "autovsoc-v1.safety-sys-alias", sysmem, 0,
                             UINT64_MAX);
    memory_region_add_subregion_overlap(&s->view, 0, &s->sys_alias, -1);
    memory_region_init_alias(&s->boot_alias, OBJECT(s),
                             "autovsoc-v1.safety-boot-alias",
                             &s->safety_sram, 0,
                             AUTOVSOC_V1_BOOT_ALIAS_SIZE);
    memory_region_add_subregion_overlap(&s->view, 0, &s->boot_alias, 0);
    autovsoc_view_add_deny(&s->view, "autovsoc-v1.safety-deny-sec-sram",
                           AUTOVSOC_V1_SEC_SRAM_BASE,
                           AUTOVSOC_V1_SEC_SRAM_SIZE);

    for (i = 0; i < AUTOVSOC_V1_NUM_R52_CPUS; i++) {
        ARMCPU *cpu = &s->cpu[i];

        object_property_set_link(OBJECT(cpu), "memory", OBJECT(&s->view),
                                 &error_abort);
        object_property_set_uint(OBJECT(cpu), "mp-affinity",
                                 AUTOVSOC_V1_NUM_AP_CPUS + i, &error_abort);
        object_property_set_int(OBJECT(cpu), "reset-cbar",
                                AUTOVSOC_V1_SAFETY_GICD_BASE, &error_abort);
        if (!qdev_realize(DEVICE(cpu), NULL, &local_err)) {
            error_propagate(errp, local_err);
            return;
        }
        qemu_register_reset(autovsoc_cpu_reset, cpu);
    }
    autovsoc_safety_island_init_gic(s);
}

qemu_irq autovsoc_safety_island_spi_irq(AutoVSocSafetyIsland *s,
                                        unsigned int spi)
{
    assert(spi < AUTOVSOC_V1_NUM_SPIS);
    return qdev_get_gpio_in(DEVICE(&s->gic), spi);
}

ARMCPU *autovsoc_safety_island_get_cpu(AutoVSocSafetyIsland *s,
                                       unsigned int index)
{
    assert(index < AUTOVSOC_V1_NUM_R52_CPUS);
    return &s->cpu[index];
}

static void autovsoc_safety_island_class_init(ObjectClass *oc, const void *data)
{
    DeviceClass *dc = DEVICE_CLASS(oc);

    dc->realize = autovsoc_safety_island_realize;
    dc->user_creatable = false;
}

static const TypeInfo autovsoc_safety_island_info = {
    .name = TYPE_AUTOVSOC_SAFETY_ISLAND,
    .parent = TYPE_SYS_BUS_DEVICE,
    .instance_size = sizeof(AutoVSocSafetyIsland),
    .instance_init = autovsoc_safety_island_init,
    .class_init = autovsoc_safety_island_class_init,
};

static void autovsoc_safety_island_register_types(void)
{
    type_register_static(&autovsoc_safety_island_info);
}

type_init(autovsoc_safety_island_register_types)
