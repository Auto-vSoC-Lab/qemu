/*
 * QTest for the Auto-vSoC v1 reference machine
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include "qemu/osdep.h"
#include "qemu/bswap.h"
#include "libqtest.h"
#include "qobject/qdict.h"
#include "qobject/qlist.h"

#define AUTOVSOC_MACHINE_ARGS "-machine autovsoc-v1-ref -serial none"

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
        { AUTOVSOC_SEC_SRAM_BASE, AUTOVSOC_SEC_SRAM_SIZE, 0xddeeff00 },
        { AUTOVSOC_SEC_BOOT_ROM_BASE, AUTOVSOC_SEC_BOOT_ROM_SIZE, 0x0badf00d },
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

    /* APP reset alias at 0x0 maps the first 512 KiB of app_sram. */
    qtest_writel(qts, AUTOVSOC_APP_SRAM_BASE + 0x200, 0xa5a5f00d);
    g_assert_cmphex(qtest_readl(qts, 0x200), ==, 0xa5a5f00d);

    qtest_quit(qts);
}

int main(int argc, char **argv)
{
    g_test_init(&argc, &argv, NULL);

    qtest_add_func("autovsoc-v1/machine-init", test_machine_init);
    qtest_add_func("autovsoc-v1/memory-map", test_memory_map);

    return g_test_run();
}
