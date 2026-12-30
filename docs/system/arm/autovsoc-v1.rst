Auto-vSoC v1 Machine (``autovsoc-v1``)
======================================

``autovsoc-v1`` is a heterogeneous functional machine modelling the
Auto-vSoC v1 platform from ``AutovSoC_v1_QEMU_SystemC_Simulation_Spec_v0.5``:
two Cortex-A720AE, two Cortex-R52 and two independent Cortex-M85 processors
(SCP and Secure Island Security Processor). The NPU is not modelled.

This is a functional model: no cycle-accurate timing, bandwidth, power or
security-certification claims.

CPU domains
-----------

.. list-table::
   :header-rows: 1

   * - Domain
     - CPUs
     - QOM type
     - Notes
   * - Application (``dsu``)
     - 2x Cortex-A720AE
     - ``cortex-a720ae-arm-cpu``
     - mp-affinity 0, 1; GICv3 first-cpu-index 0
   * - Safety Island (``safety``)
     - 2x Cortex-R52
     - ``cortex-r52-arm-cpu``
     - mp-affinity 2, 3; GICv3 first-cpu-index 2
   * - System Control (``scp``)
     - 1x Cortex-M85
     - ``cortex-m85-arm-cpu``
     - own ``TYPE_ARMV7M`` container/NVIC; VTOR 0x0
   * - Secure Island (``sec``)
     - 1x Cortex-M85
     - ``cortex-m85-arm-cpu``
     - own ``TYPE_ARMV7M`` container/NVIC; VTOR 0x04200000

Each domain has its own CPU ``MemoryRegion`` view: an alias of system memory
at priority -1 plus a 512 KiB boot alias at address 0 to the domain's SRAM
(the Secure Island boots from its secure boot ROM via VTOR instead). The
non-SEC views deny the Secure Island SRAM window (functional firewall).
CPUs share the system ``AddressSpace``; isolation is functional, not a
security boundary.

Cortex-M85 in QEMU has no PACBTI (``ID_ISAR5`` reports no PACBTI) and no
TCM model; the TCM window is left unmapped.

Memory map
----------

.. list-table::
   :header-rows: 1

   * - Region
     - Base
     - Size
   * - Boot ROM (read-only ROM)
     - ``0x0000_0000``
     - 512 KiB
   * - Application SRAM
     - ``0x0100_0000``
     - 4 MiB
   * - Safety SRAM
     - ``0x0200_0000``
     - 2 MiB
   * - SCP SRAM
     - ``0x0300_0000``
     - 1 MiB
   * - Secure-Island SRAM
     - ``0x0400_0000``
     - 1 MiB
   * - Secure Boot ROM (read-only ROM)
     - ``0x0420_0000``
     - 512 KiB
   * - System controller (sysctrl 4K, bootctrl @0x8000)
     - ``0x1000_0000``
     - 64 KiB
   * - Inter-domain mailbox
     - ``0x1001_0000``
     - 64 KiB
   * - AP GICv3 distributor / redistributor
     - ``0x1100_0000`` / ``0x110A_0000``
     - 64 KiB / 2x128 KiB
   * - SMMUv3 (``arm-smmuv3``, PCIe + platform SID 0..4)
     - ``0x1200_0000``
     - 128 KiB
   * - Safety GICv3 distributor / redistributor
     - ``0x1300_0000`` / ``0x130A_0000``
     - 64 KiB / 2x128 KiB
   * - UART0 / UART1 (PL011)
     - ``0x2000_0000`` / ``0x2001_0000``
     - 64 KiB each
   * - CAN-FD (``xlnx.versal-canfd``)
     - ``0x2010_0000``
     - 64 KiB
   * - Ethernet (``lan9118``)
     - ``0x2020_0000``
     - 64 KiB
   * - I2C0 (``designware-i2c``)
     - ``0x2030_0000``
     - 64 KiB
   * - SPI0 (``pl022``)
     - ``0x2040_0000``
     - 64 KiB
   * - GPIO (``pl061``)
     - ``0x2050_0000``
     - 64 KiB
   * - Timer (``sp804``)
     - ``0x2060_0000``
     - 64 KiB
   * - Watchdog (``sbsa-gwdt``)
     - ``0x2070_0000``
     - 64 KiB
   * - Domain timers/WDTs (Safety/SCP/SEC) and DMA fabric
     - ``0x2080_0000``..``0x2085_0000``
     - 64 KiB each
   * - DMA (``pl080``)
     - ``0x2100_0000``
     - 64 KiB
   * - CSI / ISP / LDC / DPU
     - ``0x2200_0000``..``0x2300_0000``
     - 64 KiB each
   * - HSM / OTP / TRNG / secdebug
     - ``0x2400_0000``..``0x2430_0000``
     - 64 KiB each
   * - PCIe host bridge (GPEX MMIO / ECAM / PIO)
     - ``0x3000_0000`` / ``0x4000_0000`` / ``0x5000_0000``
     - 16 MiB / 256 MiB / 64 KiB
   * - System DRAM
     - ``0x8000_0000``
     - 1 GiB default (``-m``)

