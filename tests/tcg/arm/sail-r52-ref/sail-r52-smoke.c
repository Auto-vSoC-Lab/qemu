/* SPDX-License-Identifier: GPL-2.0-or-later */
/*
 * SAIL-R52 Reference Platform bare-metal smoke firmware.
 *
 * Verifies on real QEMU TCG execution:
 *  - all four Cortex-R52 cores start and report distinct MPIDR identities
 *  - UART0 PL011 console output
 *  - shared SRAM and system RAM access from all cores
 *  - LDREX/STREX based inter-core synchronization and shared counter
 *  - GICv3 CPU interface + architectural generic timer PPI 30 interrupt
 *
 * The firmware exits via Arm semihosting SYS_EXIT; run QEMU with
 * -semihosting-config enable=on.
 */

#include <stdint.h>

#define UART0_BASE 0x09000000u
#define UART_DR    0x00
#define UART_FR    0x18
#define UART_IBRD  0x24
#define UART_FBRD  0x28
#define UART_LCR_H 0x2c
#define UART_CR    0x30

#define SHARED_BASE 0x10040000u
#define SYSTEM_RAM_BASE 0x20000000u

#define CAN0_BASE 0x0a000000u
#define CAN1_BASE 0x0a010000u
#define ETH_BASE  0x0a020000u

#define CAN_SRR       0x00
#define CAN_MSR       0x04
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
#define CAN_SR_NORMAL (1u << 3)
#define CAN_SRR_SRST  (1u << 0)
#define CAN_SRR_CEN   (1u << 1)
#define CAN_ISR_TXOK  (1u << 1)
#define CAN_ISR_RXOK  (1u << 4)

#define LAN9118_TX_FIFO      0x20
#define LAN9118_RX_STATUS    0x40
#define LAN9118_TX_STATUS    0x48
#define LAN9118_ID_REV       0x50
#define LAN9118_IRQ_CFG      0x54
#define LAN9118_INT_STS      0x58
#define LAN9118_INT_EN       0x5c
#define LAN9118_BYTE_TEST    0x64
#define LAN9118_RX_FIFO_INF  0x7c
#define LAN9118_MAC_CSR_CMD  0xa4
#define LAN9118_MAC_CSR_DATA 0xa8
#define LAN9118_RX_FIFO      0x00
#define LAN9118_IRQ_EN       (1u << 8)
#define LAN9118_IRQ_POL      (1u << 4)
#define LAN9118_IRQ_TYPE     (1u << 0)
#define LAN9118_TX_IOC_INT   0x00200000u
#define LAN9118_RSFL_INT     (1u << 3)

#define GICD_BASE 0xf0000000u
#define GICR_BASE 0xf0100000u
#define GICR_STRIDE 0x20000u

#define GICD_CTLR        0x0000
#define GICR_WAKER       0x0014
#define GICR_SGI_BASE    0x10000
#define GICR_IGROUPR0    (GICR_SGI_BASE + 0x0080)
#define GICR_ISENABLER0  (GICR_SGI_BASE + 0x0100)
#define GICR_IPRIORITYR0 (GICR_SGI_BASE + 0x0400)

#define ARCH_TIMER_NS_EL1_IRQ 30

struct shared_state {
    volatile uint32_t lock;           /* 0x00 */
    volatile uint32_t uart_ready;     /* 0x04 */
    volatile uint32_t ready_mask;     /* 0x08 */
    volatile uint32_t counter;        /* 0x0c */
    volatile uint32_t core_magic[4];  /* 0x10 */
    volatile uint32_t timer_irq;      /* 0x20 */
    volatile uint32_t reserved;       /* 0x24 */
};

/* The shared SRAM control block is accessed with volatile semantics. */
static volatile struct shared_state *const sh =
    (volatile struct shared_state *)SHARED_BASE; /* shared SRAM control block */

static inline uint32_t read32(uintptr_t addr)
{
    /* MMIO and shared SRAM reads must not be optimized away. */
    return *(volatile uint32_t *)addr;
}

static inline void write32(uintptr_t addr, uint32_t val)
{
    /* MMIO and shared SRAM writes must not be optimized away. */
    *(volatile uint32_t *)addr = val;
}

