/* SPDX-License-Identifier: GPL-2.0-or-later */
/*
 * Cortex-A720AE CPU identification and basic system register test.
 *
 * Values match the Cortex-A720AE TRM Issue 03 r0p1 (102828_0001_03_en)
 * verification; keep in sync with the CPU model.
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

static uint64_t read_ccsidr(uint64_t csselr)
{
    uint64_t ccsidr;

    asm volatile("msr S3_2_C0_C0_0, %0\n\t"
                 "isb\n\t"
                 : : "r"(csselr));
    asm volatile("mrs %0, S3_1_C0_C0_0" : "=r"(ccsidr));
    return ccsidr;
}

#define READ_SYSREG(reg) ({                             \
    uint64_t _v;                                        \
    asm volatile("mrs %0, " reg : "=r"(_v));            \
    _v;                                                 \
})

/* Use S3 encodings so older assemblers accept all ID registers. */
#define SYS_MIDR          "S3_0_C0_C0_0"
#define SYS_REVIDR        "S3_0_C0_C0_6"
#define SYS_ID_PFR0       "S3_0_C0_C4_0"
#define SYS_ID_PFR1       "S3_0_C0_C4_1"
#define SYS_ID_PFR2       "S3_0_C0_C4_2"
#define SYS_ID_ZFR0       "S3_0_C0_C4_4"
#define SYS_ID_DFR0       "S3_0_C0_C5_0"
#define SYS_ID_DFR1       "S3_0_C0_C5_1"
#define SYS_ID_AFR0       "S3_0_C0_C5_4"
#define SYS_ID_AFR1       "S3_0_C0_C5_5"
#define SYS_ID_ISAR0      "S3_0_C0_C6_0"
#define SYS_ID_ISAR1      "S3_0_C0_C6_1"
#define SYS_ID_ISAR2      "S3_0_C0_C6_2"
#define SYS_ID_MMFR0      "S3_0_C0_C7_0"
#define SYS_ID_MMFR1      "S3_0_C0_C7_1"
#define SYS_ID_MMFR2      "S3_0_C0_C7_2"
#define SYS_CLIDR         "S3_1_C0_C0_1"
#define SYS_CTR           "S3_3_C0_C0_1"
#define SYS_DCZID         "S3_3_C0_C0_7"
#define SYS_GMID          "S3_1_C0_C0_4"
#define SYS_PMCR          "S3_3_C9_C12_0"

int main(void)
{
    uint64_t pfr0;

    check("MIDR_EL1", READ_SYSREG(SYS_MIDR), 0x410fd891ULL);
    check("REVIDR_EL1", READ_SYSREG(SYS_REVIDR), 0);

    /*
     * Runtime values after QEMU TCG realization:
     * - GIC field is filled at runtime (virt uses GICv3, so GIC=1).
     * - ID_AA64PFR0.MPAM is retained (CA720AE enables the MPAM CPU layer);
     *   AMU is still cleared by TCG (target/arm/cpu.c:2343-2346).
     * - ID_AA64DFR0 SPE/trace fields are cleared by TCG
     *   (target/arm/cpu.c:2331-2341); PMUVER is set to 6.
     * - CA720AE defaults to PAuth QARMA3, so ISAR1/2 match the manifest.
     */
    pfr0 = READ_SYSREG(SYS_ID_PFR0);
    check("ID_AA64PFR0_EL1", pfr0, 0x1201011121111111ULL);

    check("ID_AA64PFR1_EL1", READ_SYSREG(SYS_ID_PFR1),
          0x0000000000010321ULL);
    check("ID_AA64PFR2_EL1", READ_SYSREG(SYS_ID_PFR2), 0);
    check("ID_AA64ZFR0_EL1", READ_SYSREG(SYS_ID_ZFR0),
          0x0000110100110021ULL);
    check("ID_AA64DFR0_EL1", READ_SYSREG(SYS_ID_DFR0),
          0x100f00f010305609ULL);
    check("ID_AA64DFR1_EL1", READ_SYSREG(SYS_ID_DFR1), 0);
    check("ID_AA64AFR0_EL1", READ_SYSREG(SYS_ID_AFR0), 0);
    check("ID_AA64AFR1_EL1", READ_SYSREG(SYS_ID_AFR1), 0);
    check("ID_AA64ISAR0_EL1", READ_SYSREG(SYS_ID_ISAR0),
          0x0221111110212120ULL);
    check("ID_AA64ISAR1_EL1", READ_SYSREG(SYS_ID_ISAR1),
          0x0111111100211002ULL);
    check("ID_AA64ISAR2_EL1", READ_SYSREG(SYS_ID_ISAR2),
          0x0000000001005102ULL);
    check("ID_AA64MMFR0_EL1", READ_SYSREG(SYS_ID_MMFR0),
          0x2100022200101125ULL);
    check("ID_AA64MMFR1_EL1", READ_SYSREG(SYS_ID_MMFR1),
          0x1001111010312122ULL);
    check("ID_AA64MMFR2_EL1", READ_SYSREG(SYS_ID_MMFR2),
          0x1221011110101011ULL);

    check("CLIDR_EL1", READ_SYSREG(SYS_CLIDR), 0x0000001482000023ULL);
    check("CTR_EL0", READ_SYSREG(SYS_CTR), 0x000000049444c004ULL);
    check("DCZID_EL0", READ_SYSREG(SYS_DCZID), 4);
    check("GMID_EL1", READ_SYSREG(SYS_GMID), 4);
    check("PMCR_EL0", READ_SYSREG(SYS_PMCR), 0xa040ULL);

    /* L1 D-cache, L1 I-cache, L2 D-cache: 64K/64K 4-way, 1M 8-way. */
    check("CCSIDR_EL1 L1D", read_ccsidr(0), 0x000000ff0000001aULL);
    check("CCSIDR_EL1 L1I", read_ccsidr(1), 0x000000ff0000001aULL);
    check("CCSIDR_EL1 L2D", read_ccsidr(2), 0x000007ff0000003aULL);

    if (failures) {
        ml_printf("Cortex-A720AE ID test: %d failure(s)\n", failures);
        return 1;
    }
    ml_printf("Cortex-A720AE ID test: OK\n");
    return 0;
}
