/*
 * Auto-vSoC v1 per-domain view helpers (functional firewall)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include "qemu/osdep.h"
#include "hw/arm/autovsoc/autovsoc-v1.h"
#include "system/memory.h"

static uint64_t autovsoc_deny_read(void *opaque, hwaddr offset,
                                   unsigned int size)
{
    return 0;
}

static void autovsoc_deny_write(void *opaque, hwaddr offset,
                                uint64_t value, unsigned int size)
{
}

static const MemoryRegionOps autovsoc_deny_ops = {
    .read = autovsoc_deny_read,
    .write = autovsoc_deny_write,
    .endianness = DEVICE_LITTLE_ENDIAN,
    .valid.min_access_size = 1,
    .valid.max_access_size = 8,
};

void autovsoc_view_add_deny(MemoryRegion *view, const char *name,
                            uint64_t base, uint64_t size)
{
    MemoryRegion *deny = g_new0(MemoryRegion, 1);

    memory_region_init_io(deny, NULL, &autovsoc_deny_ops, NULL, name, size);
    memory_region_add_subregion_overlap(view, base, deny, 0);
}
