/*
 * Auto-vSoC v1 SoC composition object
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include "qemu/osdep.h"
#include "qemu/bswap.h"
#include "qapi/error.h"
#include "hw/core/cpu.h"
#include "hw/core/qdev-properties.h"
#include "hw/arm/autovsoc/autovsoc-v1-soc.h"
#include "hw/arm/autovsoc/autovsoc-v1.h"
#include "system/address-spaces.h"
#include "system/memory.h"
#include "system/system.h"
#include "hw/char/pl011.h"
#include "hw/misc/autovsoc-mailbox.h"
#include "qom/object.h"

void autovsoc_cpu_reset(void *opaque)
{
    cpu_reset(CPU(opaque));
}

static void autovsoc_v1_soc_init(Object *obj)
{
    AutoVSocV1State *s = AUTOVSOC_V1_SOC(obj);

    object_initialize_child(obj, "dsu", &s->dsu, TYPE_AUTOVSOC_DSU120AE);
    object_initialize_child(obj, "safety", &s->safety,
                            TYPE_AUTOVSOC_SAFETY_ISLAND);
    object_initialize_child(obj, "scp", &s->scp, TYPE_AUTOVSOC_M85_DOMAIN);
    object_initialize_child(obj, "sec", &s->sec, TYPE_AUTOVSOC_M85_DOMAIN);
    object_initialize_child(obj, "uart0", &s->uart0, TYPE_PL011);
    object_initialize_child(obj, "uart1", &s->uart1, TYPE_PL011);
    object_initialize_child(obj, "mailbox", &s->mailbox,
                            TYPE_AUTOVSOC_V1_MAILBOX);
}

static void autovsoc_v1_soc_realize(DeviceState *dev, Error **errp)
{
    AutoVSocV1State *s = AUTOVSOC_V1_SOC(dev);
    MemoryRegion *sysmem = get_system_memory();
    Error *local_err = NULL;

    memory_region_init_ram(&s->boot_rom, OBJECT(s), "autovsoc-v1.boot-rom",
                           AUTOVSOC_V1_BOOT_ROM_SIZE, &error_fatal);
    memory_region_add_subregion(sysmem, AUTOVSOC_V1_BOOT_ROM_BASE,
                                &s->boot_rom);
    memory_region_init_ram(&s->sec_boot_rom, OBJECT(s),
                           "autovsoc-v1.sec-boot-rom",
                           AUTOVSOC_V1_SEC_BOOT_ROM_SIZE, &error_fatal);
    memory_region_add_subregion(sysmem, AUTOVSOC_V1_SEC_BOOT_ROM_BASE,
                                &s->sec_boot_rom);
    {
        /* Default secure reset image: Thumb self-loop; tests overwrite. */
        uint8_t *p = memory_region_get_ram_ptr(&s->sec_boot_rom);

        stl_le_p(p + 0x00, (uint32_t)(AUTOVSOC_V1_SEC_SRAM_BASE + 0x1000));
        stl_le_p(p + 0x04, (uint32_t)(AUTOVSOC_V1_SEC_BOOT_ROM_BASE + 0x41));
        stl_le_p(p + 0x40, 0x0000e7fe);
    }

    if (!sysbus_realize(SYS_BUS_DEVICE(&s->dsu), &local_err)) {
        error_propagate(errp, local_err);
        return;
    }
    if (!sysbus_realize(SYS_BUS_DEVICE(&s->safety), &local_err)) {
        error_propagate(errp, local_err);
        return;
    }

    qdev_prop_set_uint64(DEVICE(&s->scp), "sram-base",
                         AUTOVSOC_V1_SCP_SRAM_BASE);
    qdev_prop_set_uint64(DEVICE(&s->scp), "sram-size",
                         AUTOVSOC_V1_SCP_SRAM_SIZE);
    qdev_prop_set_uint64(DEVICE(&s->scp), "init-svtor", 0);
    if (!sysbus_realize(SYS_BUS_DEVICE(&s->scp), &local_err)) {
        error_propagate(errp, local_err);
        return;
    }

    qdev_prop_set_uint64(DEVICE(&s->sec), "sram-base",
                         AUTOVSOC_V1_SEC_SRAM_BASE);
    qdev_prop_set_uint64(DEVICE(&s->sec), "sram-size",
                         AUTOVSOC_V1_SEC_SRAM_SIZE);
    qdev_prop_set_uint64(DEVICE(&s->sec), "init-svtor",
                         AUTOVSOC_V1_SEC_BOOT_ROM_BASE);
    if (!sysbus_realize(SYS_BUS_DEVICE(&s->sec), &local_err)) {
        error_propagate(errp, local_err);
        return;
    }

    if (!sysbus_realize(SYS_BUS_DEVICE(&s->mailbox), &local_err)) {
        error_propagate(errp, local_err);
        return;
    }
    sysbus_mmio_map(SYS_BUS_DEVICE(&s->mailbox), 0,
                    AUTOVSOC_V1_MAILBOX_BASE);

    qdev_prop_set_chr(DEVICE(&s->uart0), "chardev", serial_hd(0));
    if (!sysbus_realize(SYS_BUS_DEVICE(&s->uart0), &local_err)) {
        error_propagate(errp, local_err);
        return;
    }
    sysbus_mmio_map(SYS_BUS_DEVICE(&s->uart0), 0, AUTOVSOC_V1_UART0_BASE);

    qdev_prop_set_chr(DEVICE(&s->uart1), "chardev", serial_hd(1));
    if (!sysbus_realize(SYS_BUS_DEVICE(&s->uart1), &local_err)) {
        error_propagate(errp, local_err);
        return;
    }
    sysbus_mmio_map(SYS_BUS_DEVICE(&s->uart1), 0, AUTOVSOC_V1_UART1_BASE);

    sysbus_connect_irq(SYS_BUS_DEVICE(&s->uart0), 0,
                       autovsoc_dsu120ae_spi_irq(&s->dsu,
                                                 AUTOVSOC_V1_AP_SPI_UART0));
    sysbus_connect_irq(SYS_BUS_DEVICE(&s->uart1), 0,
                       autovsoc_m85_domain_irq(&s->scp,
                                               AUTOVSOC_V1_NVIC_SCP_UART1));
    sysbus_connect_irq(SYS_BUS_DEVICE(&s->mailbox), 0,
                       autovsoc_dsu120ae_spi_irq(&s->dsu,
                                                 AUTOVSOC_V1_AP_SPI_MBOX));
    sysbus_connect_irq(SYS_BUS_DEVICE(&s->mailbox), 1,
                       autovsoc_safety_island_spi_irq(&s->safety,
                                                      AUTOVSOC_V1_SAFETY_SPI_MBOX));
    sysbus_connect_irq(SYS_BUS_DEVICE(&s->mailbox), 2,
                       autovsoc_m85_domain_irq(&s->scp,
                                               AUTOVSOC_V1_NVIC_SCP_MBOX));
    sysbus_connect_irq(SYS_BUS_DEVICE(&s->mailbox), 3,
                       autovsoc_m85_domain_irq(&s->sec,
                                               AUTOVSOC_V1_NVIC_SEC_MBOX));
}

static void autovsoc_v1_soc_class_init(ObjectClass *oc, const void *data)
{
    DeviceClass *dc = DEVICE_CLASS(oc);

    dc->realize = autovsoc_v1_soc_realize;
    dc->user_creatable = false;
}

static const TypeInfo autovsoc_v1_soc_info = {
    .name = TYPE_AUTOVSOC_V1_SOC,
    .parent = TYPE_SYS_BUS_DEVICE,
    .instance_size = sizeof(AutoVSocV1State),
    .instance_init = autovsoc_v1_soc_init,
    .class_init = autovsoc_v1_soc_class_init,
};

static void autovsoc_v1_soc_register_types(void)
{
    type_register_static(&autovsoc_v1_soc_info);
}

type_init(autovsoc_v1_soc_register_types)
