SAIL-R52 Safety Island Reference Platform (``sail-r52-ref``)
============================================================

The ``sail-r52-ref`` machine models a standalone four-core Cortex-R52
Safety Island reference platform with automotive communication
interfaces. It is intended for bare-metal firmware development and for
validating reusable SAIL-R52 subsystem integration.

The machine contains:

- four Cortex-R52 CPU instances using QEMU's TCG ``cortex-r52`` model
- a GICv3 interrupt controller (distributor, four redistributors and
  the AArch32 CPU interface)
- 1 MiB of island shared SRAM
- 256 KiB of boot memory at address ``0x00000000``
- 128 MiB of system RAM at address ``0x20000000``
- a PL011 UART0 debug console
- two Xilinx Versal CAN FD controllers (CAN0 and CAN1)
- one SMSC LAN9118 Ethernet MAC with an internal PHY model
- the Cortex-R52 architectural generic timer, wired to the GIC PPIs

QOM hierarchy
-------------

The reusable subsystem is separated from the standalone board:

``sail-r52-island``
  Reusable Safety Island device. It owns the ``sail-r52-cluster`` child,
  the GICv3 instance and the shared SRAM. It has a ``memory-region`` link
  property which supplies the address-space container into which the
  island maps its memory and interrupt controller; the same container is
  used as the CPU memory space. The island contains no CAN or Ethernet
  hardware and has no dependency on the board's communication devices.

``sail-r52-cluster``
  Reusable quad-core cluster device. It creates four ``cortex-r52`` CPU
  objects with distinct MPIDR affinities (``Aff0`` 0, 1, 2 and 3). The
  cluster has a ``memory`` link property used as the CPU memory space.

The reference board adds the board-level boot memory, system RAM, UART0,
CAN0/CAN1 and Ethernet MAC around the reusable island, and connects their
interrupts through the island's SPI inputs. A larger SoC model can
instantiate ``sail-r52-island`` directly, link its ``memory-region`` to
the SoC address-space container, route external SPIs through the island,
and attach its own CAN/Ethernet subsystem without modifying the CPU
cluster implementation.

Memory map
----------

==================== =========== ========================================
Address              Size        Component
==================== =========== ========================================
``0x00000000``       256 KiB     Boot memory (RAM-backed)
``0x09000000``       4 KiB       UART0 (PL011)
``0x0A000000``       64 KiB      CAN0 (Versal CAN FD; 0x5300 bytes)
``0x0A010000``       64 KiB      CAN1 (Versal CAN FD; 0x5300 bytes)
``0x0A020000``       4 KiB       Ethernet MAC (LAN9118; 0x100 bytes)
``0x10000000``       1 MiB       SAIL-R52 island shared SRAM
``0x20000000``       128 MiB     System RAM (``-m`` changes this size)
``0xF0000000``       64 KiB      GICv3 distributor
``0xF0100000``       1 MiB       GICv3 redistributors (4 x 128 KiB)
==================== =========== ========================================

The CAN and Ethernet slots are page-aligned address reservations; the
actual MemoryRegion sizes are those created by the reused QEMU devices
(``0x5300`` bytes for each Versal CAN FD controller and ``0x100`` bytes
for the LAN9118). No custom register layouts are defined by the board.

All four CPUs share the same flat physical address space. TCM is not
modelled: QEMU's ``cortex-r52`` CPU reports no TCM regions and its
implementation-defined TCM region registers are RAZ. No external SRAM
range is presented as TCM.

Interrupt map
-------------

The GICv3 implements 64 SPIs (INTID 32..95), SGIs 0..15 and the
architectural PPIs used by each Cortex-R52:

============= ================================================
Interrupt(s)  Use
============= ================================================
SGI 0..15     Software generated interrupts
PPI 23        Virtual PMU interrupt
PPI 25        GICv3 maintenance interrupt
PPI 26        Non-secure EL2 physical timer (``CNTHP``)
PPI 27        Virtual timer (``CNTV``)
PPI 30        Non-secure EL1 physical timer (``CNTP``)
SPI 0 (ID 32) UART0 combined interrupt
SPI 1 (ID 33) CAN0 interrupt
SPI 2 (ID 34) CAN1 interrupt
SPI 3 (ID 35) Ethernet MAC interrupt
SPI 4..63     Reserved / unimplemented
============= ================================================

