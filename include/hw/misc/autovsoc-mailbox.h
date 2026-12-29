/*
 * Auto-vSoC v1 inter-domain mailbox
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#ifndef HW_MISC_AUTOVSOC_MAILBOX_H
#define HW_MISC_AUTOVSOC_MAILBOX_H

#include "hw/core/sysbus.h"
#include "qom/object.h"

#define TYPE_AUTOVSOC_V1_MAILBOX "autovsoc-v1-mailbox"
OBJECT_DECLARE_SIMPLE_TYPE(AutoVSocV1Mailbox, AUTOVSOC_V1_MAILBOX)

#define AUTOVSOC_MAILBOX_NUM_DOMAINS 4

struct AutoVSocV1Mailbox {
    SysBusDevice parent_obj;

    MemoryRegion iomem;
    qemu_irq irq[AUTOVSOC_MAILBOX_NUM_DOMAINS];
    uint32_t pending;
    uint32_t msg[AUTOVSOC_MAILBOX_NUM_DOMAINS];
};

qemu_irq autovsoc_mailbox_irq(AutoVSocV1Mailbox *s, unsigned int domain);

#endif /* HW_MISC_AUTOVSOC_MAILBOX_H */
