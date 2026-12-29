/*
 * Auto-vSoC v1 reference machine
 *
 * Heterogeneous machine with 2x Cortex-A720AE, 2x Cortex-R52 and two
 * independent Cortex-M85 processors (SCP and Secure Island).
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include "qemu/osdep.h"
#include "qapi/error.h"
#include "qemu/units.h"
#include "system/address-spaces.h"
#include "system/memory.h"
#include "hw/core/boards.h"
#include "hw/core/sysbus.h"
#include "hw/arm/autovsoc/autovsoc-v1.h"
#include "hw/arm/autovsoc/autovsoc-v1-soc.h"
#include "qom/object.h"

struct AutoVSocV1RefMachineState {
    MachineState parent_obj;
    AutoVSocV1State soc;
};

#define TYPE_AUTOVSOC_V1_REF_MACHINE MACHINE_TYPE_NAME("autovsoc-v1-ref")
OBJECT_DECLARE_SIMPLE_TYPE(AutoVSocV1RefMachineState,
                           AUTOVSOC_V1_REF_MACHINE)

static void autovsoc_v1_ref_init(MachineState *machine)
{
    AutoVSocV1RefMachineState *s = AUTOVSOC_V1_REF_MACHINE(machine);
    MemoryRegion *sysmem = get_system_memory();

    object_initialize_child(OBJECT(machine), "soc", &s->soc,
                            TYPE_AUTOVSOC_V1_SOC);
    sysbus_realize(SYS_BUS_DEVICE(&s->soc), &error_fatal);

    memory_region_add_subregion(sysmem, AUTOVSOC_V1_DRAM_BASE, machine->ram);
}

static void autovsoc_v1_ref_class_init(ObjectClass *oc, const void *data)
{
    MachineClass *mc = MACHINE_CLASS(oc);

    mc->desc = "Auto-vSoC v1 heterogeneous reference machine "
               "(2x Cortex-A720AE, 2x Cortex-R52, 2x Cortex-M85)";
    mc->init = autovsoc_v1_ref_init;
    mc->default_cpus = 6;
    mc->min_cpus = 6;
    mc->max_cpus = 6;
    mc->default_ram_size = AUTOVSOC_V1_DEFAULT_DRAM_SIZE;
    mc->default_ram_id = "autovsoc-v1.dram";
    mc->no_floppy = 1;
    mc->no_cdrom = 1;
    mc->no_parallel = 1;
}

static const TypeInfo autovsoc_v1_ref_machine_info = {
    .name = TYPE_AUTOVSOC_V1_REF_MACHINE,
    .parent = TYPE_MACHINE,
    .instance_size = sizeof(AutoVSocV1RefMachineState),
    .class_init = autovsoc_v1_ref_class_init,
};

static void autovsoc_v1_ref_machine_register_types(void)
{
    type_register_static(&autovsoc_v1_ref_machine_info);
}

type_init(autovsoc_v1_ref_machine_register_types)
