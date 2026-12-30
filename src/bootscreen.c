// SPDX-License-Identifier: GPL-2.0
/*
 * NuggetLoader: make a Kickstart open its boot screen (2.04: "Boot Menu", 3.x: "Early Startup Control") as if both mouse
 * buttons were held. Changes the ROM in fast RAM before it starts, never the file. The code is found by its instructions.
 * No hardware: test/bootscreen_test.c runs this file on the build machine.
 */
#include "nl.h"

#define PAIR_MAX	64	/* bytes from the test of the left button to that of the right one */

/* 2.04 to 3.1: move.l #address,a0; btst #bit,(a0); then a branch */
static const uint8_t left[] = { 0x20, 0x7c, 0x00, 0xbf, 0xe0, 0x01, 0x08, 0x10, 0x00, 0x06 };
static const uint8_t right[] = { 0x20, 0x7c, 0x00, 0xdf, 0xf0, 0x16, 0x08, 0x10, 0x00 };	/* bit 2, or 10: the same */
/* 47.x: moveq #$60,d1; lsl.l #8,d1; and.l d1,d0; cmpi.l #$6000,d0; beq.s: both buttons in the qualifiers */
static const uint8_t both[] = { 0x72, 0x60, 0xe1, 0x89, 0xc0, 0x81, 0x0c, 0x80, 0x00, 0x00, 0x60, 0x00, 0x67 };

/* 44.x: the same with d7, but cmpi.l #$6000,d7; seq d1; neg.b d1; ext.w d1 */
static const uint8_t both_seq[] = { 0x72, 0x60, 0xe1, 0x89, 0xce, 0x81, 0x0c, 0x87, 0x00, 0x00, 0x60, 0x00, 0x57, 0xc1, 0x44, 0x01, 0x48, 0x81 };
#define SEQ_AT	12

static int same(const uint8_t *p, const uint8_t *q, uint32_t n)
{
	while (n && *p == *q) {
		p++;
		q++;
		n--;
	}
	return !n;
}

/* The branch taken when the button is not held: bne.w (2.04), or the beq.s over a clr.b (3.x) */
static int branch_ok(const uint8_t *p)
{
	return (p[0] == 0x66 && !p[1]) || (p[0] == 0x67 && p[1] == 0x04);
}

static void open_branch(uint8_t *p)
{
	if (p[0] == 0x57) {
		p[0] = 0x50;			/* st */
	} else if (p[0] == 0x67) {
		p[0] = 0x60;			/* bra.s */
	} else {
		p[0] = p[2] = 0x4e;		/* nop, nop */
		p[1] = p[3] = 0x71;
	}
}

/* The sum of a Kickstart is 0xffffffff, with the carry added again */
static uint32_t rom_sum(const uint8_t *p)
{
	uint32_t s = 0, v, i;

	for (i = 0; i < ROM_SIZE; i += 4) {
		v = (uint32_t)p[i] << 24 | (uint32_t)p[i + 1] << 16 | p[i + 2] << 8 | p[i + 3];
		s += v;
		s += s < v;
	}
	return s;
}

/* SIZE bytes at ROM, a multiple of 512 KB. 1 when changed; 0, and nothing changed, unless the test is there exactly once */
int bootscreen_open(uint8_t *rom, uint32_t size)
{
	uint8_t *a = NULL, *b = NULL, *part, *sum;
	uint32_t i, k, v;
	int found = 0, had_sum;

	for (i = 0; i + PAIR_MAX + 16 <= size; i += 2) {
		uint8_t *p = rom + i;

		if (p[0] == left[0] && same(p, left, sizeof(left)) && branch_ok(p + sizeof(left))) {
			for (k = sizeof(left) + 2; k < PAIR_MAX; k += 2)
				if (same(p + k, right, sizeof(right)) && (p[k + sizeof(right)] & 7) == 2 &&
				    branch_ok(p + k + sizeof(right) + 1)) {
					a = p + sizeof(left);
					b = p + k + sizeof(right) + 1;
					found++;
					break;
				}
		} else if (p[0] == both[0] && same(p, both, sizeof(both))) {
			a = p + sizeof(both) - 1;
			b = NULL;
			found++;
		} else if (p[0] == both_seq[0] && same(p, both_seq, sizeof(both_seq))) {
			a = p + SEQ_AT;
			b = NULL;
			found++;
		}
	}
	if (found != 1)
		return 0;
	part = rom + (a - rom) / ROM_SIZE * ROM_SIZE;
	if (b && b + 4 > part + ROM_SIZE)
		return 0;
	had_sum = rom_sum(part) == 0xffffffff;
	open_branch(a);
	if (b)
		open_branch(b);
	if (had_sum) {			/* the Kickstart checks it */
		sum = part + ROM_SIZE - 24;
		memset(sum, 0, 4);
		v = ~rom_sum(part);
		for (i = 0; i < 4; i++)
			sum[i] = v >> (24 - 8 * i);
	}
	return 1;
}
