/*
 * Auto-vSoC v1 Cortex-M85 domain (SCP or Secure Island)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include "qemu/osdep.h"
#include "qemu/bswap.h"
#include "qapi/error.h"
#include "hw/core/qdev-properties.h"
#include "hw/core/qdev-clock.h"
#include "hw/core/clock.h"
#include "hw/arm/autovsoc/autovsoc-m85-domain.h"
#include "hw/arm/autovsoc/autovsoc-v1.h"
#include "hw/core/cpu.h"
#include "system/address-spaces.h"
#include "system/memory.h"
#include "system/reset.h"
#include "qom/object.h"

static void autovsoc_m85_domain_init(Object *obj)
{
    AutoVSocM85Domain *s = AUTOVSOC_M85_DOMAIN(obj);

    object_initialize_child(obj, "armv7m", &s->armv7m, TYPE_ARMV7M);
    s->cpuclk = clock_new(OBJECT(s), "cpuclk");
    clock_set_hz(s->cpuclk, AUTOVSOC_V1_M85_CPUCLK_HZ);
}

static void autovsoc_m85_domain_realize(DeviceState *dev, Error **errp)
{
    AutoVSocM85Domain *s = AUTOVSOC_M85_DOMAIN(dev);
    DeviceState *mdev = DEVICE(&s->armv7m);
    MemoryRegion *sysmem = get_system_memory();
    Error *local_err = NULL;
    g_autofree char *ram_name =
        g_strdup_printf("autovsoc-v1.m85-sram-0x%" PRIx64, s->sram_base);
    g_autofree char *view_name =
        g_strdup_printf("autovsoc-v1.m85-view-0x%" PRIx64, s->sram_base);
    g_autofree char *sys_alias_name =
        g_strdup_printf("autovsoc-v1.m85-sys-alias-0x%" PRIx64, s->sram_base);
    g_autofree char *boot_alias_name =
        g_strdup_printf("autovsoc-v1.m85-boot-alias-0x%" PRIx64,
                        s->sram_base);

    if (s->sram_size < AUTOVSOC_V1_BOOT_ALIAS_SIZE) {
        error_setg(errp, "autovsoc-m85-domain: sram-size too small");
        return;
    }

    memory_region_init_ram(&s->sram, OBJECT(s), ram_name,
                           s->sram_size, &error_fatal);
    memory_region_add_subregion(sysmem, s->sram_base, &s->sram);

    if (s->init_svtor == 0) {
        /*
         * Default reset image: a safe Thumb self-loop so the M85 does not
         * lock up before firmware is loaded. Tests overwrite this.
         */
        uint8_t *p = memory_region_get_ram_ptr(&s->sram);

        stl_le_p(p + 0x00, (uint32_t)(s->sram_base + 0x1000));
        stl_le_p(p + 0x04, (uint32_t)(s->sram_base + 0x41));
        stl_le_p(p + 0x40, 0x0000e7fe);
    }
    if (s->secure) {
        uint8_t *p = memory_region_get_ram_ptr(&s->sram);

        stl_le_p(p + 0x200, 0x5a5a5a5a);
    }

    /* Per-domain view: whole system memory plus own reset boot alias. */
    memory_region_init(&s->view, OBJECT(s), view_name, UINT64_MAX);
    memory_region_init_alias(&s->sys_alias, OBJECT(s), sys_alias_name,
                             sysmem, 0, UINT64_MAX);
    memory_region_add_subregion_overlap(&s->view, 0, &s->sys_alias, -1);
    if (!s->secure) {
        g_autofree char *deny_name =
            g_strdup_printf("autovsoc-v1.m85-deny-sec-sram-0x%" PRIx64,
                            s->sram_base);

        autovsoc_view_add_deny(&s->view, deny_name,
                               AUTOVSOC_V1_SEC_SRAM_BASE,
                               AUTOVSOC_V1_SEC_SRAM_SIZE);
    }
    if (s->init_svtor == 0) {
        memory_region_init_alias(&s->sram_alias, OBJECT(s), boot_alias_name,
                                 &s->sram, 0, AUTOVSOC_V1_BOOT_ALIAS_SIZE);
        memory_region_add_subregion_overlap(&s->view, 0, &s->sram_alias, 0);
    }

    qdev_prop_set_string(mdev, "cpu-type", ARM_CPU_TYPE_NAME("cortex-m85"));
    qdev_prop_set_uint32(mdev, "num-irq", s->num_irq);
    qdev_prop_set_uint32(mdev, "init-svtor", (uint32_t)s->init_svtor);
    object_property_set_link(OBJECT(mdev), "memory", OBJECT(&s->view),
                             &error_abort);
    qdev_connect_clock_in(mdev, "cpuclk", s->cpuclk);
    if (!sysbus_realize(SYS_BUS_DEVICE(&s->armv7m), &local_err)) {
        error_propagate(errp, local_err);
        return;
    }
    qemu_register_reset(autovsoc_cpu_reset, s->armv7m.cpu);
}

ARMCPU *autovsoc_m85_domain_cpu(AutoVSocM85Domain *s)
{
    return s->armv7m.cpu;
}

qemu_irq autovsoc_m85_domain_irq(AutoVSocM85Domain *s, unsigned int irq)
{
    assert(irq < s->num_irq);
    return qdev_get_gpio_in(DEVICE(&s->armv7m), irq);
}

static const Property autovsoc_m85_domain_properties[] = {
    DEFINE_PROP_UINT64("sram-base", AutoVSocM85Domain, sram_base, 0),
    DEFINE_PROP_UINT64("sram-size", AutoVSocM85Domain, sram_size,
                       AUTOVSOC_V1_SCP_SRAM_SIZE),
    DEFINE_PROP_UINT64("init-svtor", AutoVSocM85Domain, init_svtor, 0),
    DEFINE_PROP_UINT32("num-irq", AutoVSocM85Domain, num_irq,
                       AUTOVSOC_V1_M85_NUM_IRQ),
    DEFINE_PROP_BOOL("secure", AutoVSocM85Domain, secure, false),
};

static void autovsoc_m85_domain_class_init(ObjectClass *oc, const void *data)
{
    DeviceClass *dc = DEVICE_CLASS(oc);

    dc->realize = autovsoc_m85_domain_realize;
    dc->user_creatable = false;
    device_class_set_props(dc, autovsoc_m85_domain_properties);
}

static const TypeInfo autovsoc_m85_domain_info = {
    .name = TYPE_AUTOVSOC_M85_DOMAIN,
    .parent = TYPE_SYS_BUS_DEVICE,
    .instance_size = sizeof(AutoVSocM85Domain),
    .instance_init = autovsoc_m85_domain_init,
    .class_init = autovsoc_m85_domain_class_init,
};

static void autovsoc_m85_domain_register_types(void)
{
    type_register_static(&autovsoc_m85_domain_info);
}

type_init(autovsoc_m85_domain_register_types)