The GICv3 is instantiated without security extensions (single security
state, ``GICD_CTLR.DS=1``) because Cortex-R52 has EL2 but no EL3. LPIs
and ITS are not modelled.

Communication devices
---------------------

CAN FD
""""""

CAN0 and CAN1 use QEMU's reusable SysBus ``xlnx.versal-canfd`` model
(Xilinx Versal CAN FD register interface, 25 MHz reference clock via the
``ext_clk_freq`` property). The model supports classic CAN and CAN FD
frames, loopback mode, acceptance filters, TX/RX FIFOs, error status /
error counter registers and a level-sensitive interrupt line.

By default the board creates one internal QEMU ``can-bus`` object and
connects both controllers to it, so CAN0 and CAN1 can exchange frames
without any host setup. Two machine properties allow replacing that
default for host or multi-bus integration:

``canbus0``
  Link to an external ``can-bus`` object for CAN0.
``canbus1``
  Link to an external ``can-bus`` object for CAN1.

To put both controllers on an external bus and bridge it to a Linux
SocketCAN interface (for example a host ``vcan0`` or physical ``can0``):

.. code-block:: sh

   qemu-system-arm -M sail-r52-ref -smp 4 -nographic \
       -object can-bus,id=canbus \
       -object can-host-socketcan,id=canhost0,if=can0,canbus=canbus \
       -machine canbus0=canbus -machine canbus1=canbus \
       -kernel sail-r52-smoke.elf

The host interface must be configured independently (for example
``ip link set can0 up type can bitrate 1000000``). CAN FD frames are
forwarded to SocketCAN when the host interface supports CAN FD; CAN
bitrate and bit-timing are not propagated between the host and the
emulated controllers. If only one of ``canbus0``/``canbus1`` is supplied,
the other controller remains on the internal bus.

Ethernet
""""""""

The Ethernet MAC is QEMU's reusable SysBus ``lan9118`` model (SMSC
LAN9118/LAN9220-compatible MAC with an internal PHY model, 256-byte
MMIO register window and one interrupt line). It uses the standard QEMU
NIC/NetClient model, so it works with QEMU network backends such as
socket, stream, dgram, tap or user-mode slirp networking when those
backends are built.

Host backends are attached with the standard ``-nic`` option, for
example a socket backend:

.. code-block:: sh

   qemu-system-arm -M sail-r52-ref -smp 4 -nographic \
       -nic socket,fd=3,model=lan9118 \
       -kernel sail-r52-smoke.elf

When QEMU is built with libslirp, user-mode networking can be selected
with ``-nic user,model=lan9118``. The LAN9118 model provides an internal
PHY loopback mode and a TX/RX FIFO; it has no DMA engine, no hardware
checksum offload (unlike LAN9220) and no TSN/automotive Ethernet
features. Physical transceivers, PHY timing and link negotiation timing
are not modelled.

Reset, clocks and configuration notes
"""""""""""""""""""""""""""""""""""""

- CAN0/CAN1: ``ext_clk_freq`` is 25 MHz; the controllers enter
  configuration mode when ``SOFTWARE_RESET_REGISTER.CEN`` is cleared,
  and software reset is triggered by ``SOFTWARE_RESET_REGISTER.SRST``.
- LAN9118: device reset is triggered by ``HW_CFG.SRST`` or QEMU system
  reset; the model's PHY loopback is controlled through the MII
  management registers.
- QEMU system reset resets the CPUs, GIC, UART, CAN controllers and
  Ethernet MAC through the standard device reset framework.
- All communication interrupts are active-high level inputs to the GIC
  SPI 1..3 lines.

Usage
-----

Bare-metal firmware is loaded with ``-kernel``; ELF binaries are
recommended so that the ELF entry point is used:

.. code-block:: sh

   qemu-system-arm \
       -M sail-r52-ref \
       -smp 4 \
       -nographic \
       -semihosting-config enable=on \
       -kernel sail-r52-smoke.elf

``-smp 4`` is the default and required topology (``min_cpus`` and
``max_cpus`` are both 4). Only the ``cortex-r52`` CPU model is accepted.
All four CPUs are released together at the loaded ELF entry point on
reset; firmware selects its per-core path from ``MPIDR``. PSCI is not
used. QEMU's standard system reset resets the CPUs and devices.

Firmware smoke test
-------------------

