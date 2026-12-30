/*
 * Auto-vSoC v1 LDC (Lens Distortion Correction) functional model
 *
 * MMIO (4 KiB @ 0x2220_0000):
 *   0x00 SRC_ADDR, 0x04 DEST_ADDR,
 *   0x08 SRC_W, 0x0C SRC_H, 0x10 DEST_W, 0x14 DEST_H,
 *   0x18 SRC_STRIDE, 0x1C DEST_STRIDE,
 *   0x20 FORMAT (0 RGB888), 0x24 MODE (0 identity, 1 radial),
 *   0x28 K1, 0x2C K2 (Q16.16 signed),
 *   0x30 GO, 0x34 STATUS, 0x38 IRQ_ENABLE, 0x3C IRQ_STATUS, 0x40 IRQ_CLEAR
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include "qemu/osdep.h"
#include <math.h>
#include "hw/core/qdev-properties.h"
#include "hw/misc/autovsoc-video.h"
#include "system/address-spaces.h"
#include "system/memory.h"
#include "qom/object.h"

#define LDC_MAX_DIM 256

static void ldc_update_irq(AutoVSocLdcState *s)
{
    qemu_set_irq(s->irq, (s->irq_status & s->irq_enable) != 0);
}

static void ldc_fail(AutoVSocLdcState *s)
{
    s->status = 1u << AUTOVSOC_VIDEO_IRQ_ERR;
    s->irq_status |= 1u << AUTOVSOC_VIDEO_IRQ_ERR;
    ldc_update_irq(s);
}

static void ldc_sample(const uint8_t *src, int sw, int sh, int stride,
                       double sx, double sy, uint8_t out[3])
{
    int x0, y0, x1, y1, c;
    double wx, wy;

    if (sx < 0) sx = 0;
    if (sy < 0) sy = 0;
    if (sx > sw - 1) sx = sw - 1;
    if (sy > sh - 1) sy = sh - 1;
    x0 = (int)floor(sx);
    y0 = (int)floor(sy);
    if (x0 > sw - 1) x0 = sw - 1;
    if (y0 > sh - 1) y0 = sh - 1;
    x1 = MIN(x0 + 1, sw - 1);
    y1 = MIN(y0 + 1, sh - 1);
    wx = sx - x0;
    wy = sy - y0;
    for (c = 0; c < 3; c++) {
        double v00 = src[y0 * stride + x0 * 3 + c];
        double v10 = src[y0 * stride + x1 * 3 + c];
        double v01 = src[y1 * stride + x0 * 3 + c];
        double v11 = src[y1 * stride + x1 * 3 + c];
        double v = v00 * (1 - wx) * (1 - wy) + v10 * wx * (1 - wy) +
                   v01 * (1 - wx) * wy + v11 * wx * wy;
        int iv = (int)lround(v);

        out[c] = (uint8_t)MAX(0, MIN(255, iv));
    }
}

static void ldc_run(AutoVSocLdcState *s)
{
    uint8_t *src, *dst;
    double k1, k2;
    double cxs, cys, cxd, cyd;
    uint32_t dx, dy;

    s->status = 0;
    if (s->format != 0 || s->mode > 1 ||
        s->src_w == 0 || s->src_h == 0 ||
        s->dest_w == 0 || s->dest_h == 0 ||
        s->src_w > LDC_MAX_DIM || s->src_h > LDC_MAX_DIM ||
        s->dest_w > LDC_MAX_DIM || s->dest_h > LDC_MAX_DIM ||
        s->src_stride < s->src_w * 3 ||
        s->dest_stride < s->dest_w * 3 ||
        (uint64_t)s->src_addr + (uint64_t)s->src_stride * s->src_h >
            0x100000000ULL ||
        (uint64_t)s->dest_addr + (uint64_t)s->dest_stride * s->dest_h >
            0x100000000ULL) {
        ldc_fail(s);
        return;
    }
    src = g_malloc(s->src_stride * s->src_h);
    dst = g_malloc(s->dest_stride * s->dest_h);
    address_space_rw(s->dma_as, s->src_addr,
                     MEMTXATTRS_UNSPECIFIED, src,
                     s->src_stride * s->src_h, false);
    memset(dst, 0, s->dest_stride * s->dest_h);

    k1 = (double)s->k1 / 65536.0;
    k2 = (double)s->k2 / 65536.0;
    cxs = s->src_w / 2.0;
    cys = s->src_h / 2.0;
    cxd = s->dest_w / 2.0;
    cyd = s->dest_h / 2.0;

    {
        uint32_t py;

        for (py = 0; py < s->dest_h; py++) {
            for (dx = 0; dx < s->dest_w; dx++) {
                double nx = (dx + 0.5 - cxd) / cxd;
                double ny = (py + 0.5 - cyd) / cyd;
                double scale = 1.0;

                if (s->mode == 1) {
                    double r2 = nx * nx + ny * ny;

                    scale = 1.0 + k1 * r2 + k2 * r2 * r2;
                }
                ldc_sample(src, s->src_w, s->src_h, s->src_stride,
                           nx * scale * cxs + cxs - 0.5,
                           ny * scale * cys + cys - 0.5,
                           dst + py * s->dest_stride + dx * 3);
            }
        }
    }

    address_space_rw(s->dma_as, s->dest_addr,
                     MEMTXATTRS_UNSPECIFIED, dst,
                     s->dest_stride * s->dest_h, true);
    g_free(src);
    g_free(dst);
    s->status = 1u << AUTOVSOC_VIDEO_IRQ_DONE;
    s->irq_status |= 1u << AUTOVSOC_VIDEO_IRQ_DONE;
    ldc_update_irq(s);
    (void)dy;
}

static uint64_t ldc_read(void *opaque, hwaddr offset, unsigned int size)
{
    AutoVSocLdcState *s = opaque;

    switch (offset) {
    case 0x00: return s->src_addr;
    case 0x04: return s->dest_addr;
    case 0x08: return s->src_w;
    case 0x0c: return s->src_h;
    case 0x10: return s->dest_w;
    case 0x14: return s->dest_h;
    case 0x18: return s->src_stride;
    case 0x1c: return s->dest_stride;
    case 0x20: return s->format;
    case 0x24: return s->mode;
    case 0x28: return (uint32_t)s->k1;
    case 0x2c: return (uint32_t)s->k2;
    case 0x34: return s->status;
    case 0x38: return s->irq_enable;
    case 0x3c: return s->irq_status;
    default: return 0;
    }
}

static void ldc_write(void *opaque, hwaddr offset, uint64_t value,
                      unsigned int size)
{
    AutoVSocLdcState *s = opaque;
    uint32_t v = (uint32_t)value;

    switch (offset) {
    case 0x00: s->src_addr = v; break;
    case 0x04: s->dest_addr = v; break;
    case 0x08: s->src_w = v; break;
    case 0x0c: s->src_h = v; break;
    case 0x10: s->dest_w = v; break;
    case 0x14: s->dest_h = v; break;
    case 0x18: s->src_stride = v; break;
    case 0x1c: s->dest_stride = v; break;
    case 0x20: s->format = v; break;
    case 0x24: s->mode = v; break;
    case 0x28: s->k1 = (int32_t)v; break;
    case 0x2c: s->k2 = (int32_t)v; break;
    case 0x30: ldc_run(s); break;
    case 0x38: s->irq_enable = v & 3u; ldc_update_irq(s); break;
    case 0x40: s->irq_status &= ~(v & 3u); ldc_update_irq(s); break;
    default: break;
    }
}

static const MemoryRegionOps ldc_ops = {
    .read = ldc_read,
    .write = ldc_write,
    .endianness = DEVICE_LITTLE_ENDIAN,
    .valid.min_access_size = 4,
    .valid.max_access_size = 4,
};

static void ldc_reset(DeviceState *dev)
{
    AutoVSocLdcState *s = AUTOVSOC_LDC(dev);

    memset((char *)s + offsetof(AutoVSocLdcState, src_addr), 0,
           sizeof(*s) - offsetof(AutoVSocLdcState, src_addr));
    ldc_update_irq(s);
}

static void ldc_realize(DeviceState *dev, Error **errp)
{
    AutoVSocLdcState *s = AUTOVSOC_LDC(dev);
    SysBusDevice *sbd = SYS_BUS_DEVICE(dev);

    memory_region_init_io(&s->iomem, OBJECT(s), &ldc_ops, s,
                          TYPE_AUTOVSOC_LDC, 0x1000);
    sysbus_init_mmio(sbd, &s->iomem);
    sysbus_init_irq(sbd, &s->irq);
    if (!s->dma_as) {
        s->dma_as = &address_space_memory;
    }
}

static void ldc_class_init(ObjectClass *oc, const void *data)
{
    DeviceClass *dc = DEVICE_CLASS(oc);

    dc->realize = ldc_realize;
    device_class_set_legacy_reset(dc, ldc_reset);
    dc->user_creatable = false;
}

static const TypeInfo ldc_info = {
    .name = TYPE_AUTOVSOC_LDC,
    .parent = TYPE_SYS_BUS_DEVICE,
    .instance_size = sizeof(AutoVSocLdcState),
    .class_init = ldc_class_init,
};

static void ldc_register_types(void)
{
    type_register_static(&ldc_info);
}

type_init(ldc_register_types)
