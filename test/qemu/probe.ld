/* SPDX-License-Identifier: GPL-2.0 */
/*
 * Partial link (ld -r) for the Emu68 ELF loader: one RO section that starts
 * with the entry code (Emu68 jumps to the start of the RO area), one RW
 * section, one BSS section.
 */
SECTIONS
{
	.text : {
		*(.text.entry)
		*(.text .text.*)
		*(.rodata .rodata.*)
	}
	.data : { *(.data .data.*) }
	.bss : { *(.bss .bss.*) *(COMMON) }
	/DISCARD/ : { *(.comment) *(.note.*) }
}
