/*
 * Auto-vSoC v1 SoC composition object
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#ifndef HW_ARM_AUTOVSOC_V1_SOC_H
#define HW_ARM_AUTOVSOC_V1_SOC_H

#include "hw/core/sysbus.h"
#include "hw/arm/autovsoc/autovsoc-dsu120ae.h"
#include "hw/arm/autovsoc/autovsoc-safety-island.h"
#include "hw/arm/autovsoc/autovsoc-m85-domain.h"
#include "hw/char/pl011.h"
#include "hw/misc/autovsoc-mailbox.h"
#include "hw/misc/autovsoc-sysctrl.h"
#include "hw/misc/autovsoc-otp.h"
#include "hw/misc/autovsoc-trng.h"
#include "hw/misc/autovsoc-secdebug.h"
#include "hw/misc/autovsoc-hsm.h"
#include "hw/misc/autovsoc-bootctrl.h"
#include "hw/misc/autovsoc-video.h"
#include "hw/misc/autovsoc-dma-fabric.h"
#include "hw/misc/autovsoc-rport.h"
#include "qom/object.h"

#define TYPE_AUTOVSOC_V1_SOC "autovsoc-v1-soc"
OBJECT_DECLARE_SIMPLE_TYPE(AutoVSocV1State, AUTOVSOC_V1_SOC)

struct AutoVSocV1State {
    SysBusDevice parent_obj;

    AutoVSocDsu120ae dsu;
    AutoVSocSafetyIsland safety;
    AutoVSocM85Domain scp;
    AutoVSocM85Domain sec;

    MemoryRegion boot_rom;
    MemoryRegion sec_boot_rom;

    PL011State uart0;
    PL011State uart1;
    AutoVSocV1Mailbox mailbox;
    AutoVSocV1Sysctrl sysctrl;
    AutoVSocOtpState otp;
    AutoVSocTrngState trng;
    AutoVSocSecdebugState secdebug;
    AutoVSocHsmState hsm;
    AutoVSocBootctrlState bootctrl;
    AutoVSocCsiState csi;
    AutoVSocIspState isp;
    AutoVSocLdcState ldc;
    AutoVSocDpuState dpu;
    AutoVSocDmaFabric dma_fabric;
    AutoVSocRport rport;

    char *secure_backend;
    char *video_backend;
    char *rport_socket;
    char *power_model;
    bool sc_secure;
    bool sc_video;

    DeviceState *dma;
    DeviceState *canfd;
    DeviceState *eth;
    DeviceState *i2c0;
    DeviceState *spi0;
    DeviceState *gpio0;
    DeviceState *timer0;
    DeviceState *wdt0;
    DeviceState *safety_timer;
    DeviceState *safety_wdt;
    DeviceState *scp_timer;
    DeviceState *scp_wdt;
    DeviceState *sec_timer;
};

#endif /* HW_ARM_AUTOVSOC_V1_SOC_H */
