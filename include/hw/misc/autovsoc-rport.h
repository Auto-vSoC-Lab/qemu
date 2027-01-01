/*
 * Auto-vSoC v1 remote-port bridge (QEMU side)
 *
 * Minimal remote-port protocol v4.x implementation used to co-simulate
 * selected SoC devices with SystemC TLM models.  QEMU advertises
 * CAP_BUSACCESS_EXT_BASE and (unless requester-cap=off)
 * CAP_BUSACCESS_EXT_REQUESTER_ID in HELLO and uses the extended
 * 80/88-byte busaccess layout when negotiated with the peer; otherwise
 * it falls back to the legacy layout.
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#ifndef HW_MISC_AUTOVSOC_RPORT_H
#define HW_MISC_AUTOVSOC_RPORT_H

#include "hw/core/sysbus.h"
#include "hw/core/irq.h"
#include "system/memory.h"
#include "qom/object.h"

#define TYPE_AUTOVSOC_RPORT "autovsoc-rport"
OBJECT_DECLARE_SIMPLE_TYPE(AutoVSocRport, AUTOVSOC_RPORT)

#define TYPE_AUTOVSOC_RPORT_PROXY "autovsoc-rport-proxy"
OBJECT_DECLARE_SIMPLE_TYPE(AutoVSocRportProxy, AUTOVSOC_RPORT_PROXY)

/* Device id used by the SystemC side for interrupt/wire updates. */
#define AUTOVSOC_RPORT_WIRES_DEV 500

/* Interrupt wire numbers on AUTOVSOC_RPORT_WIRES_DEV. */
#define AUTOVSOC_RPORT_IRQ_HSM_DONE   0
#define AUTOVSOC_RPORT_IRQ_HSM_ERR    1
#define AUTOVSOC_RPORT_IRQ_HSM_ALERT  2
#define AUTOVSOC_RPORT_IRQ_TRNG       3
#define AUTOVSOC_RPORT_IRQ_SECDEBUG   4
#define AUTOVSOC_RPORT_IRQ_BOOTCTRL   5
#define AUTOVSOC_RPORT_IRQ_ISP        6
#define AUTOVSOC_RPORT_IRQ_LDC        7
#define AUTOVSOC_RPORT_IRQ_NUM        8

/* Remote-port device ids assigned to QEMU proxy windows. */
#define AUTOVSOC_RPORT_DEV_HSM        1
#define AUTOVSOC_RPORT_DEV_TRNG       2
#define AUTOVSOC_RPORT_DEV_SECDEBUG   3
#define AUTOVSOC_RPORT_DEV_BOOTCTRL   4
#define AUTOVSOC_RPORT_DEV_ISP        5
#define AUTOVSOC_RPORT_DEV_LDC        6
/* Generic manifest-driven SystemC SMMU guest MMIO proxy group (QWP-1). */
#define AUTOVSOC_RPORT_DEV_SMMU       100
/* Device id used by the SystemC side for guest-memory accesses. */
#define AUTOVSOC_RPORT_DEV_MEM        20
/* Device id used by QEMU to request SystemC module resets. */
#define AUTOVSOC_RPORT_DEV_CTRL       90

struct AutoVSocRportPending {
    uint32_t id;
    uint8_t *buf;
    uint32_t len;
    bool is_write;
    bool done;
    int resp;
};

typedef struct AutoVSocRportIrq {
    uint32_t dev;
    uint32_t line;
    qemu_irq irq;
} AutoVSocRportIrq;

typedef struct AutoVSocRportMasterAs {
    uint16_t master_id;
    AddressSpace *as;
} AutoVSocRportMasterAs;

struct AutoVSocRport {
    DeviceState parent_obj;

    char *socket_path;
    int listen_fd;
    int fd;
    bool hello_sent;
    uint32_t next_id;
    int64_t clk_base;

    bool requester_cap;
    bool peer_ext_base;
    bool peer_requester;

    struct AutoVSocRportPending pending[16];
    int pending_depth;

    GArray *irqs;
    GArray *master_as;
};

struct AutoVSocRportProxy {
    SysBusDevice parent_obj;

    AutoVSocRport *rport;
    uint32_t dev_id;
    uint64_t addr_base;
    uint32_t size;
    MemoryRegion iomem;
};

void autovsoc_rport_add_irq(AutoVSocRport *s, uint32_t dev, uint32_t line,
                            qemu_irq irq);
void autovsoc_rport_set_master_as(AutoVSocRport *s, uint16_t master_id,
                                  AddressSpace *as);
void autovsoc_rport_ctrl(AutoVSocRport *s, uint32_t module_dev);
bool autovsoc_rport_txn(AutoVSocRport *s, uint32_t dev, uint64_t addr,
                        uint8_t *buf, uint32_t len, bool is_write);
bool autovsoc_rport_txn_req(AutoVSocRport *s, uint32_t dev, uint64_t addr,
                            uint8_t *buf, uint32_t len, bool is_write,
                            uint16_t requester_id);

#endif /* HW_MISC_AUTOVSOC_RPORT_H */
