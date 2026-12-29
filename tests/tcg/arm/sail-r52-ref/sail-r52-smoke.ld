/* SPDX-License-Identifier: GPL-2.0-or-later */
/*
 * Link the SAIL-R52 smoke firmware into the 256 KiB boot memory at 0x0.
 * Per-core stacks and the shared control block live in the island's
 * 1 MiB shared SRAM at 0x10000000.
 */
OUTPUT_ARCH(arm)
ENTRY(_start)

SECTIONS
{
    . = 0x00000000;

    .vectors : {
        *(.vectors)
    }

    .text : {
        *(.text*)
    }

    .rodata : {
        *(.rodata*)
    }

    .data : {
        *(.data*)
    }

    .bss : {
        *(.bss*)
        *(COMMON)
    }

    /DISCARD/ : {
        *(.ARM.exidx*)
        *(.ARM.attributes)
    }
}
