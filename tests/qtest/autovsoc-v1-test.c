/*
 * QTest for the Auto-vSoC v1 SoC machine
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include "qemu/osdep.h"
#include <ctype.h>
#include <math.h>
#include <unistd.h>
#ifndef _WIN32
#include <sys/socket.h>
#include <sys/un.h>
#endif
#include "qemu/bswap.h"
#include "libqtest.h"
#include "qobject/qdict.h"
#include "qobject/qlist.h"
#include "libqos/pci.h"
#include "libqos/generic-pcihost.h"
#include "libqos/qos-smmuv3.h"
#include "libqos/qos-iommu-testdev.h"
#include "hw/misc/iommu-testdev.h"

#define AUTOVSOC_MACHINE_ARGS "-machine autovsoc-v1 -serial none"

static QTestState *qtest_init_sc(const char *tag, char *sock, size_t sock_len);

#define AUTOVSOC_BOOT_ROM_BASE      0x00000000
#define AUTOVSOC_BOOT_ROM_SIZE      0x00080000
#define AUTOVSOC_APP_SRAM_BASE      0x01000000
#define AUTOVSOC_APP_SRAM_SIZE      0x00400000
#define AUTOVSOC_SAFETY_SRAM_BASE   0x02000000
#define AUTOVSOC_SAFETY_SRAM_SIZE   0x00200000
#define AUTOVSOC_SCP_SRAM_BASE      0x03000000
#define AUTOVSOC_SCP_SRAM_SIZE      0x00100000
#define AUTOVSOC_SEC_SRAM_BASE      0x04000000
#define AUTOVSOC_SEC_SRAM_SIZE      0x00100000
#define AUTOVSOC_SEC_BOOT_ROM_BASE  0x04200000
#define AUTOVSOC_SEC_BOOT_ROM_SIZE  0x00080000
#define AUTOVSOC_DRAM_BASE          0x80000000
#define AUTOVSOC_DRAM_SIZE          0x40000000
#define AUTOVSOC_UART0_BASE         0x20000000
#define AUTOVSOC_AP_GICD_BASE       0x11000000
#define AUTOVSOC_AP_GICR_BASE       0x110A0000
#define AUTOVSOC_SAFETY_GICD_BASE   0x13000000
#define AUTOVSOC_SAFETY_GICR_BASE   0x130A0000
#define GICD_TYPER                  0x0004
#define GICD_ISPENDR                0x0200
#define GICR_TYPER                  0x0008
#define GICR_STRIDE                 0x00020000

/* PL011 register offsets */
#define PL011_DR    0x00
#define PL011_FR    0x18
#define PL011_IBRD  0x24
#define PL011_FBRD  0x28
#define PL011_LCR_H 0x2c
#define PL011_CR    0x30
#define PL011_IMSC  0x38
#define PL011_ICR   0x44
#define PL011_ID0   0xfe0

static int64_t qom_get_int(QTestState *qts, const char *path,
                           const char *property)
{
    QDict *resp;
    int64_t value;

    resp = qtest_qmp(qts, "{ 'execute': 'qom-get', 'arguments': "
                          "{ 'path': %s, 'property': %s } }",
                     path, property);
    g_assert(resp);
    g_assert(qdict_haskey(resp, "return"));
    value = qdict_get_int(resp, "return");
    qobject_unref(resp);
    return value;
}

static bool qom_has_child(QTestState *qts, const char *path,
                          const char *name, const char *type_substr)
{
    QDict *resp;
    QList *list;
    QListEntry *e;
    bool found = false;

    resp = qtest_qmp(qts, "{ 'execute': 'qom-list', 'arguments': "
                          "{ 'path': %s } }", path);
    g_assert(resp);
    g_assert(qdict_haskey(resp, "return"));
    list = qdict_get_qlist(resp, "return");
    g_assert(list);

    QLIST_FOREACH_ENTRY(list, e) {
        QDict *d = qobject_to(QDict, qlist_entry_obj(e));
        const char *entry_name = qdict_get_str(d, "name");

        if (strcmp(entry_name, name) != 0) {
            continue;
        }
        if (!type_substr) {
            found = true;
        } else {
            const char *type = qdict_get_str(d, "type");
            found = strstr(type, type_substr) != NULL;
        }
        break;
    }

    qobject_unref(resp);
    return found;
}

static void test_machine_init(void)
{
    QTestState *qts = qtest_init(AUTOVSOC_MACHINE_ARGS);
    QDict *resp;
    QList *cpus;
    QListEntry *e;
    unsigned int seen = 0;

    static const char * const expected_type[] = {
        "cortex-a720ae-arm-cpu",
        "cortex-a720ae-arm-cpu",
        "cortex-r52-arm-cpu",
        "cortex-r52-arm-cpu",
        "cortex-m85-arm-cpu",
        "cortex-m85-arm-cpu",
    };

    resp = qtest_qmp(qts, "{ 'execute': 'query-cpus-fast' }");
    g_assert(resp);
    g_assert(qdict_haskey(resp, "return"));
    cpus = qdict_get_qlist(resp, "return");
    g_assert(cpus);

    QLIST_FOREACH_ENTRY(cpus, e) {
        QDict *cpu = qobject_to(QDict, qlist_entry_obj(e));
        int64_t idx = qdict_get_int(cpu, "cpu-index");
        const char *type = qdict_get_str(cpu, "qom-type");

        g_assert_cmpint(idx, >=, 0);
        g_assert_cmpint(idx, <, 6);
        g_assert_false(seen & (1u << idx));
        g_assert_cmpstr(type, ==, expected_type[idx]);
        seen |= 1u << idx;
    }
    g_assert_cmphex(seen, ==, 0x3f);
    qobject_unref(resp);

    g_assert_true(qom_has_child(qts, "/machine", "soc", "autovsoc-v1-soc"));
    g_assert_true(qom_has_child(qts, "/machine/soc", "dsu",
                                "autovsoc-dsu120ae"));
    g_assert_true(qom_has_child(qts, "/machine/soc", "safety",
                                "autovsoc-safety-island"));
    g_assert_true(qom_has_child(qts, "/machine/soc", "scp",
                                "autovsoc-m85-domain"));
    g_assert_true(qom_has_child(qts, "/machine/soc", "sec",
                                "autovsoc-m85-domain"));
    g_assert_true(qom_has_child(qts, "/machine/soc/scp", "armv7m", "armv7m"));
    g_assert_true(qom_has_child(qts, "/machine/soc/sec", "armv7m", "armv7m"));
    g_assert_true(qom_has_child(qts, "/machine/soc/scp/armv7m", "nvic",
                                "armv7m_nvic"));
    g_assert_true(qom_has_child(qts, "/machine/soc/sec/armv7m", "nvic",
                                "armv7m_nvic"));
    g_assert_cmpint(qom_get_int(qts, "/machine/soc/dsu/cpu0", "mp-affinity"),
                    ==, 0);
    g_assert_cmpint(qom_get_int(qts, "/machine/soc/dsu/cpu1", "mp-affinity"),
                    ==, 1);
    g_assert_cmpint(qom_get_int(qts, "/machine/soc/safety/cpu0",
                                "mp-affinity"), ==, 2);
    g_assert_cmpint(qom_get_int(qts, "/machine/soc/safety/cpu1",
                                "mp-affinity"), ==, 3);

    qtest_quit(qts);
}

static void test_memory_map(void)
{
    QTestState *qts = qtest_init(AUTOVSOC_MACHINE_ARGS);
    /*
     * QTest memory access uses first_cpu's address space, which is the
     * APP domain view: system memory with [0, 512K) aliased to app_sram.
     */
    const struct {
        uint64_t base;
        uint64_t size;
        uint32_t value;
    } regions[] = {
        { AUTOVSOC_APP_SRAM_BASE, AUTOVSOC_APP_SRAM_SIZE, 0x11223344 },
        { AUTOVSOC_SAFETY_SRAM_BASE, AUTOVSOC_SAFETY_SRAM_SIZE, 0x55667788 },
        { AUTOVSOC_SCP_SRAM_BASE, AUTOVSOC_SCP_SRAM_SIZE, 0x99aabbcc },
        /* sec_sram is hidden from the APP view by the firewall */
        { AUTOVSOC_DRAM_BASE, AUTOVSOC_DRAM_SIZE, 0xdeadbeef },
    };
    unsigned int i;

    for (i = 0; i < ARRAY_SIZE(regions); i++) {
        uint64_t first = regions[i].base + 0x100;
        uint64_t last = regions[i].base + regions[i].size - 4;
        uint32_t value = regions[i].value ^ i;

        qtest_writel(qts, first, value);
        qtest_writel(qts, last, value ^ 0xffffffffu);
    }

    for (i = 0; i < ARRAY_SIZE(regions); i++) {
        uint64_t first = regions[i].base + 0x100;
        uint64_t last = regions[i].base + regions[i].size - 4;
        uint32_t value = regions[i].value ^ i;

        g_assert_cmphex(qtest_readl(qts, first), ==, value);
        g_assert_cmphex(qtest_readl(qts, last), ==, value ^ 0xffffffffu);
    }

    /* Secure Boot ROM is read-only: guest writes are rejected. */
    qtest_writel(qts, AUTOVSOC_SEC_BOOT_ROM_BASE + 0x100, 0x0badf00d);
    g_assert_cmphex(qtest_readl(qts, AUTOVSOC_SEC_BOOT_ROM_BASE + 0x100), ==, 0);

    /* APP reset alias at 0x0 maps the first 512 KiB of app_sram. */
    qtest_writel(qts, AUTOVSOC_APP_SRAM_BASE + 0x200, 0xa5a5f00d);
    g_assert_cmphex(qtest_readl(qts, 0x200), ==, 0xa5a5f00d);

    qtest_quit(qts);
}

static void test_uart_mmio(void)
{
    QTestState *qts = qtest_init(AUTOVSOC_MACHINE_ARGS);
    uintptr_t base = AUTOVSOC_UART0_BASE;

    /* Reset values */
    g_assert_cmphex(qtest_readl(qts, base + PL011_FR), ==, 0x90);
    g_assert_cmphex(qtest_readl(qts, base + PL011_CR), ==, 0x300);

    /* PL011 ID registers */
    g_assert_cmphex(qtest_readl(qts, base + PL011_ID0 + 0x00), ==, 0x11);
    g_assert_cmphex(qtest_readl(qts, base + PL011_ID0 + 0x04), ==, 0x10);
    g_assert_cmphex(qtest_readl(qts, base + PL011_ID0 + 0x08), ==, 0x14);
    g_assert_cmphex(qtest_readl(qts, base + PL011_ID0 + 0x0c), ==, 0x00);
    g_assert_cmphex(qtest_readl(qts, base + PL011_ID0 + 0x10), ==, 0x0d);
    g_assert_cmphex(qtest_readl(qts, base + PL011_ID0 + 0x14), ==, 0xf0);
    g_assert_cmphex(qtest_readl(qts, base + PL011_ID0 + 0x18), ==, 0x05);
    g_assert_cmphex(qtest_readl(qts, base + PL011_ID0 + 0x1c), ==, 0xb1);

    qtest_writel(qts, base + PL011_IBRD, 0x1234);
    g_assert_cmphex(qtest_readl(qts, base + PL011_IBRD), ==, 0x1234);
    qtest_writel(qts, base + PL011_FBRD, 0x55);
    g_assert_cmphex(qtest_readl(qts, base + PL011_FBRD), ==, 0x15);
    qtest_writel(qts, base + PL011_LCR_H, 0x70);
    g_assert_cmphex(qtest_readl(qts, base + PL011_LCR_H), ==, 0x70);
    qtest_writel(qts, base + PL011_CR, 0x301);
    g_assert_cmphex(qtest_readl(qts, base + PL011_CR), ==, 0x301);

    qtest_quit(qts);
}

static void test_uart_console(void)
{
#ifdef _WIN32
    g_test_skip("serial socket test not supported on Windows");
#else
    int sock_fd = -1;
    QTestState *qts = qtest_init_with_serial("-machine autovsoc-v1",
                                             &sock_fd);
    const char msg[] = "AUTOVSOC\n";
    char buf[sizeof(msg) - 1];
    size_t got = 0;

    qtest_writel(qts, AUTOVSOC_UART0_BASE + PL011_CR, 0x301);
    for (size_t i = 0; i < sizeof(msg) - 1; i++) {
        qtest_writel(qts, AUTOVSOC_UART0_BASE + PL011_DR,
                     (uint8_t)msg[i]);
    }

    while (got < sizeof(buf)) {
        ssize_t n = recv(sock_fd, buf + got, sizeof(buf) - got, 0);

        g_assert_cmpint(n, >, 0);
        got += n;
    }
    g_assert_true(memcmp(buf, msg, sizeof(buf)) == 0);

    close(sock_fd);
    qtest_quit(qts);
#endif
}

static void check_gic(QTestState *qts, uint64_t gicd, uint64_t gicr,
                      const uint32_t *aff, unsigned int n)
{
    unsigned int i;

    g_assert_cmphex(qtest_readl(qts, gicd + GICD_TYPER) & 0x1f, ==, 2);
    for (i = 0; i < n; i++) {
        uint64_t base = gicr + i * GICR_STRIDE;
        uint32_t lo = qtest_readl(qts, base + GICR_TYPER);
        uint32_t hi = qtest_readl(qts, base + GICR_TYPER + 4);

        g_assert_cmphex(hi, ==, aff[i]);
        g_assert_cmphex((lo >> 8) & 0xff, ==, i);
        g_assert_true(lo & (1u << 24));
        if (i == n - 1) {
            g_assert_true(lo & (1u << 4));
        } else {
            g_assert_false(lo & (1u << 4));
        }
    }
    qtest_writel(qts, gicd + GICD_ISPENDR + 4, 1);
    g_assert_true(qtest_readl(qts, gicd + GICD_ISPENDR + 4) & 1);
}

static void test_gic_topology(void)
{
    QTestState *qts = qtest_init(AUTOVSOC_MACHINE_ARGS);
    static const uint32_t ap_aff[] = { 0, 1 };
    static const uint32_t safety_aff[] = { 2, 3 };

    check_gic(qts, AUTOVSOC_AP_GICD_BASE, AUTOVSOC_AP_GICR_BASE,
              ap_aff, ARRAY_SIZE(ap_aff));
    check_gic(qts, AUTOVSOC_SAFETY_GICD_BASE, AUTOVSOC_SAFETY_GICR_BASE,
              safety_aff, ARRAY_SIZE(safety_aff));

    qtest_quit(qts);
}

static void test_mailbox(void)
{
    QTestState *qts = qtest_init(AUTOVSOC_MACHINE_ARGS);
    const uintptr_t mb = 0x10010000;

    qtest_writel(qts, mb + 0x10, 0x12345678);
    g_assert_cmphex(qtest_readl(qts, mb + 0x10), ==, 0x12345678);

    /* Doorbell to AP domain -> AP GIC SPI 13 */
    qtest_writel(qts, mb + 0x20, 1);
    g_assert_cmphex(qtest_readl(qts, mb + 0x00), ==, 1);
    g_assert_true(qtest_readl(qts, AUTOVSOC_AP_GICD_BASE + GICD_ISPENDR + 4) &
                  (1u << 13));
    qtest_writel(qts, mb + 0x04, 1);
    g_assert_cmphex(qtest_readl(qts, mb + 0x00), ==, 0);
    g_assert_false(qtest_readl(qts, AUTOVSOC_AP_GICD_BASE + GICD_ISPENDR + 4) &
                   (1u << 13));

    /* Doorbell to Safety Island -> Safety GIC SPI 0 */
    qtest_writel(qts, mb + 0x20, 2);
    g_assert_true(qtest_readl(qts, AUTOVSOC_SAFETY_GICD_BASE +
                              GICD_ISPENDR + 4) & (1u << 0));
    qtest_writel(qts, mb + 0x04, 2);
    g_assert_false(qtest_readl(qts, AUTOVSOC_SAFETY_GICD_BASE +
                               GICD_ISPENDR + 4) & (1u << 0));

    /* UART0 IRQ -> AP GIC SPI 0 */
    qtest_writel(qts, AUTOVSOC_UART0_BASE + PL011_IMSC, 1u << 5);
    qtest_writel(qts, AUTOVSOC_UART0_BASE + PL011_CR, 0x301);
    qtest_writel(qts, AUTOVSOC_UART0_BASE + PL011_DR, 'X');
    g_assert_true(qtest_readl(qts, AUTOVSOC_AP_GICD_BASE + GICD_ISPENDR + 4) &
                  (1u << 0));
    qtest_writel(qts, AUTOVSOC_UART0_BASE + PL011_ICR, 1u << 5);
    g_assert_false(qtest_readl(qts, AUTOVSOC_AP_GICD_BASE + GICD_ISPENDR + 4) &
                   (1u << 0));

    qtest_quit(qts);
}

static void test_reset_domains(void)
{
    QTestState *qts = qtest_init(AUTOVSOC_MACHINE_ARGS);
    const uintptr_t sysctrl = 0x10000000;
    const uintptr_t uart1 = 0x20010000;

    qtest_writel(qts, AUTOVSOC_UART0_BASE + PL011_IBRD, 0x1234);
    qtest_writel(qts, uart1 + PL011_IBRD, 0x5678);
    g_assert_cmphex(qtest_readl(qts, AUTOVSOC_UART0_BASE + PL011_IBRD),
                    ==, 0x1234);
    g_assert_cmphex(qtest_readl(qts, uart1 + PL011_IBRD), ==, 0x5678);

    qtest_writel(qts, 0x20500400, 0xff); /* GPIODIR */
    qtest_writel(qts, 0x205003fc, 0x5a); /* GPIODATA */
    g_assert_cmphex(qtest_readl(qts, 0x205003fc) & 0xff, ==, 0x5a);

    /* APP reset resets UART0 and APP peripherals only */
    qtest_writel(qts, sysctrl + 0x00, 1);
    g_assert_cmphex(qtest_readl(qts, AUTOVSOC_UART0_BASE + PL011_IBRD),
                    ==, 0);
    g_assert_cmphex(qtest_readl(qts, uart1 + PL011_IBRD), ==, 0x5678);
    g_assert_cmphex(qtest_readl(qts, 0x20500400) & 0xff, ==, 0);
    g_assert_cmphex(qtest_readl(qts, 0x205003fc) & 0xff, ==, 0);
    g_assert_cmphex(qtest_readl(qts, sysctrl + 0x04), ==, 1);

    /* SCP reset resets UART1 only */
    qtest_writel(qts, uart1 + PL011_IBRD, 0x5678);
    qtest_writel(qts, sysctrl + 0x00, 4);
    g_assert_cmphex(qtest_readl(qts, uart1 + PL011_IBRD), ==, 0);
    g_assert_cmphex(qtest_readl(qts, sysctrl + 0x04), ==, 5);

    /* clock enable read/write */
    qtest_writel(qts, sysctrl + 0x08, 0x5a5a0001);
    g_assert_cmphex(qtest_readl(qts, sysctrl + 0x08), ==, 0x5a5a0001);
    g_assert_cmphex(qtest_readl(qts, sysctrl + 0x0c), ==, 0x5a5a0001);

    qtest_quit(qts);
}

static void test_dma(void)
{
    QTestState *qts = qtest_init(AUTOVSOC_MACHINE_ARGS);
    const uintptr_t dma = 0x21000000;
    uint32_t pat[16];
    unsigned int i;

    for (i = 0; i < 16; i++) {
        pat[i] = 0x11110000u + i;
        qtest_writel(qts, AUTOVSOC_DRAM_BASE + 0x1000 + i * 4, pat[i]);
        qtest_writel(qts, AUTOVSOC_APP_SRAM_BASE + 0x2000 + i * 4, 0);
    }

    qtest_writel(qts, dma + 0x30, 0x1);          /* enable DMAC */
    qtest_writel(qts, dma + 0x100, 0x80001000);  /* SrcAddr */
    qtest_writel(qts, dma + 0x104, 0x01002000);  /* DestAddr */
    qtest_writel(qts, dma + 0x108, 0);           /* LLI */
    qtest_writel(qts, dma + 0x10c,
                 0x80000000u | (2u << 18) | (2u << 21) | 0x0c000000u | 16);
    qtest_writel(qts, dma + 0x110, 0x8001);      /* E | ITC */

    for (i = 0; i < 16; i++) {
        g_assert_cmphex(qtest_readl(qts, AUTOVSOC_APP_SRAM_BASE +
                                    0x2000 + i * 4), ==, pat[i]);
    }
    g_assert_true(qtest_readl(qts, AUTOVSOC_AP_GICD_BASE +
                              GICD_ISPENDR + 4) & (1u << 6));

    qtest_quit(qts);
}

/* Versal CAN FD register offsets/bits */
#define AUTOVSOC_CAN_BASE   0x20100000
#define AUTOVSOC_ETH_BASE   0x20200000
#define CAN_SRR       0x00
#define CAN_MSR       0x04
#define CAN_BRP       0x08
#define CAN_ECR       0x10
#define CAN_ESR       0x14
#define CAN_SR        0x18
#define CAN_ISR       0x1c
#define CAN_IER       0x20
#define CAN_ICR       0x24
#define CAN_TRR       0x90
#define CAN_AFCR      0xe0
#define CAN_RXFS      0xe8
#define CAN_TB_ID     0x100
#define CAN_TB_DLC    0x104
#define CAN_TB_DW0    0x108
#define CAN_AFMR0     0xa00
#define CAN_AFIR0     0xa04
#define CAN_RB_ID0    0x2100
#define CAN_RB_STRIDE 0x48
#define CAN_SR_CONFIG (1u << 0)
#define CAN_SR_LBACK  (1u << 1)
#define CAN_SR_NORMAL (1u << 3)
#define CAN_MSR_LBACK (1u << 1)
#define CAN_SRR_SRST  (1u << 0)
#define CAN_SRR_CEN   (1u << 1)
#define CAN_ISR_TXOK  (1u << 1)
#define CAN_ISR_RXOK  (1u << 4)

