/* SPDX-License-Identifier: GPL-2.0-or-later */
/*
 * Cortex-A720AE RAS error-record register test.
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

#define SYS_ERRIDR    "S3_0_C5_C3_0"
#define SYS_ERRSELR   "S3_0_C5_C3_1"
#define SYS_ERXGSR    "S3_0_C5_C3_2"
#define SYS_ERXFR     "S3_0_C5_C4_0"
#define SYS_ERXCTLR   "S3_0_C5_C4_1"
#define SYS_ERXSTATUS "S3_0_C5_C4_2"
#define SYS_ERXADDR   "S3_0_C5_C4_3"
#define SYS_ERXPFGF   "S3_0_C5_C4_4"
#define SYS_ERXPFGCTL "S3_0_C5_C4_5"
#define SYS_ERXPFGCDN "S3_0_C5_C4_6"
#define SYS_ERXMISC0  "S3_0_C5_C5_0"
#define SYS_ERXMISC1  "S3_0_C5_C5_1"
#define SYS_ERXMISC2  "S3_0_C5_C5_2"
#define SYS_ERXMISC3  "S3_0_C5_C5_3"

int main(void)
{
    check("ERRIDR_EL1", READ_SYSREG(SYS_ERRIDR), 2);
    check("ERRSELR_EL1 reset", READ_SYSREG(SYS_ERRSELR), 0);
    check("ERXFR_EL1", READ_SYSREG(SYS_ERXFR), 0x0010a9a2ULL);
    check("ERXPFGF_EL1", READ_SYSREG(SYS_ERXPFGF), 0x40000062ULL);
    check("ERXGSR_EL1", READ_SYSREG(SYS_ERXGSR), 0);

    WRITE_SYSREG(SYS_ERRSELR, 1);
    check("ERRSELR_EL1 write", READ_SYSREG(SYS_ERRSELR), 1);
    check("record 1 status reset", READ_SYSREG(SYS_ERXSTATUS), 0);

    WRITE_SYSREG(SYS_ERXSTATUS, 0x00000000c0000001ULL);
    WRITE_SYSREG(SYS_ERXCTLR, 0x0000000000000002ULL);
    WRITE_SYSREG(SYS_ERXADDR, 0x00000000deadbeefULL);
    WRITE_SYSREG(SYS_ERXMISC0, 0x1111111111111111ULL);
    WRITE_SYSREG(SYS_ERXMISC1, 0x2222222222222222ULL);
    WRITE_SYSREG(SYS_ERXMISC2, 0x3333333333333333ULL);
    WRITE_SYSREG(SYS_ERXMISC3, 0x4444444444444444ULL);
    WRITE_SYSREG(SYS_ERXPFGCTL, 0x0000000000000003ULL);
    WRITE_SYSREG(SYS_ERXPFGCDN, 0x0000000000000004ULL);

    check("record 1 status", READ_SYSREG(SYS_ERXSTATUS), 0x00000000c0000001ULL);
    check("record 1 ctlr", READ_SYSREG(SYS_ERXCTLR), 0x2);
    check("record 1 addr", READ_SYSREG(SYS_ERXADDR), 0xdeadbeefULL);
    check("record 1 misc0", READ_SYSREG(SYS_ERXMISC0), 0x1111111111111111ULL);
    check("record 1 misc1", READ_SYSREG(SYS_ERXMISC1), 0x2222222222222222ULL);
    check("record 1 misc2", READ_SYSREG(SYS_ERXMISC2), 0x3333333333333333ULL);
    check("record 1 misc3", READ_SYSREG(SYS_ERXMISC3), 0x4444444444444444ULL);
    check("record 1 pfgctl", READ_SYSREG(SYS_ERXPFGCTL), 0x3);
    check("record 1 pfgcdn", READ_SYSREG(SYS_ERXPFGCDN), 0x4);

    WRITE_SYSREG(SYS_ERRSELR, 0);
    check("record 0 status reset", READ_SYSREG(SYS_ERXSTATUS), 0);
    WRITE_SYSREG(SYS_ERRSELR, 1);
    check("record 1 status retained", READ_SYSREG(SYS_ERXSTATUS),
          0x00000000c0000001ULL);

    /* ERRSELR.SEL is one bit; upper bits are RES0. */
    WRITE_SYSREG(SYS_ERRSELR, 0xff);
    check("ERRSELR_EL1 RES0 masking", READ_SYSREG(SYS_ERRSELR), 1);
    check("record 1 selected by masked SEL", READ_SYSREG(SYS_ERXSTATUS),
          0x00000000c0000001ULL);

    if (failures) {
        ml_printf("Cortex-A720AE RAS test: %d failure(s)\n", failures);
        return 1;
    }
    ml_printf("Cortex-A720AE RAS test: OK\n");
    return 0;
}
