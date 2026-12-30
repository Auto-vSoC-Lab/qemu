/*
 * Auto-vSoC v1 ISP functional pipeline (pass-through / RGB888->ARGB8888)
 *
 * MMIO (4 KiB @ 0x2210_0000):
 *   0x00 SRC_ADDR, 0x04 DEST_ADDR, 0x08 SRC_W, 0x0C SRC_H,
 *   0x10 SRC_STRIDE, 0x14 DEST_STRIDE,
 *   0x18 SRC_FORMAT (0 RGB888, 1 ARGB8888), 0x1C DEST_FORMAT,
 *   0x20 CONFIG (bit0 pass-through, bit1 RGB888->ARGB8888),
 *   0x24 GO, 0x28 STATUS, 0x2C IRQ_ENABLE, 0x30 IRQ_STATUS, 0x34 IRQ_CLEAR
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include "qemu/osdep.h"
#include "hw/core/qdev-properties.h"
#include "hw/misc/autovsoc-video.h"
#include "system/address-spaces.h"
#include "system/memory.h"
#include "qom/object.h"

#define ISP_MAX_DIM 256

static void isp_update_irq(AutoVSocIspState *s)
{
    qemu_set_irq(s->irq, (s->irq_status & s->irq_enable) != 0);
}

static void isp_fail(AutoVSocIspState *s)
{
    s->status = 1u << AUTOVSOC_VIDEO_IRQ_ERR;
    s->irq_status |= 1u << AUTOVSOC_VIDEO_IRQ_ERR;
    isp_update_irq(s);
}

static void isp_run(AutoVSocIspState *s)
{
    uint32_t w = s->src_w, h = s->src_h;
    uint32_t bpp_in = s->src_format ? 4 : 3;
    uint32_t bpp_out = s->dest_format ? 4 : 3;
    uint8_t *in, *out;
    uint32_t x, y;

    s->status = 0;
    if (s->src_format > 1 || s->dest_format > 1 ||
        w == 0 || h == 0 || w > ISP_MAX_DIM || h > ISP_MAX_DIM ||
        s->src_stride < w * bpp_in || s->dest_stride < w * bpp_out ||
        (uint64_t)s->src_addr + (uint64_t)s->src_stride * h > 0x100000000ULL ||
        (uint64_t)s->dest_addr + (uint64_t)s->dest_stride * h > 0x100000000ULL) {
        isp_fail(s);
        return;
    }
    if (s->src_format != s->dest_format &&
        !(s->src_format == 0 && s->dest_format == 1)) {
        isp_fail(s);
        return;
    }
    if (s->config == 0) {
        isp_fail(s);
        return;
    }
    in = g_malloc(w * bpp_in);
    out = g_malloc(s->dest_stride);
    for (y = 0; y < h; y++) {
        address_space_rw(s->dma_as,
                         s->src_addr + y * s->src_stride,
                         MEMTXATTRS_UNSPECIFIED, in, w * bpp_in, false);
        memset(out, 0, s->dest_stride);
        if (s->src_format == s->dest_format) {
            memcpy(out, in, w * bpp_in);
        } else {
            for (x = 0; x < w; x++) {
                out[x * 4 + 0] = in[x * 3 + 2]; /* B */
                out[x * 4 + 1] = in[x * 3 + 1]; /* G */
                out[x * 4 + 2] = in[x * 3 + 0]; /* R */
                out[x * 4 + 3] = 0xff;          /* A */
            }
        }
        address_space_rw(s->dma_as,
                         s->dest_addr + y * s->dest_stride,
                         MEMTXATTRS_UNSPECIFIED, out, s->dest_stride, true);
    }
    g_free(in);
    g_free(out);
    s->status = 1u << AUTOVSOC_VIDEO_IRQ_DONE;
    s->irq_status |= 1u << AUTOVSOC_VIDEO_IRQ_DONE;
    isp_update_irq(s);
}

static uint64_t isp_read(void *opaque, hwaddr offset, unsigned int size)
{
    AutoVSocIspState *s = opaque;

    switch (offset) {
    case 0x00: return s->src_addr;
    case 0x04: return s->dest_addr;
    case 0x08: return s->src_w;
    case 0x0c: return s->src_h;
    case 0x10: return s->src_stride;
    case 0x14: return s->dest_stride;
    case 0x18: return s->src_format;
    case 0x1c: return s->dest_format;
    case 0x20: return s->config;
    case 0x28: return s->status;
    case 0x2c: return s->irq_enable;
    case 0x30: return s->irq_status;
    default: return 0;
    }
}

static void isp_write(void *opaque, hwaddr offset, uint64_t value,
                      unsigned int size)
{
    AutoVSocIspState *s = opaque;
    uint32_t v = (uint32_t)value;

    switch (offset) {
    case 0x00: s->src_addr = v; break;
    case 0x04: s->dest_addr = v; break;
    case 0x08: s->src_w = v; break;
    case 0x0c: s->src_h = v; break;
    case 0x10: s->src_stride = v; break;
    case 0x14: s->dest_stride = v; break;
    case 0x18: s->src_format = v; break;
    case 0x1c: s->dest_format = v; break;
    case 0x20: s->config = v; break;
    case 0x24: isp_run(s); break;
    case 0x2c: s->irq_enable = v & 3u; isp_update_irq(s); break;
    case 0x34: s->irq_status &= ~(v & 3u); isp_update_irq(s); break;
    default: break;
    }
}

static const MemoryRegionOps isp_ops = {
    .read = isp_read,
    .write = isp_write,
    .endianness = DEVICE_LITTLE_ENDIAN,
    .valid.min_access_size = 4,
    .valid.max_access_size = 4,
};

static void isp_reset(DeviceState *dev)
{
    AutoVSocIspState *s = AUTOVSOC_ISP(dev);

    memset((char *)s + offsetof(AutoVSocIspState, src_addr), 0,
           sizeof(*s) - offsetof(AutoVSocIspState, src_addr));
    isp_update_irq(s);
}

static void isp_realize(DeviceState *dev, Error **errp)
{
    AutoVSocIspState *s = AUTOVSOC_ISP(dev);
    SysBusDevice *sbd = SYS_BUS_DEVICE(dev);

    memory_region_init_io(&s->iomem, OBJECT(s), &isp_ops, s,
                          TYPE_AUTOVSOC_ISP, 0x1000);
    sysbus_init_mmio(sbd, &s->iomem);
    sysbus_init_irq(sbd, &s->irq);
    if (!s->dma_as) {
        s->dma_as = &address_space_memory;
    }
}

static void isp_class_init(ObjectClass *oc, const void *data)
{
    DeviceClass *dc = DEVICE_CLASS(oc);

    dc->realize = isp_realize;
    device_class_set_legacy_reset(dc, isp_reset);
    dc->user_creatable = false;
}

static const TypeInfo isp_info = {
    .name = TYPE_AUTOVSOC_ISP,
    .parent = TYPE_SYS_BUS_DEVICE,
    .instance_size = sizeof(AutoVSocIspState),
    .class_init = isp_class_init,
};

static void isp_register_types(void)
{
    type_register_static(&isp_info);
}

type_init(isp_register_types)