static inline void write8(uintptr_t addr, uint8_t val)
{
    /* Byte-wide MMIO writes must not be optimized away. */
    *(volatile uint8_t *)addr = val;
}

static inline void dmb(void)
{
    asm volatile("dmb" : : : "memory");
}

static void spin_lock(volatile uint32_t *lock) /* shared lock word */
{
    uint32_t val, status;

    do {
        do {
            asm volatile("ldrex %0, [%1]"
                         : "=&r"(val) : "r"(lock) : "memory");
        } while (val != 0);
        asm volatile("strex %0, %1, [%2]"
                     : "=&r"(status) : "r"(1), "r"(lock) : "memory");
    } while (status != 0);
    dmb();
}

static void spin_unlock(volatile uint32_t *lock) /* shared lock word */
{
    dmb();
    *lock = 0;
}

static void uart_init(void)
{
    write32(UART0_BASE + UART_CR, 0);
    write32(UART0_BASE + UART_IBRD, 1);
    write32(UART0_BASE + UART_FBRD, 0);
    write32(UART0_BASE + UART_LCR_H, 0x70);
    write32(UART0_BASE + UART_CR, 0x301); /* UARTEN | TXE | RXE */
}

static void uart_putc(char c)
{
    while (read32(UART0_BASE + UART_FR) & (1u << 5)) {
        /* TXFF */
    }
    write32(UART0_BASE + UART_DR, (uint8_t)c);
}

static void uart_puts(const char *s)
{
    while (*s) {
        uart_putc(*s++);
    }
}

static void uart_putdec(uint32_t v)
{
    char buf[11];
    int i = 0;

    if (v == 0) {
        uart_putc('0');
        return;
    }
    while (v) {
        buf[i++] = '0' + (v % 10);
        v /= 10;
    }
    while (i--) {
        uart_putc(buf[i]);
    }
}

static void semihost_exit(int code)
{
    register uint32_t r0 asm("r0") = 0x18; /* SYS_EXIT */
    register uint32_t r1 asm("r1") = code ? 1 : 0x20026;

    asm volatile("svc 0x123456" : : "r"(r0), "r"(r1) : "memory");
    __builtin_unreachable();
}

static void fail(const char *msg)
{
    spin_lock(&sh->lock);
    uart_puts("FAIL: ");
    uart_puts(msg);
    uart_puts("\n");
    spin_unlock(&sh->lock);
    semihost_exit(1);
}

static inline uint32_t read_cntfrq(void)
{
    uint32_t val;

    asm volatile("mrc p15, 0, %0, c14, c0, 0" : "=r"(val));
    return val;
}

static inline uint64_t read_cntpct(void)
{
    uint32_t lo, hi;

    asm volatile("mrrc p15, 0, %0, %1, c14" : "=r"(lo), "=r"(hi));
    return ((uint64_t)hi << 32) | lo;
}

static inline void write_cntp_tval(uint32_t val)
{
    asm volatile("mcr p15, 0, %0, c14, c2, 0" : : "r"(val));
}

static inline void write_cntp_ctl(uint32_t val)
{
    asm volatile("mcr p15, 0, %0, c14, c2, 1" : : "r"(val));
}

static void gic_cpu0_init(void)
{
    uintptr_t gicr = GICR_BASE;
    uint32_t typer_lo, typer_hi;

    /* Confirm the redistributor frame is present. */
    typer_lo = read32(gicr + 0x0008);
    typer_hi = read32(gicr + 0x000c);
    if (typer_lo == 0 && typer_hi == 0) {
        fail("GICR_TYPER is zero");
    }

    write32(GICD_BASE + GICD_CTLR, 0x3); /* Group0 + Group1NS */
    write32(gicr + GICR_WAKER, 0);
    while (read32(gicr + GICR_WAKER) & (1u << 2)) {
        /* ChildrenAsleep */
    }

    write32(gicr + GICR_IGROUPR0, 0xffffffffu);
    write8(gicr + GICR_IPRIORITYR0 + ARCH_TIMER_NS_EL1_IRQ, 0x80);
    write32(gicr + GICR_ISENABLER0, 1u << ARCH_TIMER_NS_EL1_IRQ);

    /* ICC_SRE_EL1, ICC_PMR_EL1, ICC_BPR1_EL1, ICC_IGRPEN1_EL1 */
    asm volatile("mcr p15, 0, %0, c12, c12, 5" : : "r"(0x7u));
    asm volatile("mcr p15, 0, %0, c4, c6, 0" : : "r"(0xffu));
    asm volatile("mcr p15, 0, %0, c12, c12, 3" : : "r"(0u));
    asm volatile("mcr p15, 0, %0, c12, c12, 7" : : "r"(1u));
}

