/*
 * SAIL-R52 Safety Island
 *
 * Reusable subsystem containing the four-core Cortex-R52 cluster, the
 * GICv3 interrupt controller and the island shared SRAM.
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include "qemu/osdep.h"
#include "qapi/error.h"
#include "hw/core/qdev-properties.h"
#include "hw/arm/sail/sail-r52-island.h"
#include "qom/object.h"

static void sail_r52_island_init(Object *obj)
{
    SailR52Island *s = SAIL_R52_ISLAND(obj);

    object_initialize_child(obj, "cluster", &s->cluster,
                            TYPE_SAIL_R52_CLUSTER);
    object_initialize_child(obj, "gic", &s->gic, TYPE_ARM_GICV3);
}

static void sail_r52_island_realize(DeviceState *dev, Error **errp)
{
    SailR52Island *s = SAIL_R52_ISLAND(dev);
    Error *local_err = NULL;

    if (!s->memory_region) {
        error_setg(errp, "sail-r52-island: 'memory-region' link must be set");
        return;
    }

    object_property_set_link(OBJECT(&s->cluster), "memory",
                             OBJECT(s->memory_region), &error_abort);
    if (!qdev_realize(DEVICE(&s->cluster), NULL, &local_err)) {
        error_propagate(errp, local_err);
        return;
    }

    sail_r52_island_init_memory(s);
    sail_r52_island_init_interrupt(s);
}

static const Property sail_r52_island_properties[] = {
    DEFINE_PROP_LINK("memory-region", SailR52Island, memory_region,
                     TYPE_MEMORY_REGION, MemoryRegion *),
};

static void sail_r52_island_class_init(ObjectClass *oc, const void *data)
{
    DeviceClass *dc = DEVICE_CLASS(oc);

    dc->realize = sail_r52_island_realize;
    dc->user_creatable = false;
    device_class_set_props(dc, sail_r52_island_properties);
}

static const TypeInfo sail_r52_island_info = {
    .name = TYPE_SAIL_R52_ISLAND,
    .parent = TYPE_DEVICE,
    .instance_size = sizeof(SailR52Island),
    .instance_init = sail_r52_island_init,
    .class_init = sail_r52_island_class_init,
};

static void sail_r52_island_register_types(void)
{
    type_register_static(&sail_r52_island_info);
}

type_init(sail_r52_island_register_types)
