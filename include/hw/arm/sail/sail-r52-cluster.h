/*
 * SAIL-R52 Cortex-R52 quad-core cluster
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#ifndef HW_ARM_SAIL_R52_CLUSTER_H
#define HW_ARM_SAIL_R52_CLUSTER_H

#include "system/memory.h"
#include "hw/core/qdev.h"
#include "hw/arm/sail/sail-r52.h"
#include "target/arm/cpu.h"
#include "qom/object.h"

#define TYPE_SAIL_R52_CLUSTER "sail-r52-cluster"
OBJECT_DECLARE_SIMPLE_TYPE(SailR52Cluster, SAIL_R52_CLUSTER)

struct SailR52Cluster {
    DeviceState parent_obj;

    ARMCPU cpu[SAIL_R52_NUM_CPUS];
    MemoryRegion *memory;
};

/*
 * Return the CPU object for @index, 0 <= index < SAIL_R52_NUM_CPUS.
 * The cluster must have been realized.
 */
ARMCPU *sail_r52_cluster_get_cpu(SailR52Cluster *s, unsigned int index);

#endif /* HW_ARM_SAIL_R52_CLUSTER_H */
