/*
 * Auto-vSoC v1 DPU (Display Processing Unit)
 *
 * Two planes (primary + overlay), RGB888/ARGB8888, composition and
 * QEMU console scanout.
 *
 * MMIO (4 KiB @ 0x2300_0000):
 *   0x00 CTRL (bit0 enable, bit1 FRAME_GO W1S)
 *   0x04 DISP_W, 0x08 DISP_H
 *   0x0C STATUS (bit0 frame done, bit1 vblank, bit2 underflow, bit3 error)
 *   0x10 IRQ_ENABLE, 0x14 IRQ_STATUS, 0x18 IRQ_CLEAR
 *   Plane p (p = 0,1) at 0x40 + p * 0x40:
 *     +0x00 BASE_ADDR, +0x04 STRIDE, +0x08 FORMAT (0 RGB888, 1 ARGB8888),
 *     +0x0C WIDTH, +0x10 HEIGHT, +0x14 SRC_X, +0x18 SRC_Y,
 *     +0x1C DST_X, +0x20 DST_Y, +0x24 ALPHA, +0x28 ENABLE
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include "qemu/osdep.h"
#include "hw/core/qdev-properties.h"
#include "hw/misc/autovsoc-video.h"
#include "system/address-spaces.h"
#include "system/memory.h"
#include "ui/console.h"
#include "ui/surface.h"
#include "qom/object.h"

#define DPU_MAX_DIM 256
#define DPU_MAX_BUF (4 * 1024 * 1024)

static void dpu_update_irq(AutoVSocDpuState *s)
{
    qemu_set_irq(s->irq, (s->irq_status & s->irq_enable) != 0);
}

static bool dpu_compose(AutoVSocDpuState *s)
{
    uint32_t w = s->disp_w, h = s->disp_h;
    DisplaySurface *surface;
    uint32_t *fb;
    int stride;
    uint32_t p, dx, dy;

    if (!s->con || w == 0 || h == 0 || w > DPU_MAX_DIM || h > DPU_MAX_DIM) {
        return false;
    }
    surface = qemu_console_surface(s->con);
    if (!surface || surface_width(surface) != (int)w ||
        surface_height(surface) != (int)h) {
        qemu_console_resize(s->con, w, h);
        surface = qemu_console_surface(s->con);
    }
    if (!surface) {
        return false;
    }
    stride = surface_stride(surface);
    fb = surface_data(surface);
    memset(fb, 0, (size_t)stride * h);

    for (p = 0; p < 2; p++) {
        struct AutoVSocDpuPlane *pl = &s->plane[p];
        uint32_t bpp, buf_rows;
        uint64_t buf_size;
        uint8_t *buf;

        if (!(pl->enable & 1u)) {
            continue;
        }
        if (pl->format > 1 || pl->width == 0 || pl->height == 0) {
            return false;
        }
        bpp = pl->format ? 4 : 3;
        if (pl->stride < (pl->src_x + pl->width) * bpp) {
            return false;
        }
        buf_rows = pl->src_y + pl->height;
        buf_size = (uint64_t)pl->stride * buf_rows;
        if (buf_size == 0 || buf_size > DPU_MAX_BUF ||
            (uint64_t)pl->base_addr + buf_size > 0x100000000ULL) {
            return false;
        }
        buf = g_malloc(buf_size);
        address_space_rw(s->dma_as, pl->base_addr,
                         MEMTXATTRS_UNSPECIFIED, buf, buf_size, false);

        for (dy = 0; dy < pl->height; dy++) {
            uint32_t oy = pl->dst_y + dy;

            if (oy >= h) {
                continue;
            }
            for (dx = 0; dx < pl->width; dx++) {
                uint32_t ox = pl->dst_x + dx;
                const uint8_t *px;
                uint32_t sa, sr, sg, sb, a, dp, dr, dg, db;
                size_t idx;

                if (ox >= w) {
                    continue;
                }
                px = buf + (size_t)(pl->src_y + dy) * pl->stride +
                     (size_t)(pl->src_x + dx) * bpp;
                if (pl->format == 0) {
                    sr = px[0];
                    sg = px[1];
                    sb = px[2];
                    sa = 255;
                } else {
                    sb = px[0];
                    sg = px[1];
                    sr = px[2];
                    sa = px[3];
                }
                a = sa * MIN(pl->alpha, 255u) / 255;
                idx = (size_t)oy * (stride / 4) + ox;
                dp = fb[idx];
                dr = (dp >> 16) & 0xff;
                dg = (dp >> 8) & 0xff;
                db = dp & 0xff;
                dr = (dr * (255 - a) + sr * a) / 255;
                dg = (dg * (255 - a) + sg * a) / 255;
                db = (db * (255 - a) + sb * a) / 255;
                fb[idx] = 0xff000000u | (dr << 16) | (dg << 8) | db;
            }
        }
        g_free(buf);
    }
    qemu_console_update_full(s->con);
    return true;
}

static void dpu_go(AutoVSocDpuState *s)
{
    s->status = 0;
    if (!(s->ctrl & 1u) || !dpu_compose(s)) {
        s->status |= (1u << 2) | (1u << 3); /* underflow | error */
        s->irq_status |= 1u << AUTOVSOC_VIDEO_IRQ_ERR;
    } else {
        s->status |= (1u << 0) | (1u << 1); /* frame done | vblank */
        s->irq_status |= 1u << AUTOVSOC_VIDEO_IRQ_DONE;
    }
    dpu_update_irq(s);
}

