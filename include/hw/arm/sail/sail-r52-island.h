/*
 * SAIL-R52 Safety Island
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#ifndef HW_ARM_SAIL_R52_ISLAND_H
#define HW_ARM_SAIL_R52_ISLAND_H

#include "system/memory.h"
#include "hw/core/irq.h"
#include "hw/core/qdev.h"
#include "hw/arm/sail/sail-r52-cluster.h"
#include "hw/intc/arm_gicv3.h"
#include "qom/object.h"

#define TYPE_SAIL_R52_ISLAND "sail-r52-island"
OBJECT_DECLARE_SIMPLE_TYPE(SailR52Island, SAIL_R52_ISLAND)

struct SailR52Island {
    DeviceState parent_obj;

    /*
     * Address-space container provided by the integrating SoC/board.
     * The island maps its shared SRAM and GIC into this container and
     * passes it to the Cortex-R52 cluster as the CPUs' memory space.
     */
    MemoryRegion *memory_region;

    SailR52Cluster cluster;
    GICv3State gic;
    MemoryRegion shared_sram;
};

/*
 * Return the qemu_irq line feeding GIC SPI @spi (0 <= spi < SAIL_R52_NUM_SPIS).
 * The island must have been realized.
 */
qemu_irq sail_r52_island_spi_irq(SailR52Island *s, unsigned int spi);

/* Internal helpers used by sail-r52-island.c. */
void sail_r52_island_init_memory(SailR52Island *s);
void sail_r52_island_init_interrupt(SailR52Island *s);

#endif /* HW_ARM_SAIL_R52_ISLAND_H */
