/*
 * SAIL-R52 Safety Island Reference Platform
 *
 * Standalone reference board containing a reusable SAIL-R52 island
 * (four Cortex-R52 cores, GICv3, shared SRAM), boot memory, system RAM,
 * a PL011 debug UART, two CAN FD controllers and an Ethernet MAC.
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include "qemu/osdep.h"
#include "qapi/error.h"
#include "qemu/cutils.h"
#include "qemu/error-report.h"
#include "qemu/units.h"
#include "system/address-spaces.h"
#include "system/system.h"
#include "system/memory.h"
#include "hw/core/boards.h"
#include "hw/core/qdev-properties.h"
#include "hw/core/sysbus.h"
#include "hw/arm/boot.h"
#include "hw/arm/sail/sail-r52-island.h"
#include "hw/char/pl011.h"
#include "hw/net/lan9118.h"
#include "hw/net/xlnx-versal-canfd.h"
#include "net/can_emu.h"
#include "net/net.h"
#include "qom/object.h"

#define SAIL_R52_CAN_CLK_HZ 25000000

struct SailR52RefMachineState {
    MachineState parent_obj;

    SailR52Island island;
    PL011State uart0;
    MemoryRegion boot_memory;
    struct arm_boot_info bootinfo;
    CanBusState *canbus[2];
};

#define TYPE_SAIL_R52_REF_MACHINE MACHINE_TYPE_NAME("sail-r52-ref")
OBJECT_DECLARE_SIMPLE_TYPE(SailR52RefMachineState, SAIL_R52_REF_MACHINE)

static void sail_r52_ref_create_can(MachineState *machine,
                                    SailR52RefMachineState *s,
                                    unsigned int index)
{
    const hwaddr base = index == 0 ? SAIL_R52_CAN0_BASE : SAIL_R52_CAN1_BASE;
    const unsigned int spi = index == 0 ? SAIL_R52_CAN0_SPI :
                                          SAIL_R52_CAN1_SPI;
    g_autofree char *name = g_strdup_printf("can%u", index);
    DeviceState *dev = qdev_new(TYPE_XILINX_CANFD);
    SysBusDevice *sbd = SYS_BUS_DEVICE(dev);

    object_property_add_child(OBJECT(machine), name, OBJECT(dev));
    qdev_prop_set_uint32(dev, "ext_clk_freq", SAIL_R52_CAN_CLK_HZ);
    object_property_set_link(OBJECT(dev), "canfdbus",
                             OBJECT(s->canbus[index]), &error_abort);
    sysbus_realize_and_unref(sbd, &error_fatal);
    sysbus_mmio_map(sbd, 0, base);
    sysbus_connect_irq(sbd, 0,
                       sail_r52_island_spi_irq(&s->island, spi));
}

static void sail_r52_ref_create_eth(MachineState *machine,
                                    SailR52RefMachineState *s)
{
    DeviceState *dev = qdev_new(TYPE_LAN9118);
    SysBusDevice *sbd = SYS_BUS_DEVICE(dev);

    object_property_add_child(OBJECT(machine), "eth0", OBJECT(dev));
    qemu_configure_nic_device(dev, true, NULL);
    sysbus_realize_and_unref(sbd, &error_fatal);
    sysbus_mmio_map(sbd, 0, SAIL_R52_ETH_BASE);
    sysbus_connect_irq(sbd, 0,
                       sail_r52_island_spi_irq(&s->island, SAIL_R52_ETH_SPI));
}

static void sail_r52_ref_init(MachineState *machine)
{
    SailR52RefMachineState *s = SAIL_R52_REF_MACHINE(machine);
    MemoryRegion *sysmem = get_system_memory();
    SysBusDevice *uart0_sbd;
    CanBusState *internal_canbus = NULL;
    unsigned int i;

    if (machine->smp.cpus != SAIL_R52_NUM_CPUS) {
        error_report("sail-r52-ref requires exactly %d CPUs",
                     SAIL_R52_NUM_CPUS);
        exit(EXIT_FAILURE);
    }

    object_initialize_child(OBJECT(machine), "sail-island", &s->island,
                            TYPE_SAIL_R52_ISLAND);
    object_property_set_link(OBJECT(&s->island), "memory-region",
                             OBJECT(sysmem), &error_abort);
    qdev_realize(DEVICE(&s->island), NULL, &error_fatal);

    memory_region_init_ram(&s->boot_memory, NULL,
                           "sail-r52.boot-memory",
                           SAIL_R52_BOOT_SIZE, &error_fatal);
    memory_region_add_subregion(sysmem, SAIL_R52_BOOT_BASE,
                                &s->boot_memory);

    memory_region_add_subregion(sysmem, SAIL_R52_SYSTEM_RAM_BASE,
                                machine->ram);

    object_initialize_child(OBJECT(machine), "uart0", &s->uart0, TYPE_PL011);
    qdev_prop_set_chr(DEVICE(&s->uart0), "chardev", serial_hd(0));
    uart0_sbd = SYS_BUS_DEVICE(&s->uart0);
    sysbus_realize(uart0_sbd, &error_fatal);
    sysbus_mmio_map(uart0_sbd, 0, SAIL_R52_UART0_BASE);
    sysbus_connect_irq(uart0_sbd, 0,
                       sail_r52_island_spi_irq(&s->island,
                                               SAIL_R52_UART0_SPI));

    /*
     * Both CAN FD controllers share one internal virtual bus by default
     * so they can communicate without host setup. User-provided canbus0
     * and/or canbus1 links override this for host SocketCAN or separate
     * buses.
     */
    for (i = 0; i < ARRAY_SIZE(s->canbus); i++) {
        if (!s->canbus[i]) {
            if (!internal_canbus) {
                internal_canbus = CAN_BUS(object_new(TYPE_CAN_BUS));
                object_property_add_child(OBJECT(machine),
                                          "canbus-internal",
                                          OBJECT(internal_canbus));
                object_unref(OBJECT(internal_canbus));
            }
            s->canbus[i] = internal_canbus;
        }
        sail_r52_ref_create_can(machine, s, i);
    }

    sail_r52_ref_create_eth(machine, s);

    /*
     * All four cores start together at the loaded bare-metal ELF entry
     * point. Firmware uses MPIDR to select its per-core startup path;
     * QEMU's standard reset handler restarts all cores on system reset.
     */
    s->bootinfo.ram_size = machine->ram_size;
    s->bootinfo.board_id = -1;
    s->bootinfo.loader_start = SAIL_R52_BOOT_BASE;
    s->bootinfo.psci_conduit = QEMU_PSCI_CONDUIT_DISABLED;
    arm_load_kernel(sail_r52_cluster_get_cpu(&s->island.cluster, 0),
                    machine, &s->bootinfo);
}

