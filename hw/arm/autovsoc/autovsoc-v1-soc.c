/*
 * Auto-vSoC v1 SoC composition object
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include "qemu/osdep.h"
#include "qemu/bswap.h"
#include "qapi/error.h"
#include "hw/core/cpu.h"
#include "hw/core/irq.h"
#include "hw/core/qdev.h"
#include "hw/core/qdev-properties.h"
#include "hw/arm/autovsoc/autovsoc-v1-soc.h"
#include "hw/arm/autovsoc/autovsoc-v1.h"
#include "system/address-spaces.h"
#include "system/memory.h"
#include "system/runstate.h"
#include "system/system.h"
#include "hw/char/pl011.h"
#include "hw/dma/pl080.h"
#include "hw/misc/autovsoc-mailbox.h"
#include "hw/misc/autovsoc-sysctrl.h"
#include "hw/misc/autovsoc-otp.h"
#include "hw/misc/autovsoc-trng.h"
#include "hw/misc/autovsoc-secdebug.h"
#include "hw/misc/autovsoc-hsm.h"
#include "hw/misc/autovsoc-bootctrl.h"
#include "hw/misc/autovsoc-video.h"
#include "hw/misc/autovsoc-dma-fabric.h"
#include "hw/core/split-irq.h"
#include "hw/i2c/designware_i2c.h"
#include "hw/pci/pci.h"
#include "hw/pci-host/gpex.h"
#include "hw/arm/smmuv3.h"
#include "hw/net/lan9118.h"
#include "hw/net/xlnx-versal-canfd.h"
#include "hw/ssi/pl022.h"
#include "hw/watchdog/sbsa_gwdt.h"
#include "net/can_emu.h"
#include "net/net.h"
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
    object_initialize_child(obj, "sysctrl", &s->sysctrl,
                            TYPE_AUTOVSOC_V1_SYSCTRL);
    object_initialize_child(obj, "otp", &s->otp, TYPE_AUTOVSOC_OTP);
    object_initialize_child(obj, "csi", &s->csi, TYPE_AUTOVSOC_CSI);
    object_initialize_child(obj, "dpu", &s->dpu, TYPE_AUTOVSOC_DPU);
    object_initialize_child(obj, "dma-fabric", &s->dma_fabric,
                            TYPE_AUTOVSOC_DMA_FABRIC);
}

static void autovsoc_v1_soc_reset_domain(AutoVSocV1State *s,
                                         unsigned int domain)
{
    unsigned int i;

    switch (domain) {
    case AUTOVSOC_RESET_APP:
        for (i = 0; i < AUTOVSOC_V1_NUM_AP_CPUS; i++) {
            cpu_reset(CPU(autovsoc_dsu120ae_get_cpu(&s->dsu, i)));
        }
        device_cold_reset(DEVICE(&s->dsu.gic));
        device_cold_reset(DEVICE(&s->uart0));
        if (s->dma) {
            device_cold_reset(s->dma);
        }
        if (s->canfd) {
            device_cold_reset(s->canfd);
        }
        if (s->eth) {
            device_cold_reset(s->eth);
        }
        if (s->i2c0) {
            device_cold_reset(s->i2c0);
        }
        if (s->spi0) {
            device_cold_reset(s->spi0);
        }
        if (s->gpio0) {
            device_cold_reset(s->gpio0);
        }
        if (s->timer0) {
            device_cold_reset(s->timer0);
        }
        if (s->wdt0) {
            device_cold_reset(s->wdt0);
        }
        device_cold_reset(DEVICE(&s->csi));
        if (!s->sc_video) {
            device_cold_reset(DEVICE(&s->isp));
            device_cold_reset(DEVICE(&s->ldc));
        } else {
            autovsoc_rport_ctrl(&s->rport, AUTOVSOC_RPORT_DEV_ISP);
            autovsoc_rport_ctrl(&s->rport, AUTOVSOC_RPORT_DEV_LDC);
        }
        device_cold_reset(DEVICE(&s->dpu));
        break;
    case AUTOVSOC_RESET_SAFETY:
        for (i = 0; i < AUTOVSOC_V1_NUM_R52_CPUS; i++) {
            cpu_reset(CPU(autovsoc_safety_island_get_cpu(&s->safety, i)));
        }
        device_cold_reset(DEVICE(&s->safety.gic));
        if (s->safety_timer) {
            device_cold_reset(s->safety_timer);
        }
        if (s->safety_wdt) {
            device_cold_reset(s->safety_wdt);
        }
        break;
    case AUTOVSOC_RESET_SCP:
        cpu_reset(CPU(autovsoc_m85_domain_cpu(&s->scp)));
        device_cold_reset(DEVICE(&s->scp.armv7m.nvic));
        device_cold_reset(DEVICE(&s->uart1));
        if (s->scp_timer) {
            device_cold_reset(s->scp_timer);
        }
        if (s->scp_wdt) {
            device_cold_reset(s->scp_wdt);
        }
        break;
    case AUTOVSOC_RESET_SEC:
        cpu_reset(CPU(autovsoc_m85_domain_cpu(&s->sec)));
        device_cold_reset(DEVICE(&s->sec.armv7m.nvic));
        if (!s->sc_secure) {
            device_cold_reset(DEVICE(&s->hsm));
            device_cold_reset(DEVICE(&s->trng));
            device_cold_reset(DEVICE(&s->secdebug));
        } else {
            autovsoc_rport_ctrl(&s->rport, AUTOVSOC_RPORT_DEV_HSM);
            autovsoc_rport_ctrl(&s->rport, AUTOVSOC_RPORT_DEV_TRNG);
            autovsoc_rport_ctrl(&s->rport, AUTOVSOC_RPORT_DEV_SECDEBUG);
        }
        if (s->sec_timer) {
            device_cold_reset(s->sec_timer);
        }
        break;
    case AUTOVSOC_RESET_SEC_ENG:
        if (!s->sc_secure) {
            device_cold_reset(DEVICE(&s->hsm));
        } else {
            autovsoc_rport_ctrl(&s->rport, AUTOVSOC_RPORT_DEV_HSM);
        }
        break;
    case AUTOVSOC_RESET_SYSTEM:
        qemu_system_reset_request(SHUTDOWN_CAUSE_GUEST_RESET);
        break;
    default:
        break;
    }
}

static void autovsoc_v1_soc_reset_line(void *opaque, int n, int level)
{
    AutoVSocV1State *s = opaque;

    if (level) {
        autovsoc_v1_soc_reset_domain(s, n);
    }
}

static DeviceState *autovsoc_v1_add_proxy(AutoVSocV1State *s, const char *name,
                                          uint32_t dev_id, uint64_t base,
                                          uint64_t size, Error **errp)
{
    DeviceState *proxy = qdev_new(TYPE_AUTOVSOC_RPORT_PROXY);

    object_property_add_child(OBJECT(s), name, OBJECT(proxy));
    object_property_set_link(OBJECT(proxy), "rport", OBJECT(&s->rport),
                             &error_abort);
    qdev_prop_set_uint32(proxy, "dev-id", dev_id);
    qdev_prop_set_uint64(proxy, "addr-base", base);
    qdev_prop_set_uint32(proxy, "size", size);
    if (!sysbus_realize(SYS_BUS_DEVICE(proxy), errp)) {
        return NULL;
    }
    sysbus_mmio_map(SYS_BUS_DEVICE(proxy), 0, base);
    return proxy;
}

static int autovsoc_backend_is_sc(const char *val, const char *prop,
                                  Error **errp)
{
    if (!val || strcmp(val, "qemu") == 0) {
        return 0;
    }
    if (strcmp(val, "systemc") == 0) {
        return 1;
    }
    error_setg(errp, "invalid %s '%s' (expected qemu or systemc)", prop, val);
    return -1;
}

static void autovsoc_v1_soc_realize(DeviceState *dev, Error **errp)
{
    AutoVSocV1State *s = AUTOVSOC_V1_SOC(dev);
    MemoryRegion *sysmem = get_system_memory();
    Error *local_err = NULL;
    const char *secure_backend = s->secure_backend ?: "qemu";
    const char *video_backend = s->video_backend ?: "qemu";
    const char *power_model = s->power_model ?: "legacy";
    bool strict_power = false;

    if (strcmp(power_model, "legacy") != 0 &&
        strcmp(power_model, "strict") != 0) {
        error_setg(errp, "invalid power-model '%s' "
                   "(expected legacy or strict)", power_model);
        return;
    }
    strict_power = strcmp(power_model, "strict") == 0;

    int backend = autovsoc_backend_is_sc(secure_backend, "secure-backend",
                                        errp);
    if (backend < 0) {
        return;
    }
    s->sc_secure = backend;
    backend = autovsoc_backend_is_sc(video_backend, "video-backend", errp);
    if (backend < 0) {
        return;
    }
    s->sc_video = backend;
    if (s->sc_secure || s->sc_video) {
        if (!s->rport_socket || !s->rport_socket[0]) {
            error_setg(errp, "rport-socket is required for systemc backend");
            return;
        }
        object_initialize_child(OBJECT(s), "rport", &s->rport,
                                TYPE_AUTOVSOC_RPORT);
        qdev_prop_set_string(DEVICE(&s->rport), "socket", s->rport_socket);
        if (!qdev_realize(DEVICE(&s->rport), NULL, &local_err)) {
            error_propagate(errp, local_err);
            return;
        }
    }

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
    object_property_set_bool(OBJECT(&s->sec), "secure", true, &error_abort);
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

    qdev_prop_set_bit(DEVICE(&s->sysctrl), "strict-power", strict_power);
    if (!sysbus_realize(SYS_BUS_DEVICE(&s->sysctrl), &local_err)) {
        error_propagate(errp, local_err);
        return;
    }
    sysbus_mmio_map(SYS_BUS_DEVICE(&s->sysctrl), 0,
                    AUTOVSOC_V1_SYSCTRL_BASE);
    for (unsigned int i = 0; i < AUTOVSOC_SYSCTRL_NUM_RESETS; i++) {
        qdev_connect_gpio_out(DEVICE(&s->sysctrl), i,
                              qemu_allocate_irq(autovsoc_v1_soc_reset_line,
                                                s, i));
    }

    if (!sysbus_realize(SYS_BUS_DEVICE(&s->dma_fabric), &local_err)) {
        error_propagate(errp, local_err);
        return;
    }
    sysbus_mmio_map(SYS_BUS_DEVICE(&s->dma_fabric), 0,
                    AUTOVSOC_V1_FABRIC_BASE);
    sysbus_connect_irq(SYS_BUS_DEVICE(&s->dma_fabric), 0,
                       autovsoc_dsu120ae_spi_irq(&s->dsu,
                                                 AUTOVSOC_V1_AP_SPI_FABRIC_ERR));

    s->dma = qdev_new(TYPE_PL080);
    object_property_add_child(OBJECT(s), "dma0", OBJECT(s->dma));
    object_property_set_link(OBJECT(s->dma), "downstream",
                             OBJECT(autovsoc_dma_fabric_master_mem(
                                 &s->dma_fabric, AUTOVSOC_DMA_MASTER_PL080)),
                             &error_abort);
    if (!sysbus_realize(SYS_BUS_DEVICE(s->dma), &local_err)) {
        error_propagate(errp, local_err);
        return;
    }
    sysbus_mmio_map(SYS_BUS_DEVICE(s->dma), 0, AUTOVSOC_V1_DMA_BASE);
    sysbus_connect_irq(SYS_BUS_DEVICE(s->dma), 0,
                       autovsoc_dsu120ae_spi_irq(&s->dsu,
                                                 AUTOVSOC_V1_AP_SPI_DMA));

    {
        CanBusState *canbus = CAN_BUS(object_new(TYPE_CAN_BUS));
        DeviceState *can;
        DeviceState *eth;

        object_property_add_child(OBJECT(s), "canbus-internal",
                                  OBJECT(canbus));
        object_unref(OBJECT(canbus));

        can = qdev_new(TYPE_XILINX_CANFD);
        object_property_add_child(OBJECT(s), "can0", OBJECT(can));
        qdev_prop_set_uint32(can, "ext_clk_freq", 25000000);
        object_property_set_link(OBJECT(can), "canfdbus", OBJECT(canbus),
                                 &error_abort);
        if (!sysbus_realize(SYS_BUS_DEVICE(can), &local_err)) {
            error_propagate(errp, local_err);
            return;
        }
        sysbus_mmio_map(SYS_BUS_DEVICE(can), 0, AUTOVSOC_V1_CANFD_BASE);
        sysbus_connect_irq(SYS_BUS_DEVICE(can), 0,
                           autovsoc_dsu120ae_spi_irq(&s->dsu,
                                                     AUTOVSOC_V1_AP_SPI_CANFD));
        s->canfd = can;

        eth = qdev_new(TYPE_LAN9118);
        object_property_add_child(OBJECT(s), "eth0", OBJECT(eth));
        qemu_configure_nic_device(eth, true, NULL);
        if (!sysbus_realize(SYS_BUS_DEVICE(eth), &local_err)) {
            error_propagate(errp, local_err);
            return;
        }
        sysbus_mmio_map(SYS_BUS_DEVICE(eth), 0, AUTOVSOC_V1_ETH_BASE);
        sysbus_connect_irq(SYS_BUS_DEVICE(eth), 0,
                           autovsoc_dsu120ae_spi_irq(&s->dsu,
                                                     AUTOVSOC_V1_AP_SPI_ETH));
        s->eth = eth;
    }

    {
        DeviceState *pdev;

        pdev = qdev_new(TYPE_DESIGNWARE_I2C);
        object_property_add_child(OBJECT(s), "i2c0", OBJECT(pdev));
        if (!sysbus_realize(SYS_BUS_DEVICE(pdev), &local_err)) {
            error_propagate(errp, local_err);
            return;
        }
        sysbus_mmio_map(SYS_BUS_DEVICE(pdev), 0, AUTOVSOC_V1_I2C_BASE);
        sysbus_connect_irq(SYS_BUS_DEVICE(pdev), 0,
                           autovsoc_dsu120ae_spi_irq(&s->dsu,
                                                     AUTOVSOC_V1_AP_SPI_I2C));
        s->i2c0 = pdev;

        pdev = qdev_new(TYPE_PL022);
        object_property_add_child(OBJECT(s), "spi0", OBJECT(pdev));
        if (!sysbus_realize(SYS_BUS_DEVICE(pdev), &local_err)) {
            error_propagate(errp, local_err);
            return;
        }
        sysbus_mmio_map(SYS_BUS_DEVICE(pdev), 0, AUTOVSOC_V1_SPI_BASE);
        sysbus_connect_irq(SYS_BUS_DEVICE(pdev), 0,
                           autovsoc_dsu120ae_spi_irq(&s->dsu,
                                                     AUTOVSOC_V1_AP_SPI_SPI));
        s->spi0 = pdev;

        pdev = qdev_new("pl061");
        object_property_add_child(OBJECT(s), "gpio0", OBJECT(pdev));
        if (!sysbus_realize(SYS_BUS_DEVICE(pdev), &local_err)) {
            error_propagate(errp, local_err);
            return;
        }
        sysbus_mmio_map(SYS_BUS_DEVICE(pdev), 0, AUTOVSOC_V1_GPIO_BASE);
        sysbus_connect_irq(SYS_BUS_DEVICE(pdev), 0,
                           autovsoc_dsu120ae_spi_irq(&s->dsu,
                                                     AUTOVSOC_V1_AP_SPI_GPIO));
        s->gpio0 = pdev;

        pdev = qdev_new("sp804");
        object_property_add_child(OBJECT(s), "timer0", OBJECT(pdev));
        qdev_prop_set_uint32(pdev, "freq0", 25000000);
        qdev_prop_set_uint32(pdev, "freq1", 25000000);
        if (!sysbus_realize(SYS_BUS_DEVICE(pdev), &local_err)) {
            error_propagate(errp, local_err);
            return;
        }
        sysbus_mmio_map(SYS_BUS_DEVICE(pdev), 0, AUTOVSOC_V1_TIMER_BASE);
        sysbus_connect_irq(SYS_BUS_DEVICE(pdev), 0,
                           autovsoc_dsu120ae_spi_irq(&s->dsu,
                                                     AUTOVSOC_V1_AP_SPI_TIMER));
        s->timer0 = pdev;

        pdev = qdev_new(TYPE_WDT_SBSA);
        object_property_add_child(OBJECT(s), "wdt0", OBJECT(pdev));
        qdev_prop_set_uint64(pdev, "clock-frequency", 25000000);
        if (!sysbus_realize(SYS_BUS_DEVICE(pdev), &local_err)) {
            error_propagate(errp, local_err);
            return;
        }
        sysbus_mmio_map(SYS_BUS_DEVICE(pdev), 0, AUTOVSOC_V1_WDT_BASE);
        sysbus_mmio_map(SYS_BUS_DEVICE(pdev), 1,
                        AUTOVSOC_V1_WDT_BASE + 0x1000);
        sysbus_connect_irq(SYS_BUS_DEVICE(pdev), 0,
                           autovsoc_dsu120ae_spi_irq(&s->dsu,
                                                     AUTOVSOC_V1_AP_SPI_WDT));
        s->wdt0 = pdev;
    }

    /* Domain-local timers and watchdogs (25 MHz) */
    {
        DeviceState *tdev;

        tdev = qdev_new("sp804");
        object_property_add_child(OBJECT(s), "safety-timer", OBJECT(tdev));
        qdev_prop_set_uint32(tdev, "freq0", 25000000);
        qdev_prop_set_uint32(tdev, "freq1", 25000000);
        if (!sysbus_realize(SYS_BUS_DEVICE(tdev), &local_err)) {
            error_propagate(errp, local_err);
            return;
        }
        sysbus_mmio_map(SYS_BUS_DEVICE(tdev), 0,
                        AUTOVSOC_V1_SAFETY_TIMER_BASE);
        sysbus_connect_irq(SYS_BUS_DEVICE(tdev), 0,
                           autovsoc_safety_island_spi_irq(&s->safety,
                                                          AUTOVSOC_V1_SAFETY_SPI_TIMER));
        s->safety_timer = tdev;

        tdev = qdev_new(TYPE_WDT_SBSA);
        object_property_add_child(OBJECT(s), "safety-wdt", OBJECT(tdev));
        qdev_prop_set_uint64(tdev, "clock-frequency", 25000000);
        if (!sysbus_realize(SYS_BUS_DEVICE(tdev), &local_err)) {
            error_propagate(errp, local_err);
            return;
        }
        sysbus_mmio_map(SYS_BUS_DEVICE(tdev), 0,
                        AUTOVSOC_V1_SAFETY_WDT_BASE);
        sysbus_mmio_map(SYS_BUS_DEVICE(tdev), 1,
                        AUTOVSOC_V1_SAFETY_WDT_BASE + 0x1000);
        sysbus_connect_irq(SYS_BUS_DEVICE(tdev), 0,
                           autovsoc_safety_island_spi_irq(&s->safety,
                                                          AUTOVSOC_V1_SAFETY_SPI_WDT));
        s->safety_wdt = tdev;

        tdev = qdev_new("sp804");
        object_property_add_child(OBJECT(s), "scp-timer", OBJECT(tdev));
        qdev_prop_set_uint32(tdev, "freq0", 25000000);
        qdev_prop_set_uint32(tdev, "freq1", 25000000);
        if (!sysbus_realize(SYS_BUS_DEVICE(tdev), &local_err)) {
            error_propagate(errp, local_err);
            return;
        }
        sysbus_mmio_map(SYS_BUS_DEVICE(tdev), 0, AUTOVSOC_V1_SCP_TIMER_BASE);
        sysbus_connect_irq(SYS_BUS_DEVICE(tdev), 0,
                           autovsoc_m85_domain_irq(&s->scp,
                                                   AUTOVSOC_V1_NVIC_SCP_TIMER));
        s->scp_timer = tdev;

        tdev = qdev_new(TYPE_WDT_SBSA);
        object_property_add_child(OBJECT(s), "scp-wdt", OBJECT(tdev));
        qdev_prop_set_uint64(tdev, "clock-frequency", 25000000);
        if (!sysbus_realize(SYS_BUS_DEVICE(tdev), &local_err)) {
            error_propagate(errp, local_err);
            return;
        }
        sysbus_mmio_map(SYS_BUS_DEVICE(tdev), 0, AUTOVSOC_V1_SCP_WDT_BASE);
        sysbus_mmio_map(SYS_BUS_DEVICE(tdev), 1,
                        AUTOVSOC_V1_SCP_WDT_BASE + 0x1000);
        sysbus_connect_irq(SYS_BUS_DEVICE(tdev), 0,
                           autovsoc_m85_domain_irq(&s->scp,
                                                   AUTOVSOC_V1_NVIC_SCP_WDT));
        s->scp_wdt = tdev;

        tdev = qdev_new("sp804");
        object_property_add_child(OBJECT(s), "sec-timer", OBJECT(tdev));
        qdev_prop_set_uint32(tdev, "freq0", 25000000);
        qdev_prop_set_uint32(tdev, "freq1", 25000000);
        if (!sysbus_realize(SYS_BUS_DEVICE(tdev), &local_err)) {
            error_propagate(errp, local_err);
            return;
        }
        sysbus_mmio_map(SYS_BUS_DEVICE(tdev), 0, AUTOVSOC_V1_SEC_TIMER_BASE);
        sysbus_connect_irq(SYS_BUS_DEVICE(tdev), 0,
                           autovsoc_m85_domain_irq(&s->sec,
                                                   AUTOVSOC_V1_NVIC_SEC_TIMER));
        s->sec_timer = tdev;
    }

    if (!sysbus_realize(SYS_BUS_DEVICE(&s->otp), &local_err)) {
        error_propagate(errp, local_err);
        return;
    }
    sysbus_mmio_map(SYS_BUS_DEVICE(&s->otp), 0, AUTOVSOC_V1_OTP_BASE);

    /* Interrupt fan-out devices used by both QEMU and SystemC backends. */
    DeviceState *hsm_alert_split = qdev_new(TYPE_SPLIT_IRQ);
    DeviceState *boot_irq_split = qdev_new(TYPE_SPLIT_IRQ);

    object_property_add_child(OBJECT(s), "hsm-alert-split",
                              OBJECT(hsm_alert_split));
    qdev_prop_set_uint32(hsm_alert_split, "num-lines", 4);
    if (!qdev_realize(hsm_alert_split, NULL, &local_err)) {
        error_propagate(errp, local_err);
        return;
    }
    qdev_connect_gpio_out(hsm_alert_split, 0,
                          autovsoc_m85_domain_irq(&s->sec,
                                                  AUTOVSOC_V1_NVIC_SEC_ALERT));
    qdev_connect_gpio_out(hsm_alert_split, 1,
                          autovsoc_m85_domain_irq(&s->scp,
                                                  AUTOVSOC_V1_NVIC_SCP_SEC_ALERT));
    qdev_connect_gpio_out(hsm_alert_split, 2,
                          autovsoc_safety_island_spi_irq(&s->safety,
                                                         AUTOVSOC_V1_SAFETY_SPI_SEC_ALERT));
    qdev_connect_gpio_out(hsm_alert_split, 3,
                          autovsoc_dsu120ae_spi_irq(&s->dsu,
                                                    AUTOVSOC_V1_AP_SPI_SEC_ALERT));

    object_property_add_child(OBJECT(s), "boot-irq-split",
                              OBJECT(boot_irq_split));
    qdev_prop_set_uint32(boot_irq_split, "num-lines", 2);
    if (!qdev_realize(boot_irq_split, NULL, &local_err)) {
        error_propagate(errp, local_err);
        return;
    }
    qdev_connect_gpio_out(boot_irq_split, 0,
                          autovsoc_m85_domain_irq(&s->scp,
                                                  AUTOVSOC_V1_NVIC_SCP_BOOT_RESULT));
    qdev_connect_gpio_out(boot_irq_split, 1,
                          autovsoc_m85_domain_irq(&s->sec,
                                                  AUTOVSOC_V1_NVIC_SEC_BOOTCTRL));

    if (!s->sc_secure) {
        object_initialize_child(OBJECT(s), "trng", &s->trng,
                                TYPE_AUTOVSOC_TRNG);
        object_initialize_child(OBJECT(s), "secdebug", &s->secdebug,
                                TYPE_AUTOVSOC_SECDEBUG);
        object_initialize_child(OBJECT(s), "hsm", &s->hsm,
                                TYPE_AUTOVSOC_HSM);
        object_initialize_child(OBJECT(s), "bootctrl", &s->bootctrl,
                                TYPE_AUTOVSOC_V1_BOOTCTRL);
        if (!sysbus_realize(SYS_BUS_DEVICE(&s->trng), &local_err)) {
            error_propagate(errp, local_err);
            return;
        }
        sysbus_mmio_map(SYS_BUS_DEVICE(&s->trng), 0, AUTOVSOC_V1_TRNG_BASE);
        sysbus_connect_irq(SYS_BUS_DEVICE(&s->trng), 0,
                           autovsoc_m85_domain_irq(&s->sec,
                                                   AUTOVSOC_V1_NVIC_SEC_TRNG));
        if (!sysbus_realize(SYS_BUS_DEVICE(&s->secdebug), &local_err)) {
            error_propagate(errp, local_err);
            return;
        }
        sysbus_mmio_map(SYS_BUS_DEVICE(&s->secdebug), 0,
                        AUTOVSOC_V1_SECDEBUG_BASE);
        sysbus_connect_irq(SYS_BUS_DEVICE(&s->secdebug), 0,
                           autovsoc_m85_domain_irq(&s->sec,
                                                   AUTOVSOC_V1_NVIC_SEC_SECDEBUG));
        if (!sysbus_realize(SYS_BUS_DEVICE(&s->hsm), &local_err)) {
            error_propagate(errp, local_err);
            return;
        }
        sysbus_mmio_map(SYS_BUS_DEVICE(&s->hsm), 0, AUTOVSOC_V1_HSM_BASE);
        sysbus_connect_irq(SYS_BUS_DEVICE(&s->hsm), AUTOVSOC_HSM_IRQ_DONE,
                           autovsoc_m85_domain_irq(&s->sec,
                                                   AUTOVSOC_V1_NVIC_SEC_HSM_DONE));
        sysbus_connect_irq(SYS_BUS_DEVICE(&s->hsm), AUTOVSOC_HSM_IRQ_ERR,
                           autovsoc_m85_domain_irq(&s->sec,
                                                   AUTOVSOC_V1_NVIC_SEC_HSM_ERR));
        sysbus_connect_irq(SYS_BUS_DEVICE(&s->hsm), AUTOVSOC_HSM_IRQ_ALERT,
                           qdev_get_gpio_in(hsm_alert_split, 0));
        if (!sysbus_realize(SYS_BUS_DEVICE(&s->bootctrl), &local_err)) {
            error_propagate(errp, local_err);
            return;
        }
        sysbus_mmio_map(SYS_BUS_DEVICE(&s->bootctrl), 0,
                        AUTOVSOC_V1_BOOTCTRL_BASE);
        autovsoc_bootctrl_set_devices(&s->bootctrl, &s->hsm, &s->otp,
                                      &s->secdebug);
        sysbus_connect_irq(SYS_BUS_DEVICE(&s->bootctrl), 0,
                           qdev_get_gpio_in(boot_irq_split, 0));
    } else {
        if (!autovsoc_v1_add_proxy(s, "trng-proxy", AUTOVSOC_RPORT_DEV_TRNG,
                                   AUTOVSOC_V1_TRNG_BASE, 0x1000, errp) ||
            !autovsoc_v1_add_proxy(s, "secdebug-proxy",
                                   AUTOVSOC_RPORT_DEV_SECDEBUG,
                                   AUTOVSOC_V1_SECDEBUG_BASE, 0x1000, errp) ||
            !autovsoc_v1_add_proxy(s, "hsm-proxy", AUTOVSOC_RPORT_DEV_HSM,
                                   AUTOVSOC_V1_HSM_BASE, 0x1000, errp) ||
            !autovsoc_v1_add_proxy(s, "bootctrl-proxy",
                                   AUTOVSOC_RPORT_DEV_BOOTCTRL,
                                   AUTOVSOC_V1_BOOTCTRL_BASE, 0x1000, errp)) {
            return;
        }
        autovsoc_rport_add_irq(&s->rport, AUTOVSOC_RPORT_WIRES_DEV,
                               AUTOVSOC_RPORT_IRQ_HSM_DONE,
                               autovsoc_m85_domain_irq(&s->sec,
                                                       AUTOVSOC_V1_NVIC_SEC_HSM_DONE));
        autovsoc_rport_add_irq(&s->rport, AUTOVSOC_RPORT_WIRES_DEV,
                               AUTOVSOC_RPORT_IRQ_HSM_ERR,
                               autovsoc_m85_domain_irq(&s->sec,
                                                       AUTOVSOC_V1_NVIC_SEC_HSM_ERR));
        autovsoc_rport_add_irq(&s->rport, AUTOVSOC_RPORT_WIRES_DEV,
                               AUTOVSOC_RPORT_IRQ_HSM_ALERT,
                               qdev_get_gpio_in(hsm_alert_split, 0));
        autovsoc_rport_add_irq(&s->rport, AUTOVSOC_RPORT_WIRES_DEV,
                               AUTOVSOC_RPORT_IRQ_TRNG,
                               autovsoc_m85_domain_irq(&s->sec,
                                                       AUTOVSOC_V1_NVIC_SEC_TRNG));
        autovsoc_rport_add_irq(&s->rport, AUTOVSOC_RPORT_WIRES_DEV,
                               AUTOVSOC_RPORT_IRQ_SECDEBUG,
                               autovsoc_m85_domain_irq(&s->sec,
                                                       AUTOVSOC_V1_NVIC_SEC_SECDEBUG));
        autovsoc_rport_add_irq(&s->rport, AUTOVSOC_RPORT_WIRES_DEV,
                               AUTOVSOC_RPORT_IRQ_BOOTCTRL,
                               qdev_get_gpio_in(boot_irq_split, 0));
    }

    s->csi.dma_as = autovsoc_dma_fabric_master_as(&s->dma_fabric,
                                                  AUTOVSOC_DMA_MASTER_CSI);
    s->dpu.dma_as = autovsoc_dma_fabric_master_as(&s->dma_fabric,
                                                  AUTOVSOC_DMA_MASTER_DPU);
    if (!sysbus_realize(SYS_BUS_DEVICE(&s->csi), &local_err)) {
        error_propagate(errp, local_err);
        return;
    }
    sysbus_mmio_map(SYS_BUS_DEVICE(&s->csi), 0, AUTOVSOC_V1_CSI_BASE);
    sysbus_connect_irq(SYS_BUS_DEVICE(&s->csi), 0,
                       autovsoc_dsu120ae_spi_irq(&s->dsu,
                                                 AUTOVSOC_V1_AP_SPI_CSI));
    if (!s->sc_video) {
        object_initialize_child(OBJECT(s), "isp", &s->isp, TYPE_AUTOVSOC_ISP);
        object_initialize_child(OBJECT(s), "ldc", &s->ldc, TYPE_AUTOVSOC_LDC);
        s->isp.dma_as = autovsoc_dma_fabric_master_as(&s->dma_fabric,
                                                      AUTOVSOC_DMA_MASTER_ISP);
        s->ldc.dma_as = autovsoc_dma_fabric_master_as(&s->dma_fabric,
                                                      AUTOVSOC_DMA_MASTER_LDC);
        if (!sysbus_realize(SYS_BUS_DEVICE(&s->isp), &local_err)) {
            error_propagate(errp, local_err);
            return;
        }
        sysbus_mmio_map(SYS_BUS_DEVICE(&s->isp), 0, AUTOVSOC_V1_ISP_BASE);
        sysbus_connect_irq(SYS_BUS_DEVICE(&s->isp), 0,
                           autovsoc_dsu120ae_spi_irq(&s->dsu,
                                                     AUTOVSOC_V1_AP_SPI_ISP));
        if (!sysbus_realize(SYS_BUS_DEVICE(&s->ldc), &local_err)) {
            error_propagate(errp, local_err);
            return;
        }
        sysbus_mmio_map(SYS_BUS_DEVICE(&s->ldc), 0, AUTOVSOC_V1_LDC_BASE);
        sysbus_connect_irq(SYS_BUS_DEVICE(&s->ldc), 0,
                           autovsoc_dsu120ae_spi_irq(&s->dsu,
                                                     AUTOVSOC_V1_AP_SPI_LDC));
    } else {
        if (!autovsoc_v1_add_proxy(s, "isp-proxy", AUTOVSOC_RPORT_DEV_ISP,
                                   AUTOVSOC_V1_ISP_BASE, 0x1000, errp) ||
            !autovsoc_v1_add_proxy(s, "ldc-proxy", AUTOVSOC_RPORT_DEV_LDC,
                                   AUTOVSOC_V1_LDC_BASE, 0x1000, errp)) {
            return;
        }
        autovsoc_rport_add_irq(&s->rport, AUTOVSOC_RPORT_WIRES_DEV,
                               AUTOVSOC_RPORT_IRQ_ISP,
                               autovsoc_dsu120ae_spi_irq(&s->dsu,
                                                         AUTOVSOC_V1_AP_SPI_ISP));
        autovsoc_rport_add_irq(&s->rport, AUTOVSOC_RPORT_WIRES_DEV,
                               AUTOVSOC_RPORT_IRQ_LDC,
                               autovsoc_dsu120ae_spi_irq(&s->dsu,
                                                         AUTOVSOC_V1_AP_SPI_LDC));
        autovsoc_rport_set_master_as(&s->rport, AUTOVSOC_DMA_MASTER_ISP,
                                     autovsoc_dma_fabric_master_as(
                                         &s->dma_fabric,
                                         AUTOVSOC_DMA_MASTER_ISP));
        autovsoc_rport_set_master_as(&s->rport, AUTOVSOC_DMA_MASTER_LDC,
                                     autovsoc_dma_fabric_master_as(
                                         &s->dma_fabric,
                                         AUTOVSOC_DMA_MASTER_LDC));
    }
    if (!sysbus_realize(SYS_BUS_DEVICE(&s->dpu), &local_err)) {
        error_propagate(errp, local_err);
        return;
    }
    sysbus_mmio_map(SYS_BUS_DEVICE(&s->dpu), 0, AUTOVSOC_V1_DPU_BASE);
    sysbus_connect_irq(SYS_BUS_DEVICE(&s->dpu), 0,
                       autovsoc_dsu120ae_spi_irq(&s->dsu,
                                                 AUTOVSOC_V1_AP_SPI_DPU));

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

    /* PCIe host bridge + official SMMUv3 (P0: PCIe DMA masters) */
    {
        DeviceState *gpex = qdev_new(TYPE_GPEX_HOST);
        PCIHostState *pci;
        MemoryRegion *ecam_alias, *mmio_alias;
        DeviceState *smmu;
        unsigned int irq, master;

        object_property_add_child(OBJECT(s), "gpex", OBJECT(gpex));
        sysbus_realize_and_unref(SYS_BUS_DEVICE(gpex), &error_fatal);

        ecam_alias = g_new0(MemoryRegion, 1);
        memory_region_init_alias(ecam_alias, OBJECT(gpex),
                                 "autovsoc-v1.pcie-ecam",
                                 sysbus_mmio_get_region(SYS_BUS_DEVICE(gpex),
                                                        0),
                                 0, AUTOVSOC_V1_GPEX_ECAM_SIZE);
        memory_region_add_subregion(sysmem, AUTOVSOC_V1_GPEX_ECAM_BASE,
                                    ecam_alias);

        mmio_alias = g_new0(MemoryRegion, 1);
        memory_region_init_alias(mmio_alias, OBJECT(gpex),
                                 "autovsoc-v1.pcie-mmio",
                                 sysbus_mmio_get_region(SYS_BUS_DEVICE(gpex),
                                                        1),
                                 AUTOVSOC_V1_GPEX_MMIO_BASE,
                                 AUTOVSOC_V1_GPEX_MMIO_SIZE);
        memory_region_add_subregion(sysmem, AUTOVSOC_V1_GPEX_MMIO_BASE,
                                    mmio_alias);
        sysbus_mmio_map(SYS_BUS_DEVICE(gpex), 2,
                        AUTOVSOC_V1_GPEX_PIO_BASE);

        pci = PCI_HOST_BRIDGE(gpex);

        smmu = qdev_new(TYPE_ARM_SMMUV3);
        object_property_add_child(OBJECT(s), "smmu", OBJECT(smmu));
        object_property_set_str(OBJECT(smmu), "stage", "nested",
                                &error_fatal);
        qdev_prop_set_bit(smmu, "platform_masters", true);
        object_property_set_link(OBJECT(smmu), "primary-bus",
                                 OBJECT(pci->bus), &error_abort);
        object_property_set_link(OBJECT(smmu), "memory", OBJECT(sysmem),
                                 &error_abort);
        object_property_set_link(OBJECT(smmu), "secure-memory",
                                 OBJECT(sysmem), &error_abort);
        sysbus_realize_and_unref(SYS_BUS_DEVICE(smmu), &error_fatal);
        sysbus_mmio_map(SYS_BUS_DEVICE(smmu), 0, AUTOVSOC_V1_SMMU_BASE);
        for (irq = 0; irq < 4; irq++) {
            sysbus_connect_irq(SYS_BUS_DEVICE(smmu), irq,
                               autovsoc_dsu120ae_spi_irq(&s->dsu,
                                                         AUTOVSOC_V1_AP_SPI_SMMU +
                                                         irq));
        }

        /*
         * P2 platform-master POC: expose one SMMU platform AddressSpace per
         * internal DMA master (fixed StreamID = fabric master id) and route
         * each DMA fabric master through it.
         */
        for (master = 0; master < AUTOVSOC_DMA_NUM_MASTERS; master++) {
            g_autofree char *name =
                g_strdup_printf("autovsoc-master-%u", master);
            AddressSpace *as =
                smmu_register_platform_master(ARM_SMMU(smmu), master, name,
                                              &error_fatal);

            autovsoc_dma_fabric_set_master_downstream(&s->dma_fabric, master,
                                                      as);
        }

        /*
         * Create the PCI endpoint after the SMMU is realized so that
         * pci_device_iommu_address_space() returns the SMMU AddressSpace.
         */
        pci_create_simple(pci->bus, 0x08, "iommu-testdev");
    }
}

static const Property autovsoc_v1_soc_properties[] = {
    DEFINE_PROP_STRING("secure-backend", AutoVSocV1State, secure_backend),
    DEFINE_PROP_STRING("video-backend", AutoVSocV1State, video_backend),
    DEFINE_PROP_STRING("rport-socket", AutoVSocV1State, rport_socket),
    DEFINE_PROP_STRING("power-model", AutoVSocV1State, power_model),
};

static void autovsoc_v1_soc_class_init(ObjectClass *oc, const void *data)
{
    DeviceClass *dc = DEVICE_CLASS(oc);

    dc->realize = autovsoc_v1_soc_realize;
    device_class_set_props(dc, autovsoc_v1_soc_properties);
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
