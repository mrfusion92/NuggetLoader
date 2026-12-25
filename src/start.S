/* SPDX-License-Identifier: GPL-2.0 */
/*
 * NuggetLoader: ROM header, reset entry and exception stubs.
 *
 * The ROM is the first half of a 1 MB image, the user's Kickstart is the second. Emu68 maps this half at 0xE00000
 * (and 0xF00000), and its overlay shows it at 0 after a reset: the first two longwords are SSP and PC.
 */
#include "hw.h"

	.section .rom.header, "ax"
	.globl	_rom_start
_rom_start:
	.word	0x1114			/* 512 KB ROM marker (SSP high word at reset) */
	jmp	_reset			/* 0x4EF9 + address: the reset PC is the address */
	.word	0x0000, 0xffff		/* like Kickstart: diag pattern */
	.word	0, 1			/* version 0, revision 1 */
	.word	0, 1
	.long	_rom_start		/* ROM base, for tools that look */
	.ascii	"NuggetLoader\0"
	.balign	4

	.text
	.globl	_reset
_reset:
	move.w	#0x2700, %sr

	/* CIA-A port A: bit 0 OVL off (chip RAM at 0), bit 1 LED off */
	move.b	#0x03, CIAA_DDRA
	move.b	#0x02, CIAA_PRA

	/* Silence the chipset: interrupts, requests, DMA */
	lea	CUSTOM, %a6
	move.w	#0x7fff, INTENA(%a6)
	move.w	#0x7fff, INTREQ(%a6)
	move.w	#0x7fff, INTREQ(%a6)
	move.w	#0x7fff, DMACON(%a6)
	move.w	#0x0444, COLOR00(%a6)	/* stage 1: grey, CPU alive */

	/* CIAs: no interrupts, timers stopped */
	move.b	#0x7f, CIAA_ICR
	move.b	#0x7f, CIAB_ICR
	clr.b	CIAA_CRA
	clr.b	CIAA_CRB
	clr.b	CIAB_CRA
	clr.b	CIAB_CRB

	/* 68040 caches off, no transparent translation */
	moveq	#0, %d0
	movec	%d0, %cacr
	movec	%d0, %itt0
	movec	%d0, %itt1
	movec	%d0, %dtt0
	movec	%d0, %dtt1
	cinva	%bc

	lea	_stack_top, %sp

	/* .data from ROM to chip RAM, .bss cleared */
	lea	_data_load, %a0
	lea	_data_start, %a1
	lea	_data_end, %a2
1:	cmp.l	%a2, %a1
	bhs.s	2f
	move.l	(%a0)+, (%a1)+
	bra.s	1b
2:	lea	_bss_start, %a1
	lea	_bss_end, %a2
3:	cmp.l	%a2, %a1
	bhs.s	4f
	clr.l	(%a1)+
	bra.s	3b
4:
	/* Vector table in RAM: every vector goes to the common stub */
	lea	vector_table, %a0
	lea	exc_entry, %a1
	move.w	#255, %d0
5:	move.l	%a1, (%a0)+
	dbra	%d0, 5b
	lea	vector_table, %a0
	movec	%a0, %vbr

	move.w	#0x0060, COLOR00(%a6)	/* stage 2: dark green, RAM usable */
	jsr	nl_main
	/* nl_main does not return; if it does, halt */
halt:	stop	#0x2700
	bra.s	halt

/*
 * void hand_over(uint32_t start): leave no trace and start the other ROM as after a reset. RESET puts Emu68's
 * Zorro boards and the overlay back; this code stays where it is, at 0xE00000. No stack after it.
 */
	.globl	hand_over
hand_over:
	move.l	4(%sp), %a0
	move.w	#0x2700, %sr
	lea	CUSTOM, %a6
	move.w	#0x7fff, INTENA(%a6)
	move.w	#0x7fff, INTREQ(%a6)
	move.w	#0x7fff, INTREQ(%a6)
	move.w	#0x7fff, DMACON(%a6)
	move.w	#0, COLOR00(%a6)
	moveq	#0, %d0
	movec	%d0, %vbr
	cpusha	%bc
	movec	%d0, %cacr
	reset
	jmp	(%a0)

/*
 * Exception stub: the 68040 frame has SR at 0(sp), PC at 2(sp) and the
 * format/vector word at 6(sp). Pass them to C and halt there.
 */
exc_entry:
	move.w	#0x0f00, CUSTOM+COLOR00	/* red: unexpected exception */
	moveq	#0, %d0
	move.w	6(%sp), %d0
	andi.w	#0x0fff, %d0
	lsr.w	#2, %d0			/* vector number */
	move.l	%sp, -(%sp)		/* frame */
	move.l	%d0, -(%sp)
	jsr	nl_exception
	bra.s	halt

	.bss
	.balign	4
	.globl	vector_table
vector_table:
	.space	256 * 4
