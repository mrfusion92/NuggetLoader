/* SPDX-License-Identifier: GPL-2.0 */
/*
 * NuggetLoader link map: 512 KB ROM at 0xE00000, data and stack in chip RAM.
 * Chip RAM use (the minimum A500 has 512 KB): 0x1000 up: .data, .bss
 * (screen, copper list, vector table); stack below 0x80000.
 */
OUTPUT_FORMAT("elf32-m68k")
ENTRY(_reset)

MEMORY
{
	rom  (rx)  : ORIGIN = 0x00e00000, LENGTH = 512K - 24
	chip (rwx) : ORIGIN = 0x00001000, LENGTH = 0x7f000
}

SECTIONS
{
	.text : {
		KEEP(*(.rom.header))
		*(.text .text.*)
		*(.rodata .rodata.*)
		. = ALIGN(4);
	} > rom

	.data : {
		_data_start = .;
		*(.data .data.*)
		. = ALIGN(4);
		_data_end = .;
	} > chip AT > rom
	_data_load = LOADADDR(.data);

	.bss (NOLOAD) : {
		_bss_start = .;
		*(.bss .bss.*) *(COMMON)
		. = ALIGN(4);
		_bss_end = .;
	} > chip

	_stack_top = 0x00080000;

	/DISCARD/ : { *(.comment) *(.note.*) *(.eh_frame) }
}