Interrupt map
-------------

* AP GICv3 (first-cpu-index 0, num-irq 96): SPI 0 UART0, 1 CAN-FD, 2 Ethernet,
  3 I2C, 4 SPI, 5 GPIO, 6 DMA, 7 timer, 8 watchdog, 9 CSI, 10 ISP, 11 LDC,
  12 DPU, 13 mailbox, 15 security alert, 16-19 SMMUv3
  (evtq, priq, cmd_sync, gerror), 20 DMA fabric denied-access fault,
  21-24 GPEX PCIe INTA..INTD.
* Safety GICv3 (first-cpu-index 2, num-irq 96): SPI 0 mailbox, 1 timer,
  2 watchdog, 3 security alert (SPI 4 unused).
* SCP M85 NVIC: 0 UART1, 1 mailbox, 2 timer, 3 watchdog, 4 security alert,
  5 boot result (NVIC 6 unused).
* SEC M85 NVIC: 0 HSM done, 1 HSM error, 2 security alert, 3 TRNG,
  4 secure debug, 5 timer, 6 mailbox, 7 boot control.
* There is no separate HSM status IRQ; HSM status is polled via the HSM MMIO
  registers and the alert line is fanned out. HSM alert is fanned out with
  ``split-irq`` to AP/Safety/SCP/SEC; boot controller failure IRQ is fanned
  out to SCP and SEC.
* GPEX legacy PCIe INTx INTA..INTD are wired to AP GICv3 SPI 21..24
  (INTID 53..56); PCIe MSI/ITS is not modeled.

Reset domains
-------------

``autovsoc-v1-sysctrl`` (``0x1000_0000``) exposes ``DOMAIN_RESET`` W1S bits:
APP (0), SAFETY (1), SCP (2), SEC (3), SEC_ENGINE (4), SYSTEM (5).
``SCP_RESET`` does not reset the Secure Island; ``SECURE_RESET`` clears HSM
volatile state/keys and bootctrl volatile configuration/result but preserves
OTP fuses, lifecycle state and the rollback counter; ``SEC_ENGINE`` resets only
the HSM engine.

``autovsoc-v1-sysctrl`` also exposes a functional power/clock model:
``CLOCK_ENABLE``/``CLOCK_STATUS`` (``0x08``/``0x0C``), ``POWER_ENABLE``
(``0x10``, bits 0..6 APP/SAFETY/SCP/SEC/SEC_ENGINE/VIDEO/DMA_FABRIC),
``POWER_STATUS`` (``0x14`` = ``POWER_ENABLE & CLOCK_ENABLE[6:0]``),
sticky ``POWER_FAULT`` (``0x18``) and ``POWER_FAULT_CLEAR`` (``0x1C`` W1C).
Machine property ``power-model=legacy|strict`` (default ``legacy``):
in ``strict`` mode ``DOMAIN_RESET`` bits 0..4 are skipped and recorded as
``POWER_FAULT`` if the domain is not ready (clock enabled + power requested);
``SYSTEM`` is always allowed. ``CLOCK_ENABLE`` keeps the full 32-bit legacy
mirror behavior at ``0x0C``.

Devices
-------

* Secure Island: ``autovsoc-otp`` (write-once fuse array, always QEMU).
  HSM (SHA-256, HMAC-SHA256, AES-128/256-CTR, AES-CMAC, ECDSA P-256, internal
  key slots), TRNG, secdebug (lifecycle OPEN/PROVISIONED/LOCKED/RMA) and
  bootctrl (image signature/rollback/lifecycle verification) are SystemC TLM
  modules served by the common ``autovsoc-cosim`` process through the
  ``autovsoc-rport`` remote-port bridge; QEMU exposes MMIO proxy windows and
  forwards IRQ wires.
* Video/display: ``autovsoc-csi`` (two virtual camera sources, deterministic
  pattern) and ``autovsoc-dpu`` (two planes, RGB888/ARGB8888, QEMU console
  scanout) are QEMU natives; ISP (pass-through, RGB888->ARGB8888) and LDC
  (identity and radial bilinear correction) are SystemC TLM modules served by
  the same ``autovsoc-cosim`` process.