static void sail_r52_ref_instance_init(Object *obj)
{
    SailR52RefMachineState *s = SAIL_R52_REF_MACHINE(obj);

    object_property_add_link(obj, "canbus0", TYPE_CAN_BUS,
                             (Object **)&s->canbus[0],
                             object_property_allow_set_link, 0);
    object_property_add_link(obj, "canbus1", TYPE_CAN_BUS,
                             (Object **)&s->canbus[1],
                             object_property_allow_set_link, 0);
}

static void sail_r52_ref_class_init(ObjectClass *oc, const void *data)
{
    MachineClass *mc = MACHINE_CLASS(oc);
    static const char * const valid_cpu_types[] = {
        ARM_CPU_TYPE_NAME("cortex-r52"),
        NULL
    };

    mc->desc = "SAIL-R52 Safety Island Reference Platform "
               "(4x Cortex-R52, 2x CAN FD, 1x Ethernet)";
    mc->init = sail_r52_ref_init;
    mc->default_cpus = SAIL_R52_NUM_CPUS;
    mc->min_cpus = SAIL_R52_NUM_CPUS;
    mc->max_cpus = SAIL_R52_NUM_CPUS;
    mc->default_cpu_type = ARM_CPU_TYPE_NAME("cortex-r52");
    mc->valid_cpu_types = valid_cpu_types;
    mc->default_ram_size = SAIL_R52_SYSTEM_RAM_SIZE;
    mc->default_ram_id = "sail-r52.system-ram";
    mc->no_floppy = 1;
    mc->no_cdrom = 1;
    mc->no_parallel = 1;
}

static const TypeInfo sail_r52_ref_machine_info = {
    .name = TYPE_SAIL_R52_REF_MACHINE,
    .parent = TYPE_MACHINE,
    .instance_size = sizeof(SailR52RefMachineState),
    .instance_init = sail_r52_ref_instance_init,
    .class_init = sail_r52_ref_class_init,
};

static void sail_r52_ref_machine_register_types(void)
{
    type_register_static(&sail_r52_ref_machine_info);
}

type_init(sail_r52_ref_machine_register_types)
