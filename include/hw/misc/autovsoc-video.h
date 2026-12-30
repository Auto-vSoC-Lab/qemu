/*
 * Auto-vSoC v1 video/display devices: CSI, ISP, LDC, DPU
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#ifndef HW_MISC_AUTOVSOC_VIDEO_H
#define HW_MISC_AUTOVSOC_VIDEO_H

#include "hw/core/sysbus.h"
#include "hw/core/irq.h"
#include "system/memory.h"
#include "ui/console.h"
#include "qom/object.h"

#define TYPE_AUTOVSOC_CSI "autovsoc-csi"
OBJECT_DECLARE_SIMPLE_TYPE(AutoVSocCsiState, AUTOVSOC_CSI)

#define TYPE_AUTOVSOC_ISP "autovsoc-isp"
OBJECT_DECLARE_SIMPLE_TYPE(AutoVSocIspState, AUTOVSOC_ISP)

#define TYPE_AUTOVSOC_LDC "autovsoc-ldc"
OBJECT_DECLARE_SIMPLE_TYPE(AutoVSocLdcState, AUTOVSOC_LDC)

#define TYPE_AUTOVSOC_DPU "autovsoc-dpu"
OBJECT_DECLARE_SIMPLE_TYPE(AutoVSocDpuState, AUTOVSOC_DPU)

#define AUTOVSOC_VIDEO_IRQ_DONE 0
#define AUTOVSOC_VIDEO_IRQ_ERR  1

struct AutoVSocCsiState {
    SysBusDevice parent_obj;
    MemoryRegion iomem;
    qemu_irq irq;
    AddressSpace *dma_as;
    uint32_t ctl;
    uint32_t src_sel;
    uint32_t width;
    uint32_t height;
    uint32_t format;
    uint32_t dest_addr;
    uint32_t stride;
    uint32_t status;
    uint32_t irq_enable;
    uint32_t irq_status;
};

struct AutoVSocIspState {
    SysBusDevice parent_obj;
    MemoryRegion iomem;
    qemu_irq irq;
    AddressSpace *dma_as;
    uint32_t src_addr;
    uint32_t dest_addr;
    uint32_t src_w;
    uint32_t src_h;
    uint32_t src_stride;
    uint32_t dest_stride;
    uint32_t src_format;
    uint32_t dest_format;
    uint32_t config;
    uint32_t status;
    uint32_t irq_enable;
    uint32_t irq_status;
};

struct AutoVSocLdcState {
    SysBusDevice parent_obj;
    MemoryRegion iomem;
    qemu_irq irq;
    AddressSpace *dma_as;
    uint32_t src_addr;
    uint32_t dest_addr;
    uint32_t src_w;
    uint32_t src_h;
    uint32_t dest_w;
    uint32_t dest_h;
    uint32_t src_stride;
    uint32_t dest_stride;
    uint32_t format;
    uint32_t mode;
    int32_t k1;
    int32_t k2;
    uint32_t status;
    uint32_t irq_enable;
    uint32_t irq_status;
};

struct AutoVSocDpuPlane {
    uint32_t base_addr;
    uint32_t stride;
    uint32_t format;
    uint32_t width;
    uint32_t height;
    uint32_t src_x;
    uint32_t src_y;
    uint32_t dst_x;
    uint32_t dst_y;
    uint32_t alpha;
    uint32_t enable;
};

struct AutoVSocDpuState {
    SysBusDevice parent_obj;
    MemoryRegion iomem;
    qemu_irq irq;
    AddressSpace *dma_as;
    QemuConsole *con;
    uint32_t ctrl;
    uint32_t disp_w;
    uint32_t disp_h;
    uint32_t status;
    uint32_t irq_enable;
    uint32_t irq_status;
    struct AutoVSocDpuPlane plane[2];
};

#endif /* HW_MISC_AUTOVSOC_VIDEO_H */