static uint64_t dpu_read(void *opaque, hwaddr offset, unsigned int size)
{
    AutoVSocDpuState *s = opaque;

    if (offset >= 0x40 && offset < 0x40 + 2 * 0x40) {
        uint32_t p = (offset - 0x40) / 0x40;
        uint32_t r = (offset - 0x40) % 0x40;
        struct AutoVSocDpuPlane *pl = &s->plane[p];

        switch (r) {
        case 0x00: return pl->base_addr;
        case 0x04: return pl->stride;
        case 0x08: return pl->format;
        case 0x0c: return pl->width;
        case 0x10: return pl->height;
        case 0x14: return pl->src_x;
        case 0x18: return pl->src_y;
        case 0x1c: return pl->dst_x;
        case 0x20: return pl->dst_y;
        case 0x24: return pl->alpha;
        case 0x28: return pl->enable;
        default: return 0;
        }
    }
    switch (offset) {
    case 0x00: return s->ctrl;
    case 0x04: return s->disp_w;
    case 0x08: return s->disp_h;
    case 0x0c: return s->status;
    case 0x10: return s->irq_enable;
    case 0x14: return s->irq_status;
    default: return 0;
    }
}

static void dpu_write(void *opaque, hwaddr offset, uint64_t value,
                      unsigned int size)
{
    AutoVSocDpuState *s = opaque;
    uint32_t v = (uint32_t)value;

    if (offset >= 0x40 && offset < 0x40 + 2 * 0x40) {
        uint32_t p = (offset - 0x40) / 0x40;
        uint32_t r = (offset - 0x40) % 0x40;
        struct AutoVSocDpuPlane *pl = &s->plane[p];

        switch (r) {
        case 0x00: pl->base_addr = v; break;
        case 0x04: pl->stride = v; break;
        case 0x08: pl->format = v; break;
        case 0x0c: pl->width = v; break;
        case 0x10: pl->height = v; break;
        case 0x14: pl->src_x = v; break;
        case 0x18: pl->src_y = v; break;
        case 0x1c: pl->dst_x = v; break;
        case 0x20: pl->dst_y = v; break;
        case 0x24: pl->alpha = v; break;
        case 0x28: pl->enable = v; break;
        default: break;
        }
        return;
    }
    switch (offset) {
    case 0x00:
        s->ctrl = v & 1u;
        if (v & 2u) {
            dpu_go(s);
        }
        break;
    case 0x04: s->disp_w = v; break;
    case 0x08: s->disp_h = v; break;
    case 0x10: s->irq_enable = v & 3u; dpu_update_irq(s); break;
    case 0x18: s->irq_status &= ~(v & 3u); dpu_update_irq(s); break;
    default: break;
    }
}

static const MemoryRegionOps dpu_ops = {
    .read = dpu_read,
    .write = dpu_write,
    .endianness = DEVICE_LITTLE_ENDIAN,
    .valid.min_access_size = 4,
    .valid.max_access_size = 4,
};

static bool dpu_gfx_update(void *opaque)
{
    AutoVSocDpuState *s = opaque;

    if (s->ctrl & 1u) {
        dpu_compose(s);
    }
    return true;
}

static const GraphicHwOps dpu_gfx_ops = {
    .gfx_update = dpu_gfx_update,
};

static void dpu_reset(DeviceState *dev)
{
    AutoVSocDpuState *s = AUTOVSOC_DPU(dev);

    s->ctrl = 0;
    s->disp_w = 0;
    s->disp_h = 0;
    s->status = 0;
    s->irq_enable = 0;
    s->irq_status = 0;
    memset(s->plane, 0, sizeof(s->plane));
    dpu_update_irq(s);
}

static void dpu_realize(DeviceState *dev, Error **errp)
{
    AutoVSocDpuState *s = AUTOVSOC_DPU(dev);
    SysBusDevice *sbd = SYS_BUS_DEVICE(dev);

    memory_region_init_io(&s->iomem, OBJECT(s), &dpu_ops, s,
                          TYPE_AUTOVSOC_DPU, 0x1000);
    sysbus_init_mmio(sbd, &s->iomem);
    sysbus_init_irq(sbd, &s->irq);
    if (!s->dma_as) {
        s->dma_as = &address_space_memory;
    }
    s->con = qemu_graphic_console_create(dev, 0, &dpu_gfx_ops, s);
}

static void dpu_class_init(ObjectClass *oc, const void *data)
{
    DeviceClass *dc = DEVICE_CLASS(oc);

    dc->realize = dpu_realize;
    device_class_set_legacy_reset(dc, dpu_reset);
    dc->user_creatable = false;
}

static const TypeInfo dpu_info = {
    .name = TYPE_AUTOVSOC_DPU,
    .parent = TYPE_SYS_BUS_DEVICE,
    .instance_size = sizeof(AutoVSocDpuState),
    .class_init = dpu_class_init,
};

static void dpu_register_types(void)
{
    type_register_static(&dpu_info);
}

type_init(dpu_register_types)