static int timer_test(void)
{
    uint32_t frq = read_cntfrq();
    uint64_t start, now;
    uint32_t tval;

    if (frq == 0) {
        return 0;
    }

    /* Architectural counter must advance. */
    start = read_cntpct();
    do {
        now = read_cntpct();
    } while (now == start);
    if (now <= start) {
        return 0;
    }

    gic_cpu0_init();
    asm volatile("cpsie i" : : : "memory");

    sh->timer_irq = 0;
    tval = frq >> 6;
    if (tval == 0) {
        tval = 1000;
    }
    write_cntp_tval(tval);
    write_cntp_ctl(1); /* ENABLE, unmask */

    start = read_cntpct();
    while (!sh->timer_irq) {
        now = read_cntpct();
        if (now - start > frq) { /* one second timeout */
            write_cntp_ctl(0);
            return 0;
        }
    }

    asm volatile("cpsid i" : : : "memory");
    return 1;
}

static int can_configure(uintptr_t base)
{
    uint32_t sr;

    write32(base + CAN_SRR, 0);
    write32(base + CAN_MSR, 0);
    write32(base + CAN_AFMR0, 0);
    write32(base + CAN_AFIR0, 0);
    write32(base + CAN_AFCR, 1);
    write32(base + CAN_IER, CAN_ISR_TXOK | CAN_ISR_RXOK);
    sr = read32(base + CAN_SR);
    if ((sr & 0xf) != CAN_SR_CONFIG) {
        return 0;
    }
    write32(base + CAN_SRR, CAN_SRR_CEN);
    sr = read32(base + CAN_SR);
    return (sr & 0xf) == CAN_SR_NORMAL;
}

static int can_send(uintptr_t base, uint32_t id_reg, uint32_t dlc_reg,
                    const uint32_t *data, uint32_t words)
{
    uint32_t i;

    write32(base + CAN_TB_ID, id_reg);
    write32(base + CAN_TB_DLC, dlc_reg);
    for (i = 0; i < words; i++) {
        write32(base + CAN_TB_DW0 + 4 * i, data[i]);
    }
    write32(base + CAN_TRR, 1);
    return (read32(base + CAN_ISR) & CAN_ISR_TXOK) != 0;
}