* PCIe/SMMU: GPEX PCIe host bridge (ECAM/MMIO/PIO) with an ``iommu-testdev``
  endpoint and the official ``arm-smmuv3`` (stage nested). GPEX legacy INTx
  outputs INTA..INTD are connected to AP GICv3 SPI 21..24 (INTID 53..56);
  PCIe MSI/ITS is not modeled. The same SMMUv3 instance exposes platform
  AddressSpaces for internal masters with fixed StreamIDs: PL080=0, CSI=1,
  ISP=2, LDC=3, DPU=4 (``platform_masters=true`` QOM property; PCIe endpoint
  SID remains its BDF 0x0008).
* DMA fabric (``autovsoc-dma-fabric``): per-master AddressSpace relay and
  config/fault register window at ``0x2085_0000`` for PL080/CSI/ISP/LDC/DPU.
  Each master's relay forwards through its SMMUv3 platform AddressSpace
  (pass-through when SMMU disabled). Denied accesses set sticky
  FAULT_STATUS/FAULT_ADDR/FAULT_MASTER (W1C FAULT_CLEAR) and raise AP SPI 20;
  denied read returns 0 and denied write is dropped without memory corruption.

Usage
-----

.. code-block:: bash

   qemu-system-aarch64 -M autovsoc-v1 -nographic
   qemu-system-aarch64 -M autovsoc-v1 -S -s -display none   # GDB stub
   qemu-system-aarch64 -M autovsoc-v1,power-model=strict -nographic

SystemC TLM bridge (mandatory for secure and ISP/LDC windows):

.. code-block:: bash

   # HSM/TRNG/secdebug/bootctrl (and ISP/LDC) are implemented in SystemC and
   # served by the common autovsoc-cosim process over remote-port.  QEMU
   # listens on the unix socket (created at machine realize; default
   # /tmp/autovsoc-rport-<qemu-pid>.sock) and waits for the SystemC client on
   # the first access to a SystemC-backed window.
   qemu-system-aarch64 -M autovsoc-v1 \
       -machine rport-socket=/tmp/autovsoc-rport.sock \
       -nographic &
   /path/to/autovsoc-cosim /tmp/autovsoc-rport.sock

Testing
-------

.. code-block:: bash

   ninja -C build-aarch64
   meson test -C build-aarch64 --print-errorlogs qtest-aarch64/autovsoc-v1-test

Model fidelity and limitations
------------------------------

QEMU native: PL011, xlnx.versal-canfd, lan9118, designware-i2c, pl022,
pl061, sp804, sbsa-gwdt, pl080, arm-gicv3, armv7m/nvic.
QEMU custom functional: autovsoc domain devices, mailbox, sysctrl, OTP, CSI,
DPU, DMA fabric, remote-port bridge.
SystemC TLM (mandatory via ``autovsoc-cosim``): HSM/SHA/AES/ECDSA/KeyVault,
TRNG, secdebug, bootctrl, ISP, LDC.

* The QEMU-native duplicates of HSM/TRNG/secdebug/bootctrl/ISP/LDC were
  removed; those windows are remote-port proxies to SystemC.  The bridge
  implements the legacy remote-port v4.x busaccess layout (no extended
  caps/ATS). SystemC ISP/LDC DMA is routed through the DMA fabric via master
  ids 2/3; reset domains propagate reset notifications to connected SystemC
  modules (notifications before the first client connection are not queued).
* Boot ROM and Secure Boot ROM are read-only ``MemoryRegion`` ROMs: host
  images are preloaded (for example with ``-device loader,file=...,addr=...,
  force-raw=on``), guest writes are rejected. The default Secure Boot ROM
  contains a small Thumb self-loop reset image written by the host model.
* No NPU (deferred from v1).
* No TCM model for Cortex-M85; ``0x0410_0000`` window unmapped.
* SMMUv3 covers PCIe DMA masters through GPEX and platform DMA masters via
  fixed platform StreamIDs (POC; stage-1/S2/nested translation and fault
  verified in ``platform-smmu``; platform MAP notifiers unsupported and
  ATS/PRI remain PCI-only). The DMA fabric abstraction remains the default
  policy layer in front of SMMUv3.
* HSM crypto is implemented in SystemC using OpenSSL (including ECDSA P-256);
  OTP and all other non-SystemC devices remain QEMU-native.
* No cycle-accurate timing, bandwidth, power, physical PHY or security
  certification claims.
