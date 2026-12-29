/* SPDX-License-Identifier: GPL-2.0-or-later */
/*
 * SAIL-R52 bare-metal startup, exception vectors and timer IRQ handler.
 *
 * Cortex-R52 implements EL2 without EL3, so QEMU resets it into AArch32
 * HYP mode. Drop to SVC (EL1) before running the C payload.
 *
 * Shared SRAM layout used here:
 *   0x10000000..0x1003ffff  four 64 KiB SVC stacks
 *   0x10040000..0x10040fff  shared control block
 *   0x10050000..0x1005ffff  four 16 KiB IRQ stacks
 */

    .syntax unified
    .arm

    .section .vectors, "ax"
    .global _start
_start:
    b reset_handler
    b hang
    b hang
    b hang
    b hang
    b hang
    b irq_handler
    b hang

    .section .text
    .arm

reset_handler:
    mrs r0, cpsr
    and r0, r0, #0x1f
    cmp r0, #0x1a              @ HYP mode?
    bne svc_entry

    ldr r0, =0x1d3            @ SVC mode, A/I/F masked, ARM state
    msr spsr_cxsf, r0
    adr r1, svc_entry
    msr elr_hyp, r1
    eret

svc_entry:
    mrc p15, 0, r0, c0, c0, 5  @ MPIDR
    and r4, r0, #0xff          @ core id

    add r1, r4, #1
    lsl r1, r1, #16
    ldr r2, =0x10000000
    add sp, r2, r1             @ SVC stack top

    cps #0x12                  @ IRQ mode
    add r1, r4, #1
    lsl r1, r1, #14
    ldr r2, =0x10050000
    add sp, r2, r1             @ IRQ stack top
    cps #0x13                  @ back to SVC

    mov r0, r4
    bl main
    b hang

hang:
    wfi
    b hang

irq_handler:
    sub lr, lr, #4
    push {r0-r3, r12, lr}

    mrc p15, 0, r0, c12, c12, 0  @ ICC_IAR1_EL1
    cmp r0, #30                  @ ARCH_TIMER_NS_EL1_IRQ (PPI 30)
    bne 1f

    mov r1, #0
    mcr p15, 0, r1, c14, c2, 1   @ CNTP_CTL = 0 (disable timer)
    ldr r1, =0x10040020          @ shared->timer_irq
    mov r2, #1
    str r2, [r1]

1:
    mcr p15, 0, r0, c12, c12, 1  @ ICC_EOIR1_EL1
    ldmia sp!, {r0-r3, r12, pc}^