/* LAN9118 offsets/bits */
#define LAN9118_RX_FIFO       0x00
#define LAN9118_TX_FIFO       0x20
#define LAN9118_RX_STATUS     0x40
#define LAN9118_TX_STATUS     0x48
#define LAN9118_ID_REV        0x50
#define LAN9118_IRQ_CFG       0x54
#define LAN9118_INT_STS       0x58
#define LAN9118_INT_EN        0x5c
#define LAN9118_BYTE_TEST     0x64
#define LAN9118_FIFO_INT      0x68
#define LAN9118_HW_CFG        0x74
#define LAN9118_RX_FIFO_INF   0x7c
#define LAN9118_MAC_CSR_CMD   0xa4
#define LAN9118_MAC_CSR_DATA  0xa8
#define LAN9118_IRQ_EN   (1u << 8)
#define LAN9118_IRQ_POL  (1u << 4)
#define LAN9118_IRQ_TYPE (1u << 0)
#define LAN9118_SW_INT   0x80000000u
#define LAN9118_TX_IOC_INT 0x00200000u
#define LAN9118_MAC_CR   1
#define LAN9118_MAC_CR_PRMS 0x00040000u
#define LAN9118_MAC_CR_TXEN 0x00000008u
#define LAN9118_MAC_CR_RXEN 0x00000004u
#define LAN9118_MAC_ADDRH 2
#define LAN9118_MAC_ADDRL 3
#define LAN9118_MAC_MII_ACC 6
#define LAN9118_MAC_MII_DATA 7

static void can_configure(QTestState *qts, uintptr_t base, uint32_t mode)
{
    uint32_t sr;

    qtest_writel(qts, base + CAN_SRR, 0);
    qtest_writel(qts, base + CAN_MSR, mode);
    qtest_writel(qts, base + CAN_AFMR0, 0);
    qtest_writel(qts, base + CAN_AFIR0, 0);
    qtest_writel(qts, base + CAN_AFCR, 1);
    qtest_writel(qts, base + CAN_IER, CAN_ISR_TXOK | CAN_ISR_RXOK);
    sr = qtest_readl(qts, base + CAN_SR);
    g_assert_cmphex(sr & 0xf, ==, CAN_SR_CONFIG);
    qtest_writel(qts, base + CAN_SRR, CAN_SRR_CEN);
    sr = qtest_readl(qts, base + CAN_SR);
    g_assert_cmphex(sr & 0xf, ==,
                    (mode & CAN_MSR_LBACK) ? CAN_SR_LBACK : CAN_SR_NORMAL);
}

static void can_send(QTestState *qts, uintptr_t base, uint32_t id_reg,
                     uint32_t dlc_reg, const uint32_t *data, unsigned int words)
{
    unsigned int i;

    qtest_writel(qts, base + CAN_TB_ID, id_reg);
    qtest_writel(qts, base + CAN_TB_DLC, dlc_reg);
    for (i = 0; i < words; i++) {
        qtest_writel(qts, base + CAN_TB_DW0 + 4 * i, data[i]);
    }
    qtest_writel(qts, base + CAN_TRR, 1);
}

static void can_read(QTestState *qts, uintptr_t base, uint32_t *id_reg,
                     uint32_t *dlc_reg, uint32_t *data, unsigned int words)
{
    uint32_t rxfs = qtest_readl(qts, base + CAN_RXFS);
    uint32_t ri = rxfs & 0x3f;
    uint32_t fl = (rxfs >> 8) & 0x7f;
    uintptr_t slot;
    unsigned int i;

    g_assert_true(qtest_readl(qts, base + CAN_ISR) & CAN_ISR_RXOK);
    g_assert_cmpuint(fl, >, 0);
    slot = base + CAN_RB_ID0 + ri * CAN_RB_STRIDE;
    *id_reg = qtest_readl(qts, slot);
    *dlc_reg = qtest_readl(qts, slot + 4);
    for (i = 0; i < words; i++) {
        data[i] = qtest_readl(qts, slot + 8 + 4 * i);
    }
    qtest_writel(qts, base + CAN_RXFS, (fl << 8) | (1u << 7) | ri);
    qtest_writel(qts, base + CAN_ICR, CAN_ISR_RXOK);
}

static void test_can(void)
{
    QTestState *qts = qtest_init(AUTOVSOC_MACHINE_ARGS);
    const uintptr_t base = AUTOVSOC_CAN_BASE;
    const uint32_t id_reg = 0x123u << 21;
    const uint32_t dlc_reg = 8u << 28;
    const uint32_t tx_data[2] = { 0x11223344, 0x55667788 };
    uint32_t rx_data[2] = { 0 };
    uint32_t rx_id = 0, rx_dlc = 0;

    g_assert_true(qom_has_child(qts, "/machine/soc", "can0",
                                "xlnx.versal-canfd"));
    can_configure(qts, base, CAN_MSR_LBACK);
    can_send(qts, base, id_reg, dlc_reg, tx_data, 2);
    can_read(qts, base, &rx_id, &rx_dlc, rx_data, 2);
    g_assert_cmphex(rx_id, ==, id_reg);
    g_assert_cmphex(rx_dlc & 0xf8000000u, ==, dlc_reg & 0xf8000000u);
    g_assert_cmphex(rx_data[0], ==, tx_data[0]);
    g_assert_cmphex(rx_data[1], ==, tx_data[1]);

    qtest_quit(qts);
}

static void eth_mac_write(QTestState *qts, uint32_t reg, uint32_t val)
{
    qtest_writel(qts, AUTOVSOC_ETH_BASE + LAN9118_MAC_CSR_DATA, val);
    qtest_writel(qts, AUTOVSOC_ETH_BASE + LAN9118_MAC_CSR_CMD,
                 0x80000000u | reg);
}

static uint32_t eth_mac_read(QTestState *qts, uint32_t reg)
{
    qtest_writel(qts, AUTOVSOC_ETH_BASE + LAN9118_MAC_CSR_CMD,
                 0xc0000000u | reg);
    return qtest_readl(qts, AUTOVSOC_ETH_BASE + LAN9118_MAC_CSR_DATA);
}

static void eth_tx_packet(QTestState *qts, const uint8_t *buf, size_t len)
{
    const uint32_t cmd_a = 0x80003000u | (uint32_t)len;
    const uint32_t tag = 0x12340000u;
    size_t words = (len + 3) / 4;
    size_t i, j;

    g_assert_cmpuint(len, <, 2048);
    qtest_writel(qts, AUTOVSOC_ETH_BASE + LAN9118_TX_FIFO, cmd_a);
    qtest_writel(qts, AUTOVSOC_ETH_BASE + LAN9118_TX_FIFO + 4, tag);
    for (i = 0; i < words; i++) {
        uint32_t word = 0;

        for (j = 0; j < 4 && i * 4 + j < len; j++) {
            word |= (uint32_t)buf[i * 4 + j] << (8 * j);
        }
        qtest_writel(qts, AUTOVSOC_ETH_BASE + LAN9118_TX_FIFO, word);
    }
}

static size_t eth_rx_packet(QTestState *qts, uint8_t *buf, size_t buflen)
{
    uint32_t inf = qtest_readl(qts, AUTOVSOC_ETH_BASE + LAN9118_RX_FIFO_INF);
    uint32_t status;
    size_t len, words, i, j;

    g_assert_cmpuint((inf >> 16) & 0xffff, >, 0);
    status = qtest_readl(qts, AUTOVSOC_ETH_BASE + LAN9118_RX_STATUS);
    len = ((status >> 16) & 0xffff) - 4;
    g_assert_cmpuint(len, <=, buflen);

    words = (len + 3) / 4 + 1;
    for (i = 0; i < words; i++) {
        uint32_t word = qtest_readl(qts, AUTOVSOC_ETH_BASE +
                                    LAN9118_RX_FIFO);

        for (j = 0; j < 4 && i * 4 + j < len; j++) {
            buf[i * 4 + j] = word >> (8 * j);
        }
    }
    return len;
}

static void test_eth(void)
{
    QTestState *qts = qtest_init(AUTOVSOC_MACHINE_ARGS);
    const uintptr_t base = AUTOVSOC_ETH_BASE;
    uint8_t tx[60];
    uint8_t rx[60] = { 0 };
    size_t i;

    g_assert_true(qom_has_child(qts, "/machine/soc", "eth0", "lan9118"));
    g_assert_cmphex(qtest_readl(qts, base + LAN9118_ID_REV), ==, 0x01180001);
    g_assert_cmphex(qtest_readl(qts, base + LAN9118_BYTE_TEST),
                    ==, 0x87654321);
    g_assert_cmphex(eth_mac_read(qts, LAN9118_MAC_CR),
                    ==, LAN9118_MAC_CR_PRMS);

    qtest_writel(qts, base + LAN9118_IRQ_CFG,
                 LAN9118_IRQ_EN | LAN9118_IRQ_POL | LAN9118_IRQ_TYPE);
    qtest_writel(qts, base + LAN9118_INT_EN, LAN9118_SW_INT);
    g_assert_true(qtest_readl(qts, base + LAN9118_INT_STS) & LAN9118_SW_INT);
    g_assert_true(qtest_readl(qts, AUTOVSOC_AP_GICD_BASE +
                              GICD_ISPENDR + 4) & (1u << 2));
    qtest_writel(qts, base + LAN9118_INT_STS, LAN9118_SW_INT);
    g_assert_false(qtest_readl(qts, base + LAN9118_INT_STS) & LAN9118_SW_INT);

    /* internal PHY loopback + MAC TX/RX */
    eth_mac_write(qts, LAN9118_MAC_MII_DATA, 0x4000);
    eth_mac_write(qts, LAN9118_MAC_MII_ACC, 0x2);
    eth_mac_write(qts, LAN9118_MAC_CR,
                  LAN9118_MAC_CR_PRMS | LAN9118_MAC_CR_TXEN |
                  LAN9118_MAC_CR_RXEN);
    for (i = 0; i < sizeof(tx); i++) {
        tx[i] = (uint8_t)(i ^ 0x5a);
    }
    eth_tx_packet(qts, tx, sizeof(tx));
    g_assert_true(qtest_readl(qts, base + LAN9118_INT_STS) &
                  LAN9118_TX_IOC_INT);
    g_assert_cmphex(qtest_readl(qts, base + LAN9118_TX_STATUS),
                    ==, 0x12340000);
    g_assert_cmpuint(eth_rx_packet(qts, rx, sizeof(rx)), ==, sizeof(tx));
    g_assert_true(memcmp(rx, tx, sizeof(tx)) == 0);

    qtest_quit(qts);
}

static void test_peripherals(void)
{
    QTestState *qts = qtest_init(AUTOVSOC_MACHINE_ARGS);

    g_assert_true(qom_has_child(qts, "/machine/soc", "i2c0",
                                "designware-i2c"));
    g_assert_true(qom_has_child(qts, "/machine/soc", "spi0", "pl022"));
    g_assert_true(qom_has_child(qts, "/machine/soc", "gpio0", "pl061"));
    g_assert_true(qom_has_child(qts, "/machine/soc", "timer0", "sp804"));
    g_assert_true(qom_has_child(qts, "/machine/soc", "wdt0", "sbsa-gwdt"));

    /* PL061 GPIO */
    qtest_writel(qts, 0x20500400, 0xff); /* GPIODIR */
    qtest_writel(qts, 0x205003fc, 0x5a); /* GPIODATA with 8-bit mask */
    g_assert_cmphex(qtest_readl(qts, 0x205003fc) & 0xff, ==, 0x5a);

    /* DesignWare I2C target address register */
    qtest_writel(qts, 0x20300004, 0x3c);
    g_assert_cmphex(qtest_readl(qts, 0x20300004) & 0x3ff, ==, 0x3c);

    /* SP804 one-shot interrupt -> AP GIC SPI 7 */
    qtest_writel(qts, 0x20600000, 50);
    qtest_writel(qts, 0x20600008, 0xa3); /* enable|IE|32bit|oneshot */
    qtest_clock_step(qts, 1000000);
    g_assert_true(qtest_readl(qts, AUTOVSOC_AP_GICD_BASE +
                              GICD_ISPENDR + 4) & (1u << 7));
    qtest_writel(qts, 0x2060000c, 1);

    /* SBSA GWDT identification register in control frame */
    g_assert_cmphex(qtest_readl(qts, 0x20701000 + 0xfcc), ==, 0x1043b);

    qtest_quit(qts);
}

static void test_otp(void)
{
    QTestState *qts = qtest_init(AUTOVSOC_MACHINE_ARGS);
    const uintptr_t base = 0x24100000;

    qtest_writel(qts, base + 0x04, 0);
    qtest_writel(qts, base + 0x00, 0x3);
    qtest_writel(qts, base + 0x08, 1);
    g_assert_cmphex(qtest_readl(qts, base + 0x00), ==, 0x3);

    /* 1 -> 0 attempt rejected, ERROR set */
    qtest_writel(qts, base + 0x00, 0x1);
    qtest_writel(qts, base + 0x08, 1);
    g_assert_cmphex(qtest_readl(qts, base + 0x00), ==, 0x3);
    g_assert_true(qtest_readl(qts, base + 0x0c) & 1);
    qtest_writel(qts, base + 0x0c, 1);
    g_assert_cmphex(qtest_readl(qts, base + 0x0c), ==, 0);

    qtest_writel(qts, base + 0x04, 1);
    qtest_writel(qts, base + 0x00, 0x7);
    qtest_writel(qts, base + 0x08, 1);
    g_assert_cmphex(qtest_readl(qts, base + 0x00), ==, 0x7);

    qtest_writel(qts, base + 0x10, 1);
    g_assert_cmphex(qtest_readl(qts, base + 0x10), ==, 1);
    qtest_writel(qts, base + 0x04, 2);
    qtest_writel(qts, base + 0x00, 0xf);
    qtest_writel(qts, base + 0x08, 1);
    g_assert_cmphex(qtest_readl(qts, base + 0x00), ==, 0);
    g_assert_true(qtest_readl(qts, base + 0x0c) & 1);

    qtest_quit(qts);
}

static void test_trng(void)
{
    char sock[160];
    QTestState *qts = qtest_init_sc("trng", sock, sizeof sock);
    const uintptr_t base = 0x24200000;
    uint32_t v1, v2, w1, w2;

    if (!qts) {
        return;
    }
    g_assert_true(qtest_readl(qts, base + 0x04) & 2);
    g_assert_false(qtest_readl(qts, base + 0x04) & 1);
    qtest_writel(qts, base + 0x08, 1);
    g_assert_true(qtest_readl(qts, base + 0x04) & 1);
    v1 = qtest_readl(qts, base + 0x00);
    v2 = qtest_readl(qts, base + 0x00);
    g_assert_cmphex(v1, !=, v2);

    qtest_system_reset(qts);
    qtest_writel(qts, base + 0x08, 1);
    w1 = qtest_readl(qts, base + 0x00);
    w2 = qtest_readl(qts, base + 0x00);
    g_assert_cmphex(w1, ==, v1);
    g_assert_cmphex(w2, ==, v2);

    qtest_quit(qts);
    g_unlink(sock);
}

static void test_secdebug(void)
{
    char sock[160];
    QTestState *qts = qtest_init_sc("secdebug", sock, sizeof sock);
    const uintptr_t base = 0x24300000;
    const uintptr_t sysctrl = 0x10000000;

    if (!qts) {
        return;
    }
    g_assert_cmphex(qtest_readl(qts, base + 0x00), ==, 0);
    qtest_writel(qts, base + 0x08, 1);
    g_assert_cmphex(qtest_readl(qts, base + 0x0c), ==, 1);

    qtest_writel(qts, base + 0x04, 1); /* PROVISIONED */
    g_assert_cmphex(qtest_readl(qts, base + 0x00), ==, 1);
    qtest_writel(qts, base + 0x04, 2); /* LOCKED */
    g_assert_cmphex(qtest_readl(qts, base + 0x00), ==, 2);
    g_assert_cmphex(qtest_readl(qts, base + 0x0c), ==, 2);
    qtest_writel(qts, base + 0x08, 1);
    g_assert_cmphex(qtest_readl(qts, base + 0x0c), ==, 2);
    qtest_writel(qts, base + 0x04, 3); /* RMA */
    g_assert_cmphex(qtest_readl(qts, base + 0x00), ==, 3);
    g_assert_cmphex(qtest_readl(qts, base + 0x0c), ==, 6);
    qtest_writel(qts, base + 0x04, 2); /* illegal backwards */
    g_assert_cmphex(qtest_readl(qts, base + 0x00), ==, 3);

    /* SECURE_RESET (bit3) preserves lifecycle state */
    qtest_writel(qts, sysctrl + 0x00, 1 << 3);
    g_assert_cmphex(qtest_readl(qts, base + 0x00), ==, 3);

    qtest_quit(qts);
    g_unlink(sock);
}

static void mem_write_bytes(QTestState *qts, uint64_t addr,
                            const uint8_t *buf, size_t len)
{
    size_t i;

    for (i = 0; i < len; i++) {
        qtest_writeb(qts, addr + i, buf[i]);
    }
}

static void mem_read_bytes(QTestState *qts, uint64_t addr,
                           uint8_t *buf, size_t len)
{
    size_t i;

    for (i = 0; i < len; i++) {
        buf[i] = qtest_readb(qts, addr + i);
    }
}

static void test_hsm(void)
{
    char sock[160];
    QTestState *qts = qtest_init_sc("hsm", sock, sizeof sock);
    const uintptr_t hsm = 0x24000000;
    const uint64_t scratch = 0x80020000;
    static const uint8_t sha_abc[32] = {
        0xba, 0x78, 0x16, 0xbf, 0x8f, 0x01, 0xcf, 0xea,
        0x41, 0x41, 0x40, 0xde, 0x5d, 0xae, 0x22, 0x23,
        0xb0, 0x03, 0x61, 0xa3, 0x96, 0x17, 0x7a, 0x9c,
        0xb4, 0x10, 0xff, 0x61, 0xf2, 0x00, 0x15, 0xad,
    };
    static const uint8_t hmac_4231_1[32] = {
        0xb0, 0x34, 0x4c, 0x61, 0xd8, 0xdb, 0x38, 0x53,
        0x5c, 0xa8, 0xaf, 0xce, 0xaf, 0x0b, 0xf1, 0x2b,
        0x88, 0x1d, 0xc2, 0x00, 0xc9, 0x83, 0x3d, 0xa7,
        0x26, 0xe9, 0x37, 0x6c, 0x2e, 0x32, 0xcf, 0xf7,
    };
    static const uint8_t aes_key[16] = {
        0x2b, 0x7e, 0x15, 0x16, 0x28, 0xae, 0xd2, 0xa6,
        0xab, 0xf7, 0x15, 0x88, 0x09, 0xcf, 0x4f, 0x3c,
    };
    static const uint8_t aes_iv[16] = {
        0xf0, 0xf1, 0xf2, 0xf3, 0xf4, 0xf5, 0xf6, 0xf7,
        0xf8, 0xf9, 0xfa, 0xfb, 0xfc, 0xfd, 0xfe, 0xff,
    };
    static const uint8_t aes_pt[16] = {
        0x6b, 0xc1, 0xbe, 0xe2, 0x2e, 0x40, 0x9f, 0x96,
        0xe9, 0x3d, 0x7e, 0x11, 0x73, 0x93, 0x17, 0x2a,
    };
    static const uint8_t aes_ct[16] = {
        0x87, 0x4d, 0x61, 0x91, 0xb6, 0x20, 0xe3, 0x26,
        0x1b, 0xef, 0x68, 0x64, 0x99, 0x0d, 0xb6, 0xce,
    };
    static const uint8_t cmac_tag[16] = {
        0x07, 0x0a, 0x16, 0xb4, 0x6b, 0x4d, 0x41, 0x44,
        0xf7, 0x9b, 0xdd, 0x9d, 0xd0, 0x4a, 0x28, 0x7c,
    };
    uint8_t key20[20];
    uint8_t got[32];
    uint32_t cap;

    if (!qts) {
        return;
    }
    cap = qtest_readl(qts, hsm + 0x04);
    g_assert_cmphex(cap & 0x1f, ==, 0x1f);

    /* LOAD_KEY slot 1 = 20 x 0x0b */
    memset(key20, 0x0b, sizeof(key20));
    mem_write_bytes(qts, scratch, key20, sizeof(key20));
    qtest_writel(qts, hsm + 0x14, (uint32_t)scratch);
    qtest_writel(qts, hsm + 0x1c, sizeof(key20));
    qtest_writel(qts, hsm + 0x20, 1);
    qtest_writel(qts, hsm + 0x10, 7);
    g_assert_cmphex(qtest_readl(qts, hsm + 0x28), ==, 0);
    qtest_writel(qts, hsm + 0x34, 7);

    /* SHA-256("abc") */
    mem_write_bytes(qts, scratch, (const uint8_t *)"abc", 3);
    qtest_writel(qts, hsm + 0x14, (uint32_t)scratch);
    qtest_writel(qts, hsm + 0x18, (uint32_t)(scratch + 0x100));
    qtest_writel(qts, hsm + 0x1c, 3);
    qtest_writel(qts, hsm + 0x10, 1);
    g_assert_cmphex(qtest_readl(qts, hsm + 0x28), ==, 0);
    g_assert_true(qtest_readl(qts, hsm + 0x2c) & 1);
    mem_read_bytes(qts, scratch + 0x100, got, 32);
    g_assert_true(memcmp(got, sha_abc, 32) == 0);
    qtest_writel(qts, hsm + 0x34, 7);

    /* HMAC-SHA256 RFC 4231 case 1 */
    mem_write_bytes(qts, scratch, (const uint8_t *)"Hi There", 8);
    qtest_writel(qts, hsm + 0x14, (uint32_t)scratch);
    qtest_writel(qts, hsm + 0x18, (uint32_t)(scratch + 0x100));
    qtest_writel(qts, hsm + 0x1c, 8);
    qtest_writel(qts, hsm + 0x20, 1);
    qtest_writel(qts, hsm + 0x10, 2);
    g_assert_cmphex(qtest_readl(qts, hsm + 0x28), ==, 0);
    mem_read_bytes(qts, scratch + 0x100, got, 32);
    g_assert_true(memcmp(got, hmac_4231_1, 32) == 0);
    qtest_writel(qts, hsm + 0x34, 7);

    /* LOAD_KEY slot 2 = AES-128 key */
    mem_write_bytes(qts, scratch, aes_key, 16);
    qtest_writel(qts, hsm + 0x14, (uint32_t)scratch);
    qtest_writel(qts, hsm + 0x1c, 16);
    qtest_writel(qts, hsm + 0x20, 2);
    qtest_writel(qts, hsm + 0x10, 7);
    g_assert_cmphex(qtest_readl(qts, hsm + 0x28), ==, 0);
    qtest_writel(qts, hsm + 0x34, 7);

    /* AES-128-CTR encrypt (IV at SOURCE + LENGTH) */
    mem_write_bytes(qts, scratch, aes_pt, 16);
    mem_write_bytes(qts, scratch + 16, aes_iv, 16);
    qtest_writel(qts, hsm + 0x14, (uint32_t)scratch);
    qtest_writel(qts, hsm + 0x18, (uint32_t)(scratch + 0x100));
    qtest_writel(qts, hsm + 0x1c, 16);
    qtest_writel(qts, hsm + 0x20, 2);
    qtest_writel(qts, hsm + 0x10, 3);
    g_assert_cmphex(qtest_readl(qts, hsm + 0x28), ==, 0);
    mem_read_bytes(qts, scratch + 0x100, got, 16);
    g_assert_true(memcmp(got, aes_ct, 16) == 0);
    qtest_writel(qts, hsm + 0x34, 7);

    /* AES-128-CTR decrypt */
    mem_write_bytes(qts, scratch + 0x200, aes_ct, 16);
    mem_write_bytes(qts, scratch + 0x210, aes_iv, 16);
    qtest_writel(qts, hsm + 0x14, (uint32_t)(scratch + 0x200));
    qtest_writel(qts, hsm + 0x18, (uint32_t)(scratch + 0x300));
    qtest_writel(qts, hsm + 0x1c, 16);
    qtest_writel(qts, hsm + 0x10, 4);
    g_assert_cmphex(qtest_readl(qts, hsm + 0x28), ==, 0);
    mem_read_bytes(qts, scratch + 0x300, got, 16);
    g_assert_true(memcmp(got, aes_pt, 16) == 0);
    qtest_writel(qts, hsm + 0x34, 7);

    /* AES-CMAC RFC 4493 example 2 */
    mem_write_bytes(qts, scratch, aes_pt, 16);
    qtest_writel(qts, hsm + 0x14, (uint32_t)scratch);
    qtest_writel(qts, hsm + 0x18, (uint32_t)(scratch + 0x100));
    qtest_writel(qts, hsm + 0x1c, 16);
    qtest_writel(qts, hsm + 0x20, 2);
    qtest_writel(qts, hsm + 0x10, 5);
    g_assert_cmphex(qtest_readl(qts, hsm + 0x28), ==, 0);
    mem_read_bytes(qts, scratch + 0x100, got, 16);
    g_assert_true(memcmp(got, cmac_tag, 16) == 0);
    qtest_writel(qts, hsm + 0x34, 7);

    /* Bad key slot -> error IRQ status */
    qtest_writel(qts, hsm + 0x20, 15);
    qtest_writel(qts, hsm + 0x10, 2);
    g_assert_cmphex(qtest_readl(qts, hsm + 0x28), ==, 2);
    g_assert_true(qtest_readl(qts, hsm + 0x2c) & 2);
    qtest_writel(qts, hsm + 0x34, 7);

    if (!(cap & 0x20)) {
        g_test_message("ECDSA P-256 unsupported: no QEMU akcipher backend");
    }

    qtest_quit(qts);
    g_unlink(sock);
}

