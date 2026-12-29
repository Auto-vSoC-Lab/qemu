/*
 * SAIL-R52 Safety Island Reference Platform - common definitions
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#ifndef HW_ARM_SAIL_R52_H
#define HW_ARM_SAIL_R52_H

#include "qemu/units.h"

#define SAIL_R52_NUM_CPUS 4

/*
 * Flat physical address map shared by all four Cortex-R52 cores.
 * The CPU's private TCM interfaces are not modelled by QEMU's
 * cortex-r52 CPU, so no address ranges are reserved for TCM.
 */
#define SAIL_R52_BOOT_BASE          0x00000000
#define SAIL_R52_BOOT_SIZE          (256 * KiB)
#define SAIL_R52_UART0_BASE         0x09000000
#define SAIL_R52_UART0_SIZE         (4 * KiB)
#define SAIL_R52_CAN0_BASE          0x0a000000
#define SAIL_R52_CAN0_SIZE          (64 * KiB)
#define SAIL_R52_CAN1_BASE          0x0a010000
#define SAIL_R52_CAN1_SIZE          (64 * KiB)
#define SAIL_R52_ETH_BASE           0x0a020000
#define SAIL_R52_ETH_SIZE           (4 * KiB)
#define SAIL_R52_SHARED_SRAM_BASE   0x10000000
#define SAIL_R52_SHARED_SRAM_SIZE   (1 * MiB)
#define SAIL_R52_SYSTEM_RAM_BASE    0x20000000
#define SAIL_R52_SYSTEM_RAM_SIZE    (128 * MiB)
#define SAIL_R52_GICD_BASE          0xf0000000
#define SAIL_R52_GICD_SIZE          (64 * KiB)
#define SAIL_R52_GICR_BASE          0xf0100000
#define SAIL_R52_GICR_SIZE          (1 * MiB)

/* Number of implemented SPI lines (INTID 32..95). */
#define SAIL_R52_NUM_SPIS           64

/* SPI allocation for reference board peripherals. */
#define SAIL_R52_UART0_SPI          0
#define SAIL_R52_CAN0_SPI           1
#define SAIL_R52_CAN1_SPI           2
#define SAIL_R52_ETH_SPI            3

#endif /* HW_ARM_SAIL_R52_H */