A bare-metal multicore smoke test is provided in
``tests/tcg/arm/sail-r52-ref/``. It verifies per-core ``MPIDR``
identification, UART0 output, shared SRAM and system RAM access from all
cores, LDREX/STREX synchronization, a GICv3 generic timer PPI 30
interrupt, CAN0/CAN1 classic and CAN FD frame exchange with SPI 1/2
interrupt routing, and Ethernet MAC register access plus a loopback
packet TX/RX with SPI 3 interrupt routing.

Build it with an Arm bare-metal toolchain, for example:

.. code-block:: sh

   make -C tests/tcg/arm/sail-r52-ref CROSS_COMPILE=arm-none-eabi-

or with Clang/LLD:

.. code-block:: sh

   make -C tests/tcg/arm/sail-r52-ref \
       CC="clang --target=arm-none-eabi" \
       LDFLAGS="-nostdlib -Wl,-T,sail-r52-smoke.ld -Wl,--build-id=none -fuse-ld=lld"

Run it with:

.. code-block:: sh

   qemu-system-arm \
       -M sail-r52-ref \
       -smp 4 \
       -nographic \
       -semihosting-config enable=on \
       -kernel tests/tcg/arm/sail-r52-ref/sail-r52-smoke.elf

Expected console output (the four ``CPU<n>: Started`` lines are printed
by the cores and may appear in any order):

.. code-block:: text

   SAIL-R52 Reference Platform
   ---------------------------

   CPU0: Started
   CPU1: Started
   CPU2: Started
   CPU3: Started

   Memory: Initialized
   Interrupt Controller: Initialized
   UART0: Initialized
   CAN0/CAN1: Initialized
   Ethernet: Initialized

   SAIL-R52 initialization complete.

The firmware exits through Arm semihosting ``SYS_EXIT``; QEMU returns
exit status 0 on success and non-zero on a firmware-detected failure.

QTest
-----

``tests/qtest/sail-r52-test.c`` verifies machine registration, four
unique Cortex-R52 CPUs, QOM hierarchy and MPIDR affinities, the memory
map, UART MMIO registers and console output, GICv3 topology and UART0
SPI routing, system reset, CAN register access and error/config mode
behavior, CAN classic and CAN FD frame transfer over the internal and
external CAN buses (including SPI 1/2 interrupt routing), Ethernet MAC
register access and SPI 3 interrupt routing, Ethernet loopback packet
TX/RX and Ethernet host socket-netdev TX/RX. After building QEMU for
``arm-softmmu``:

.. code-block:: sh

   QTEST_QEMU_BINARY=./qemu-system-arm \
       ./tests/qtest/sail-r52-test

The test is also registered in the arm QTest set when
``CONFIG_SAIL_R52_REF`` is enabled.

Known limitations (SAIL-R52 Base v0.1 revision)
-----------------------------------------------

- TCG only. The machine uses QEMU's existing ``cortex-r52`` CPU model,
  which implements Armv8-R AArch32, PMSAv8, EL2, the generic timer and
  GICv3 system-register access. QEMU's Cortex-R52 model does not model
  TCM, ECC, MBIST/LBIST, cache maintenance details beyond its existing
  implementation, or a performance monitoring unit.
- No EL3, TrustZone, TF-A, U-Boot, Linux or UEFI boot support is
  provided or claimed for this board. The boot path is AArch32 bare-metal
  ELF firmware loaded through QEMU's existing ``arm_load_kernel()``.
- There is no generated device tree and no memory-mapped timer; the
  Cortex-R52 architectural generic timer is used.
- Boot memory is backed by RAM (writable in the model) rather than a
  read-only ROM.
- The CAN FD controllers use the Versal CAN FD register interface, not a
  specific automotive Safety Island CAN IP. The QEMU model does not inject
  bus-off/error frames or model transceiver/bit-timing behavior; error
  status and error-counter registers are provided by the reused model.
- The LAN9118 Ethernet MAC is a legacy 10/100 MAC model. It does not
  model physical transceivers, PHY timing, TSN, automotive Ethernet or
  hardware checksum offload.
- SocketCAN host bridging requires a Linux host with a CAN/vcan
  interface; user-mode Ethernet networking requires QEMU to be built
  with libslirp.
- Not implemented by design in this phase: ECC, MBIST, LBIST, Safety
  Manager, watchdog, lockstep and DMA. The island shared SRAM is a single
  shared region; per-core private local memory is not modelled.
- The machine is not versioned yet; future QEMU changes may alter its
  behaviour without a ``sail-r52-ref-x.y`` compatibility alias.