static void boot_load_key(QTestState *qts, const uint8_t *key, size_t len)
{
    const uintptr_t hsm = 0x24000000;
    const uint64_t scratch = 0x80020000;

    mem_write_bytes(qts, scratch, key, len);
    qtest_writel(qts, hsm + 0x14, (uint32_t)scratch);
    qtest_writel(qts, hsm + 0x1c, (uint32_t)len);
    qtest_writel(qts, hsm + 0x20, 0);
    qtest_writel(qts, hsm + 0x10, 7);
    g_assert_cmphex(qtest_readl(qts, hsm + 0x28), ==, 0);
    qtest_writel(qts, hsm + 0x34, 7);
}

static void test_secure_boot(void)
{
    char sock[160];
    QTestState *qts = qtest_init_sc("sboot", sock, sizeof sock);
    const uintptr_t bc = 0x10008000;
    const uint64_t img_addr = 0x80020100;
    static const char img[] = "AUTOVSOC-IMAGE-V1";
    static const uint8_t tag[32] = {
        0x6b, 0x1c, 0x95, 0x86, 0x68, 0xe3, 0x8d, 0x02,
        0xf8, 0x71, 0xa1, 0x65, 0xcb, 0xf7, 0x7d, 0x68,
        0x1f, 0x1b, 0xbc, 0xe2, 0xf0, 0xa1, 0x71, 0xdc,
        0xf1, 0xbd, 0x9e, 0xb0, 0xae, 0xb7, 0x6e, 0x54,
    };
    static const uint8_t digest[32] = {
        0x17, 0x55, 0x1f, 0x1b, 0x99, 0xba, 0x91, 0x26,
        0xf1, 0xf4, 0xd7, 0x60, 0x21, 0xa7, 0xcb, 0x11,
        0x49, 0xd0, 0x36, 0x60, 0xb2, 0x49, 0xb1, 0x9b,
        0x0f, 0x64, 0x10, 0x89, 0x26, 0x59, 0xd7, 0xa0,
    };
    uint8_t key[32];
    uint8_t bad[17];
    unsigned int i;

    if (!qts) {
        return;
    }
    memset(key, 0x42, sizeof(key));
    boot_load_key(qts, key, sizeof(key));

    mem_write_bytes(qts, img_addr, (const uint8_t *)img, 17);
    mem_write_bytes(qts, img_addr + 17, tag, 32);
    qtest_writel(qts, bc + 0x00, (uint32_t)img_addr);
    qtest_writel(qts, bc + 0x04, 17);
    qtest_writel(qts, bc + 0x18, 1);
    qtest_writel(qts, bc + 0x08, 1);
    g_assert_cmphex(qtest_readl(qts, bc + 0x0c), ==, 0);
    g_assert_cmphex(qtest_readl(qts, bc + 0x10), ==, 7);
    g_assert_cmphex(qtest_readl(qts, bc + 0x14), ==, 1);
    for (i = 0; i < 8; i++) {
        uint32_t exp = (uint32_t)digest[i * 4] |
                       ((uint32_t)digest[i * 4 + 1] << 8) |
                       ((uint32_t)digest[i * 4 + 2] << 16) |
                       ((uint32_t)digest[i * 4 + 3] << 24);
        g_assert_cmphex(qtest_readl(qts, bc + 0x20 + i * 4), ==, exp);
    }

    /* Same counter again -> rollback reject */
    qtest_writel(qts, bc + 0x08, 1);
    g_assert_cmphex(qtest_readl(qts, bc + 0x0c), ==, 2);
    g_assert_cmphex(qtest_readl(qts, bc + 0x10), ==, 0);
    g_assert_true(qtest_readl(qts, bc + 0x44) & 1);

    /* Counter 2 accepted */
    qtest_writel(qts, bc + 0x18, 2);
    qtest_writel(qts, bc + 0x08, 1);
    g_assert_cmphex(qtest_readl(qts, bc + 0x0c), ==, 0);
    g_assert_cmphex(qtest_readl(qts, bc + 0x10), ==, 7);
    g_assert_cmphex(qtest_readl(qts, bc + 0x14), ==, 2);

    /* Corrupted image -> signature fail */
    memcpy(bad, img, 17);
    bad[0] ^= 1;
    mem_write_bytes(qts, 0x80020200, bad, 17);
    mem_write_bytes(qts, 0x80020200 + 17, tag, 32);
    qtest_writel(qts, bc + 0x00, 0x80020200);
    qtest_writel(qts, bc + 0x18, 3);
    qtest_writel(qts, bc + 0x08, 1);
    g_assert_cmphex(qtest_readl(qts, bc + 0x0c), ==, 1);
    g_assert_cmphex(qtest_readl(qts, bc + 0x10), ==, 0);

    qtest_quit(qts);
    g_unlink(sock);
}

static void test_secure_boot_revoked_lifecycle(void)
{
    const uintptr_t bc = 0x10008000;
    const uint64_t img_addr = 0x80020100;
    static const char img[] = "AUTOVSOC-IMAGE-V1";
    static const uint8_t tag[32] = {
        0x6b, 0x1c, 0x95, 0x86, 0x68, 0xe3, 0x8d, 0x02,
        0xf8, 0x71, 0xa1, 0x65, 0xcb, 0xf7, 0x7d, 0x68,
        0x1f, 0x1b, 0xbc, 0xe2, 0xf0, 0xa1, 0x71, 0xdc,
        0xf1, 0xbd, 0x9e, 0xb0, 0xae, 0xb7, 0x6e, 0x54,
    };
    uint8_t key[32];
    char sock[160];
    QTestState *qts;

    memset(key, 0x42, sizeof(key));

    /* Revoked key (OTP word 14 bit 0) */
    qts = qtest_init_sc("sbrl1", sock, sizeof sock);
    if (!qts) {
        return;
    }
    boot_load_key(qts, key, sizeof(key));
    qtest_writel(qts, 0x24100004, 14);
    qtest_writel(qts, 0x24100000, 1);
    qtest_writel(qts, 0x24100008, 1);
    g_assert_cmphex(qtest_readl(qts, 0x24100000), ==, 1);
    mem_write_bytes(qts, img_addr, (const uint8_t *)img, 17);
    mem_write_bytes(qts, img_addr + 17, tag, 32);
    qtest_writel(qts, bc + 0x00, (uint32_t)img_addr);
    qtest_writel(qts, bc + 0x04, 17);
    qtest_writel(qts, bc + 0x18, 1);
    qtest_writel(qts, bc + 0x08, 1);
    g_assert_cmphex(qtest_readl(qts, bc + 0x0c), ==, 3);
    qtest_quit(qts);
    g_unlink(sock);

    /* RMA lifecycle denies boot */
    qts = qtest_init_sc("sbrl2", sock, sizeof sock);
    if (!qts) {
        return;
    }
    boot_load_key(qts, key, sizeof(key));
    qtest_writel(qts, 0x24300004, 1);
    qtest_writel(qts, 0x24300004, 2);
    qtest_writel(qts, 0x24300004, 3);
    g_assert_cmphex(qtest_readl(qts, 0x24300000), ==, 3);
    mem_write_bytes(qts, img_addr, (const uint8_t *)img, 17);
    mem_write_bytes(qts, img_addr + 17, tag, 32);
    qtest_writel(qts, bc + 0x00, (uint32_t)img_addr);
    qtest_writel(qts, bc + 0x04, 17);
    qtest_writel(qts, bc + 0x18, 1);
    qtest_writel(qts, bc + 0x08, 1);
    g_assert_cmphex(qtest_readl(qts, bc + 0x0c), ==, 4);
    qtest_quit(qts);
    g_unlink(sock);
}

static void test_alert_fanout(void)
{
    char sock[160];
    QTestState *qts = qtest_init_sc("alert", sock, sizeof sock);
    const uintptr_t hsm = 0x24000000;

    if (!qts) {
        return;
    }
    qtest_writel(qts, hsm + 0x30, 4); /* IRQ_ENABLE alert */
    qtest_writel(qts, hsm + 0x08, 2); /* FORCE_ALERT */
    g_assert_true(qtest_readl(qts, hsm + 0x38) & 1);
    g_assert_true(qtest_readl(qts, AUTOVSOC_AP_GICD_BASE +
                              GICD_ISPENDR + 4) & (1u << 15));
    g_assert_true(qtest_readl(qts, AUTOVSOC_SAFETY_GICD_BASE +
                              GICD_ISPENDR + 4) & (1u << 3));
    qtest_writel(qts, hsm + 0x34, 4);
    g_assert_false(qtest_readl(qts, AUTOVSOC_AP_GICD_BASE +
                               GICD_ISPENDR + 4) & (1u << 15));
    g_assert_false(qtest_readl(qts, AUTOVSOC_SAFETY_GICD_BASE +
                               GICD_ISPENDR + 4) & (1u << 3));
    qtest_quit(qts);
    g_unlink(sock);
}

static void test_reset_domains_secure(void)
{
    char sock[160];
    QTestState *qts = qtest_init_sc("resetsec", sock, sizeof sock);
    const uintptr_t hsm = 0x24000000;
    const uintptr_t otp = 0x24100000;
    const uintptr_t secdebug = 0x24300000;
    const uintptr_t bootctrl = 0x10008000;
    const uintptr_t uart1 = 0x20010000;
    uint8_t key[32];

    if (!qts) {
        return;
    }
    memset(key, 0x42, sizeof(key));
    boot_load_key(qts, key, sizeof(key));
    qtest_writel(qts, secdebug + 0x04, 1); /* PROVISIONED */
    qtest_writel(qts, otp + 0x04, 3);
    qtest_writel(qts, otp + 0x00, 0x2);
    qtest_writel(qts, otp + 0x08, 1);
    qtest_writel(qts, uart1 + PL011_IBRD, 0x1234);
    qtest_writel(qts, bootctrl + 0x00, 0x80020000);
    qtest_writel(qts, bootctrl + 0x04, 16);
    qtest_writel(qts, bootctrl + 0x18, 7);

    /* SCP reset: UART1 resets; HSM key, lifecycle, OTP, bootctrl persist */
    qtest_writel(qts, 0x10000000, 4);
    g_assert_cmphex(qtest_readl(qts, uart1 + PL011_IBRD), ==, 0);
    g_assert_cmphex(qtest_readl(qts, bootctrl + 0x00), ==, 0x80020000);
    g_assert_cmphex(qtest_readl(qts, bootctrl + 0x04), ==, 16);
    g_assert_cmphex(qtest_readl(qts, bootctrl + 0x18), ==, 7);
    mem_write_bytes(qts, 0x80020000, (const uint8_t *)"A", 1);
    qtest_writel(qts, hsm + 0x14, 0x80020000);
    qtest_writel(qts, hsm + 0x18, 0x80020100);
    qtest_writel(qts, hsm + 0x1c, 1);
    qtest_writel(qts, hsm + 0x20, 0);
    qtest_writel(qts, hsm + 0x10, 2);
    g_assert_cmphex(qtest_readl(qts, hsm + 0x28), ==, 0);
    g_assert_cmphex(qtest_readl(qts, secdebug + 0x00), ==, 1);
    qtest_writel(qts, otp + 0x04, 3);
    g_assert_cmphex(qtest_readl(qts, otp + 0x00), ==, 2);

    /* SECURE_RESET: HSM volatile state and bootctrl config cleared;
       UART1, lifecycle, OTP persist */
    qtest_writel(qts, uart1 + PL011_IBRD, 0x2222);
    qtest_writel(qts, 0x10000000, 8);
    g_assert_cmphex(qtest_readl(qts, uart1 + PL011_IBRD), ==, 0x2222);
    g_assert_cmphex(qtest_readl(qts, bootctrl + 0x00), ==, 0);
    g_assert_cmphex(qtest_readl(qts, bootctrl + 0x04), ==, 0);
    g_assert_cmphex(qtest_readl(qts, bootctrl + 0x18), ==, 0);
    qtest_writel(qts, hsm + 0x20, 0);
    qtest_writel(qts, hsm + 0x10, 2);
    g_assert_cmphex(qtest_readl(qts, hsm + 0x28), ==, 2);
    g_assert_cmphex(qtest_readl(qts, secdebug + 0x00), ==, 1);
    qtest_writel(qts, otp + 0x04, 3);
    g_assert_cmphex(qtest_readl(qts, otp + 0x00), ==, 2);

    qtest_quit(qts);
    g_unlink(sock);
}

static void test_csi(void)
{
    QTestState *qts = qtest_init(AUTOVSOC_MACHINE_ARGS);
    const uintptr_t base = 0x22000000;
    const uint64_t dst = 0x80030000;
    unsigned int x, y;

    qtest_writel(qts, base + 0x00, 1);
    qtest_writel(qts, base + 0x04, 0);
    qtest_writel(qts, base + 0x08, 8);
    qtest_writel(qts, base + 0x0c, 8);
    qtest_writel(qts, base + 0x10, 0);
    qtest_writel(qts, base + 0x14, (uint32_t)dst);
    qtest_writel(qts, base + 0x18, 24);
    qtest_writel(qts, base + 0x24, 3);
    qtest_writel(qts, base + 0x1c, 1);
    g_assert_true(qtest_readl(qts, base + 0x28) & 1);
    g_assert_true(qtest_readl(qts, AUTOVSOC_AP_GICD_BASE +
                              GICD_ISPENDR + 4) & (1u << 9));
    for (y = 0; y < 8; y++) {
        for (x = 0; x < 8; x++) {
            uint64_t off = dst + y * 24 + x * 3;

            g_assert_cmphex(qtest_readb(qts, off + 0), ==,
                            (x * 3 + y * 5) & 0xff);
            g_assert_cmphex(qtest_readb(qts, off + 1), ==,
                            (x * 7 + y * 2) & 0xff);
            g_assert_cmphex(qtest_readb(qts, off + 2), ==,
                            (x * 11 + y * 13) & 0xff);
        }
    }
    qtest_writel(qts, base + 0x2c, 3);
    qtest_writel(qts, base + 0x08, 0);
    qtest_writel(qts, base + 0x1c, 1);
    g_assert_true(qtest_readl(qts, base + 0x28) & 2);
    qtest_quit(qts);
}

static void test_isp(void)
{
    char sock[160];
    QTestState *qts = qtest_init_sc("isp", sock, sizeof sock);
    const uintptr_t base = 0x22100000;
    const uint64_t src = 0x80031000;
    const uint64_t dst = 0x80031100;
    unsigned int x, y;

    if (!qts) {
        return;
    }
    for (y = 0; y < 2; y++) {
        for (x = 0; x < 4; x++) {
            uint8_t px[3] = { (uint8_t)(x * 10 + 1),
                              (uint8_t)(y * 20 + 2), 0x33 };
            mem_write_bytes(qts, src + y * 12 + x * 3, px, 3);
        }
    }
    qtest_writel(qts, base + 0x00, (uint32_t)src);
    qtest_writel(qts, base + 0x04, (uint32_t)dst);
    qtest_writel(qts, base + 0x08, 4);
    qtest_writel(qts, base + 0x0c, 2);
    qtest_writel(qts, base + 0x10, 12);
    qtest_writel(qts, base + 0x14, 16);
    qtest_writel(qts, base + 0x18, 0);
    qtest_writel(qts, base + 0x1c, 1);
    qtest_writel(qts, base + 0x20, 2);
    qtest_writel(qts, base + 0x2c, 3);
    qtest_writel(qts, base + 0x24, 1);
    g_assert_true(qtest_readl(qts, base + 0x28) & 1);
    g_assert_true(qtest_readl(qts, AUTOVSOC_AP_GICD_BASE +
                              GICD_ISPENDR + 4) & (1u << 10));
    for (y = 0; y < 2; y++) {
        for (x = 0; x < 4; x++) {
            uint8_t got[4];

            mem_read_bytes(qts, dst + y * 16 + x * 4, got, 4);
            g_assert_cmphex(got[0], ==, 0x33);
            g_assert_cmphex(got[1], ==, (y * 20 + 2) & 0xff);
            g_assert_cmphex(got[2], ==, (x * 10 + 1) & 0xff);
            g_assert_cmphex(got[3], ==, 0xff);
        }
    }
    /* invalid destination format -> error */
    qtest_writel(qts, base + 0x34, 3);
    qtest_writel(qts, base + 0x1c, 2);
    qtest_writel(qts, base + 0x24, 1);
    g_assert_true(qtest_readl(qts, base + 0x28) & 2);
    qtest_quit(qts);
    g_unlink(sock);
}

static void ldc_ref_sample(const uint8_t *src, int sw, int sh, int stride,
                           double sx, double sy, uint8_t out[3])
{
    int x0, y0, x1, y1, c;
    double wx, wy;

    if (sx < 0) sx = 0;
    if (sy < 0) sy = 0;
    if (sx > sw - 1) sx = sw - 1;
    if (sy > sh - 1) sy = sh - 1;
    x0 = (int)floor(sx);
    y0 = (int)floor(sy);
    if (x0 > sw - 1) x0 = sw - 1;
    if (y0 > sh - 1) y0 = sh - 1;
    x1 = MIN(x0 + 1, sw - 1);
    y1 = MIN(y0 + 1, sh - 1);
    wx = sx - x0;
    wy = sy - y0;
    for (c = 0; c < 3; c++) {
        double v00 = src[y0 * stride + x0 * 3 + c];
        double v10 = src[y0 * stride + x1 * 3 + c];
        double v01 = src[y1 * stride + x0 * 3 + c];
        double v11 = src[y1 * stride + x1 * 3 + c];
        double v = v00 * (1 - wx) * (1 - wy) + v10 * wx * (1 - wy) +
                   v01 * (1 - wx) * wy + v11 * wx * wy;
        int iv = (int)lround(v);

        out[c] = (uint8_t)MAX(0, MIN(255, iv));
    }
}

static void test_ldc(void)
{
    char sock[160];
    QTestState *qts = qtest_init_sc("ldc", sock, sizeof sock);
    const uintptr_t base = 0x22200000;
    const uint64_t src = 0x80032000;
    const uint64_t dst = 0x80032100;
    uint8_t in[8 * 24];
    uint8_t out[8 * 24];
    unsigned int x, y;

    if (!qts) {
        return;
    }
    for (y = 0; y < 8; y++) {
        for (x = 0; x < 8; x++) {
            in[y * 24 + x * 3 + 0] = (uint8_t)(x * 30 + y * 3 + 5);
            in[y * 24 + x * 3 + 1] = (uint8_t)(x * 7 + y * 40 + 9);
            in[y * 24 + x * 3 + 2] = (uint8_t)(x * 11 + y * 13 + 21);
        }
    }
    mem_write_bytes(qts, src, in, sizeof(in));

    /* identity mode: pixel exact */
    qtest_writel(qts, base + 0x00, (uint32_t)src);
    qtest_writel(qts, base + 0x04, (uint32_t)dst);
    qtest_writel(qts, base + 0x08, 8);
    qtest_writel(qts, base + 0x0c, 8);
    qtest_writel(qts, base + 0x10, 8);
    qtest_writel(qts, base + 0x14, 8);
    qtest_writel(qts, base + 0x18, 24);
    qtest_writel(qts, base + 0x1c, 24);
    qtest_writel(qts, base + 0x20, 0);
    qtest_writel(qts, base + 0x24, 0);
    qtest_writel(qts, base + 0x28, 0);
    qtest_writel(qts, base + 0x2c, 0);
    qtest_writel(qts, base + 0x38, 3);
    qtest_writel(qts, base + 0x30, 1);
    g_assert_true(qtest_readl(qts, base + 0x34) & 1);
    g_assert_true(qtest_readl(qts, AUTOVSOC_AP_GICD_BASE +
                              GICD_ISPENDR + 4) & (1u << 11));
    mem_read_bytes(qts, dst, out, sizeof(out));
    g_assert_true(memcmp(out, in, sizeof(in)) == 0);

    /* radial mode with k1 = -0.125 (Q16.16 -8192), k2 = 0 */
    qtest_writel(qts, base + 0x40, 3);
    qtest_writel(qts, base + 0x24, 1);
    qtest_writel(qts, base + 0x28, (uint32_t)(int32_t)-8192);
    qtest_writel(qts, base + 0x2c, 0);
    qtest_writel(qts, base + 0x30, 1);
    g_assert_true(qtest_readl(qts, base + 0x34) & 1);
    mem_read_bytes(qts, dst, out, sizeof(out));
    for (y = 0; y < 8; y++) {
        for (x = 0; x < 8; x++) {
            double nx = (x + 0.5 - 4.0) / 4.0;
            double ny = (y + 0.5 - 4.0) / 4.0;
            double r2 = nx * nx + ny * ny;
            double scale = 1.0 - 0.125 * r2;
            uint8_t exp[3];

            ldc_ref_sample(in, 8, 8, 24,
                           nx * scale * 4.0 + 3.5,
                           ny * scale * 4.0 + 3.5, exp);
            g_assert_cmpint(abs((int)out[y * 24 + x * 3 + 0] - exp[0]), <=, 2);
            g_assert_cmpint(abs((int)out[y * 24 + x * 3 + 1] - exp[1]), <=, 2);
            g_assert_cmpint(abs((int)out[y * 24 + x * 3 + 2] - exp[2]), <=, 2);
        }
    }

    /* invalid config -> error */
    qtest_writel(qts, base + 0x40, 3);
    qtest_writel(qts, base + 0x08, 0);
    qtest_writel(qts, base + 0x30, 1);
    g_assert_true(qtest_readl(qts, base + 0x34) & 2);
    qtest_quit(qts);
    g_unlink(sock);
}

