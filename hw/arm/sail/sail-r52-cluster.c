/*
 * SAIL-R52 Cortex-R52 quad-core cluster
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include "qemu/osdep.h"
#include "qapi/error.h"
#include "hw/core/qdev-properties.h"
#include "hw/arm/sail/sail-r52-cluster.h"
#include "qom/object.h"

static void sail_r52_cluster_init(Object *obj)
{
    SailR52Cluster *s = SAIL_R52_CLUSTER(obj);
    unsigned int i;

    for (i = 0; i < SAIL_R52_NUM_CPUS; i++) {
        g_autofree char *name = g_strdup_printf("cpu%u", i);

        object_initialize_child(obj, name, &s->cpu[i],
                                ARM_CPU_TYPE_NAME("cortex-r52"));
    }
}

static void sail_r52_cluster_realize(DeviceState *dev, Error **errp)
{
    SailR52Cluster *s = SAIL_R52_CLUSTER(dev);
    unsigned int i;

    if (!s->memory) {
        error_setg(errp, "sail-r52-cluster: 'memory' link must be set");
        return;
    }

    for (i = 0; i < SAIL_R52_NUM_CPUS; i++) {
        ARMCPU *cpu = &s->cpu[i];
        Error *local_err = NULL;

        object_property_set_link(OBJECT(cpu), "memory",
                                 OBJECT(s->memory), &error_abort);
        object_property_set_uint(OBJECT(cpu), "mp-affinity", i, &error_abort);
        object_property_set_int(OBJECT(cpu), "reset-cbar",
                                SAIL_R52_GICD_BASE, &error_abort);
        if (!qdev_realize(DEVICE(cpu), NULL, &local_err)) {
            error_propagate(errp, local_err);
            return;
        }
    }
}

ARMCPU *sail_r52_cluster_get_cpu(SailR52Cluster *s, unsigned int index)
{
    assert(index < SAIL_R52_NUM_CPUS);
    return &s->cpu[index];
}

static const Property sail_r52_cluster_properties[] = {
    DEFINE_PROP_LINK("memory", SailR52Cluster, memory, TYPE_MEMORY_REGION,
                     MemoryRegion *),
};

static void sail_r52_cluster_class_init(ObjectClass *oc, const void *data)
{
    DeviceClass *dc = DEVICE_CLASS(oc);

    dc->realize = sail_r52_cluster_realize;
    dc->user_creatable = false;
    device_class_set_props(dc, sail_r52_cluster_properties);
}

static const TypeInfo sail_r52_cluster_info = {
    .name = TYPE_SAIL_R52_CLUSTER,
    .parent = TYPE_DEVICE,
    .instance_size = sizeof(SailR52Cluster),
    .instance_init = sail_r52_cluster_init,
    .class_init = sail_r52_cluster_class_init,
};

static void sail_r52_cluster_register_types(void)
{
    type_register_static(&sail_r52_cluster_info);
}

type_init(sail_r52_cluster_register_types)
