/*
 * QTest for the SAIL-R52 Safety Island Reference Platform
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include "qemu/osdep.h"
#include "qemu/bswap.h"
#include "libqtest.h"
#include "qobject/qdict.h"
#include "qobject/qlist.h"

#define SAIL_R52_MACHINE_ARGS "-machine sail-r52-ref -smp 4 -serial none"

#define SAIL_R52_BOOT_BASE        0x00000000
#define SAIL_R52_BOOT_SIZE        0x00040000
#define SAIL_R52_UART0_BASE       0x09000000
#define SAIL_R52_CAN0_BASE        0x0a000000
#define SAIL_R52_CAN1_BASE        0x0a010000
#define SAIL_R52_ETH_BASE         0x0a020000
#define SAIL_R52_SHARED_SRAM_BASE 0x10000000
#define SAIL_R52_SHARED_SRAM_SIZE 0x00100000
#define SAIL_R52_SYSTEM_RAM_BASE  0x20000000
#define SAIL_R52_SYSTEM_RAM_SIZE  0x08000000
#define SAIL_R52_GICD_BASE        0xf0000000
#define SAIL_R52_GICR_BASE        0xf0100000
#define SAIL_R52_GICR_STRIDE      0x00020000

/* Versal CAN FD register offsets */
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

/* LAN9118 register offsets and bits */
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

/* GICv3 distributor/redistributor offsets */
#define GICD_CTLR    0x0000
#define GICD_TYPER   0x0004
#define GICD_ISPENDR 0x0200
#define GICR_TYPER   0x0008
#define GICR_WAKER   0x0014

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
    QTestState *qts = qtest_init(SAIL_R52_MACHINE_ARGS);
    QDict *resp;
    QList *cpus;
    QListEntry *e;
    unsigned int seen = 0;
    unsigned int i;

    resp = qtest_qmp(qts, "{ 'execute': 'query-cpus-fast' }");
    g_assert(resp);
    g_assert(qdict_haskey(resp, "return"));
    cpus = qdict_get_qlist(resp, "return");
    g_assert(cpus);

    QLIST_FOREACH_ENTRY(cpus, e) {
        QDict *cpu = qobject_to(QDict, qlist_entry_obj(e));
        int64_t idx = qdict_get_int(cpu, "cpu-index");
        const char *type = qdict_get_str(cpu, "qom-type");

        g_assert_cmpstr(type, ==, "cortex-r52-arm-cpu");
        g_assert_cmpint(idx, >=, 0);
        g_assert_cmpint(idx, <, 4);
        g_assert_false(seen & (1u << idx));
        seen |= 1u << idx;
    }
    g_assert_cmphex(seen, ==, 0xf);
    qobject_unref(resp);

    g_assert_true(qom_has_child(qts, "/machine", "sail-island",
                                "sail-r52-island"));
    g_assert_true(qom_has_child(qts, "/machine/sail-island", "cluster",
                                "sail-r52-cluster"));
    g_assert_true(qom_has_child(qts, "/machine/sail-island", "gic",
                                "arm-gicv3"));

    for (i = 0; i < 4; i++) {
        g_autofree char *cpu_path =
            g_strdup_printf("/machine/sail-island/cluster/cpu%u", i);
        g_autofree char *child_name = g_strdup_printf("cpu%u", i);

        g_assert_true(qom_has_child(qts, "/machine/sail-island/cluster",
                                    child_name, "cortex-r52-arm-cpu"));
        g_assert_cmpint(qom_get_int(qts, cpu_path, "mp-affinity"), ==, i);
    }

    qtest_quit(qts);
}