static int can_test(void)
{
    const uint32_t id_reg = 0x123u << 21;
    const uint32_t dlc_reg = 8u << 28;
    const uint32_t tx_data[2] = { 0x11223344u, 0x55667788u };
    const uint32_t ext_id = 0x01abcde5u;
    const uint32_t ext_id_reg = ((ext_id >> 18) << 21) |
                                ((ext_id & 0x3ffffu) << 1) |
                                (1u << 20) | (1u << 19);
    const uint32_t fd_dlc_reg = 0xfc000000u;
    uint32_t fd_tx[16];
    uint32_t rxfs, ri, fl, rx_id, rx_dlc, word;
    uintptr_t slot;
    uint32_t i;

    if (!can_configure(CAN0_BASE) || !can_configure(CAN1_BASE)) {
        return 0;
    }

    if (!can_send(CAN0_BASE, id_reg, dlc_reg, tx_data, 2)) {
        return 0;
    }
    if (!(read32(CAN1_BASE + CAN_ISR) & CAN_ISR_RXOK)) {
        return 0;
    }
    if ((read32(GICD_BASE + 0x204) & ((1u << 1) | (1u << 2))) !=
        ((1u << 1) | (1u << 2))) {
        return 0;
    }

    rxfs = read32(CAN1_BASE + CAN_RXFS);
    ri = rxfs & 0x3f;
    fl = (rxfs >> 8) & 0x7f;
    if (fl == 0) {
        return 0;
    }
    slot = CAN1_BASE + CAN_RB_ID0 + ri * CAN_RB_STRIDE;
    if (read32(slot) != id_reg ||
        (read32(slot + 4) & 0xf8000000u) != (dlc_reg & 0xf8000000u) ||
        read32(slot + 8) != tx_data[0] ||
        read32(slot + 12) != tx_data[1]) {
        return 0;
    }
    write32(CAN1_BASE + CAN_RXFS, (fl << 8) | (1u << 7) | ri);
    write32(CAN1_BASE + CAN_ICR, CAN_ISR_RXOK);
    write32(CAN0_BASE + CAN_ICR, CAN_ISR_TXOK);
    if (read32(GICD_BASE + 0x204) & ((1u << 1) | (1u << 2))) {
        return 0;
    }

    for (i = 0; i < 16; i++) {
        fd_tx[i] = 0xa5000000u | i;
    }
    if (!can_send(CAN1_BASE, ext_id_reg, fd_dlc_reg, fd_tx, 16)) {
        return 0;
    }
    if (!(read32(CAN0_BASE + CAN_ISR) & CAN_ISR_RXOK)) {
        return 0;
    }
    rxfs = read32(CAN0_BASE + CAN_RXFS);
    ri = rxfs & 0x3f;
    fl = (rxfs >> 8) & 0x7f;
    if (fl == 0) {
        return 0;
    }
    slot = CAN0_BASE + CAN_RB_ID0 + ri * CAN_RB_STRIDE;
    rx_id = read32(slot);
    rx_dlc = read32(slot + 4);
    if (rx_id != ext_id_reg || (rx_dlc & 0xfc000000u) != fd_dlc_reg) {
        return 0;
    }
    for (i = 0; i < 16; i++) {
        word = read32(slot + 8 + 4 * i);
        if (word != fd_tx[i]) {
            return 0;
        }
    }
    write32(CAN0_BASE + CAN_RXFS, (fl << 8) | (1u << 7) | ri);
    write32(CAN0_BASE + CAN_ICR, CAN_ISR_RXOK);
    write32(CAN1_BASE + CAN_ICR, CAN_ISR_TXOK);
    return 1;
}

static void eth_mac_write(uintptr_t base, uint32_t reg, uint32_t val)
{
    write32(base + LAN9118_MAC_CSR_DATA, val);
    write32(base + LAN9118_MAC_CSR_CMD, 0x80000000u | reg);
}

