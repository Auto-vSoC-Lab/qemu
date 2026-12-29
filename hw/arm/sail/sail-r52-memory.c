/*
 * SAIL-R52 Safety Island memory subsystem
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include "qemu/osdep.h"
#include "qapi/error.h"
#include "hw/arm/sail/sail-r52-island.h"
#include "system/memory.h"

void sail_r52_island_init_memory(SailR52Island *s)
{
    memory_region_init_ram(&s->shared_sram, OBJECT(s),
                           "sail-r52.shared-sram",
                           SAIL_R52_SHARED_SRAM_SIZE, &error_fatal);
    memory_region_add_subregion(s->memory_region,
                                SAIL_R52_SHARED_SRAM_BASE,
                                &s->shared_sram);
}