static bool ppm_read(const char *path, int *w, int *h, uint8_t **pixels)
{
    FILE *f = fopen(path, "rb");
    char magic[3] = { 0 }, tok[64];
    int vals[3], nvals = 0;

    if (!f) {
        return false;
    }
    if (fread(magic, 1, 2, f) != 2 || magic[0] != 'P' || magic[1] != '6') {
        fclose(f);
        return false;
    }
    while (nvals < 3) {
        int c = fgetc(f);

        if (c == '#') {
            while ((c = fgetc(f)) != EOF && c != '\n') {
            }
            continue;
        }
        if (isspace(c)) {
            continue;
        }
        ungetc(c, f);
        if (fscanf(f, "%63s", tok) != 1) {
            fclose(f);
            return false;
        }
        vals[nvals++] = atoi(tok);
    }
    /* single whitespace after maxval */
    if (fgetc(f) == EOF) {
        fclose(f);
        return false;
    }
    *w = vals[0];
    *h = vals[1];
    *pixels = g_malloc((size_t)(*w) * (*h) * 3);
    if (fread(*pixels, 1, (size_t)(*w) * (*h) * 3, f) !=
        (size_t)(*w) * (*h) * 3) {
        fclose(f);
        g_free(*pixels);
        return false;
    }
    fclose(f);
    return true;
}

static void test_dpu(void)
{
    QTestState *qts = qtest_init(AUTOVSOC_MACHINE_ARGS);
    const uintptr_t base = 0x23000000;
    const uint64_t prim = 0x80033000;
    const uint64_t ovl = 0x80033100;
    const char *path = "/tmp/autovsoc-dpu-test.ppm";
    uint8_t *pix = NULL;
    int w = 0, h = 0;
    unsigned int i;
    size_t idx;

    /* primary 8x8 RGB888 solid red */
    for (i = 0; i < 8 * 8; i++) {
        uint8_t px[3] = { 0xff, 0x00, 0x00 };

        mem_write_bytes(qts, prim + i * 3, px, 3);
    }
    /* overlay 4x4 ARGB8888 green with alpha 128 */
    for (i = 0; i < 4 * 4; i++) {
        uint8_t px[4] = { 0x00, 0xff, 0x00, 0x80 };

        mem_write_bytes(qts, ovl + i * 4, px, 4);
    }

    qtest_writel(qts, base + 0x04, 8);
    qtest_writel(qts, base + 0x08, 8);
    /* plane 0 primary */
    qtest_writel(qts, base + 0x40 + 0x00, (uint32_t)prim);
    qtest_writel(qts, base + 0x40 + 0x04, 24);
    qtest_writel(qts, base + 0x40 + 0x08, 0);
    qtest_writel(qts, base + 0x40 + 0x0c, 8);
    qtest_writel(qts, base + 0x40 + 0x10, 8);
    qtest_writel(qts, base + 0x40 + 0x24, 255);
    qtest_writel(qts, base + 0x40 + 0x28, 1);
    /* plane 1 overlay at 2,2 */
    qtest_writel(qts, base + 0x80 + 0x00, (uint32_t)ovl);
    qtest_writel(qts, base + 0x80 + 0x04, 16);
    qtest_writel(qts, base + 0x80 + 0x08, 1);
    qtest_writel(qts, base + 0x80 + 0x0c, 4);
    qtest_writel(qts, base + 0x80 + 0x10, 4);
    qtest_writel(qts, base + 0x80 + 0x1c, 2);
    qtest_writel(qts, base + 0x80 + 0x20, 2);
    qtest_writel(qts, base + 0x80 + 0x24, 255);
    qtest_writel(qts, base + 0x80 + 0x28, 1);
    qtest_writel(qts, base + 0x10, 3);
    qtest_writel(qts, base + 0x00, 3); /* enable + GO */
    g_assert_true(qtest_readl(qts, base + 0x0c) & 3);
    g_assert_true(qtest_readl(qts, AUTOVSOC_AP_GICD_BASE +
                              GICD_ISPENDR + 4) & (1u << 12));

    qtest_qmp_assert_success(qts,
        "{'execute': 'screendump', 'arguments': {'filename': %s}}",
        path);
    g_assert_true(ppm_read(path, &w, &h, &pix));
    g_assert_cmpint(w, ==, 8);
    g_assert_cmpint(h, ==, 8);
    /* (0,0) red primary */
    idx = (0 * 8 + 0) * 3;
    g_assert_cmphex(pix[idx + 0], ==, 0xff);
    g_assert_cmphex(pix[idx + 1], ==, 0x00);
    g_assert_cmphex(pix[idx + 2], ==, 0x00);
    /* (2,2) blended: r=127, g=128, b=0 */
    idx = (2 * 8 + 2) * 3;
    g_assert_cmpint(abs((int)pix[idx + 0] - 127), <=, 2);
    g_assert_cmpint(abs((int)pix[idx + 1] - 128), <=, 2);
    g_assert_cmpint(abs((int)pix[idx + 2] - 0), <=, 1);
    /* (6,6) red only */
    idx = (6 * 8 + 6) * 3;
    g_assert_cmphex(pix[idx + 0], ==, 0xff);
    g_assert_cmphex(pix[idx + 1], ==, 0x00);
    g_free(pix);

    /* underflow/error: invalid plane geometry */
    qtest_writel(qts, base + 0x18, 3);
    qtest_writel(qts, base + 0x40 + 0x0c, 0);
    qtest_writel(qts, base + 0x00, 3);
    g_assert_true(qtest_readl(qts, base + 0x0c) & (1u << 2));
    g_assert_true(qtest_readl(qts, base + 0x0c) & (1u << 3));

    qtest_quit(qts);
}

static void test_video_pipeline(void)
{
    char sock[160];
    QTestState *qts = qtest_init_sc("vpipe_qemu", sock, sizeof sock);
    const uintptr_t csi = 0x22000000, isp = 0x22100000;
    const uintptr_t ldc = 0x22200000, dpu = 0x23000000;
    const uint64_t csi_out = 0x80034000;
    const uint64_t isp_out = 0x80034100;
    const uint64_t ldc_out = 0x80034200;
    const char *path = "/tmp/autovsoc-video-pipeline.ppm";
    uint8_t *pix = NULL;
    int w = 0, h = 0;
    unsigned int x, y;

    if (!qts) {
        return;
    }
    /* CSI: 8x8 RGB888 pattern */
    qtest_writel(qts, csi + 0x00, 1);
    qtest_writel(qts, csi + 0x04, 0);
    qtest_writel(qts, csi + 0x08, 8);
    qtest_writel(qts, csi + 0x0c, 8);
    qtest_writel(qts, csi + 0x10, 0);
    qtest_writel(qts, csi + 0x14, (uint32_t)csi_out);
    qtest_writel(qts, csi + 0x18, 24);
    qtest_writel(qts, csi + 0x24, 3);
    qtest_writel(qts, csi + 0x1c, 1);
    g_assert_true(qtest_readl(qts, csi + 0x28) & 1);

    /* ISP pass-through */
    qtest_writel(qts, isp + 0x00, (uint32_t)csi_out);
    qtest_writel(qts, isp + 0x04, (uint32_t)isp_out);
    qtest_writel(qts, isp + 0x08, 8);
    qtest_writel(qts, isp + 0x0c, 8);
    qtest_writel(qts, isp + 0x10, 24);
    qtest_writel(qts, isp + 0x14, 24);
    qtest_writel(qts, isp + 0x18, 0);
    qtest_writel(qts, isp + 0x1c, 0);
    qtest_writel(qts, isp + 0x20, 1);
    qtest_writel(qts, isp + 0x2c, 3);
    qtest_writel(qts, isp + 0x24, 1);
    g_assert_true(qtest_readl(qts, isp + 0x28) & 1);

    /* LDC identity */
    qtest_writel(qts, ldc + 0x00, (uint32_t)isp_out);
    qtest_writel(qts, ldc + 0x04, (uint32_t)ldc_out);
    qtest_writel(qts, ldc + 0x08, 8);
    qtest_writel(qts, ldc + 0x0c, 8);
    qtest_writel(qts, ldc + 0x10, 8);
    qtest_writel(qts, ldc + 0x14, 8);
    qtest_writel(qts, ldc + 0x18, 24);
    qtest_writel(qts, ldc + 0x1c, 24);
    qtest_writel(qts, ldc + 0x20, 0);
    qtest_writel(qts, ldc + 0x24, 0);
    qtest_writel(qts, ldc + 0x28, 0);
    qtest_writel(qts, ldc + 0x2c, 0);
    qtest_writel(qts, ldc + 0x38, 3);
    qtest_writel(qts, ldc + 0x30, 1);
    g_assert_true(qtest_readl(qts, ldc + 0x34) & 1);

    /* DPU primary plane from LDC output */
    qtest_writel(qts, dpu + 0x04, 8);
    qtest_writel(qts, dpu + 0x08, 8);
    qtest_writel(qts, dpu + 0x40 + 0x00, (uint32_t)ldc_out);
    qtest_writel(qts, dpu + 0x40 + 0x04, 24);
    qtest_writel(qts, dpu + 0x40 + 0x08, 0);
    qtest_writel(qts, dpu + 0x40 + 0x0c, 8);
    qtest_writel(qts, dpu + 0x40 + 0x10, 8);
    qtest_writel(qts, dpu + 0x40 + 0x24, 255);
    qtest_writel(qts, dpu + 0x40 + 0x28, 1);
    qtest_writel(qts, dpu + 0x10, 3);
    qtest_writel(qts, dpu + 0x00, 3);
    g_assert_true(qtest_readl(qts, dpu + 0x0c) & 1);

    for (x = 9; x <= 12; x++) {
        g_assert_true(qtest_readl(qts, AUTOVSOC_AP_GICD_BASE +
                                  GICD_ISPENDR + 4) & (1u << x));
    }

    qtest_qmp_assert_success(qts,
        "{'execute': 'screendump', 'arguments': {'filename': %s}}", path);
    g_assert_true(ppm_read(path, &w, &h, &pix));
    g_assert_cmpint(w, ==, 8);
    g_assert_cmpint(h, ==, 8);
    for (y = 0; y < 8; y++) {
        for (x = 0; x < 8; x++) {
            size_t idx = (y * 8 + x) * 3;

            g_assert_cmphex(pix[idx + 0], ==, (x * 3 + y * 5) & 0xff);
            g_assert_cmphex(pix[idx + 1], ==, (x * 7 + y * 2) & 0xff);
            g_assert_cmphex(pix[idx + 2], ==, (x * 11 + y * 13) & 0xff);
        }
    }
    g_free(pix);
    qtest_quit(qts);
    g_unlink(sock);
}

static void test_system_integration(void)
{
    char sock[160];
    QTestState *qts = qtest_init_sc("sysint", sock, sizeof sock);
    const uint64_t scratch = 0x80020000;
    const uintptr_t hsm = 0x24000000;
    const uintptr_t bc = 0x10008000;
    static const uint8_t sha_abc[32] = {
        0xba, 0x78, 0x16, 0xbf, 0x8f, 0x01, 0xcf, 0xea,
        0x41, 0x41, 0x40, 0xde, 0x5d, 0xae, 0x22, 0x23,
        0xb0, 0x03, 0x61, 0xa3, 0x96, 0x17, 0x7a, 0x9c,
        0xb4, 0x10, 0xff, 0x61, 0xf2, 0x00, 0x15, 0xad,
    };
    static const uint8_t tag[32] = {
        0x6b, 0x1c, 0x95, 0x86, 0x68, 0xe3, 0x8d, 0x02,
        0xf8, 0x71, 0xa1, 0x65, 0xcb, 0xf7, 0x7d, 0x68,
        0x1f, 0x1b, 0xbc, 0xe2, 0xf0, 0xa1, 0x71, 0xdc,
        0xf1, 0xbd, 0x9e, 0xb0, 0xae, 0xb7, 0x6e, 0x54,
    };
    uint8_t key[32], got[32];
    uint32_t rx_id = 0, rx_dlc = 0, rx_data[2] = { 0 };
    const uint32_t tx_data[2] = { 0xa1b2c3d4, 0x55667788 };
    unsigned int i;

    if (!qts) {
        return;
    }
    /* mailbox */
    qtest_writel(qts, 0x10010020, 1);
    g_assert_true(qtest_readl(qts, 0x11000200 + 4) & (1u << 13));
    qtest_writel(qts, 0x10010004, 1);

    /* DMA copy 4 words */
    for (i = 0; i < 4; i++) {
        qtest_writel(qts, AUTOVSOC_DRAM_BASE + 0x4000 + i * 4, 0x77000000u + i);
        qtest_writel(qts, AUTOVSOC_APP_SRAM_BASE + 0x5000 + i * 4, 0);
    }
    qtest_writel(qts, 0x21000030, 1);
    qtest_writel(qts, 0x21000100, 0x80004000);
    qtest_writel(qts, 0x21000104, 0x01005000);
    qtest_writel(qts, 0x21000108, 0);
    qtest_writel(qts, 0x2100010c, 0x80000000u | (2u << 18) | (2u << 21) |
                 0x0c000000u | 4);
    qtest_writel(qts, 0x21000110, 0x8001);
    for (i = 0; i < 4; i++) {
        g_assert_cmphex(qtest_readl(qts, AUTOVSOC_APP_SRAM_BASE + 0x5000 + i * 4),
                        ==, 0x77000000u + i);
    }

    /* CAN loopback */
    can_configure(qts, AUTOVSOC_CAN_BASE, CAN_MSR_LBACK);
    can_send(qts, AUTOVSOC_CAN_BASE, 0x123u << 21, 8u << 28, tx_data, 2);
    can_read(qts, AUTOVSOC_CAN_BASE, &rx_id, &rx_dlc, rx_data, 2);
    g_assert_cmphex(rx_data[0], ==, tx_data[0]);
    g_assert_cmphex(rx_data[1], ==, tx_data[1]);

    /* HSM SHA-256("abc") */
    mem_write_bytes(qts, scratch, (const uint8_t *)"abc", 3);
    qtest_writel(qts, hsm + 0x14, (uint32_t)scratch);
    qtest_writel(qts, hsm + 0x18, (uint32_t)(scratch + 0x100));
    qtest_writel(qts, hsm + 0x1c, 3);
    qtest_writel(qts, hsm + 0x10, 1);
    g_assert_cmphex(qtest_readl(qts, hsm + 0x28), ==, 0);
    mem_read_bytes(qts, scratch + 0x100, got, 32);
    g_assert_true(memcmp(got, sha_abc, 32) == 0);
    qtest_writel(qts, hsm + 0x34, 7);

    /* Secure boot valid image */
    memset(key, 0x42, sizeof(key));
    boot_load_key(qts, key, sizeof(key));
    mem_write_bytes(qts, 0x80020100, (const uint8_t *)"AUTOVSOC-IMAGE-V1", 17);
    mem_write_bytes(qts, 0x80020111, tag, 32);
    qtest_writel(qts, bc + 0x00, 0x80020100);
    qtest_writel(qts, bc + 0x04, 17);
    qtest_writel(qts, bc + 0x18, 1);
    qtest_writel(qts, bc + 0x08, 1);
    g_assert_cmphex(qtest_readl(qts, bc + 0x0c), ==, 0);
    g_assert_cmphex(qtest_readl(qts, bc + 0x10), ==, 7);

    /* Reset independence */
    qtest_writel(qts, AUTOVSOC_UART0_BASE + PL011_IBRD, 0x1234);
    qtest_writel(qts, 0x20010000 + PL011_IBRD, 0x5678);
    qtest_writel(qts, 0x10000000, 4); /* SCP reset */
    g_assert_cmphex(qtest_readl(qts, 0x20010000 + PL011_IBRD), ==, 0);
    g_assert_cmphex(qtest_readl(qts, AUTOVSOC_UART0_BASE + PL011_IBRD),
                    ==, 0x1234);

    qtest_quit(qts);
    g_unlink(sock);
}

static void write_thumb_irq_probe(QTestState *qts,
                                  const uint32_t words[13])
{
    unsigned int i;

    for (i = 0; i < 12; i++) {
        qtest_writel(qts, words[0] + 0x80 + i * 4, words[i + 1]);
    }
}

static char *write_temp_blob(const void *data, size_t len)
{
    g_autofree char *path = NULL;
    g_autoptr(GError) err = NULL;
    int fd = g_file_open_tmp("autovsoc-secrom-XXXXXX", &path, &err);

    g_assert_no_error(err);
    g_assert_cmpint(fd, >=, 0);
    g_assert_cmpint(write(fd, data, len), ==, (ssize_t)len);
    close(fd);
    return g_steal_pointer(&path);
}

static QTestState *qtest_init_tcg_sec_rom(const void *blob, size_t len)
{
    g_autofree char *path = write_temp_blob(blob, len);
    g_autofree char *args = g_strdup_printf(
        AUTOVSOC_MACHINE_ARGS " -accel tcg -S"
        " -device loader,file=%s,addr=0x%x,force-raw=on",
        path, AUTOVSOC_SEC_BOOT_ROM_BASE);
    QTestState *qts = qtest_init(args);

    g_unlink(path);
    return qts;
}

static void test_m85_irq(void)
{
    /* base, code at +0x80/+0xA0, literals at +0xB0 */
    static const uint32_t scp_words[13] = {
        0x03000000,
        0x2102480b, 0xE7FE6001, 0, 0, 0, 0, 0, 0,
        0x68014804, 0x60013101, 0x21024803, 0x47706001,
    };
    static const uint32_t sec_words[13] = {
        0x04200000,
        0x2140480b, 0xE7FE6001, 0, 0, 0, 0, 0, 0,
        0x68014804, 0x60013101, 0x21404803, 0x47706001,
    };
    uint8_t sec_rom[0x100] = { 0 };
    QTestState *qts;
    unsigned int i;

    /*
     * SEC Boot ROM is read-only; host-preload its vector table and handler.
     * The SEC counter lives in writable DRAM (visible from the APP view).
     */
    for (i = 0; i < 12; i++) {
        stl_le_p(sec_rom + 0x80 + i * 4, sec_words[i + 1]);
    }
    stl_le_p(sec_rom + 0x00, 0x04001000);
    stl_le_p(sec_rom + 0x04, AUTOVSOC_SEC_BOOT_ROM_BASE + 0x81);
    stl_le_p(sec_rom + 0x58, AUTOVSOC_SEC_BOOT_ROM_BASE + 0xa1);
    stl_le_p(sec_rom + 0xb0, 0xe000e100);
    stl_le_p(sec_rom + 0xb4, 0x80030000);
    stl_le_p(sec_rom + 0xb8, 0xe000e280);
    qts = qtest_init_tcg_sec_rom(sec_rom, sizeof(sec_rom));

    write_thumb_irq_probe(qts, scp_words);
    /* SCP literals and vectors (writable SCP SRAM) */
    qtest_writel(qts, 0x030000b0, 0xe000e100);
    qtest_writel(qts, 0x030000b4, 0x03000200);
    qtest_writel(qts, 0x030000b8, 0xe000e280);
    qtest_writel(qts, 0x03000000, 0x03001000);
    qtest_writel(qts, 0x03000004, 0x03000081);
    qtest_writel(qts, 0x03000044, 0x030000a1);

    qtest_system_reset(qts);
    qtest_qmp_assert_success(qts, "{'execute': 'cont'}");
    g_usleep(100000);

    /* Ring SCP (bit2) and SEC (bit3) mailbox doorbells */
    qtest_writel(qts, 0x10010020, 0x0c);
    for (i = 0; i < 5000; i++) {
        if (qtest_readl(qts, 0x03000200) >= 1 &&
            qtest_readl(qts, 0x80030000) >= 1) {
            break;
        }
        g_usleep(1000);
    }
    qtest_writel(qts, 0x10010004, 0x0c);
    g_assert_cmpint(qtest_readl(qts, 0x03000200), >=, 1);
    g_assert_cmpint(qtest_readl(qts, 0x80030000), >=, 1);

    qtest_quit(qts);
}

static void save_pci_dev(QPCIDevice *dev, int devfn, void *data)
{
    *(QPCIDevice **)data = dev;
}

static void autovsoc_pci_setup(QTestState *qts, QGenericPCIBus *gbus,
                               QPCIDevice **dev_out, QPCIBar *bar)
{
    QPCIDevice *dev = NULL;

    qpci_init_generic(gbus, qts, NULL, false);
    gbus->ecam_alloc_ptr = 0x40000000ULL;
    gbus->bus.mmio_alloc_ptr = 0x30000000ULL;
    gbus->bus.mmio_limit = 0x30ffffffULL;
    qpci_device_foreach(&gbus->bus, IOMMU_TESTDEV_VENDOR_ID,
                        IOMMU_TESTDEV_DEVICE_ID, save_pci_dev, &dev);
    g_assert(dev);
    qpci_device_enable(dev);
    *bar = qpci_iomap(dev, 0, NULL);
    g_assert_false(bar->is_io);
    *dev_out = dev;
}

