/*
 * Auto-vSoC v1 SoC internal DMA fabric abstraction
 *
 * Provides a per-master AddressSpace for internal DMA-capable devices
 * (PL080, CSI, ISP, LDC, DPU). Default policy is pass-through to system
 * memory; a future SMMUv3 platform implementation plugs into this layer
 * without changing individual peripherals.
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#ifndef HW_MISC_AUTOVSOC_DMA_FABRIC_H
#define HW_MISC_AUTOVSOC_DMA_FABRIC_H

#include "hw/core/sysbus.h"
#include "hw/core/irq.h"
#include "system/memory.h"
#include "qom/object.h"

#define TYPE_AUTOVSOC_DMA_FABRIC "autovsoc-dma-fabric"
OBJECT_DECLARE_SIMPLE_TYPE(AutoVSocDmaFabric, AUTOVSOC_DMA_FABRIC)

#define AUTOVSOC_DMA_MASTER_PL080 0
#define AUTOVSOC_DMA_MASTER_CSI   1
#define AUTOVSOC_DMA_MASTER_ISP   2
#define AUTOVSOC_DMA_MASTER_LDC   3
#define AUTOVSOC_DMA_MASTER_DPU   4
#define AUTOVSOC_DMA_NUM_MASTERS  5

struct AutoVSocDmaFabric;

struct AutoVSocDmaFabricMaster {
    MemoryRegion relay;
    AddressSpace as;
    struct AutoVSocDmaFabric *fabric;
    bool deny;
    uint32_t deny_base;
    uint32_t deny_size;
    uint32_t master_id;
    AddressSpace *downstream_as;
};

struct AutoVSocDmaFabric {
    SysBusDevice parent_obj;

    MemoryRegion iomem;
    qemu_irq irq;
    struct AutoVSocDmaFabricMaster masters[AUTOVSOC_DMA_NUM_MASTERS];
    uint32_t cfg_master;
    uint32_t cfg_base;
    uint32_t cfg_size;
    uint32_t cfg_enable;
    uint32_t fault_status;
    uint32_t fault_addr;
    uint32_t fault_master;
};

MemoryRegion *autovsoc_dma_fabric_master_mem(AutoVSocDmaFabric *s,
                                             unsigned int master);
AddressSpace *autovsoc_dma_fabric_master_as(AutoVSocDmaFabric *s,
                                            unsigned int master);
void autovsoc_dma_fabric_set_master_downstream(AutoVSocDmaFabric *s,
                                               unsigned int master,
                                               AddressSpace *as);

#endif /* HW_MISC_AUTOVSOC_DMA_FABRIC_H */