static int eth_test(void)
{
    uint8_t tx[60], rx[60];
    uint32_t i, j, word, status, inf, len, words;
    uint32_t cmd_a = 0x80003000u | sizeof(tx);

    for (i = 0; i < sizeof(tx); i++) {
        tx[i] = (uint8_t)(i ^ 0x5a);
    }
    if (read32(ETH_BASE + LAN9118_ID_REV) != 0x01180001u ||
        read32(ETH_BASE + LAN9118_BYTE_TEST) != 0x87654321u) {
        return 0;
    }

    /* Internal PHY loopback; MAC accepts all frames, TX and RX enabled. */
    eth_mac_write(ETH_BASE, 7, 0x4000);
    eth_mac_write(ETH_BASE, 6, 0x2);
    eth_mac_write(ETH_BASE, 1, 0x0004000cu);

    write32(ETH_BASE + LAN9118_IRQ_CFG,
            LAN9118_IRQ_EN | LAN9118_IRQ_POL | LAN9118_IRQ_TYPE);
    write32(ETH_BASE + LAN9118_INT_EN, LAN9118_RSFL_INT);

    write32(ETH_BASE + LAN9118_TX_FIFO, cmd_a);
    write32(ETH_BASE + LAN9118_TX_FIFO, 0x12340000u);
    for (i = 0; i < 15; i++) {
        word = (uint32_t)tx[4 * i] |
               ((uint32_t)tx[4 * i + 1] << 8) |
               ((uint32_t)tx[4 * i + 2] << 16) |
               ((uint32_t)tx[4 * i + 3] << 24);
        write32(ETH_BASE + LAN9118_TX_FIFO, word);
    }

    if (!(read32(ETH_BASE + LAN9118_INT_STS) & LAN9118_TX_IOC_INT) ||
        read32(ETH_BASE + LAN9118_TX_STATUS) != 0x12340000u) {
        return 0;
    }

    inf = read32(ETH_BASE + LAN9118_RX_FIFO_INF);
    if (((inf >> 16) & 0xffff) == 0) {
        return 0;
    }
    status = read32(ETH_BASE + LAN9118_RX_STATUS);
    len = ((status >> 16) & 0xffff) - 4;
    if (len != sizeof(tx)) {
        return 0;
    }
    words = (len + 3) / 4 + 1;
    for (i = 0; i < words; i++) {
        word = read32(ETH_BASE + LAN9118_RX_FIFO);
        for (j = 0; j < 4 && i * 4 + j < len; j++) {
            rx[i * 4 + j] = (uint8_t)(word >> (8 * j));
        }
    }
    for (i = 0; i < sizeof(tx); i++) {
        if (rx[i] != tx[i]) {
            return 0;
        }
    }

    /* Ethernet IRQ line is GIC SPI 3 (INTID 35, bit 3 of ISPENDR1). */
    if (!(read32(GICD_BASE + 0x204) & (1u << 3))) {
        return 0;
    }
    write32(ETH_BASE + LAN9118_INT_STS, LAN9118_RSFL_INT);
    if (read32(GICD_BASE + 0x204) & (1u << 3)) {
        return 0;
    }
    write32(ETH_BASE + LAN9118_INT_EN, 0);
    return 1;
}

int main(uint32_t core)
{
    uint32_t i;
    uint32_t magic = 0x5a5a0000u | core;

    if (core >= 4) {
        fail("unexpected MPIDR affinity");
    }

    if (core == 0) {
        uart_init();
        spin_lock(&sh->lock);
        uart_puts("SAIL-R52 Reference Platform\n");
        uart_puts("---------------------------\n\n");
        sh->uart_ready = 1;
        spin_unlock(&sh->lock);
    } else {
        while (!sh->uart_ready) {
            /* wait for CPU0 UART init */
        }
    }

    /* System RAM and shared SRAM access from every core. */
    write32(SYSTEM_RAM_BASE + core * 0x1000, magic);
    spin_lock(&sh->lock);
    sh->core_magic[core] = magic;
    sh->counter++;
    spin_unlock(&sh->lock);

    spin_lock(&sh->lock);
    uart_puts("CPU");
    uart_putdec(core);
    uart_puts(": Started\n");
    spin_unlock(&sh->lock);

    spin_lock(&sh->lock);
    sh->ready_mask |= 1u << core;
    spin_unlock(&sh->lock);

    while ((sh->ready_mask & 0xfu) != 0xfu) {
        /* all cores have reported */
    }

    if (core != 0) {
        while (1) {
            asm volatile("wfi");
        }
    }

    for (i = 0; i < 4; i++) {
        if (sh->core_magic[i] != (0x5a5a0000u | i)) {
            fail("shared SRAM magic mismatch");
        }
        if (read32(SYSTEM_RAM_BASE + i * 0x1000) !=
            (0x5a5a0000u | i)) {
            fail("system RAM magic mismatch");
        }
    }
    if (sh->counter != 4) {
        fail("shared counter mismatch");
    }
    if (sh->lock != 0) {
        fail("spinlock left locked");
    }

    if (!timer_test()) {
        fail("generic timer interrupt test failed");
    }
    if (!can_test()) {
        fail("CAN FD test failed");
    }
    if (!eth_test()) {
        fail("Ethernet test failed");
    }

    spin_lock(&sh->lock);
    uart_puts("\nMemory: Initialized\n");
    uart_puts("Interrupt Controller: Initialized\n");
    uart_puts("UART0: Initialized\n");
    uart_puts("CAN0/CAN1: Initialized\n");
    uart_puts("Ethernet: Initialized\n\n");
    uart_puts("SAIL-R52 initialization complete.\n");
    spin_unlock(&sh->lock);

    semihost_exit(0);
    return 0;
}
