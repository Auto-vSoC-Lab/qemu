/*
 * Auto-vSoC v1 TRNG model
 *
 * Deterministic seeded mode (default) is repeatable for tests and is
 * explicitly non-production. Non-deterministic mode uses the host RNG.
 *
 * MMIO layout (4 KiB @ 0x2420_0000):
 *   0x00 DATA   (RO: next random word when enabled)
 *   0x04 STATUS (RO: bit0 READY, bit1 TEST_MODE (non-production))
 *   0x08 CTRL   (RW: bit0 enable)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include "qemu/osdep.h"
#include "qapi/error.h"
#include "crypto/random.h"
#include "hw/core/qdev-properties.h"
#include "hw/misc/autovsoc-trng.h"
#include "qom/object.h"

static uint32_t autovsoc_trng_next(AutoVSocTrngState *s)
{
    if (s->deterministic) {
        uint64_t x = s->state;

        x ^= x >> 12;
        x ^= x << 25;
        x ^= x >> 27;
        s->state = x;
        return (uint32_t)((x * 0x2545F4914F6CDD1DULL) >> 32);
    } else {
        uint32_t v = 0;

        qcrypto_random_bytes(&v, sizeof(v), &error_fatal);
        return v;
    }
}

static uint64_t autovsoc_trng_read(void *opaque, hwaddr offset,
                                   unsigned int size)
{
    AutoVSocTrngState *s = opaque;

    switch (offset) {
    case 0x00:
        return (s->ctrl & 1u) ? autovsoc_trng_next(s) : 0;
    case 0x04:
        return ((s->ctrl & 1u) ? 1u : 0u) |
               (s->deterministic ? 2u : 0u);
    case 0x08:
        return s->ctrl;
    default:
        return 0;
    }
}

static void autovsoc_trng_write(void *opaque, hwaddr offset,
                                uint64_t value, unsigned int size)
{
    AutoVSocTrngState *s = opaque;

    if (offset == 0x08) {
        s->ctrl = (uint32_t)value & 1u;
        qemu_set_irq(s->irq, s->ctrl ? 1 : 0);
    }
}

static const MemoryRegionOps autovsoc_trng_ops = {
    .read = autovsoc_trng_read,
    .write = autovsoc_trng_write,
    .endianness = DEVICE_LITTLE_ENDIAN,
    .valid.min_access_size = 4,
    .valid.max_access_size = 4,
};

static void autovsoc_trng_reset(DeviceState *dev)
{
    AutoVSocTrngState *s = AUTOVSOC_TRNG(dev);

    s->state = s->seed;
    s->ctrl = 0;
    qemu_set_irq(s->irq, 0);
}

static void autovsoc_trng_realize(DeviceState *dev, Error **errp)
{
    AutoVSocTrngState *s = AUTOVSOC_TRNG(dev);

    memory_region_init_io(&s->iomem, OBJECT(s), &autovsoc_trng_ops, s,
                          TYPE_AUTOVSOC_TRNG, 0x1000);
    sysbus_init_mmio(SYS_BUS_DEVICE(dev), &s->iomem);
    sysbus_init_irq(SYS_BUS_DEVICE(dev), &s->irq);
}

static const Property autovsoc_trng_properties[] = {
    DEFINE_PROP_UINT64("seed", AutoVSocTrngState, seed,
                       0x9e3779b97f4a7c15ULL),
    DEFINE_PROP_BOOL("deterministic", AutoVSocTrngState, deterministic, true),
};

static void autovsoc_trng_class_init(ObjectClass *oc, const void *data)
{
    DeviceClass *dc = DEVICE_CLASS(oc);

    dc->realize = autovsoc_trng_realize;
    device_class_set_legacy_reset(dc, autovsoc_trng_reset);
    device_class_set_props(dc, autovsoc_trng_properties);
    dc->user_creatable = false;
}

static const TypeInfo autovsoc_trng_info = {
    .name = TYPE_AUTOVSOC_TRNG,
    .parent = TYPE_SYS_BUS_DEVICE,
    .instance_size = sizeof(AutoVSocTrngState),
    .class_init = autovsoc_trng_class_init,
};

static void autovsoc_trng_register_types(void)
{
    type_register_static(&autovsoc_trng_info);
}

type_init(autovsoc_trng_register_types)