static void autovsoc_smmu_run_case(QSMMUTransMode mode)
{
    QTestState *qts = qtest_init(AUTOVSOC_MACHINE_ARGS);
    QGenericPCIBus gbus;
    QPCIDevice *dev = NULL;
    QPCIBar bar;
    QSMMUTestConfig cfg = {
        .trans_mode = mode,
        .sec_sid = QSMMU_SEC_SID_NONSECURE,
        .dma_len = 4,
        .expected_result = 0,
    };

    autovsoc_pci_setup(qts, &gbus, &dev, &bar);
    qsmmu_set_space_offs_ns(0x80000000ULL);
    cfg.dma_gpa = qsmmu_space_offset(QSMMU_SPACE_NONSECURE) +
                  QSMMU_L3_PTE_VAL + (QSMMU_IOVA & 0xfff);
    qsmmu_run_translation_case(qts, dev, bar, 0x12000000ULL, &cfg);
    qtest_quit(qts);
}

static void test_smmu_pcie(void)
{
    QTestState *qts;
    QGenericPCIBus gbus;
    QPCIDevice *dev = NULL;
    QPCIBar bar;
    uint64_t eventq_base;

    autovsoc_smmu_run_case(QSMMU_TM_S1_ONLY);
    autovsoc_smmu_run_case(QSMMU_TM_S2_ONLY);
    autovsoc_smmu_run_case(QSMMU_TM_NESTED);

    /* Fault case: translation tables built for QSMMU_IOVA only */
    qts = qtest_init(AUTOVSOC_MACHINE_ARGS);
    autovsoc_pci_setup(qts, &gbus, &dev, &bar);
    qsmmu_set_space_offs_ns(0x80000000ULL);
    g_assert_cmpuint(qsmmu_build_translation(qts, QSMMU_TM_S1_ONLY,
                                             QSMMU_SPACE_NONSECURE,
                                             dev->devfn), ==, 0);
    qsmmu_program_regs(qts, 0x12000000ULL, QSMMU_SPACE_NONSECURE);
    g_assert_cmphex(qos_iommu_testdev_trigger_dma(dev, bar,
                                                  QSMMU_IOVA + 0x2000, 0, 4,
                                                  qsmmu_build_dma_attrs(
                                                      QSMMU_SPACE_NONSECURE)),
                    ==, ITD_DMA_ERR_TX_FAIL);
    eventq_base = qsmmu_space_offset(QSMMU_SPACE_NONSECURE) +
                  QSMMU_EVENTQ_BASE_ADDR;
    g_assert_cmphex(qtest_readl(qts, eventq_base) & 0xff, ==, 0x10);
    g_assert_cmphex(qtest_readl(qts, eventq_base + 4), ==, dev->devfn);
    qtest_quit(qts);
}

static void platform_pl080_copy4(QTestState *qts, uint32_t src, uint32_t dst)
{
    qtest_writel(qts, 0x21000030, 1);
    qtest_writel(qts, 0x21000100, src);
    qtest_writel(qts, 0x21000104, dst);
    qtest_writel(qts, 0x21000108, 0);
    qtest_writel(qts, 0x2100010c,
                 0x80000000u | (2u << 18) | (2u << 21) | 0x0c000000u | 4);
    qtest_writel(qts, 0x21000110, 0x8001);
}

static void platform_smmu_run_mode(QSMMUTransMode mode)
{
    QTestState *qts = qtest_init(AUTOVSOC_MACHINE_ARGS);
    const uint64_t page_iova = QSMMU_IOVA & ~0xfffULL;
    uint32_t pa_base;
    unsigned int i;

    qsmmu_set_space_offs_ns(0x80000000ULL);
    pa_base = (uint32_t)(qsmmu_space_offset(QSMMU_SPACE_NONSECURE) +
                         (QSMMU_L3_PTE_VAL & QSMMU_PTE_MASK));
    g_assert_cmpuint(qsmmu_build_translation(qts, mode,
                                             QSMMU_SPACE_NONSECURE, 0), ==, 0);
    qsmmu_program_regs(qts, 0x12000000ULL, QSMMU_SPACE_NONSECURE);
    for (i = 0; i < 4; i++) {
        qtest_writel(qts, pa_base + i * 4, 0x77880000u + i);
    }
    platform_pl080_copy4(qts, (uint32_t)page_iova,
                         (uint32_t)(page_iova + 0x100));
    for (i = 0; i < 4; i++) {
        g_assert_cmphex(qtest_readl(qts, pa_base + 0x100 + i * 4), ==,
                        0x77880000u + i);
    }
    qtest_quit(qts);
}

static void test_platform_smmu(void)
{
    char sock[160];
    QTestState *qts = qtest_init_sc("psmmu", sock, sizeof sock);
    const uint64_t page_iova = QSMMU_IOVA & ~0xfffULL;
    uint32_t pa_base;
    uint64_t eventq_base;
    uint8_t in[8 * 24], out[8 * 24];
    uint8_t rgb[4 * 2 * 3];
    uint8_t got[4];
    const char *path = "/tmp/autovsoc-platform-smmu.ppm";
    uint8_t *pix = NULL;
    int w = 0, h = 0;
    unsigned int i, x, y, sid;

    if (!qts) {
        return;
    }
    qsmmu_set_space_offs_ns(0x80000000ULL);
    pa_base = (uint32_t)(qsmmu_space_offset(QSMMU_SPACE_NONSECURE) +
                         (QSMMU_L3_PTE_VAL & QSMMU_PTE_MASK));
    eventq_base =
        qsmmu_space_offset(QSMMU_SPACE_NONSECURE) + QSMMU_EVENTQ_BASE_ADDR;
    for (sid = 0; sid < 5; sid++) {
        g_assert_cmpuint(qsmmu_build_translation(qts, QSMMU_TM_S1_ONLY,
                                                 QSMMU_SPACE_NONSECURE,
                                                 sid), ==, 0);
    }
    qsmmu_program_regs(qts, 0x12000000ULL, QSMMU_SPACE_NONSECURE);

    /* PL080 SID 0: IOVA page -> PA page translation. */
    for (i = 0; i < 4; i++) {
        qtest_writel(qts, pa_base + i * 4, 0x55660000u + i);
    }
    platform_pl080_copy4(qts, (uint32_t)page_iova,
                         (uint32_t)(page_iova + 0x100));
    for (i = 0; i < 4; i++) {
        g_assert_cmphex(qtest_readl(qts, pa_base + 0x100 + i * 4), ==,
                        0x55660000u + i);
    }

    /* CSI SID 1: pattern written via translated IOVA destination. */
    qtest_writel(qts, 0x22000000, 1);
    qtest_writel(qts, 0x22000004, 0);
    qtest_writel(qts, 0x22000008, 8);
    qtest_writel(qts, 0x2200000c, 8);
    qtest_writel(qts, 0x22000010, 0);
    qtest_writel(qts, 0x22000014, (uint32_t)(page_iova + 0x200));
    qtest_writel(qts, 0x22000018, 24);
    qtest_writel(qts, 0x22000024, 3);
    qtest_writel(qts, 0x2200001c, 1);
    g_assert_true(qtest_readl(qts, 0x22000028) & 1);
    g_assert_cmphex(qtest_readb(qts, pa_base + 0x200 + 7 * 24 + 7 * 3), ==,
                    (7 * 3 + 7 * 5) & 0xff);

    /* ISP SID 2: RGB888->ARGB8888 through translated buffers. */
    for (y = 0; y < 2; y++) {
        for (x = 0; x < 4; x++) {
            rgb[(y * 4 + x) * 3 + 0] = (uint8_t)(x * 10 + 1);
            rgb[(y * 4 + x) * 3 + 1] = (uint8_t)(y * 20 + 2);
            rgb[(y * 4 + x) * 3 + 2] = 0x33;
        }
    }
    mem_write_bytes(qts, pa_base + 0x400, rgb, sizeof(rgb));
    qtest_writel(qts, 0x22100000, (uint32_t)(page_iova + 0x400));
    qtest_writel(qts, 0x22100004, (uint32_t)(page_iova + 0x500));
    qtest_writel(qts, 0x22100008, 4);
    qtest_writel(qts, 0x2210000c, 2);
    qtest_writel(qts, 0x22100010, 12);
    qtest_writel(qts, 0x22100014, 16);
    qtest_writel(qts, 0x22100018, 0);
    qtest_writel(qts, 0x2210001c, 1);
    qtest_writel(qts, 0x22100020, 2);
    qtest_writel(qts, 0x2210002c, 3);
    qtest_writel(qts, 0x22100024, 1);
    g_assert_true(qtest_readl(qts, 0x22100028) & 1);
    mem_read_bytes(qts, pa_base + 0x500, got, 4);
    g_assert_cmphex(got[0], ==, 0x33);
    g_assert_cmphex(got[1], ==, 2);
    g_assert_cmphex(got[2], ==, 1);
    g_assert_cmphex(got[3], ==, 0xff);

    /* LDC SID 3: identity frame through translated buffers. */
    for (y = 0; y < 8; y++) {
        for (x = 0; x < 8; x++) {
            in[y * 24 + x * 3 + 0] = (uint8_t)(x * 30 + y * 3 + 5);
            in[y * 24 + x * 3 + 1] = (uint8_t)(x * 7 + y * 40 + 9);
            in[y * 24 + x * 3 + 2] = (uint8_t)(x * 11 + y * 13 + 21);
        }
    }
    mem_write_bytes(qts, pa_base + 0x600, in, sizeof(in));
    qtest_writel(qts, 0x22200000, (uint32_t)(page_iova + 0x600));
    qtest_writel(qts, 0x22200004, (uint32_t)(page_iova + 0x800));
    qtest_writel(qts, 0x22200008, 8);
    qtest_writel(qts, 0x2220000c, 8);
    qtest_writel(qts, 0x22200010, 8);
    qtest_writel(qts, 0x22200014, 8);
    qtest_writel(qts, 0x22200018, 24);
    qtest_writel(qts, 0x2220001c, 24);
    qtest_writel(qts, 0x22200020, 0);
    qtest_writel(qts, 0x22200024, 0);
    qtest_writel(qts, 0x22200028, 0);
    qtest_writel(qts, 0x2220002c, 0);
    qtest_writel(qts, 0x22200038, 3);
    qtest_writel(qts, 0x22200030, 1);
    g_assert_true(qtest_readl(qts, 0x22200034) & 1);
    mem_read_bytes(qts, pa_base + 0x800, out, sizeof(out));
    g_assert_true(memcmp(in, out, sizeof(in)) == 0);

    /* DPU SID 4: scan out primary plane from translated IOVA. */
    g_unlink(path);
    qtest_writel(qts, 0x23000004, 8);
    qtest_writel(qts, 0x23000008, 8);
    qtest_writel(qts, 0x23000040, (uint32_t)(page_iova + 0x800));
    qtest_writel(qts, 0x23000044, 24);
    qtest_writel(qts, 0x23000048, 0);
    qtest_writel(qts, 0x2300004c, 8);
    qtest_writel(qts, 0x23000050, 8);
    qtest_writel(qts, 0x23000064, 255);
    qtest_writel(qts, 0x23000068, 1);
    qtest_writel(qts, 0x23000010, 3);
    qtest_writel(qts, 0x23000000, 3);
    g_assert_true(qtest_readl(qts, 0x2300000c) & 1);
    qtest_qmp_assert_success(qts,
        "{'execute': 'screendump', 'arguments': {'filename': %s}}", path);
    g_assert_true(ppm_read(path, &w, &h, &pix));
    g_assert_cmpint(w, ==, 8);
    g_assert_cmpint(h, ==, 8);
    g_assert_cmphex(pix[0], ==, in[0]);
    g_assert_cmphex(pix[1], ==, in[1]);
    g_assert_cmphex(pix[2], ==, in[2]);
    g_free(pix);
    g_unlink(path);

    /* Fault: PL080 SID 0 to unmapped IOVA -> event queue SID 0. */
    qtest_writeq(qts, eventq_base, 0);
    qtest_writeq(qts, eventq_base + 8, 0);
    platform_pl080_copy4(qts, (uint32_t)(page_iova + 0x2000),
                         (uint32_t)(page_iova + 0x100));
    g_assert_cmphex(qtest_readl(qts, eventq_base) & 0xff, ==, 0x10);
    g_assert_cmphex(qtest_readl(qts, eventq_base + 4), ==, 0);

    qtest_quit(qts);
    g_unlink(sock);

    /* Same platform SID path with stage-2-only and nested modes. */
    platform_smmu_run_mode(QSMMU_TM_S2_ONLY);
    platform_smmu_run_mode(QSMMU_TM_NESTED);
}

static void fabric_cfg(QTestState *qts, uint32_t master, uint32_t base,
                       uint32_t size, bool apply)
{
    qtest_writel(qts, 0x20850000, master);
    if (apply) {
        qtest_writel(qts, 0x20850004, base);
        qtest_writel(qts, 0x20850008, size);
        qtest_writel(qts, 0x2085000c, 1);
    } else {
        qtest_writel(qts, 0x20850010, 1);
    }
}

static void fabric_dma_copy4(QTestState *qts, uint32_t src, uint32_t dst)
{
    unsigned int i;

    for (i = 0; i < 4; i++) {
        qtest_writel(qts, dst + i * 4, 0);
    }
    qtest_writel(qts, 0x21000030, 1);
    qtest_writel(qts, 0x21000100, src);
    qtest_writel(qts, 0x21000104, dst);
    qtest_writel(qts, 0x21000108, 0);
    qtest_writel(qts, 0x2100010c,
                 0x80000000u | (2u << 18) | (2u << 21) | 0x0c000000u | 4);
    qtest_writel(qts, 0x21000110, 0x8001);
}

static void test_dma_fabric(void)
{
    QTestState *qts = qtest_init(AUTOVSOC_MACHINE_ARGS);
    const uint32_t src = 0x80001000u;
    const uint32_t dst = 0x01002000u;
    const uint32_t csi_dst = 0x80030000u;
    unsigned int i;

    for (i = 0; i < 4; i++) {
        qtest_writel(qts, src + i * 4, 0x11110000u + i);
    }

    /* Deny PL080 (master 0) to DRAM: copy reads zeros */
    fabric_cfg(qts, 0, 0x80000000u, 0x100000u, true);
    g_assert_true(qtest_readl(qts, 0x20850014) & 1u);
    fabric_dma_copy4(qts, src, dst);
    for (i = 0; i < 4; i++) {
        g_assert_cmphex(qtest_readl(qts, dst + i * 4), ==, 0);
    }
    g_assert_true(qtest_readl(qts, 0x20850018) & 1u);
    g_assert_cmphex(qtest_readl(qts, 0x2085001c) & ~0xfu, ==, src);
    g_assert_cmphex(qtest_readl(qts, 0x20850020), ==, 0);
    g_assert_true(qtest_readl(qts, AUTOVSOC_AP_GICD_BASE +
                              GICD_ISPENDR + 4) & (1u << 20));
    qtest_writel(qts, 0x20850024, 1u);
    g_assert_false(qtest_readl(qts, 0x20850018) & 1u);
    g_assert_false(qtest_readl(qts, AUTOVSOC_AP_GICD_BASE +
                               GICD_ISPENDR + 4) & (1u << 20));
    fabric_cfg(qts, 0, 0, 0, false);
    g_assert_false(qtest_readl(qts, 0x20850014) & 1u);

    fabric_dma_copy4(qts, src, dst);
    for (i = 0; i < 4; i++) {
        g_assert_cmphex(qtest_readl(qts, dst + i * 4), ==, 0x11110000u + i);
    }

    /* Deny CSI (master 1) to its destination range */
    fabric_cfg(qts, 1, csi_dst, 0x1000u, true);
    g_assert_true(qtest_readl(qts, 0x20850014) & (1u << 1));
    for (i = 0; i < 8 * 24; i++) {
        qtest_writeb(qts, csi_dst + i, 0);
    }
    qtest_writel(qts, 0x22000000, 1);
    qtest_writel(qts, 0x22000004, 0);
    qtest_writel(qts, 0x22000008, 8);
    qtest_writel(qts, 0x2200000c, 8);
    qtest_writel(qts, 0x22000010, 0);
    qtest_writel(qts, 0x22000014, csi_dst);
    qtest_writel(qts, 0x22000018, 24);
    qtest_writel(qts, 0x22000024, 3);
    qtest_writel(qts, 0x2200001c, 1);
    g_assert_true(qtest_readl(qts, 0x22000028) & 1);
    {
        uint64_t off = csi_dst + 7 * 24 + 7 * 3;

        g_assert_cmphex(qtest_readb(qts, off + 0), ==, 0);
        g_assert_cmphex(qtest_readb(qts, off + 1), ==, 0);
        g_assert_cmphex(qtest_readb(qts, off + 2), ==, 0);
    }

    g_assert_true(qtest_readl(qts, 0x20850018) & (1u << 1));
    g_assert_cmphex(qtest_readl(qts, 0x20850020), ==, 1);
    g_assert_true(qtest_readl(qts, AUTOVSOC_AP_GICD_BASE +
                              GICD_ISPENDR + 4) & (1u << 20));
    qtest_writel(qts, 0x20850024, 1u << 1);
    g_assert_false(qtest_readl(qts, 0x20850018) & (1u << 1));
    g_assert_false(qtest_readl(qts, AUTOVSOC_AP_GICD_BASE +
                               GICD_ISPENDR + 4) & (1u << 20));

    /* Master 0 is unaffected while master 1 is denied */
    fabric_dma_copy4(qts, src, dst);
    for (i = 0; i < 4; i++) {
        g_assert_cmphex(qtest_readl(qts, dst + i * 4), ==, 0x11110000u + i);
    }

    fabric_cfg(qts, 1, 0, 0, false);
    qtest_writel(qts, 0x2200002c, 3);
    qtest_writel(qts, 0x2200001c, 1);
    {
        uint64_t off = csi_dst + 7 * 24 + 7 * 3;

        g_assert_cmphex(qtest_readb(qts, off + 0), ==, (7 * 3 + 7 * 5) & 0xff);
        g_assert_cmphex(qtest_readb(qts, off + 1), ==, (7 * 7 + 7 * 2) & 0xff);
        g_assert_cmphex(qtest_readb(qts, off + 2), ==, (7 * 11 + 7 * 13) & 0xff);
    }

    qtest_quit(qts);
}

static void wait_for_byte(QTestState *qts, uint64_t addr, uint8_t expected)
{
    unsigned int i;

    for (i = 0; i < 5000; i++) {
        if (qtest_readb(qts, addr) == expected) {
            return;
        }
        g_usleep(1000);
    }
    g_assert_cmphex(qtest_readb(qts, addr), ==, expected);
}

static void write_m85_probe(QTestState *qts, uint32_t base, uint32_t sp,
                            uint32_t magic)
{
    qtest_writel(qts, base + 0x00, sp);
    qtest_writel(qts, base + 0x04, base + 0x41);
    qtest_writel(qts, base + 0x40,
                 (uint32_t)(0x2000 | (2 << 8) | magic) |
                 ((uint32_t)0x4801 << 16));
    qtest_writel(qts, base + 0x44, 0x7002 | ((uint32_t)0xe7fe << 16));
    qtest_writel(qts, base + 0x48, base + 0x100);
}

static void test_cpu_probe(void)
{
    static const uint32_t a720ae_probe[] = {
        0xd2a02000, /* movz x0, #0x100, lsl #16 */
        0xf2802000, /* movk x0, #0x100 */
        0xd53800a2, /* mrs x2, mpidr_el1 */
        0x53001c42, /* ubfx w2, w2, #0, #8 */
        0x52801601, /* movz w1, #0xb0 */
        0x0b020021, /* add w1, w1, w2 */
        0x38226801, /* strb w1, [x0, x2] */
        0xd2a08021, /* movz x1, #0x400, lsl #16 */
        0xf2804001, /* movk x1, #0x200 */
        0xb9400023, /* ldr w3, [x1] (0x04000200) */
        0xb9000403, /* str w3, [x0, #4] */
        0x14000000, /* b . */
    };
    static const uint32_t r52_probe[] = {
        0xe10f0000, /* mrs r0, cpsr */
        0xe200001f, /* and r0, r0, #0x1f */
        0xe350001a, /* cmp r0, #0x1a */
        0x1a000004, /* bne 1f */
        0xe30001d3, /* movw r0, #0x1d3 (SVC, A/I/F masked) */
        0xe16ff000, /* msr spsr_cxsf, r0 */
        0xe28f1004, /* adr r1, 1f */
        0xe12ef301, /* msr elr_hyp, r1 */
        0xe160006e, /* eret */
        0xee102fb0, /* mrc p15, 0, r2, c0, c0, 5 (MPIDR) */
        0xe20220ff, /* and r2, r2, #0xff */
        0xe3001050, /* movw r1, #0x50 */
        0xe0811002, /* add r1, r1, r2 */
        0xe3000100, /* movw r0, #0x0100 */
        0xe3400200, /* movt r0, #0x0200 */
        0xe7c01002, /* strb r1, [r0, r2] */
        0xeafffffe, /* b . */
    };
    uint8_t sec_rom[0x4c] = { 0 };
    unsigned int i;
    QTestState *qts;

    /* SEC probe vector/code are host-preloaded into read-only SEC Boot ROM. */
    stl_le_p(sec_rom + 0x00, 0x04001000);
    stl_le_p(sec_rom + 0x04, AUTOVSOC_SEC_BOOT_ROM_BASE + 0x41);
    stl_le_p(sec_rom + 0x40,
             (uint32_t)(0x2000 | (2 << 8) | 0x86) |
             ((uint32_t)0x4801 << 16));
    stl_le_p(sec_rom + 0x44, 0x7002 | ((uint32_t)0xe7fe << 16));
    stl_le_p(sec_rom + 0x48, AUTOVSOC_DRAM_BASE + 0x100);
    qts = qtest_init_tcg_sec_rom(sec_rom, sizeof(sec_rom));

    for (i = 0; i < ARRAY_SIZE(a720ae_probe); i++) {
        qtest_writel(qts, AUTOVSOC_APP_SRAM_BASE + i * 4, a720ae_probe[i]);
    }
    for (i = 0; i < ARRAY_SIZE(r52_probe); i++) {
        qtest_writel(qts, AUTOVSOC_SAFETY_SRAM_BASE + i * 4, r52_probe[i]);
    }
    write_m85_probe(qts, AUTOVSOC_SCP_SRAM_BASE, 0x03001000, 0x85);

    /* VM starts paused (-S): load fresh vectors, then run. */
    qtest_system_reset(qts);
    qtest_qmp_assert_success(qts, "{'execute': 'cont'}");

    wait_for_byte(qts, AUTOVSOC_APP_SRAM_BASE + 0x100, 0xb0);
    wait_for_byte(qts, AUTOVSOC_APP_SRAM_BASE + 0x101, 0xb1);
    wait_for_byte(qts, AUTOVSOC_SAFETY_SRAM_BASE + 0x102, 0x52);
    wait_for_byte(qts, AUTOVSOC_SAFETY_SRAM_BASE + 0x103, 0x53);
    wait_for_byte(qts, AUTOVSOC_SCP_SRAM_BASE + 0x100, 0x85);
    wait_for_byte(qts, AUTOVSOC_DRAM_BASE + 0x100, 0x86);

    /*
     * Firewall: SEC sram[0x200] holds 0x5a5a5a5a (preloaded); the APP
     * domain view must read 0 for that address. APP probe stored the value
     * it read at app_sram[0x104].
     */
    g_assert_cmphex(qtest_readl(qts, AUTOVSOC_APP_SRAM_BASE + 0x104), ==, 0);

    qtest_quit(qts);
}

