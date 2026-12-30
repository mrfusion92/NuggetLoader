// SPDX-License-Identifier: GPL-2.0
/*
 * NuggetLoader: make a Kickstart open its boot screen (2.04: "Boot Menu", 3.x: "Early Startup Control") as if both mouse
 * buttons were held. Changes the ROM in fast RAM before it starts, never the file. The test of the buttons is
 * found by its instructions, at the start of the module "bootmenu".
 * No hardware: test/bootscreen_test.c runs this file on the build machine.
 */
#include "nl.h"

#define PAIR_MAX	64	/* bytes from the test of the left button to that of the right one */
#define CODE_MAX	512	/* bytes from the start of the module to the test */
#define GAP_MAX		0x10000	/* bytes without a module: this is no Kickstart */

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

static uint32_t get32(const uint8_t *p)
{
	return (uint32_t)p[0] << 24 | (uint32_t)p[1] << 16 | (uint32_t)p[2] << 8 | p[3];
}

/*
 * The start code of the module "bootmenu" in the 512 KB at KICK, as an offset, or 0. As exec does it: from one module
 * header to the next with its rt_EndSkip, so that only the few bytes between two modules are looked at.
 */
static uint32_t find_bootmenu(const uint8_t *kick)
{
	static const uint8_t name[] = "bootmenu";
	uint32_t i, last = 0, skip, text, init;

	for (i = 0; i + 26 <= ROM_SIZE && i - last < GAP_MAX; ) {
		if (kick[i] != 0x4a || kick[i + 1] != 0xfc || get32(kick + i + 2) != ROM_BASE + i) {
			i += 2;
			continue;
		}
		skip = get32(kick + i + 6) - ROM_BASE;
		text = get32(kick + i + 14) - ROM_BASE;
		init = get32(kick + i + 22) - ROM_BASE;
		if (text < ROM_SIZE - sizeof(name) && same(kick + text, name, sizeof(name)))
			return init < ROM_SIZE - CODE_MAX - PAIR_MAX && !(init & 1) ? init : 0;
		i = skip > i && skip < ROM_SIZE && !(skip & 1) ? skip : i + 2;
		last = i;
	}
	return 0;
}

/* Two bytes at P to V; the checksum of the Kickstart stays as right as it was: its sum has the carry added again */
static void change(uint8_t *kick, uint8_t *p, uint32_t v)
{
	uint8_t *sum = kick + ROM_SIZE - 24;
	uint32_t shift = (p - kick) & 2 ? 0 : 16, less = ~(v << shift), more = ((uint32_t)p[0] << 8 | p[1]) << shift, s, i;

	s = get32(sum) + more;
	s += s < more;
	s += less;
	s += s < less;
	p[0] = v >> 8;
	p[1] = v;
	for (i = 0; i < 4; i++)
		sum[i] = s >> (24 - 8 * i);
}

/* As if the button were held */
static void open_branch(uint8_t *kick, uint8_t *p)
{
	if (p[0] == 0x57) {
		change(kick, p, 0x5000 | p[1]);		/* st */
	} else if (p[0] == 0x67) {
		change(kick, p, 0x6000 | p[1]);		/* bra.s */
	} else {
		change(kick, p, 0x4e71);		/* nop, nop */
		change(kick, p + 2, 0x4e71);
	}
}

/* SIZE bytes at ROM, the Kickstart in the last 512 KB. 1 when changed, 0 when it has no boot screen that we know */
int bootscreen_open(uint8_t *rom, uint32_t size)
{
	uint8_t *kick = rom + size - ROM_SIZE, *p;
	uint32_t init = find_bootmenu(kick), i, k;

	if (!init)
		return 0;
	for (i = 0; i < CODE_MAX; i += 2) {
		p = kick + init + i;
		if (same(p, left, sizeof(left)) && branch_ok(p + sizeof(left)))
			for (k = sizeof(left) + 2; k < PAIR_MAX; k += 2)
				if (same(p + k, right, sizeof(right)) && (p[k + sizeof(right)] & 7) == 2 &&
				    branch_ok(p + k + sizeof(right) + 1)) {
					open_branch(kick, p + sizeof(left));
					open_branch(kick, p + k + sizeof(right) + 1);
					return 1;
				}
		if (same(p, both, sizeof(both))) {
			open_branch(kick, p + sizeof(both) - 1);
			return 1;
		}
		if (same(p, both_seq, sizeof(both_seq))) {
			open_branch(kick, p + SEQ_AT);
			return 1;
		}
	}
	return 0;
}
