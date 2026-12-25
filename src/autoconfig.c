// SPDX-License-Identifier: GPL-2.0
/*
 * NuggetLoader: Zorro II/III autoconfig through the 0xE80000 window.
 *
 * Each logical byte of the configuration ROM is two nibbles, in the high
 * half of the bytes at offset N and N+2; register N is at offset 4*N. All
 * registers except er_Type (offset 0x00) read inverted. Reads must be byte
 * reads (Emu68 serves its virtual boards only for byte reads).
 *
 * Configuration: Zorro II boards take A23-A16 of their base with a byte write
 * to 0x48 (after the low nibble at 0x4A); Zorro III boards take A31-A16 with
 * a word write to 0x44 (after A23-A16 at 0x48). Boards that cannot be placed
 * are told to "shut up" with a write to 0x4C.
 */
#include "nl.h"

#define ERT_TYPEMASK	0xc0
#define ERT_ZORROII	0xc0
#define ERT_ZORROIII	0x80
#define ERTF_MEMLIST	0x20
#define ERT_MEMMASK	0x07

#define ERFF_EXTENDED	0x20

/* Address ranges (Kickstart's choices) */
#define Z2_MEM_START	0x00200000
#define Z2_MEM_END	0x00a00000
#define Z2_IO_START	0x00e90000
#define Z2_IO_END	0x00f00000
#define Z3_START	0x40000000
#define Z3_END		0x80000000

static uint8_t ac_read(int reg, int inverted)
{
	volatile uint8_t *p = (volatile uint8_t *)(EXPANSION + reg * 4);
	uint8_t v = (p[0] & 0xf0) | (p[2] >> 4);

	return inverted ? (uint8_t)~v : v;
}

static uint32_t board_size(uint8_t type, uint8_t flags, int zorro3)
{
	static const uint32_t normal[8] = {
		8 << 20, 64 << 10, 128 << 10, 256 << 10,
		512 << 10, 1 << 20, 2 << 20, 4 << 20
	};
	static const uint32_t extended[8] = {
		16 << 20, 32 << 20, 64 << 20, 128 << 20,
		256 << 20, 512 << 20, 1024 << 20, 0
	};

	if (zorro3 && (flags & ERFF_EXTENDED))
		return extended[type & ERT_MEMMASK];
	return normal[type & ERT_MEMMASK];
}

static uint32_t align_up(uint32_t v, uint32_t a)
{
	return (v + a - 1) & ~(a - 1);
}

int autoconfig(struct zorro_board *boards, int max)
{
	uint32_t z2mem = Z2_MEM_START, z2io = Z2_IO_START, z3 = Z3_START;
	int n = 0, guard;

	for (guard = 0; guard < 32 && n < max; guard++) {
		struct zorro_board *b = &boards[n];
		volatile uint8_t *exp = (volatile uint8_t *)EXPANSION;
		uint32_t base = 0;

		b->type = ac_read(0, 0);
		b->product = ac_read(1, 1);
		b->flags = ac_read(2, 1);
		b->manufacturer = (uint16_t)(ac_read(4, 1) << 8 | ac_read(5, 1));
		b->serial = (uint32_t)ac_read(6, 1) << 24 | (uint32_t)ac_read(7, 1) << 16 |
			    (uint32_t)ac_read(8, 1) << 8 | ac_read(9, 1);

		/* No board: reserved byte not zero, or a blank manufacturer */
		if (ac_read(3, 1) != 0 || b->manufacturer == 0 ||
		    b->manufacturer == 0xffff)
			break;
		if ((b->type & ERT_TYPEMASK) != ERT_ZORROII &&
		    (b->type & ERT_TYPEMASK) != ERT_ZORROIII)
			break;

		b->zorro3 = (b->type & ERT_TYPEMASK) == ERT_ZORROIII;
		b->size = board_size(b->type, b->flags, b->zorro3);

		if (b->zorro3) {
			base = align_up(z3, b->size);
			if (b->size && base + b->size <= Z3_END && base >= z3) {
				z3 = base + b->size;
				exp[0x48] = (uint8_t)(base >> 16);
				*(volatile uint16_t *)(EXPANSION + 0x44) =
					(uint16_t)(base >> 16);
			} else {
				base = 0;
			}
		} else if (b->type & ERTF_MEMLIST || b->size > 512 << 10) {
			/* 8 MB fill the whole range, which is not a multiple of 8 MB */
			base = b->size > 4 << 20 ? z2mem : align_up(z2mem, b->size);
			if (base + b->size <= Z2_MEM_END)
				z2mem = base + b->size;
			else
				base = 0;
		} else {
			base = align_up(z2io, b->size);
			if (base + b->size <= Z2_IO_END)
				z2io = base + b->size;
			else
				base = 0;
		}

		if (!b->zorro3 && base) {
			exp[0x4a] = (uint8_t)((base >> 16) << 4);
			exp[0x48] = (uint8_t)(base >> 16);
		}
		if (!base)
			exp[0x4c] = 0;		/* shut up */

		b->base = base;
		n++;
	}
	return n;
}