static const char *sc_cosim_bin(void)
{
    const char *bin = g_getenv("AUTOVSOC_SC_BIN");

    if (!bin || !*bin) {
        bin = "/home/duoq/autovsoc-cosim-build/autovsoc-cosim";
    }
    return g_file_test(bin, G_FILE_TEST_IS_EXECUTABLE) ? bin : NULL;
}

static bool spawn_sc_cosim(const char *bin, const char *sock)
{
    char *argv[3];
    GError *err = NULL;

    argv[0] = (char *)bin;
    argv[1] = (char *)sock;
    argv[2] = NULL;
    if (!g_spawn_async(NULL, argv, NULL, G_SPAWN_DEFAULT, NULL, NULL, NULL,
                       &err)) {
        g_printerr("spawn %s failed: %s\n", bin, err->message);
        g_error_free(err);
        return false;
    }
    return true;
}

static QTestState *qtest_init_sc(const char *tag, char *sock, size_t sock_len)
{
    const char *bin = sc_cosim_bin();
    char *args;
    QTestState *qts;

    if (!bin) {
        g_test_skip("SystemC co-sim binary not built");
        return NULL;
    }
    g_snprintf(sock, sock_len, "/tmp/autovsoc-rport-%d-%s.sock",
               (int)getpid(), tag);
    g_unlink(sock);

    args = g_strdup_printf("-machine autovsoc-v1,"
                           "rport-socket=%s -serial none", sock);
    qts = qtest_init(args);
    g_free(args);
    g_assert_true(g_file_test(sock, G_FILE_TEST_EXISTS));
    g_assert_true(spawn_sc_cosim(bin, sock));
    return qts;
}

static void test_secure_systemc_smoke(void)
{
    char sock[160];
    QTestState *qts = qtest_init_sc("smoke", sock, sizeof sock);
    uint64_t x;
    uint32_t expect;

    if (!qts) {
        return;
    }

    /* TRNG is served by the SystemC TLM module over remote-port. */
    qtest_writel(qts, 0x24200008, 1);
    g_assert_cmphex(qtest_readl(qts, 0x24200004), ==, 3);
    g_assert_cmphex(qtest_readl(qts, 0x24200008), ==, 1);
    x = 0x9e3779b97f4a7c15ULL;
    x ^= x >> 12;
    x ^= x << 25;
    x ^= x >> 27;
    expect = (uint32_t)((x * 0x2545F4914F6CDD1DULL) >> 32);
    g_assert_cmphex(qtest_readl(qts, 0x24200000), ==, expect);

    /* HSM and secdebug proxy windows reach the SystemC side too. */
    g_assert_cmphex(qtest_readl(qts, 0x24000000), ==, 0x00010000);
    g_assert_cmphex(qtest_readl(qts, 0x24000004) & 0x1f, ==, 0x1f);
    g_assert_cmphex(qtest_readl(qts, 0x24300000), ==, 0);

    qtest_quit(qts);
    g_unlink(sock);
}

static void test_secure_systemc_full(void)
{
    char sock[160];
    QTestState *qts = qtest_init_sc("full", sock, sizeof sock);
    const uintptr_t hsm = 0x24000000;
    const uintptr_t bc = 0x10008000;
    const uint64_t scratch = 0x80020000;
    const uint64_t img_addr = 0x80020100;
    static const uint8_t sha_abc[32] = {
        0xba, 0x78, 0x16, 0xbf, 0x8f, 0x01, 0xcf, 0xea,
        0x41, 0x41, 0x40, 0xde, 0x5d, 0xae, 0x22, 0x23,
        0xb0, 0x03, 0x61, 0xa3, 0x96, 0x17, 0x7a, 0x9c,
        0xb4, 0x10, 0xff, 0x61, 0xf2, 0x00, 0x15, 0xad,
    };
    static const uint8_t aes_key[16] = {
        0x2b, 0x7e, 0x15, 0x16, 0x28, 0xae, 0xd2, 0xa6,
        0xab, 0xf7, 0x15, 0x88, 0x09, 0xcf, 0x4f, 0x3c,
    };
    static const uint8_t aes_iv[16] = {
        0xf0, 0xf1, 0xf2, 0xf3, 0xf4, 0xf5, 0xf6, 0xf7,
        0xf8, 0xf9, 0xfa, 0xfb, 0xfc, 0xfd, 0xfe, 0xff,
    };
    static const uint8_t aes_pt[16] = {
        0x6b, 0xc1, 0xbe, 0xe2, 0x2e, 0x40, 0x9f, 0x96,
        0xe9, 0x3d, 0x7e, 0x11, 0x73, 0x93, 0x17, 0x2a,
    };
    static const uint8_t aes_ct[16] = {
        0x87, 0x4d, 0x61, 0x91, 0xb6, 0x20, 0xe3, 0x26,
        0x1b, 0xef, 0x68, 0x64, 0x99, 0x0d, 0xb6, 0xce,
    };
    static const char img[] = "AUTOVSOC-IMAGE-V1";
    static const uint8_t tag[32] = {
        0x6b, 0x1c, 0x95, 0x86, 0x68, 0xe3, 0x8d, 0x02,
        0xf8, 0x71, 0xa1, 0x65, 0xcb, 0xf7, 0x7d, 0x68,
        0x1f, 0x1b, 0xbc, 0xe2, 0xf0, 0xa1, 0x71, 0xdc,
        0xf1, 0xbd, 0x9e, 0xb0, 0xae, 0xb7, 0x6e, 0x54,
    };
    static const uint8_t digest[32] = {
        0x17, 0x55, 0x1f, 0x1b, 0x99, 0xba, 0x91, 0x26,
        0xf1, 0xf4, 0xd7, 0x60, 0x21, 0xa7, 0xcb, 0x11,
        0x49, 0xd0, 0x36, 0x60, 0xb2, 0x49, 0xb1, 0x9b,
        0x0f, 0x64, 0x10, 0x89, 0x26, 0x59, 0xd7, 0xa0,
    };
    static const uint8_t ecdsa_pub64[64] = {
        0x78, 0x8e, 0x38, 0xb2, 0x00, 0x67, 0x3e, 0xc0,
        0x3e, 0x28, 0x71, 0x64, 0x4f, 0x8d, 0xed, 0x84,
        0xc4, 0xdd, 0x43, 0xaa, 0x39, 0xd2, 0xdd, 0x0f,
        0x33, 0x3d, 0x73, 0x64, 0x2d, 0x93, 0xc4, 0x3c,
        0x12, 0x15, 0x6d, 0x6f, 0xbf, 0xcb, 0xce, 0x06,
        0xa9, 0xbb, 0xe7, 0xa7, 0x7c, 0xf0, 0x4b, 0x6d,
        0x90, 0x23, 0x6e, 0xc7, 0xb2, 0xb4, 0x4e, 0x8c,
        0xcb, 0xa6, 0x26, 0xbb, 0x53, 0x7c, 0x30, 0x9d,
    };
    static const uint8_t ecdsa_sig64[64] = {
        0xce, 0x7c, 0xcc, 0x3e, 0x50, 0x01, 0xf2, 0x3e,
        0xd9, 0x27, 0xfb, 0x32, 0x4a, 0x7b, 0x4c, 0x97,
        0x1d, 0x9c, 0x34, 0x00, 0x6b, 0xb4, 0xb0, 0x16,
        0xc0, 0x0c, 0x68, 0x94, 0x2f, 0xf7, 0x76, 0x7e,
        0x22, 0xdd, 0x61, 0x3c, 0xf2, 0xb1, 0xf5, 0x0e,
        0x53, 0xff, 0x7e, 0x0e, 0xca, 0x12, 0xe5, 0x36,
        0x71, 0xb7, 0xa7, 0xd5, 0xba, 0x71, 0xa0, 0xd5,
        0x45, 0x11, 0x3b, 0x87, 0x15, 0xf2, 0xdb, 0xcd,
    };
    static const uint8_t hmac_4231_1[32] = {
        0xb0, 0x34, 0x4c, 0x61, 0xd8, 0xdb, 0x38, 0x53,
        0x5c, 0xa8, 0xaf, 0xce, 0xaf, 0x0b, 0xf1, 0x2b,
        0x88, 0x1d, 0xc2, 0x00, 0xc9, 0x83, 0x3d, 0xa7,
        0x26, 0xe9, 0x37, 0x6c, 0x2e, 0x32, 0xcf, 0xf7,
    };
    static const uint8_t cmac_tag[16] = {
        0x07, 0x0a, 0x16, 0xb4, 0x6b, 0x4d, 0x41, 0x44,
        0xf7, 0x9b, 0xdd, 0x9d, 0xd0, 0x4a, 0x28, 0x7c,
    };
    uint8_t got[32];
    uint8_t key[32];
    uint8_t key20[20];
    uint8_t buf96[96];
    uint32_t cap;
    unsigned int i;

    if (!qts) {
        return;
    }

    /* HSM capability (SystemC side includes ECDSA P-256). */
    cap = qtest_readl(qts, hsm + 0x04);
    g_assert_cmphex(cap & 0x1f, ==, 0x1f);
    g_assert_true(cap & 0x20);

    /* HSM SHA-256("abc") through SystemC TLM + QEMU guest memory. */
    mem_write_bytes(qts, scratch, (const uint8_t *)"abc", 3);
    qtest_writel(qts, hsm + 0x14, (uint32_t)scratch);
    qtest_writel(qts, hsm + 0x18, (uint32_t)(scratch + 0x100));
    qtest_writel(qts, hsm + 0x1c, 3);
    qtest_writel(qts, hsm + 0x10, 1);
    g_assert_cmphex(qtest_readl(qts, hsm + 0x28), ==, 0);
    g_assert_true(qtest_readl(qts, hsm + 0x2c) & 1);
    mem_read_bytes(qts, scratch + 0x100, got, 32);
    g_assert_true(memcmp(got, sha_abc, 32) == 0);
    qtest_writel(qts, hsm + 0x34, 7);

    /* AES-128-CTR encrypt through SystemC AES engine. */
    mem_write_bytes(qts, scratch, aes_key, 16);
    qtest_writel(qts, hsm + 0x14, (uint32_t)scratch);
    qtest_writel(qts, hsm + 0x1c, 16);
    qtest_writel(qts, hsm + 0x20, 2);
    qtest_writel(qts, hsm + 0x10, 7);
    g_assert_cmphex(qtest_readl(qts, hsm + 0x28), ==, 0);
    qtest_writel(qts, hsm + 0x34, 7);
    mem_write_bytes(qts, scratch, aes_pt, 16);
    mem_write_bytes(qts, scratch + 16, aes_iv, 16);
    qtest_writel(qts, hsm + 0x14, (uint32_t)scratch);
    qtest_writel(qts, hsm + 0x18, (uint32_t)(scratch + 0x100));
    qtest_writel(qts, hsm + 0x1c, 16);
    qtest_writel(qts, hsm + 0x20, 2);
    qtest_writel(qts, hsm + 0x10, 3);
    g_assert_cmphex(qtest_readl(qts, hsm + 0x28), ==, 0);
    mem_read_bytes(qts, scratch + 0x100, got, 16);
    g_assert_true(memcmp(got, aes_ct, 16) == 0);
    qtest_writel(qts, hsm + 0x34, 7);

    /* HMAC-SHA256 RFC 4231 case 1 through SystemC. */
    memset(key20, 0x0b, sizeof(key20));
    mem_write_bytes(qts, scratch, key20, sizeof(key20));
    qtest_writel(qts, hsm + 0x14, (uint32_t)scratch);
    qtest_writel(qts, hsm + 0x1c, sizeof(key20));
    qtest_writel(qts, hsm + 0x20, 1);
    qtest_writel(qts, hsm + 0x10, 7);
    g_assert_cmphex(qtest_readl(qts, hsm + 0x28), ==, 0);
    qtest_writel(qts, hsm + 0x34, 7);
    mem_write_bytes(qts, scratch, (const uint8_t *)"Hi There", 8);
    qtest_writel(qts, hsm + 0x14, (uint32_t)scratch);
    qtest_writel(qts, hsm + 0x18, (uint32_t)(scratch + 0x100));
    qtest_writel(qts, hsm + 0x1c, 8);
    qtest_writel(qts, hsm + 0x20, 1);
    qtest_writel(qts, hsm + 0x10, 2);
    g_assert_cmphex(qtest_readl(qts, hsm + 0x28), ==, 0);
    mem_read_bytes(qts, scratch + 0x100, got, 32);
    g_assert_true(memcmp(got, hmac_4231_1, 32) == 0);
    qtest_writel(qts, hsm + 0x34, 7);

    /* AES-128-CTR decrypt and AES-CMAC through SystemC. */
    mem_write_bytes(qts, scratch + 0x200, aes_ct, 16);
    mem_write_bytes(qts, scratch + 0x210, aes_iv, 16);
    qtest_writel(qts, hsm + 0x14, (uint32_t)(scratch + 0x200));
    qtest_writel(qts, hsm + 0x18, (uint32_t)(scratch + 0x300));
    qtest_writel(qts, hsm + 0x1c, 16);
    qtest_writel(qts, hsm + 0x20, 2);
    qtest_writel(qts, hsm + 0x10, 4);
    g_assert_cmphex(qtest_readl(qts, hsm + 0x28), ==, 0);
    mem_read_bytes(qts, scratch + 0x300, got, 16);
    g_assert_true(memcmp(got, aes_pt, 16) == 0);
    qtest_writel(qts, hsm + 0x34, 7);
    mem_write_bytes(qts, scratch, aes_pt, 16);
    qtest_writel(qts, hsm + 0x14, (uint32_t)scratch);
    qtest_writel(qts, hsm + 0x18, (uint32_t)(scratch + 0x100));
    qtest_writel(qts, hsm + 0x1c, 16);
    qtest_writel(qts, hsm + 0x20, 2);
    qtest_writel(qts, hsm + 0x10, 5);
    g_assert_cmphex(qtest_readl(qts, hsm + 0x28), ==, 0);
    mem_read_bytes(qts, scratch + 0x100, got, 16);
    g_assert_true(memcmp(got, cmac_tag, 16) == 0);
    qtest_writel(qts, hsm + 0x34, 7);

    /* Bad key slot -> error result + error IRQ status. */
    mem_write_bytes(qts, scratch, (const uint8_t *)"Hi There", 8);
    qtest_writel(qts, hsm + 0x14, (uint32_t)scratch);
    qtest_writel(qts, hsm + 0x18, (uint32_t)(scratch + 0x100));
    qtest_writel(qts, hsm + 0x1c, 8);
    qtest_writel(qts, hsm + 0x20, 15);
    qtest_writel(qts, hsm + 0x10, 2);
    g_assert_cmphex(qtest_readl(qts, hsm + 0x28), ==, 2);
    g_assert_true(qtest_readl(qts, hsm + 0x2c) & 2);
    qtest_writel(qts, hsm + 0x34, 7);

    /* ECDSA P-256 verify through SystemC/OpenSSL. */
    mem_write_bytes(qts, scratch, ecdsa_pub64, 64);
    qtest_writel(qts, hsm + 0x14, (uint32_t)scratch);
    qtest_writel(qts, hsm + 0x1c, 64);
    qtest_writel(qts, hsm + 0x20, 3);
    qtest_writel(qts, hsm + 0x10, 7);
    g_assert_cmphex(qtest_readl(qts, hsm + 0x28), ==, 0);
    qtest_writel(qts, hsm + 0x34, 7);
    memcpy(buf96, sha_abc, 32);
    memcpy(buf96 + 32, ecdsa_sig64, 64);
    mem_write_bytes(qts, scratch + 0x400, buf96, 96);
    qtest_writel(qts, hsm + 0x14, (uint32_t)(scratch + 0x400));
    qtest_writel(qts, hsm + 0x18, 0);
    qtest_writel(qts, hsm + 0x1c, 96);
    qtest_writel(qts, hsm + 0x20, 3);
    qtest_writel(qts, hsm + 0x10, 6);
    g_assert_cmphex(qtest_readl(qts, hsm + 0x28), ==, 0);
    qtest_writel(qts, hsm + 0x34, 7);
    buf96[0] ^= 1;
    mem_write_bytes(qts, scratch + 0x400, buf96, 96);
    qtest_writel(qts, hsm + 0x10, 6);
    g_assert_cmphex(qtest_readl(qts, hsm + 0x28), ==, 5);
    qtest_writel(qts, hsm + 0x34, 7);

    /* Alert fan-out: SystemC HSM IRQ -> QEMU GIC wires. */
    qtest_writel(qts, hsm + 0x30, 4);
    qtest_writel(qts, hsm + 0x08, 2);
    g_assert_true(qtest_readl(qts, hsm + 0x38) & 1);
    g_assert_true(qtest_readl(qts, AUTOVSOC_AP_GICD_BASE +
                              GICD_ISPENDR + 4) & (1u << 15));
    g_assert_true(qtest_readl(qts, AUTOVSOC_SAFETY_GICD_BASE +
                              GICD_ISPENDR + 4) & (1u << 3));
    qtest_writel(qts, hsm + 0x34, 4);
    g_assert_false(qtest_readl(qts, AUTOVSOC_AP_GICD_BASE +
                               GICD_ISPENDR + 4) & (1u << 15));
    g_assert_false(qtest_readl(qts, AUTOVSOC_SAFETY_GICD_BASE +
                               GICD_ISPENDR + 4) & (1u << 3));

    /* Secure boot through SystemC bootctrl + QEMU OTP over remote-port. */
    memset(key, 0x42, sizeof(key));
    boot_load_key(qts, key, sizeof(key));
    mem_write_bytes(qts, img_addr, (const uint8_t *)img, 17);
    mem_write_bytes(qts, img_addr + 17, tag, 32);
    qtest_writel(qts, bc + 0x00, (uint32_t)img_addr);
    qtest_writel(qts, bc + 0x04, 17);
    qtest_writel(qts, bc + 0x18, 1);
    qtest_writel(qts, bc + 0x08, 1);
    g_assert_cmphex(qtest_readl(qts, bc + 0x0c), ==, 0);
    g_assert_cmphex(qtest_readl(qts, bc + 0x10), ==, 7);
    g_assert_cmphex(qtest_readl(qts, bc + 0x14), ==, 1);
    for (i = 0; i < 8; i++) {
        uint32_t exp = (uint32_t)digest[i * 4] |
                       ((uint32_t)digest[i * 4 + 1] << 8) |
                       ((uint32_t)digest[i * 4 + 2] << 16) |
                       ((uint32_t)digest[i * 4 + 3] << 24);
        g_assert_cmphex(qtest_readl(qts, bc + 0x20 + i * 4), ==, exp);
    }

    /* Same counter again -> rollback reject. */
    qtest_writel(qts, bc + 0x08, 1);
    g_assert_cmphex(qtest_readl(qts, bc + 0x0c), ==, 2);
    g_assert_cmphex(qtest_readl(qts, bc + 0x10), ==, 0);
    g_assert_true(qtest_readl(qts, bc + 0x44) & 1);

    /* Secdebug lifecycle on the SystemC module (persists across SEC reset). */
    qtest_writel(qts, 0x24300008, 1);
    qtest_writel(qts, 0x24300004, 1);
    g_assert_cmphex(qtest_readl(qts, 0x24300000), ==, 1);
    qtest_writel(qts, 0x24300004, 2);
    g_assert_cmphex(qtest_readl(qts, 0x24300000), ==, 2);
    g_assert_cmphex(qtest_readl(qts, 0x2430000c), ==, 2);
    qtest_writel(qts, 0x24300008, 1);
    g_assert_cmphex(qtest_readl(qts, 0x2430000c), ==, 2);
    qtest_writel(qts, 0x24300004, 3);
    g_assert_cmphex(qtest_readl(qts, 0x24300000), ==, 3);

    /* SEC domain reset propagates to SystemC HSM/TRNG modules. */
    qtest_writel(qts, 0x24200008, 1);
    qtest_writel(qts, 0x10000000, 1u << 3);
    g_assert_cmphex(qtest_readl(qts, 0x24200008), ==, 0);
    g_assert_cmphex(qtest_readl(qts, 0x24300000), ==, 3);
    qtest_writel(qts, hsm + 0x20, 3);
    qtest_writel(qts, hsm + 0x10, 2);
    g_assert_cmphex(qtest_readl(qts, hsm + 0x28), ==, 2);

    /* System reset also resets SystemC modules through proxy reset hooks. */
    qtest_writel(qts, 0x24200008, 1);
    qtest_system_reset(qts);
    g_assert_cmphex(qtest_readl(qts, 0x24200008), ==, 0);
    g_assert_cmphex(qtest_readl(qts, hsm + 0x28), ==, 0);

    qtest_quit(qts);
    g_unlink(sock);
}

