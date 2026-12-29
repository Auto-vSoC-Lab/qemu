/* SPDX-License-Identifier: GPL-2.0-or-later */
/*
 * Cortex-A720AE MTE downgrade test without machine tag memory.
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

#define SYS_ID_PFR1 "S3_0_C0_C4_1"
#define SYS_ID_PFR2 "S3_0_C0_C4_2"

int main(void)
{
    /*
     * Without -M virt,mte=on, TCG downgrades MTE to EL0 instructions only.
     * MPAM_frac remains 1 (MPAM v1.1) in PFR1.
     */
    check("ID_AA64PFR1_EL1", READ_SYSREG(SYS_ID_PFR1), 0x10121ULL);
    check("ID_AA64PFR2_EL1", READ_SYSREG(SYS_ID_PFR2), 0);

    if (failures) {
        ml_printf("Cortex-A720AE MTE downgrade test: %d failure(s)\n",
                  failures);
        return 1;
    }
    ml_printf("Cortex-A720AE MTE downgrade test: OK\n");
    return 0;
}
