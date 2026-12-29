Auto-vSoC v1 Reference Machine (``autovsoc-v1-ref``)
====================================================

``autovsoc-v1-ref`` is a heterogeneous functional machine modelling the
Auto-vSoC v1 platform from ``AutovSoC_v1_QEMU_SystemC_Simulation_Spec_v0.3``:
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
     - mp-affinity 0, 1; separate application SRAM view
   * - Safety Island (``safety``)
     - 2x Cortex-R52
     - ``cortex-r52-arm-cpu``
     - mp-affinity 2, 3; separate safety SRAM view
   * - System Control (``scp``)
     - 1x Cortex-M85
     - ``cortex-m85-arm-cpu``
     - own ``TYPE_ARMV7M`` container and NVIC; VTOR 0x0
   * - Secure Island (``sec``)
     - 1x Cortex-M85
     - ``cortex-m85-arm-cpu``
     - own ``TYPE_ARMV7M`` container and NVIC; VTOR 0x04200000
       (secure boot ROM)

Each domain has its own CPU ``MemoryRegion`` view: an alias of system memory
at priority -1 plus a 512 KiB boot alias at address 0 to the domain's SRAM
(the Secure Island uses its secure boot ROM via VTOR instead). CPUs share
the system ``AddressSpace``; isolation is functional, not a security
boundary.

Cortex-M85 in QEMU has no PACBTI (``ID_ISAR5`` reports no PACBTI) and no
TCM model; the TCM window is left unmapped.

Memory map (implemented so far)
-------------------------------

.. list-table::
   :header-rows: 1

   * - Region
     - Base
     - Size
   * - Boot ROM (RAM-backed)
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
   * - Secure Boot ROM (RAM-backed)
     - ``0x0420_0000``
     - 512 KiB
   * - UART0 (PL011)
     - ``0x2000_0000``
     - 64 KiB window
   * - System DRAM
     - ``0x8000_0000``
     - 1 GiB default (``-m``)

The interrupt controllers, mailbox, system controller, peripherals, Secure
Island devices and video/display blocks are added by the later plan phases.

Usage
-----

.. code-block:: bash

   qemu-system-aarch64 -M autovsoc-v1-ref -nographic

Known limitations
-----------------

* No interrupt controllers, mailbox, system controller, CAN/Ethernet,
  HSM/OTP/TRNG, or CSI/ISP/LDC/DPU in this phase.
* No SystemC/TLM co-simulation in v1.
* No TCM model for Cortex-M85; no NPU; no cycle-accurate timing.