static void test_secure_systemc_boot_negative(void)
{
    char sock[160];
    QTestState *qts;
    const uintptr_t bc = 0x10008000;
    const uint64_t img_addr = 0x80020100;
    static const char img[] = "AUTOVSOC-IMAGE-V1";
    static const uint8_t tag[32] = {
        0x6b, 0x1c, 0x95, 0x86, 0x68, 0xe3, 0x8d, 0x02,
        0xf8, 0x71, 0xa1, 0x65, 0xcb, 0xf7, 0x7d, 0x68,
        0x1f, 0x1b, 0xbc, 0xe2, 0xf0, 0xa1, 0x71, 0xdc,
        0xf1, 0xbd, 0x9e, 0xb0, 0xae, 0xb7, 0x6e, 0x54,
    };
    uint8_t key[32];

    /* Session 1: wrong key, corrupt image, bad length. */
    qts = qtest_init_sc("scboot1", sock, sizeof sock);
    if (!qts) {
        return;
    }
    memset(key, 0x43, sizeof(key));
    boot_load_key(qts, key, sizeof(key));
    mem_write_bytes(qts, img_addr, (const uint8_t *)img, 17);
    mem_write_bytes(qts, img_addr + 17, tag, 32);
    qtest_writel(qts, bc + 0x00, (uint32_t)img_addr);
    qtest_writel(qts, bc + 0x04, 17);
    qtest_writel(qts, bc + 0x18, 1);
    qtest_writel(qts, bc + 0x08, 1);
    g_assert_cmphex(qtest_readl(qts, bc + 0x0c), ==, 1);
    g_assert_cmphex(qtest_readl(qts, bc + 0x10), ==, 0);

    memset(key, 0x42, sizeof(key));
    boot_load_key(qts, key, sizeof(key));
    mem_write_bytes(qts, img_addr, (const uint8_t *)img, 17);
    mem_write_bytes(qts, img_addr + 17, tag, 32);
    qtest_writeb(qts, img_addr, 'X');
    qtest_writel(qts, bc + 0x18, 2);
    qtest_writel(qts, bc + 0x08, 1);
    g_assert_cmphex(qtest_readl(qts, bc + 0x0c), ==, 1);
    qtest_writel(qts, bc + 0x04, 0);
    qtest_writel(qts, bc + 0x08, 1);
    g_assert_cmphex(qtest_readl(qts, bc + 0x0c), ==, 5);
    qtest_quit(qts);
    g_unlink(sock);

    /* Session 2: revoked OTP word 14 bit 0 -> REVOKED. */
    qts = qtest_init_sc("scboot2", sock, sizeof sock);
    if (!qts) {
        return;
    }
    memset(key, 0x42, sizeof(key));
    boot_load_key(qts, key, sizeof(key));
    qtest_writel(qts, 0x24100004, 14);
    qtest_writel(qts, 0x24100000, 1);
    qtest_writel(qts, 0x24100008, 1);
    mem_write_bytes(qts, img_addr, (const uint8_t *)img, 17);
    mem_write_bytes(qts, img_addr + 17, tag, 32);
    qtest_writel(qts, bc + 0x00, (uint32_t)img_addr);
    qtest_writel(qts, bc + 0x04, 17);
    qtest_writel(qts, bc + 0x18, 1);
    qtest_writel(qts, bc + 0x08, 1);
    g_assert_cmphex(qtest_readl(qts, bc + 0x0c), ==, 3);
    qtest_quit(qts);
    g_unlink(sock);

    /* Session 3: RMA lifecycle -> LIFECYCLE_DENY. */
    qts = qtest_init_sc("scboot3", sock, sizeof sock);
    if (!qts) {
        return;
    }
    memset(key, 0x42, sizeof(key));
    boot_load_key(qts, key, sizeof(key));
    qtest_writel(qts, 0x24300004, 1);
    qtest_writel(qts, 0x24300004, 2);
    qtest_writel(qts, 0x24300004, 3);
    g_assert_cmphex(qtest_readl(qts, 0x24300000), ==, 3);
    mem_write_bytes(qts, img_addr, (const uint8_t *)img, 17);
    mem_write_bytes(qts, img_addr + 17, tag, 32);
    qtest_writel(qts, bc + 0x00, (uint32_t)img_addr);
    qtest_writel(qts, bc + 0x04, 17);
    qtest_writel(qts, bc + 0x18, 1);
    qtest_writel(qts, bc + 0x08, 1);
    g_assert_cmphex(qtest_readl(qts, bc + 0x0c), ==, 4);
    qtest_quit(qts);
    g_unlink(sock);
}

static void test_video_systemc(void)
{
    char sock[160];
    QTestState *qts = qtest_init_sc("video", sock, sizeof sock);
    const uintptr_t isp = 0x22100000;
    const uintptr_t ldc = 0x22200000;
    const uint64_t src = 0x80031000;
    const uint64_t dst = 0x80031100;
    uint8_t in[8 * 24];
    uint8_t out[8 * 24];
    unsigned int x, y;

    if (!qts) {
        return;
    }

    /* ISP RGB888 -> ARGB8888 pass through. */
    for (y = 0; y < 2; y++) {
        for (x = 0; x < 4; x++) {
            uint8_t px[3] = { (uint8_t)(x * 10 + 1),
                              (uint8_t)(y * 20 + 2), 0x33 };
            mem_write_bytes(qts, src + y * 12 + x * 3, px, 3);
        }
    }
    qtest_writel(qts, isp + 0x00, (uint32_t)src);
    qtest_writel(qts, isp + 0x04, (uint32_t)dst);
    qtest_writel(qts, isp + 0x08, 4);
    qtest_writel(qts, isp + 0x0c, 2);
    qtest_writel(qts, isp + 0x10, 12);
    qtest_writel(qts, isp + 0x14, 16);
    qtest_writel(qts, isp + 0x18, 0);
    qtest_writel(qts, isp + 0x1c, 1);
    qtest_writel(qts, isp + 0x20, 2);
    qtest_writel(qts, isp + 0x2c, 3);
    qtest_writel(qts, isp + 0x24, 1);
    g_assert_true(qtest_readl(qts, isp + 0x28) & 1);
    g_assert_true(qtest_readl(qts, AUTOVSOC_AP_GICD_BASE +
                              GICD_ISPENDR + 4) & (1u << 10));
    for (y = 0; y < 2; y++) {
        for (x = 0; x < 4; x++) {
            uint8_t got[4];

            mem_read_bytes(qts, dst + y * 16 + x * 4, got, 4);
            g_assert_cmphex(got[0], ==, 0x33);
            g_assert_cmphex(got[1], ==, (y * 20 + 2) & 0xff);
            g_assert_cmphex(got[2], ==, (x * 10 + 1) & 0xff);
            g_assert_cmphex(got[3], ==, 0xff);
        }
    }
    qtest_writel(qts, isp + 0x34, 3);
    qtest_writel(qts, isp + 0x1c, 2);
    qtest_writel(qts, isp + 0x24, 1);
    g_assert_true(qtest_readl(qts, isp + 0x28) & 2);

    /* ISP master (2) traverses the QEMU DMA fabric: deny drops writes. */
    qtest_writel(qts, isp + 0x1c, 1);
    fabric_cfg(qts, 2, (uint32_t)dst, 0x100u, true);
    g_assert_true(qtest_readl(qts, 0x20850014) & (1u << 2));
    for (x = 0; x < 2 * 16; x++) {
        qtest_writeb(qts, dst + x, 0);
    }
    qtest_writel(qts, isp + 0x2c, 3);
    qtest_writel(qts, isp + 0x34, 3);
    qtest_writel(qts, isp + 0x24, 1);
    g_assert_true(qtest_readl(qts, isp + 0x28) & 1);
    for (x = 0; x < 2 * 16; x++) {
        g_assert_cmphex(qtest_readb(qts, dst + x), ==, 0);
    }
    g_assert_true(qtest_readl(qts, 0x20850018) & (1u << 2));
    g_assert_cmphex(qtest_readl(qts, 0x20850020), ==, 2);
    g_assert_true(qtest_readl(qts, AUTOVSOC_AP_GICD_BASE +
                              GICD_ISPENDR + 4) & (1u << 20));
    qtest_writel(qts, 0x20850024, 1u << 2);
    g_assert_false(qtest_readl(qts, 0x20850018) & (1u << 2));
    fabric_cfg(qts, 2, 0, 0, false);
    g_assert_false(qtest_readl(qts, 0x20850014) & (1u << 2));
    qtest_writel(qts, isp + 0x34, 3);
    qtest_writel(qts, isp + 0x24, 1);
    g_assert_true(qtest_readl(qts, isp + 0x28) & 1);
    {
        uint8_t got[4];

        mem_read_bytes(qts, dst, got, 4);
        g_assert_cmphex(got[0], ==, 0x33);
        g_assert_cmphex(got[1], ==, 2);
        g_assert_cmphex(got[2], ==, 1);
        g_assert_cmphex(got[3], ==, 0xff);
    }

    /* LDC identity and radial modes through SystemC TLM. */
    for (y = 0; y < 8; y++) {
        for (x = 0; x < 8; x++) {
            in[y * 24 + x * 3 + 0] = (uint8_t)(x * 30 + y * 3 + 5);
            in[y * 24 + x * 3 + 1] = (uint8_t)(x * 7 + y * 40 + 9);
            in[y * 24 + x * 3 + 2] = (uint8_t)(x * 11 + y * 13 + 21);
        }
    }
    mem_write_bytes(qts, src, in, sizeof(in));
    qtest_writel(qts, ldc + 0x00, (uint32_t)src);
    qtest_writel(qts, ldc + 0x04, (uint32_t)dst);
    qtest_writel(qts, ldc + 0x08, 8);
    qtest_writel(qts, ldc + 0x0c, 8);
    qtest_writel(qts, ldc + 0x10, 8);
    qtest_writel(qts, ldc + 0x14, 8);
    qtest_writel(qts, ldc + 0x18, 24);
    qtest_writel(qts, ldc + 0x1c, 24);
    qtest_writel(qts, ldc + 0x20, 0);
    qtest_writel(qts, ldc + 0x24, 0);
    qtest_writel(qts, ldc + 0x28, 0);
    qtest_writel(qts, ldc + 0x2c, 0);
    qtest_writel(qts, ldc + 0x38, 3);
    qtest_writel(qts, ldc + 0x30, 1);
    g_assert_true(qtest_readl(qts, ldc + 0x34) & 1);
    g_assert_true(qtest_readl(qts, AUTOVSOC_AP_GICD_BASE +
                              GICD_ISPENDR + 4) & (1u << 11));
    mem_read_bytes(qts, dst, out, sizeof(out));
    g_assert_true(memcmp(out, in, sizeof(in)) == 0);

    /* LDC master (3) also traverses the QEMU DMA fabric. */
    fabric_cfg(qts, 3, (uint32_t)dst, 0x400u, true);
    g_assert_true(qtest_readl(qts, 0x20850014) & (1u << 3));
    for (x = 0; x < sizeof(out); x++) {
        qtest_writeb(qts, dst + x, 0);
    }
    qtest_writel(qts, ldc + 0x40, 3);
    qtest_writel(qts, ldc + 0x30, 1);
    g_assert_true(qtest_readl(qts, ldc + 0x34) & 1);
    mem_read_bytes(qts, dst, out, sizeof(out));
    for (x = 0; x < sizeof(out); x++) {
        g_assert_cmphex(out[x], ==, 0);
    }
    g_assert_true(qtest_readl(qts, 0x20850018) & (1u << 3));
    g_assert_cmphex(qtest_readl(qts, 0x20850020), ==, 3);
    g_assert_true(qtest_readl(qts, AUTOVSOC_AP_GICD_BASE +
                              GICD_ISPENDR + 4) & (1u << 20));
    qtest_writel(qts, 0x20850024, 1u << 3);
    g_assert_false(qtest_readl(qts, 0x20850018) & (1u << 3));
    fabric_cfg(qts, 3, 0, 0, false);
    g_assert_false(qtest_readl(qts, 0x20850014) & (1u << 3));
    qtest_writel(qts, ldc + 0x40, 3);
    qtest_writel(qts, ldc + 0x30, 1);
    g_assert_true(qtest_readl(qts, ldc + 0x34) & 1);
    mem_read_bytes(qts, dst, out, sizeof(out));
    g_assert_true(memcmp(out, in, sizeof(in)) == 0);

    qtest_writel(qts, ldc + 0x40, 3);
    qtest_writel(qts, ldc + 0x24, 1);
    qtest_writel(qts, ldc + 0x28, (uint32_t)(int32_t)-8192);
    qtest_writel(qts, ldc + 0x2c, 0);
    qtest_writel(qts, ldc + 0x30, 1);
    g_assert_true(qtest_readl(qts, ldc + 0x34) & 1);
    mem_read_bytes(qts, dst, out, sizeof(out));
    for (y = 0; y < 8; y++) {
        for (x = 0; x < 8; x++) {
            double nx = (x + 0.5 - 4.0) / 4.0;
            double ny = (y + 0.5 - 4.0) / 4.0;
            double r2 = nx * nx + ny * ny;
            double scale = 1.0 - 0.125 * r2;
            uint8_t exp[3];

            ldc_ref_sample(in, 8, 8, 24,
                           nx * scale * 4.0 + 3.5,
                           ny * scale * 4.0 + 3.5, exp);
            g_assert_cmpint(abs((int)out[y * 24 + x * 3 + 0] - exp[0]), <=, 2);
            g_assert_cmpint(abs((int)out[y * 24 + x * 3 + 1] - exp[1]), <=, 2);
            g_assert_cmpint(abs((int)out[y * 24 + x * 3 + 2] - exp[2]), <=, 2);
        }
    }
    qtest_writel(qts, ldc + 0x40, 3);
    qtest_writel(qts, ldc + 0x08, 0);
    qtest_writel(qts, ldc + 0x30, 1);
    g_assert_true(qtest_readl(qts, ldc + 0x34) & 2);

    /* APP domain reset propagates to SystemC ISP/LDC modules. */
    qtest_writel(qts, 0x10000000, 1u);
    g_assert_cmphex(qtest_readl(qts, isp + 0x08), ==, 0);
    g_assert_cmphex(qtest_readl(qts, ldc + 0x08), ==, 0);

    qtest_quit(qts);
    g_unlink(sock);
}

static void test_video_systemc_pipeline(void)
{
    char sock[160];
    QTestState *qts = qtest_init_sc("vpipe", sock, sizeof sock);
    const uintptr_t csi = 0x22000000, isp = 0x22100000;
    const uintptr_t ldc = 0x22200000, dpu = 0x23000000;
    const uint64_t csi_out = 0x80034000;
    const uint64_t isp_out = 0x80034100;
    const uint64_t ldc_out = 0x80034200;
    const char *path = "/tmp/autovsoc-video-pipeline-sc.ppm";
    uint8_t *pix = NULL;
    int w = 0, h = 0;
    unsigned int x, y;

    if (!qts) {
        return;
    }

    g_unlink(path);
    qtest_writel(qts, csi + 0x00, 1);
    qtest_writel(qts, csi + 0x04, 0);
    qtest_writel(qts, csi + 0x08, 8);
    qtest_writel(qts, csi + 0x0c, 8);
    qtest_writel(qts, csi + 0x10, 0);
    qtest_writel(qts, csi + 0x14, (uint32_t)csi_out);
    qtest_writel(qts, csi + 0x18, 24);
    qtest_writel(qts, csi + 0x24, 3);
    qtest_writel(qts, csi + 0x1c, 1);
    g_assert_true(qtest_readl(qts, csi + 0x28) & 1);

    qtest_writel(qts, isp + 0x00, (uint32_t)csi_out);
    qtest_writel(qts, isp + 0x04, (uint32_t)isp_out);
    qtest_writel(qts, isp + 0x08, 8);
    qtest_writel(qts, isp + 0x0c, 8);
    qtest_writel(qts, isp + 0x10, 24);
    qtest_writel(qts, isp + 0x14, 24);
    qtest_writel(qts, isp + 0x18, 0);
    qtest_writel(qts, isp + 0x1c, 0);
    qtest_writel(qts, isp + 0x20, 1);
    qtest_writel(qts, isp + 0x2c, 3);
    qtest_writel(qts, isp + 0x24, 1);
    g_assert_true(qtest_readl(qts, isp + 0x28) & 1);

    qtest_writel(qts, ldc + 0x00, (uint32_t)isp_out);
    qtest_writel(qts, ldc + 0x04, (uint32_t)ldc_out);
    qtest_writel(qts, ldc + 0x08, 8);
    qtest_writel(qts, ldc + 0x0c, 8);
    qtest_writel(qts, ldc + 0x10, 8);
    qtest_writel(qts, ldc + 0x14, 8);
    qtest_writel(qts, ldc + 0x18, 24);
    qtest_writel(qts, ldc + 0x1c, 24);
    qtest_writel(qts, ldc + 0x20, 0);
    qtest_writel(qts, ldc + 0x24, 0);
    qtest_writel(qts, ldc + 0x28, 0);
    qtest_writel(qts, ldc + 0x2c, 0);
    qtest_writel(qts, ldc + 0x38, 3);
    qtest_writel(qts, ldc + 0x30, 1);
    g_assert_true(qtest_readl(qts, ldc + 0x34) & 1);

    qtest_writel(qts, dpu + 0x04, 8);
    qtest_writel(qts, dpu + 0x08, 8);
    qtest_writel(qts, dpu + 0x40 + 0x00, (uint32_t)ldc_out);
    qtest_writel(qts, dpu + 0x40 + 0x04, 24);
    qtest_writel(qts, dpu + 0x40 + 0x08, 0);
    qtest_writel(qts, dpu + 0x40 + 0x0c, 8);
    qtest_writel(qts, dpu + 0x40 + 0x10, 8);
    qtest_writel(qts, dpu + 0x40 + 0x24, 255);
    qtest_writel(qts, dpu + 0x40 + 0x28, 1);
    qtest_writel(qts, dpu + 0x10, 3);
    qtest_writel(qts, dpu + 0x00, 3);
    g_assert_true(qtest_readl(qts, dpu + 0x0c) & 1);

    for (x = 9; x <= 12; x++) {
        g_assert_true(qtest_readl(qts, AUTOVSOC_AP_GICD_BASE +
                                  GICD_ISPENDR + 4) & (1u << x));
    }

    qtest_qmp_assert_success(qts,
        "{'execute': 'screendump', 'arguments': {'filename': %s}}", path);
    g_assert_true(ppm_read(path, &w, &h, &pix));
    g_assert_cmpint(w, ==, 8);
    g_assert_cmpint(h, ==, 8);
    for (y = 0; y < 8; y++) {
        for (x = 0; x < 8; x++) {
            size_t idx = (y * 8 + x) * 3;

            g_assert_cmphex(pix[idx + 0], ==, (x * 3 + y * 5) & 0xff);
            g_assert_cmphex(pix[idx + 1], ==, (x * 7 + y * 2) & 0xff);
            g_assert_cmphex(pix[idx + 2], ==, (x * 11 + y * 13) & 0xff);
        }
    }
    g_free(pix);
    qtest_quit(qts);
    g_unlink(path);
    g_unlink(sock);
}

static void test_all_systemc(void)
{
    char sock[160];
    QTestState *qts = qtest_init_sc("all", sock, sizeof sock);
    static const uint8_t rgb[3] = { 1, 2, 3 };
    uint8_t argb[4];

    if (!qts) {
        return;
    }

    /* Secure and video SystemC proxies share one bridge connection. */
    g_assert_cmphex(qtest_readl(qts, 0x24000000), ==, 0x00010000);
    g_assert_true(qtest_readl(qts, 0x24000004) & 0x20);
    qtest_writel(qts, 0x24200008, 1);
    g_assert_cmphex(qtest_readl(qts, 0x24200004), ==, 3);
    qtest_writel(qts, 0x24200008, 0);

    mem_write_bytes(qts, 0x80033000, rgb, sizeof(rgb));
    qtest_writel(qts, 0x22100000, 0x80033000);
    qtest_writel(qts, 0x22100004, 0x80033010);
    qtest_writel(qts, 0x22100008, 1);
    qtest_writel(qts, 0x2210000c, 1);
    qtest_writel(qts, 0x22100010, 3);
    qtest_writel(qts, 0x22100014, 4);
    qtest_writel(qts, 0x22100018, 0);
    qtest_writel(qts, 0x2210001c, 1);
    qtest_writel(qts, 0x22100020, 2);
    qtest_writel(qts, 0x2210002c, 3);
    qtest_writel(qts, 0x22100024, 1);
    g_assert_true(qtest_readl(qts, 0x22100028) & 1);
    mem_read_bytes(qts, 0x80033010, argb, sizeof(argb));
    g_assert_cmphex(argb[0], ==, 3);
    g_assert_cmphex(argb[1], ==, 2);
    g_assert_cmphex(argb[2], ==, 1);
    g_assert_cmphex(argb[3], ==, 0xff);

    qtest_quit(qts);
    g_unlink(sock);
}

