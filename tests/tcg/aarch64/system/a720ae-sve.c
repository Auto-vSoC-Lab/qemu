/* SPDX-License-Identifier: GPL-2.0-or-later */
/*
 * Cortex-A720AE SVE vector length test: 128-bit maximum.
 */

#include <stdint.h>
#include <minilib.h>

static int failures;

static void check(const char *name, uint64_t got, uint64_t want)
{
    if (got != want) {
        ml_printf("FAIL: %s = %ld, expected %ld\n", name, got, want);
        failures++;
    }
}

#define READ_SYSREG(reg) ({                             \
    uint64_t _v;                                        \
    asm volatile("mrs %0, " reg : "=r"(_v));            \
    _v;                                                 \
})

#define SYS_ID_PFR0 "S3_0_C0_C4_0"
#define SYS_ID_ZFR0 "S3_0_C0_C4_4"

static uint64_t read_rdvl(void)
{
    uint64_t v;

    asm volatile("rdvl %0, #1" : "=r"(v));
    return v;
}

static void write_zcr_el1(uint64_t len)
{
    asm volatile("msr S3_0_C1_C2_0, %0\n\t"
                 "isb" : : "r"(len));
}

int main(void)
{
    uint64_t pfr0 = READ_SYSREG(SYS_ID_PFR0);
    uint64_t zfr0 = READ_SYSREG(SYS_ID_ZFR0);
    uint8_t buf[32];
    uint8_t *p = buf;
    int i;

    check("ID_AA64PFR0.SVE", (pfr0 >> 32) & 0xf, 1);
    check("ID_AA64ZFR0.SVEVER", zfr0 & 0xf, 1);

    /* The effective vector length is clamped to the 128-bit maximum. */
    check("RDVL default", read_rdvl(), 16);
    write_zcr_el1(0);
    check("RDVL LEN=0", read_rdvl(), 16);
    write_zcr_el1(1);
    check("RDVL LEN=1", read_rdvl(), 16);
    write_zcr_el1(0xf);
    check("RDVL LEN=15", read_rdvl(), 16);

    for (i = 0; i < (int)sizeof(buf); i++) {
        buf[i] = 0x55;
    }
    asm volatile("mov z0.b, #255\n\t"
                 "str z0, [%0]" : : "r"(p) : "z0", "memory");
    for (i = 0; i < 16; i++) {
        check("vector store low", buf[i], 0xff);
    }
    for (i = 16; i < (int)sizeof(buf); i++) {
        check("vector store guard", buf[i], 0x55);
    }

    if (failures) {
        ml_printf("Cortex-A720AE SVE test: %d failure(s)\n", failures);
        return 1;
    }
    ml_printf("Cortex-A720AE SVE test: OK\n");
    return 0;
}
