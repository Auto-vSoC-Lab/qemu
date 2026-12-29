/* SPDX-License-Identifier: GPL-2.0-or-later */
/*
 * Cortex-A720AE PMUv3p5 basic test.
 */

#include <stdint.h>
#include <minilib.h>

static int failures;

static void check(const char *name, uint64_t got, uint64_t want)
{
    if (got != want) {
        ml_printf("FAIL: %s = %lx, expected %lx\n", name, got, want);
        failures++;
    }
}

#define READ_SYSREG(reg) ({                             \
    uint64_t _v;                                        \
    asm volatile("mrs %0, " reg : "=r"(_v));            \
    _v;                                                 \
})

#define SYS_PMCR_EL0    "S3_3_C9_C12_0"
#define SYS_PMCEID0_EL0 "S3_3_C9_C12_6"
#define SYS_PMCEID1_EL0 "S3_3_C9_C12_7"

int main(void)
{
    uint64_t pmcr = READ_SYSREG(SYS_PMCR_EL0);
    uint64_t pmceid0 = READ_SYSREG(SYS_PMCEID0_EL0);
    uint64_t pmceid1 = READ_SYSREG(SYS_PMCEID1_EL0);

    /* PMCR_EL0.N = 20 counters for the CA720AE manifest profile. */
    check("PMCR_EL0.N", (pmcr >> 11) & 0x1f, 20);
    /* SW_INCR (0x0) and CPU_CYCLES (0x11) must be implemented. */
    check("PMCEID0 SW_INCR", (pmceid0 >> 0) & 1, 1);
    check("PMCEID0 CPU_CYCLES", (pmceid0 >> 17) & 1, 1);
    /* STALL_FRONTEND (0x23), STALL_BACKEND (0x24), STALL (0x3c). */
    check("PMCEID1 STALL_FRONTEND", (pmceid1 >> 3) & 1, 1);
    check("PMCEID1 STALL_BACKEND", (pmceid1 >> 4) & 1, 1);
    check("PMCEID1 STALL", (pmceid1 >> 28) & 1, 1);

    if (failures) {
        ml_printf("Cortex-A720AE PMU test: %d failure(s)\n", failures);
        return 1;
    }
    ml_printf("Cortex-A720AE PMU test: OK\n");
    return 0;
}
