/* SPDX-License-Identifier: GPL-2.0-or-later */
/*
 * Cortex-A720AE MPAM CPU register interface test.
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

#define WRITE_SYSREG(reg, val) \
    asm volatile("msr " reg ", %0" : : "r"(val))

#define SYS_MPAM0_EL1  "S3_0_C10_C5_1"
#define SYS_MPAM1_EL1  "S3_0_C10_C5_0"
#define SYS_MPAMIDR_EL1 "S3_0_C10_C4_4"

int main(void)
{
    const uint64_t mpam1_val = 0x0000001200345678ULL;
    const uint64_t mpam0_val = 0x0000000a000b000cULL;

    check("MPAM1_EL1 reset", READ_SYSREG(SYS_MPAM1_EL1), 0);
    check("MPAM0_EL1 reset", READ_SYSREG(SYS_MPAM0_EL1), 0);
    check("MPAMIDR_EL1", READ_SYSREG(SYS_MPAMIDR_EL1),
          0x240000010006003fULL);

    WRITE_SYSREG(SYS_MPAM1_EL1, mpam1_val);
    check("MPAM1_EL1 write", READ_SYSREG(SYS_MPAM1_EL1), mpam1_val);
    WRITE_SYSREG(SYS_MPAM0_EL1, mpam0_val);
    check("MPAM0_EL1 write", READ_SYSREG(SYS_MPAM0_EL1), mpam0_val);

    if (failures) {
        ml_printf("Cortex-A720AE MPAM test: %d failure(s)\n", failures);
        return 1;
    }
    ml_printf("Cortex-A720AE MPAM test: OK\n");
    return 0;
}
