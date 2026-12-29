/*
 * Auto-vSoC v1 DSU-120AE application cluster (2x Cortex-A720AE)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include "qemu/osdep.h"
#include "qapi/error.h"
#include "hw/core/cpu.h"
#include "hw/arm/autovsoc/autovsoc-dsu120ae.h"
#include "system/address-spaces.h"
#include "system/memory.h"
#include "system/reset.h"
#include "qom/object.h"

static void autovsoc_dsu120ae_init(Object *obj)
{
    AutoVSocDsu120ae *s = AUTOVSOC_DSU120AE(obj);
    unsigned int i;

    for (i = 0; i < AUTOVSOC_V1_NUM_AP_CPUS; i++) {
        g_autofree char *name = g_strdup_printf("cpu%u", i);

        object_initialize_child(obj, name, &s->cpu[i],
                                ARM_CPU_TYPE_NAME("cortex-a720ae"));
    }
}

static void autovsoc_dsu120ae_realize(DeviceState *dev, Error **errp)
{
    AutoVSocDsu120ae *s = AUTOVSOC_DSU120AE(dev);
    MemoryRegion *sysmem = get_system_memory();
    Error *local_err = NULL;
    unsigned int i;

    memory_region_init_ram(&s->app_sram, OBJECT(s), "autovsoc-v1.app-sram",
                           AUTOVSOC_V1_APP_SRAM_SIZE, &error_fatal);
    memory_region_add_subregion(sysmem, AUTOVSOC_V1_APP_SRAM_BASE,
                                &s->app_sram);

    memory_region_init(&s->view, OBJECT(s), "autovsoc-v1.app-view",
                       UINT64_MAX);
    memory_region_init_alias(&s->sys_alias, OBJECT(s),
                             "autovsoc-v1.app-sys-alias", sysmem, 0,
                             UINT64_MAX);
    memory_region_add_subregion_overlap(&s->view, 0, &s->sys_alias, -1);
    memory_region_init_alias(&s->boot_alias, OBJECT(s),
                             "autovsoc-v1.app-boot-alias", &s->app_sram, 0,
                             AUTOVSOC_V1_BOOT_ALIAS_SIZE);
    memory_region_add_subregion_overlap(&s->view, 0, &s->boot_alias, 0);

    for (i = 0; i < AUTOVSOC_V1_NUM_AP_CPUS; i++) {
        ARMCPU *cpu = &s->cpu[i];

        object_property_set_link(OBJECT(cpu), "memory", OBJECT(&s->view),
                                 &error_abort);
        object_property_set_uint(OBJECT(cpu), "mp-affinity", i, &error_abort);
        if (!qdev_realize(DEVICE(cpu), NULL, &local_err)) {
            error_propagate(errp, local_err);
            return;
        }
        qemu_register_reset(autovsoc_cpu_reset, cpu);
    }
}

ARMCPU *autovsoc_dsu120ae_get_cpu(AutoVSocDsu120ae *s, unsigned int index)
{
    assert(index < AUTOVSOC_V1_NUM_AP_CPUS);
    return &s->cpu[index];
}

static void autovsoc_dsu120ae_class_init(ObjectClass *oc, const void *data)
{
    DeviceClass *dc = DEVICE_CLASS(oc);

    dc->realize = autovsoc_dsu120ae_realize;
    dc->user_creatable = false;
}

static const TypeInfo autovsoc_dsu120ae_info = {
    .name = TYPE_AUTOVSOC_DSU120AE,
    .parent = TYPE_SYS_BUS_DEVICE,
    .instance_size = sizeof(AutoVSocDsu120ae),
    .instance_init = autovsoc_dsu120ae_init,
    .class_init = autovsoc_dsu120ae_class_init,
};

static void autovsoc_dsu120ae_register_types(void)
{
    type_register_static(&autovsoc_dsu120ae_info);
}

type_init(autovsoc_dsu120ae_register_types)