static void test_memory_map(void)
{
    QTestState *qts = qtest_init(SAIL_R52_MACHINE_ARGS);
    const struct {
        uint64_t base;
        uint64_t size;
        uint32_t value;
    } regions[] = {
        { SAIL_R52_BOOT_BASE, SAIL_R52_BOOT_SIZE, 0x12345678 },
        { SAIL_R52_SHARED_SRAM_BASE, SAIL_R52_SHARED_SRAM_SIZE, 0xcafebabe },
        { SAIL_R52_SYSTEM_RAM_BASE, SAIL_R52_SYSTEM_RAM_SIZE, 0xdeadbeef },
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

    qtest_quit(qts);
}

static void test_uart_mmio(void)
{
    QTestState *qts = qtest_init(SAIL_R52_MACHINE_ARGS);
    uintptr_t base = SAIL_R52_UART0_BASE;

    /* Reset values */
    g_assert_cmphex(qtest_readl(qts, base + PL011_FR), ==, 0x90);
    g_assert_cmphex(qtest_readl(qts, base + PL011_CR), ==, 0x300);

    /* PL011 ID registers: 0x11, 0x10, 0x14, 0x00, 0x0d, 0xf0, 0x05, 0xb1 */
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
    int sock_fd = -1;
    QTestState *qts = qtest_init_with_serial(
        "-machine sail-r52-ref -smp 4", &sock_fd);
    const char msg[] = "SAIL\n";
    char buf[sizeof(msg) - 1];
    size_t got = 0;

    qtest_writel(qts, SAIL_R52_UART0_BASE + PL011_CR, 0x301);
    for (size_t i = 0; i < sizeof(msg) - 1; i++) {
        qtest_writel(qts, SAIL_R52_UART0_BASE + PL011_DR,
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
}

static void test_interrupt_routing(void)
{
    QTestState *qts = qtest_init(SAIL_R52_MACHINE_ARGS);
    uint32_t typer;
    unsigned int i;

    typer = qtest_readl(qts, SAIL_R52_GICD_BASE + GICD_TYPER);
    /* 64 SPIs + 32 SGI/PPIs = 96 INTIDs -> ITLinesNumber = 2. */
    g_assert_cmphex(typer & 0x1f, ==, 2);

    for (i = 0; i < 4; i++) {
        uintptr_t base = SAIL_R52_GICR_BASE + i * SAIL_R52_GICR_STRIDE;
        uint32_t lo = qtest_readl(qts, base + GICR_TYPER);
        uint32_t hi = qtest_readl(qts, base + GICR_TYPER + 4);

        g_assert_cmphex(hi, ==, i);
        g_assert_cmphex((lo >> 8) & 0xff, ==, i);
        g_assert_true(lo & (1u << 24));
        if (i == 3) {
            g_assert_true(lo & (1u << 4)); /* Last redistributor */
        } else {
            g_assert_false(lo & (1u << 4));
        }
    }

    /* UART0 IRQ output is wired to GIC SPI 0 (INTID 32). */
    qtest_writel(qts, SAIL_R52_UART0_BASE + PL011_IMSC, 1u << 5);
    qtest_writel(qts, SAIL_R52_UART0_BASE + PL011_CR, 0x301);
    qtest_writel(qts, SAIL_R52_UART0_BASE + PL011_DR, 'X');
    g_assert_true(qtest_readl(qts, SAIL_R52_GICD_BASE + GICD_ISPENDR + 4) &
                  (1u << 0));

    qtest_writel(qts, SAIL_R52_UART0_BASE + PL011_ICR, 1u << 5);
    g_assert_false(qtest_readl(qts, SAIL_R52_GICD_BASE + GICD_ISPENDR + 4) &
                   (1u << 0));

    qtest_quit(qts);
}

static void test_reset(void)
{
    QTestState *qts = qtest_init(SAIL_R52_MACHINE_ARGS);
    QDict *resp;

    qtest_writel(qts, SAIL_R52_SHARED_SRAM_BASE, 0x11223344);
    qtest_writel(qts, SAIL_R52_UART0_BASE + PL011_IBRD, 0x1234);
    qtest_writel(qts, SAIL_R52_GICR_BASE + 0, 0);
    g_assert_cmphex(qtest_readl(qts, SAIL_R52_UART0_BASE + PL011_IBRD),
                    ==, 0x1234);

    qtest_system_reset(qts);

    /* Device state resets; RAM contents are preserved. */
    g_assert_cmphex(qtest_readl(qts, SAIL_R52_UART0_BASE + PL011_IBRD),
                    ==, 0);
    g_assert_cmphex(qtest_readl(qts, SAIL_R52_SHARED_SRAM_BASE),
                    ==, 0x11223344);

    resp = qtest_qmp(qts, "{ 'execute': 'query-cpus-fast' }");
    g_assert(resp);
    g_assert(qdict_haskey(resp, "return"));
    g_assert_cmpint(qlist_size(qdict_get_qlist(resp, "return")), ==, 4);
    qobject_unref(resp);

    qtest_quit(qts);
}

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

static void can_send_frame(QTestState *qts, uintptr_t base,
                           uint32_t id_reg, uint32_t dlc_reg,
                           const uint32_t *data, unsigned int words)
{
    unsigned int i;

    qtest_writel(qts, base + CAN_TB_ID, id_reg);
    qtest_writel(qts, base + CAN_TB_DLC, dlc_reg);
    for (i = 0; i < words; i++) {
        qtest_writel(qts, base + CAN_TB_DW0 + 4 * i, data[i]);
    }
    qtest_writel(qts, base + CAN_TRR, 1);
    g_assert_true(qtest_readl(qts, base + CAN_ISR) & CAN_ISR_TXOK);
}

static void can_read_frame(QTestState *qts, uintptr_t base,
                           uint32_t *id_reg, uint32_t *dlc_reg,
                           uint32_t *data, unsigned int words)
{
    uint32_t isr = qtest_readl(qts, base + CAN_ISR);
    uint32_t rxfs = qtest_readl(qts, base + CAN_RXFS);
    uint32_t ri = rxfs & 0x3f;
    uint32_t fl = (rxfs >> 8) & 0x7f;
    uintptr_t slot;
    unsigned int i;

    g_assert_true(isr & CAN_ISR_RXOK);
    g_assert_cmpuint(fl, >, 0);
    slot = base + CAN_RB_ID0 + ri * CAN_RB_STRIDE;
    *id_reg = qtest_readl(qts, slot);
    *dlc_reg = qtest_readl(qts, slot + 4);
    for (i = 0; i < words; i++) {
        data[i] = qtest_readl(qts, slot + 8 + 4 * i);
    }

    /* Advance the RX FIFO read index and acknowledge RXOK. */
    qtest_writel(qts, base + CAN_RXFS, (fl << 8) | (1u << 7) | ri);
    qtest_writel(qts, base + CAN_ICR, CAN_ISR_RXOK);
}

static void can_exchange_classic(QTestState *qts)
{
    const uint32_t id_reg = 0x123u << 21;
    const uint32_t dlc_reg = 8u << 28;
    const uint32_t tx_data[2] = { 0x11223344, 0x55667788 };
    uint32_t rx_data[2] = { 0 };
    uint32_t rx_id, rx_dlc;

    can_configure(qts, SAIL_R52_CAN0_BASE, 0);
    can_configure(qts, SAIL_R52_CAN1_BASE, 0);

    can_send_frame(qts, SAIL_R52_CAN0_BASE, id_reg, dlc_reg, tx_data, 2);
    g_assert_true(qtest_readl(qts, SAIL_R52_GICD_BASE + GICD_ISPENDR + 4) &
                  (1u << 1));
    g_assert_true(qtest_readl(qts, SAIL_R52_GICD_BASE + GICD_ISPENDR + 4) &
                  (1u << 2));

    can_read_frame(qts, SAIL_R52_CAN1_BASE, &rx_id, &rx_dlc, rx_data, 2);
    g_assert_cmphex(rx_id, ==, id_reg);
    g_assert_cmphex(rx_dlc & 0xf8000000u, ==, dlc_reg & 0xf8000000u);
    g_assert_cmphex(rx_data[0], ==, tx_data[0]);
    g_assert_cmphex(rx_data[1], ==, tx_data[1]);

    qtest_writel(qts, SAIL_R52_CAN0_BASE + CAN_ICR, CAN_ISR_TXOK);
    g_assert_false(qtest_readl(qts, SAIL_R52_GICD_BASE + GICD_ISPENDR + 4) &
                   (1u << 1));
    g_assert_false(qtest_readl(qts, SAIL_R52_GICD_BASE + GICD_ISPENDR + 4) &
                   (1u << 2));
}

static void test_can_registers(void)
{
    QTestState *qts = qtest_init(SAIL_R52_MACHINE_ARGS);
    uintptr_t base = SAIL_R52_CAN0_BASE;

    g_assert_true(qom_has_child(qts, "/machine", "can0",
                                "xlnx.versal-canfd"));
    g_assert_true(qom_has_child(qts, "/machine", "can1",
                                "xlnx.versal-canfd"));

    qtest_writel(qts, base + CAN_SRR, 0);
    g_assert_cmphex(qtest_readl(qts, base + CAN_SR) & CAN_SR_CONFIG,
                    ==, CAN_SR_CONFIG);
    g_assert_cmphex(qtest_readl(qts, base + CAN_ECR), ==, 0);
    g_assert_cmphex(qtest_readl(qts, base + CAN_ESR), ==, 0);
    /* Clear the documented write-1-to-clear error bits. */
    qtest_writel(qts, base + CAN_ESR, 0x00000f1f);
    g_assert_cmphex(qtest_readl(qts, base + CAN_ESR), ==, 0);

    can_configure(qts, base, 0);
    /* Error-active status after leaving configuration mode. */
    g_assert_cmphex(qtest_readl(qts, base + CAN_SR) & 0x180, ==, 0x80);

    /* Configuration registers are write-protected while enabled. */
    qtest_writel(qts, base + CAN_BRP, 0x55);
    g_assert_cmphex(qtest_readl(qts, base + CAN_BRP), ==, 0);

    /* Software reset returns to configuration mode and clears status. */
    qtest_writel(qts, base + CAN_SRR, CAN_SRR_SRST);
    g_assert_cmphex(qtest_readl(qts, base + CAN_SR) & CAN_SR_CONFIG,
                    ==, CAN_SR_CONFIG);
    g_assert_cmphex(qtest_readl(qts, base + CAN_ECR), ==, 0);
    g_assert_cmphex(qtest_readl(qts, base + CAN_ESR), ==, 0);

    qtest_quit(qts);
}

static void test_can_internal_bus(void)
{
    QTestState *qts = qtest_init(SAIL_R52_MACHINE_ARGS);
    uint32_t tx_data[16];
    uint32_t rx_data[16] = { 0 };
    const uint32_t ext_id = 0x01abcde5u;
    const uint32_t id_reg = ((ext_id >> 18) << 21) |
                            ((ext_id & 0x3ffffu) << 1) |
                            (1u << 20) | (1u << 19);
    const uint32_t dlc_reg = 0xfc000000u; /* DLC 15 (64 bytes), FDF, BRS */
    uint32_t rx_id, rx_dlc;
    unsigned int i;

    can_exchange_classic(qts);

    for (i = 0; i < ARRAY_SIZE(tx_data); i++) {
        tx_data[i] = 0xa5000000u | i;
    }
    can_send_frame(qts, SAIL_R52_CAN1_BASE, id_reg, dlc_reg, tx_data,
                   ARRAY_SIZE(tx_data));
    can_read_frame(qts, SAIL_R52_CAN0_BASE, &rx_id, &rx_dlc, rx_data,
                   ARRAY_SIZE(rx_data));
    g_assert_cmphex(rx_id, ==, id_reg);
    g_assert_cmphex(rx_dlc & 0xfc000000u, ==, dlc_reg & 0xfc000000u);
    for (i = 0; i < ARRAY_SIZE(tx_data); i++) {
        g_assert_cmphex(rx_data[i], ==, tx_data[i]);
    }

    qtest_quit(qts);
}

static void test_can_external_bus(void)
{
    QTestState *qts = qtest_init(
        SAIL_R52_MACHINE_ARGS " -object can-bus,id=canbus"
        " -machine canbus0=canbus -machine canbus1=canbus");

    can_exchange_classic(qts);
    qtest_quit(qts);
}

static void eth_mac_write(QTestState *qts, uint32_t reg, uint32_t val)
{
    qtest_writel(qts, SAIL_R52_ETH_BASE + LAN9118_MAC_CSR_DATA, val);
    qtest_writel(qts, SAIL_R52_ETH_BASE + LAN9118_MAC_CSR_CMD,
                 0x80000000u | reg);
}

static uint32_t eth_mac_read(QTestState *qts, uint32_t reg)
{
    qtest_writel(qts, SAIL_R52_ETH_BASE + LAN9118_MAC_CSR_CMD,
                 0xc0000000u | reg);
    return qtest_readl(qts, SAIL_R52_ETH_BASE + LAN9118_MAC_CSR_DATA);
}

static void eth_tx_packet(QTestState *qts, const uint8_t *buf, size_t len)
{
    const uint32_t cmd_a = 0x80003000u | (uint32_t)len;
    const uint32_t tag = 0x12340000u;
    size_t words = (len + 3) / 4;
    size_t i, j;

    g_assert_cmpuint(len, <, 2048);
    qtest_writel(qts, SAIL_R52_ETH_BASE + LAN9118_TX_FIFO, cmd_a);
    qtest_writel(qts, SAIL_R52_ETH_BASE + LAN9118_TX_FIFO + 4, tag);
    for (i = 0; i < words; i++) {
        uint32_t word = 0;

        for (j = 0; j < 4 && i * 4 + j < len; j++) {
            word |= (uint32_t)buf[i * 4 + j] << (8 * j);
        }
        qtest_writel(qts, SAIL_R52_ETH_BASE + LAN9118_TX_FIFO, word);
    }
}

static size_t eth_rx_packet(QTestState *qts, uint8_t *buf, size_t buflen)
{
    uint32_t inf;
    uint32_t status;
    size_t len, words, i, j;

    inf = qtest_readl(qts, SAIL_R52_ETH_BASE + LAN9118_RX_FIFO_INF);
    g_assert_cmpuint((inf >> 16) & 0xffff, >, 0);
    status = qtest_readl(qts, SAIL_R52_ETH_BASE + LAN9118_RX_STATUS);
    len = ((status >> 16) & 0xffff) - 4;
    g_assert_cmpuint(len, <=, buflen);

    words = (len + 3) / 4 + 1; /* data words plus CRC word */
    for (i = 0; i < words; i++) {
        uint32_t word = qtest_readl(qts, SAIL_R52_ETH_BASE + LAN9118_RX_FIFO);

        for (j = 0; j < 4 && i * 4 + j < len; j++) {
            buf[i * 4 + j] = word >> (8 * j);
        }
    }
    return len;
}

static void eth_enable_mac(QTestState *qts)
{
    eth_mac_write(qts, LAN9118_MAC_CR,
                  LAN9118_MAC_CR_PRMS | LAN9118_MAC_CR_TXEN |
                  LAN9118_MAC_CR_RXEN);
}

static void test_eth_registers(void)
{
    QTestState *qts = qtest_init(SAIL_R52_MACHINE_ARGS);
    uintptr_t base = SAIL_R52_ETH_BASE;

    g_assert_true(qom_has_child(qts, "/machine", "eth0", "lan9118"));
    g_assert_cmphex(qtest_readl(qts, base + LAN9118_ID_REV), ==, 0x01180001);
    g_assert_cmphex(qtest_readl(qts, base + LAN9118_BYTE_TEST),
                    ==, 0x87654321);
    g_assert_cmphex(qtest_readl(qts, base + LAN9118_HW_CFG), ==, 0x00050004);
    g_assert_cmphex(qtest_readl(qts, base + LAN9118_FIFO_INT),
                    ==, 0x48000000);
    g_assert_cmphex(eth_mac_read(qts, LAN9118_MAC_CR),
                    ==, LAN9118_MAC_CR_PRMS);

    eth_mac_write(qts, LAN9118_MAC_ADDRL, 0x03020100);
    eth_mac_write(qts, LAN9118_MAC_ADDRH, 0x00000504);
    g_assert_cmphex(eth_mac_read(qts, LAN9118_MAC_ADDRL), ==, 0x03020100);
    g_assert_cmphex(eth_mac_read(qts, LAN9118_MAC_ADDRH), ==, 0x0504);

    qtest_writel(qts, base + LAN9118_IRQ_CFG,
                 LAN9118_IRQ_EN | LAN9118_IRQ_POL | LAN9118_IRQ_TYPE);
    qtest_writel(qts, base + LAN9118_INT_EN, LAN9118_SW_INT);
    g_assert_true(qtest_readl(qts, base + LAN9118_INT_STS) & LAN9118_SW_INT);
    g_assert_true(qtest_readl(qts, SAIL_R52_GICD_BASE + GICD_ISPENDR + 4) &
                  (1u << 3));

    qtest_writel(qts, base + LAN9118_INT_STS, LAN9118_SW_INT);
    g_assert_false(qtest_readl(qts, base + LAN9118_INT_STS) & LAN9118_SW_INT);
    g_assert_false(qtest_readl(qts, SAIL_R52_GICD_BASE + GICD_ISPENDR + 4) &
                   (1u << 3));

    qtest_quit(qts);
}

static void test_eth_loopback(void)
{
    QTestState *qts = qtest_init(SAIL_R52_MACHINE_ARGS);
    uint8_t tx[60];
    uint8_t rx[60] = { 0 };
    size_t i;

    for (i = 0; i < sizeof(tx); i++) {
        tx[i] = (uint8_t)(i ^ 0x5a);
    }

    /* Put the internal PHY in loopback, then enable MAC TX/RX. */
    eth_mac_write(qts, LAN9118_MAC_MII_DATA, 0x4000);
    eth_mac_write(qts, LAN9118_MAC_MII_ACC, 0x2);
    eth_enable_mac(qts);

    eth_tx_packet(qts, tx, sizeof(tx));
    g_assert_true(qtest_readl(qts, SAIL_R52_ETH_BASE + LAN9118_INT_STS) &
                  LAN9118_TX_IOC_INT);
    g_assert_cmphex(qtest_readl(qts, SAIL_R52_ETH_BASE + LAN9118_TX_STATUS),
                    ==, 0x12340000);
    g_assert_cmpuint(eth_rx_packet(qts, rx, sizeof(rx)), ==, sizeof(tx));
    g_assert_true(memcmp(rx, tx, sizeof(tx)) == 0);

    qtest_quit(qts);
}

#ifndef _WIN32
static bool recv_all(int fd, void *buf, size_t len)
{
    uint8_t *p = buf;

    while (len) {
        ssize_t n = recv(fd, p, len, 0);

        if (n <= 0) {
            return false;
        }
        p += n;
        len -= n;
    }
    return true;
}

static void test_eth_host_netdev(void)
{
    int sv[2];
    QTestState *qts;
    uint8_t tx[60];
    uint8_t rx[60] = { 0 };
    uint8_t pkt[4 + sizeof(tx)];
    gint64 deadline;
    size_t i;

    for (i = 0; i < sizeof(tx); i++) {
        tx[i] = (uint8_t)(0xc0 + i);
    }

    g_assert_cmpint(socketpair(PF_UNIX, SOCK_STREAM, 0, sv), ==, 0);
    qts = qtest_initf("-machine sail-r52-ref -smp 4 -serial none "
                      "-nic socket,fd=%d,model=lan9118", sv[1]);
    close(sv[1]);

    eth_enable_mac(qts);

    /* Guest TX must reach the host socket netdev. */
    eth_tx_packet(qts, tx, sizeof(tx));
    g_assert_true(recv_all(sv[0], pkt, sizeof(pkt)));
    g_assert_cmphex(ldl_be_p(pkt), ==, sizeof(tx));
    g_assert_true(memcmp(pkt + 4, tx, sizeof(tx)) == 0);

    /* Frame sent from the host side must reach the MAC RX FIFO. */
    stl_be_p(pkt, sizeof(tx));
    memcpy(pkt + 4, tx, sizeof(tx));
    g_assert_cmpint(send(sv[0], pkt, sizeof(pkt), 0), ==, sizeof(pkt));

    deadline = g_get_monotonic_time() + 2 * G_TIME_SPAN_SECOND;
    while (((qtest_readl(qts, SAIL_R52_ETH_BASE + LAN9118_RX_FIFO_INF) >>
             16) & 0xffff) == 0) {
        g_assert_cmpint(g_get_monotonic_time(), <, deadline);
        g_usleep(1000);
    }
    g_assert_cmpuint(eth_rx_packet(qts, rx, sizeof(rx)), ==, sizeof(tx));
    g_assert_true(memcmp(rx, tx, sizeof(tx)) == 0);

    close(sv[0]);
    qtest_quit(qts);
}
#endif

int main(int argc, char **argv)
{
    g_test_init(&argc, &argv, NULL);

    qtest_add_func("sail-r52/machine-init", test_machine_init);
    qtest_add_func("sail-r52/memory-map", test_memory_map);
    qtest_add_func("sail-r52/uart-mmio", test_uart_mmio);
    qtest_add_func("sail-r52/uart-console", test_uart_console);
    qtest_add_func("sail-r52/interrupt-routing", test_interrupt_routing);
    qtest_add_func("sail-r52/reset", test_reset);
    qtest_add_func("sail-r52/can-registers", test_can_registers);
    qtest_add_func("sail-r52/can-internal-bus", test_can_internal_bus);
    qtest_add_func("sail-r52/can-external-bus", test_can_external_bus);
    qtest_add_func("sail-r52/eth-registers", test_eth_registers);
    qtest_add_func("sail-r52/eth-loopback", test_eth_loopback);
#ifndef _WIN32
    qtest_add_func("sail-r52/eth-host-netdev", test_eth_host_netdev);
#endif

    return g_test_run();
}