static void test_power_sequence(void)
{
    QTestState *qts = qtest_init("-machine autovsoc-v1,"
                                 "power-model=strict -serial none");
    const uintptr_t sc = 0x10000000;
    const uintptr_t uart0 = 0x20000000;

    g_assert_cmphex(qtest_readl(qts, sc + 0x08), ==, 0);
    g_assert_cmphex(qtest_readl(qts, sc + 0x0c), ==, 0);
    g_assert_cmphex(qtest_readl(qts, sc + 0x10), ==, 0);
    g_assert_cmphex(qtest_readl(qts, sc + 0x14), ==, 0);
    g_assert_cmphex(qtest_readl(qts, sc + 0x18), ==, 0);

    /* Reset before power/clock ready is ignored and recorded as fault. */
    qtest_writel(qts, uart0 + 0x24, 0x1234);
    qtest_writel(qts, sc + 0x00, 1u);
    g_assert_cmphex(qtest_readl(qts, uart0 + 0x24), ==, 0x1234);
    g_assert_true(qtest_readl(qts, sc + 0x18) & 1u);
    g_assert_false(qtest_readl(qts, sc + 0x04) & 1u);
    qtest_writel(qts, sc + 0x1c, 1u);
    g_assert_cmphex(qtest_readl(qts, sc + 0x18), ==, 0);

    /* Power request without clock -> fault, not ready. */
    qtest_writel(qts, sc + 0x10, 1u);
    g_assert_cmphex(qtest_readl(qts, sc + 0x10), ==, 1);
    g_assert_cmphex(qtest_readl(qts, sc + 0x14), ==, 0);
    g_assert_true(qtest_readl(qts, sc + 0x18) & 1u);
    qtest_writel(qts, sc + 0x1c, 1u);
    g_assert_cmphex(qtest_readl(qts, sc + 0x18), ==, 0);

    /* Clock enable -> power ready; APP reset works. */
    qtest_writel(qts, sc + 0x08, 1u);
    g_assert_cmphex(qtest_readl(qts, sc + 0x0c), ==, 1);
    g_assert_cmphex(qtest_readl(qts, sc + 0x14), ==, 1);
    qtest_writel(qts, sc + 0x00, 1u);
    g_assert_cmphex(qtest_readl(qts, uart0 + 0x24), ==, 0);
    g_assert_cmphex(qtest_readl(qts, sc + 0x04), ==, 1);
    g_assert_cmphex(qtest_readl(qts, sc + 0x18), ==, 0);

    /* SAFETY not ready -> fault and reset skipped. */
    qtest_writel(qts, sc + 0x00, 2u);
    g_assert_true(qtest_readl(qts, sc + 0x18) & 2u);
    g_assert_cmphex(qtest_readl(qts, sc + 0x04), ==, 1);
    qtest_writel(qts, sc + 0x1c, 2u);
    g_assert_cmphex(qtest_readl(qts, sc + 0x18), ==, 0);

    /* Request SAFETY power before clock -> fault; enabling clock makes ready. */
    qtest_writel(qts, sc + 0x10, 3u);
    g_assert_true(qtest_readl(qts, sc + 0x18) & 2u);
    qtest_writel(qts, sc + 0x1c, 2u);
    qtest_writel(qts, sc + 0x08, 3u);
    g_assert_cmphex(qtest_readl(qts, sc + 0x14), ==, 3);
    g_assert_cmphex(qtest_readl(qts, sc + 0x18), ==, 0);

    /* VIDEO/DMA fabric domain bits follow the same formula. */
    qtest_writel(qts, sc + 0x10, 0x7f);
    g_assert_true(qtest_readl(qts, sc + 0x18) & 0x7cu);
    qtest_writel(qts, sc + 0x1c, 0x7f);
    qtest_writel(qts, sc + 0x08, 0x7f);
    g_assert_cmphex(qtest_readl(qts, sc + 0x14), ==, 0x7f);
    g_assert_cmphex(qtest_readl(qts, sc + 0x18), ==, 0);

    qtest_quit(qts);
}

static void test_qwp1_smmu_mmio(void)
{
    char sock[160];
    QTestState *qts = qtest_init_sc("qwp1", sock, sizeof sock);
    const uintptr_t smmu = 0x22300000;
    uint32_t st;
    unsigned int guard = 0;

    if (!qts) {
        return;
    }

    /* Reset state: CTRL.ENABLE=0, STRABT_BASE/BYTES=0. */
    g_assert_cmphex(qtest_readl(qts, smmu + 0x00), ==, 0);
    g_assert_cmphex(qtest_readl(qts, smmu + 0x08), ==, 0);
    g_assert_cmphex(qtest_readl(qts, smmu + 0x10), ==, 0);

    /* 32-bit LOW/HIGH pair write and coherent LOW->HIGH read snapshot. */
    qtest_writel(qts, smmu + 0x08, 0x12345000u);
    qtest_writel(qts, smmu + 0x0c, 0x12u);
    g_assert_cmphex(qtest_readl(qts, smmu + 0x08), ==, 0x12345000u);
    g_assert_cmphex(qtest_readl(qts, smmu + 0x0c), ==, 0x12u);
    /* Partial LOW write preserves HIGH. */
    qtest_writel(qts, smmu + 0x08, 0x34567000u);
    g_assert_cmphex(qtest_readl(qts, smmu + 0x08), ==, 0x34567000u);
    g_assert_cmphex(qtest_readl(qts, smmu + 0x0c), ==, 0x12u);

    /* Native 64-bit guest access is split LOW->HIGH with one requester. */
    qtest_writeq(qts, smmu + 0x08, 0x0000000012345000ULL);
    g_assert_cmphex(qtest_readq(qts, smmu + 0x08), ==, 0x12345000ULL);

    qtest_writel(qts, smmu + 0x00, 1u);        /* ENABLE */
    qtest_writel(qts, smmu + 0x10, 0x4000u);   /* 256 records */
    g_assert_cmphex(qtest_readl(qts, smmu + 0x00), ==, 1);

    /* HIGH commit without staged LOW -> INCOMPLETE_PAIR (code 8). */
    qtest_writel(qts, smmu + 0x1c, 0);
    st = qtest_readl(qts, smmu + 0x30);
    g_assert_true(st & 2u);
    g_assert_cmphex((st >> 8) & 0xfu, ==, 8u);

    /* Invalid opcode -> BAD_OPCODE (code 1), no side effect. */
    qtest_writel(qts, smmu + 0x18, 0);
    qtest_writel(qts, smmu + 0x1c, 0);
    st = qtest_readl(qts, smmu + 0x30);
    g_assert_true(st & 2u);
    g_assert_cmphex((st >> 8) & 0xfu, ==, 1u);

    /* Valid CONTEXT invalidation commits on HIGH and completes (BUSY polls). */
    qtest_writel(qts, smmu + 0x18, (0x10u << 16) | 2u);
    qtest_writel(qts, smmu + 0x1c, 0);
    do {
        st = qtest_readl(qts, smmu + 0x30);
    } while ((st & 1u) && ++guard < 8);
    g_assert_cmphex(st & 3u, ==, 0);

    /* APP domain reset propagates to the SystemC SMMU register block. */
    qtest_writel(qts, 0x10000000, 1u);
    g_assert_cmphex(qtest_readl(qts, smmu + 0x00), ==, 0);
    g_assert_cmphex(qtest_readl(qts, smmu + 0x08), ==, 0);
    g_assert_cmphex(qtest_readl(qts, smmu + 0x10), ==, 0);

    /* 8/16-bit and unaligned guest accesses return an explicit error. */
    qtest_writeb_attrs_assert_failure(qts, smmu + 0x00, 1, "secure");
    qtest_readb_attrs_assert_failure(qts, smmu + 0x00, "secure");
    /* Legacy dev 1-6 ABI remains unchanged. */
    g_assert_cmphex(qtest_readl(qts, 0x24000000), ==, 0x00010000);

    qtest_quit(qts);
    g_unlink(sock);
}

static void test_qwp1_capability_off_fallback(void)
{
    const char *bin = sc_cosim_bin();
    char sock[160];
    char *args;
    QTestState *qts;
    const uintptr_t smmu = 0x22300000;

    if (!bin) {
        g_test_skip("SystemC co-sim binary not built");
        return;
    }
    g_snprintf(sock, sizeof sock, "/tmp/autovsoc-rport-%d-qwp1off.sock",
               (int)getpid());
    g_unlink(sock);
    args = g_strdup_printf(
        "-machine autovsoc-v1,rport-socket=%s -serial none "
        "-global autovsoc-rport.requester-cap=off", sock);
    qts = qtest_init(args);
    g_free(args);
    g_assert_true(g_file_test(sock, G_FILE_TEST_EXISTS));
    g_assert_true(spawn_sc_cosim(bin, sock));

    /* requesters collapse to 0 in legacy layout but 32/64-bit MMIO works. */
    qtest_writeq(qts, smmu + 0x08, 0x12345000ULL);
    g_assert_cmphex(qtest_readq(qts, smmu + 0x08), ==, 0x12345000ULL);
    qtest_writel(qts, smmu + 0x00, 1u);
    g_assert_cmphex(qtest_readl(qts, smmu + 0x00), ==, 1);
    g_assert_cmphex(qtest_readl(qts, 0x24000000), ==, 0x00010000);

    qtest_quit(qts);
    g_unlink(sock);
}

static void test_qwp4_pretranslated_dma(void)
{
    char sock[160];
    QTestState *qts = qtest_init_sc("qwp4", sock, sizeof sock);
    const uint64_t dram = 0x80000000ULL;
    const uint64_t strtab = dram + 0x4000;
    const uint64_t src = dram + 0x20000;
    const uint64_t dst = dram + 0x21000;
    const uintptr_t smmu = 0x22300000;
    const uintptr_t isp = 0x22100000;
    const uintptr_t fabric = 0x20850000;
    uint32_t st;
    unsigned guard = 0;

    if (!qts) {
        return;
    }

    /* Deny all QEMU DMA-fabric masters; a SystemC-fabric master using the
     * pre-translated/direct route (master_id=0 -> address_space_memory)
     * must bypass this QEMU fabric entirely and leave FAULT_STATUS=0. */
    for (uint32_t m = 0; m < 5; m++) {
        qtest_writel(qts, fabric + 0x00, m);
        qtest_writel(qts, fabric + 0x04, 0x00000000u);
        qtest_writel(qts, fabric + 0x08, 0xffffffffu);
        qtest_writel(qts, fabric + 0x0c, 1);
    }
    g_assert_cmphex(qtest_readl(qts, fabric + 0x14), ==, 0x1f);
    g_assert_cmphex(qtest_readl(qts, fabric + 0x18), ==, 0);

    /* Bypass context for stream 0x10 (ISP) in guest RAM. */
    qtest_writeq(qts, strtab + 0x10ULL * 64ULL, 0xf3ULL);

    /* SystemC SMMU guest MMIO programming sequence. */
    qtest_writel(qts, smmu + 0x00, 1);
    qtest_writeq(qts, smmu + 0x08, strtab);
    qtest_writel(qts, smmu + 0x10, 0x4000);
    qtest_writel(qts, smmu + 0x18, 1); /* ALL invalidation, stream 0 */
    qtest_writel(qts, smmu + 0x1c, 0);
    do {
        st = qtest_readl(qts, smmu + 0x30);
    } while ((st & 1u) && ++guard < 8);
    g_assert_cmphex(st & 3u, ==, 0);

    /* Pre-translated/direct SystemC DMA to QEMU guest RAM. */
    mem_write_bytes(qts, src, (const uint8_t[]){ 10, 20, 30 }, 3);
    qtest_writel(qts, dst, 0xdeadbeefu);
    qtest_writel(qts, isp + 0x00, (uint32_t)src);
    qtest_writel(qts, isp + 0x04, (uint32_t)dst);
    qtest_writel(qts, isp + 0x08, 1);
    qtest_writel(qts, isp + 0x0c, 1);
    qtest_writel(qts, isp + 0x10, 3);
    qtest_writel(qts, isp + 0x14, 4);
    qtest_writel(qts, isp + 0x18, 0);
    qtest_writel(qts, isp + 0x1c, 1);
    qtest_writel(qts, isp + 0x20, 1);
    qtest_writel(qts, isp + 0x24, 1);
    g_assert_true(qtest_readl(qts, isp + 0x28) & 1u);
    g_assert_cmphex(qtest_readl(qts, dst), ==, 0xff0a141eu);
    g_assert_cmphex(qtest_readl(qts, fabric + 0x18), ==, 0);
    qtest_writel(qts, isp + 0x34, 3);

    /* Error path: unmapped physical target, no QEMU fabric fault/abort. */
    qtest_writel(qts, isp + 0x04, 0x70000000u);
    qtest_writel(qts, isp + 0x24, 1);
    g_assert_true(qtest_readl(qts, isp + 0x28) & 2u);
    g_assert_cmphex(qtest_readl(qts, fabric + 0x18), ==, 0);

    qtest_quit(qts);
    g_unlink(sock);
}

#ifndef _WIN32
typedef struct RportRawPeer {
    const char *sock;
    uint64_t guest_addr;
    uint64_t mmio_addr;
} RportRawPeer;

static void rp_raw_write_all(int fd, const void *buf, size_t len)
{
    const uint8_t *p = buf;
    size_t done = 0;

    while (done < len) {
        ssize_t n = write(fd, p + done, len - done);

        g_assert_cmpint(n, >, 0);
        done += n;
    }
}

static void rp_raw_read_all(int fd, void *buf, size_t len)
{
    uint8_t *p = buf;
    size_t done = 0;

    while (done < len) {
        ssize_t n = read(fd, p + done, len - done);

        g_assert_cmpint(n, >, 0);
        done += n;
    }
}

static uint8_t *rp_raw_recv_pkt(int fd, uint32_t *cmd, uint32_t *id,
                                uint32_t *flags, uint32_t *dev,
                                uint32_t *blen)
{
    uint8_t hdr[20];
    uint8_t *body = NULL;

    rp_raw_read_all(fd, hdr, sizeof hdr);
    *cmd = ldl_be_p(hdr + 0);
    *blen = ldl_be_p(hdr + 4);
    *id = ldl_be_p(hdr + 8);
    *flags = ldl_be_p(hdr + 12);
    *dev = ldl_be_p(hdr + 16);
    if (*blen) {
        body = g_malloc(*blen);
        rp_raw_read_all(fd, body, *blen);
    }
    return body;
}

static void rp_raw_send_pkt(int fd, uint32_t cmd, uint32_t id, uint32_t flags,
                            uint32_t dev, const uint8_t *body, uint32_t blen)
{
    uint8_t hdr[20];

    stl_be_p(hdr + 0, cmd);
    stl_be_p(hdr + 4, blen);
    stl_be_p(hdr + 8, id);
    stl_be_p(hdr + 12, flags);
    stl_be_p(hdr + 16, dev);
    rp_raw_write_all(fd, hdr, sizeof hdr);
    if (blen) {
        rp_raw_write_all(fd, body, blen);
    }
}

static void rp_raw_send_busaccess(int fd, uint32_t cmd, uint32_t id,
                                  uint16_t master_id, uint64_t addr,
                                  uint32_t len, uint32_t data)
{
    uint8_t body[38 + 4] = { 0 };
    uint32_t blen = 38 + (cmd == 4 ? len : 0);

    stq_be_p(body + 16, addr);
    stl_be_p(body + 24, len);
    stl_be_p(body + 28, 4);
    stl_be_p(body + 32, len);
    stw_be_p(body + 36, master_id);
    if (cmd == 4) {
        stl_be_p(body + 38, data);
    }
    rp_raw_send_pkt(fd, cmd, id, 0, 20, body, blen);
}

static void rp_raw_expect_error_resp(int fd, uint32_t cmd, uint32_t id)
{
    uint32_t rcmd, rid, rflags, rdev, rlen;
    uint8_t *body = rp_raw_recv_pkt(fd, &rcmd, &rid, &rflags, &rdev, &rlen);
    uint64_t attr;

    g_assert_cmphex(rcmd, ==, cmd);
    g_assert_cmphex(rid, ==, id);
    g_assert_true(rflags & (1u << 1));
    g_assert_cmpuint(rlen, >=, 38u);
    attr = ldq_be_p(body + 8);
    g_assert_cmphex((attr >> 8) & 0xfu, ==, 1u);
    g_free(body);
}

static gpointer rp_raw_peer_thread(gpointer opaque)
{
    RportRawPeer *peer = opaque;
    struct sockaddr_un addr = { 0 };
    uint8_t hello[32] = { 0 };
    uint8_t *body;
    uint32_t cmd, id, flags, dev, len;
    uint32_t qcmd, qid, qflags, qdev, qlen;
    int fd;

    fd = socket(AF_UNIX, SOCK_STREAM, 0);
    g_assert_cmpint(fd, >=, 0);
    addr.sun_family = AF_UNIX;
    g_strlcpy(addr.sun_path, peer->sock, sizeof addr.sun_path);
    g_assert_cmpint(connect(fd, (struct sockaddr *)&addr, sizeof addr), ==, 0);

    /* QEMU HELLO. */
    body = rp_raw_recv_pkt(fd, &cmd, &id, &flags, &dev, &len);
    g_assert_cmphex(cmd, ==, 1);
    g_free(body);

    /* Peer HELLO with no capabilities keeps the legacy layout. */
    stl_be_p(hello + 0, 1);
    stl_be_p(hello + 4, 12);
    stw_be_p(hello + 20, 4);
    stw_be_p(hello + 22, 3);
    stl_be_p(hello + 24, 32);
    rp_raw_write_all(fd, hello, sizeof hello);

    /* QEMU proxy busaccess that is waiting for our reply. */
    body = rp_raw_recv_pkt(fd, &qcmd, &qid, &qflags, &qdev, &qlen);
    g_assert_true(qcmd == 3 || qcmd == 4);
    g_free(body);

    /* Unregistered master_id write/read to guest RAM must fail cleanly. */
    rp_raw_send_busaccess(fd, 4, 0x777, 0x1234, peer->guest_addr, 4,
                          0x11223344);
    rp_raw_expect_error_resp(fd, 4, 0x777);
    rp_raw_send_busaccess(fd, 3, 0x778, 0x1234, peer->guest_addr, 4, 0);
    rp_raw_expect_error_resp(fd, 3, 0x778);

    /* Unregistered master_id MMIO write must also fail with no side effect. */
    rp_raw_send_busaccess(fd, 4, 0x779, 0x1234, peer->mmio_addr, 4,
                          0x12345678);
    rp_raw_expect_error_resp(fd, 4, 0x779);
    rp_raw_send_busaccess(fd, 3, 0x77a, 0x1234, peer->mmio_addr, 4, 0);
    rp_raw_expect_error_resp(fd, 3, 0x77a);

    /* Complete QEMU's proxy transaction with OK. */
    {
        uint8_t resp[38] = { 0 };

        rp_raw_send_pkt(fd, qcmd, qid, 1u << 1, qdev, resp, sizeof resp);
    }
    close(fd);
    return NULL;
}
#endif

static void test_rport_unknown_master_id(void)
{
#ifdef _WIN32
    g_test_skip("remote-port socket test not supported on Windows");
#else
    char sock[160];
    char *args;
    QTestState *qts;
    RportRawPeer peer;
    GThread *thread;
    const uint64_t guest = 0x80010000ULL;
    const uint64_t mmio = 0x20000024ULL; /* UART0 IBRD */
    const uintptr_t trng = 0x24200000ULL;

    g_snprintf(sock, sizeof sock, "/tmp/autovsoc-rport-%d-unknown-mid.sock",
               (int)getpid());
    g_unlink(sock);
    args = g_strdup_printf("-machine autovsoc-v1,rport-socket=%s -serial none",
                           sock);
    qts = qtest_init(args);
    g_free(args);
    g_assert_true(g_file_test(sock, G_FILE_TEST_EXISTS));

    qtest_writel(qts, guest, 0xdeadbeefu);
    g_assert_cmphex(qtest_readl(qts, guest), ==, 0xdeadbeefu);
    g_assert_cmphex(qtest_readl(qts, mmio), ==, 0u);

    peer.sock = sock;
    peer.guest_addr = guest;
    peer.mmio_addr = mmio;
    thread = g_thread_new("rport-raw-peer", rp_raw_peer_thread, &peer);
    /* Any proxy access makes QEMU accept and service remote-port traffic. */
    qtest_writel(qts, trng + 8, 1);
    g_thread_join(thread);

    g_assert_cmphex(qtest_readl(qts, guest), ==, 0xdeadbeefu);
    g_assert_cmphex(qtest_readl(qts, mmio), ==, 0u);
    qtest_quit(qts);
    g_unlink(sock);
#endif
}

int main(int argc, char **argv)
{
    g_test_init(&argc, &argv, NULL);

    qtest_add_func("autovsoc-v1/machine-init", test_machine_init);
    qtest_add_func("autovsoc-v1/memory-map", test_memory_map);
    qtest_add_func("autovsoc-v1/cpu-probe", test_cpu_probe);
    qtest_add_func("autovsoc-v1/uart-mmio", test_uart_mmio);
    qtest_add_func("autovsoc-v1/uart-console", test_uart_console);
    qtest_add_func("autovsoc-v1/gic-topology", test_gic_topology);
    qtest_add_func("autovsoc-v1/mailbox", test_mailbox);
    qtest_add_func("autovsoc-v1/reset-domains", test_reset_domains);
    qtest_add_func("autovsoc-v1/power-sequence", test_power_sequence);
    qtest_add_func("autovsoc-v1/dma", test_dma);
    qtest_add_func("autovsoc-v1/can", test_can);
    qtest_add_func("autovsoc-v1/eth", test_eth);
    qtest_add_func("autovsoc-v1/i2c-spi-gpio-timer-wdt", test_peripherals);
    qtest_add_func("autovsoc-v1/otp", test_otp);
    qtest_add_func("autovsoc-v1/trng", test_trng);
    qtest_add_func("autovsoc-v1/secdebug", test_secdebug);
    qtest_add_func("autovsoc-v1/hsm", test_hsm);
    qtest_add_func("autovsoc-v1/secure-boot", test_secure_boot);
    qtest_add_func("autovsoc-v1/secure-boot-revoked-lifecycle",
                   test_secure_boot_revoked_lifecycle);
    qtest_add_func("autovsoc-v1/alert-fanout", test_alert_fanout);
    qtest_add_func("autovsoc-v1/reset-domains-secure",
                   test_reset_domains_secure);
    qtest_add_func("autovsoc-v1/csi", test_csi);
    qtest_add_func("autovsoc-v1/isp", test_isp);
    qtest_add_func("autovsoc-v1/ldc", test_ldc);
    qtest_add_func("autovsoc-v1/dpu", test_dpu);
    qtest_add_func("autovsoc-v1/video-pipeline", test_video_pipeline);
    qtest_add_func("autovsoc-v1/system-integration", test_system_integration);
    qtest_add_func("autovsoc-v1/m85-irq", test_m85_irq);
    qtest_add_func("autovsoc-v1/smmu-pcie", test_smmu_pcie);
    qtest_add_func("autovsoc-v1/platform-smmu", test_platform_smmu);
    qtest_add_func("autovsoc-v1/dma-fabric", test_dma_fabric);
    qtest_add_func("autovsoc-v1/secure-systemc-smoke",
                   test_secure_systemc_smoke);
    qtest_add_func("autovsoc-v1/secure-systemc-full",
                   test_secure_systemc_full);
    qtest_add_func("autovsoc-v1/secure-systemc-boot-negative",
                   test_secure_systemc_boot_negative);
    qtest_add_func("autovsoc-v1/video-systemc", test_video_systemc);
    qtest_add_func("autovsoc-v1/video-systemc-pipeline",
                   test_video_systemc_pipeline);
    qtest_add_func("autovsoc-v1/all-systemc", test_all_systemc);
    qtest_add_func("autovsoc-v1/qwp1-smmu-mmio", test_qwp1_smmu_mmio);
    qtest_add_func("autovsoc-v1/qwp1-cap-off-fallback",
                   test_qwp1_capability_off_fallback);
    qtest_add_func("autovsoc-v1/qwp4-pretranslated-dma",
                   test_qwp4_pretranslated_dma);
    qtest_add_func("autovsoc-v1/rport-unknown-master-id",
                   test_rport_unknown_master_id);
    /* firewall check lives in cpu-probe (APP probe reads denied sec SRAM) */

    return g_test_run();
}
