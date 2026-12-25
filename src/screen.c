// SPDX-License-Identifier: GPL-2.0
/*
 * NuggetLoader: text screen on the Amiga display. PAL hires 640x256 (NTSC
 * 640x200), one bitplane in chip RAM, shown by a two-instruction copper
 * list. Characters use the kernel's 8x8 VGA font (lib/fonts/font_8x8.c),
 * converted at build time: bit 7 is the leftmost pixel, as in a bitplane.
 */
#include "nl.h"

#define COLS		80
#define ROW_BYTES	(640 / 8)
#define MAX_LINES	256

static uint8_t plane[ROW_BYTES * MAX_LINES] __attribute__((aligned(8)));
static uint16_t copper[8] __attribute__((aligned(4)));
static int rows, cx, cy;
static uint8_t invert;
static uint16_t colours[2];

void screen_color(uint16_t bg, uint16_t fg)
{
	REG16(COLOR00) = bg;
	REG16(COLOR01) = fg;
	colours[0] = bg;
	colours[1] = fg;
	hdmi_color(bg, fg);
}

void screen_init(int pal)
{
	uint32_t p = (uint32_t)plane;
	int lines = pal ? 256 : 200;

	rows = lines / 8;
	cx = cy = 0;
	memset(plane, 0, sizeof(plane));
	hdmi_clear_from(0);

	copper[0] = BPL1PTH; copper[1] = (uint16_t)(p >> 16);
	copper[2] = BPL1PTL; copper[3] = (uint16_t)p;
	copper[4] = 0xffff;  copper[5] = 0xfffe;	/* wait forever */

	REG16(BPLCON0) = 0x9200;	/* hires, one bitplane, colour burst */
	REG16(BPLCON1) = 0;
	REG16(BPLCON2) = 0;
	REG16(BPL1MOD) = 0;
	REG16(BPL2MOD) = 0;
	REG16(DIWSTRT) = 0x2c81;
	REG16(DIWSTOP) = pal ? 0x2cc1 : 0xf4c1;
	REG16(DDFSTRT) = 0x003c;
	REG16(DDFSTOP) = 0x00d4;
	*(volatile uint32_t *)(CUSTOM + COP1LCH) = (uint32_t)copper;
	REG16(COPJMP1) = 0;
	/* SET | DMAEN | BPLEN | COPEN */
	REG16(DMACON) = 0x8000 | 0x0200 | 0x0100 | 0x0080;
}

/* From now on the HDMI output shows the same */
void screen_hdmi(void)
{
	hdmi_init(rows, colours[0], colours[1]);
}

void screen_info(uint32_t *addr, uint32_t *w, uint32_t *h, uint32_t *pitch,
		 uint32_t *depth)
{
	*addr = (uint32_t)plane;
	*w = 640;
	*h = rows * 8;
	*pitch = ROW_BYTES;
	*depth = 1;
}

void screen_goto(int x, int y)
{
	cx = x;
	cy = y < rows ? y : rows - 1;
}

void screen_inverse(int on)
{
	invert = on ? 0xff : 0;
}

void screen_clear_from(int row)
{
	if (row >= rows)
		return;
	memset(plane + row * 8 * ROW_BYTES, 0, (rows - row) * 8 * ROW_BYTES);
	hdmi_clear_from(row);
}

void screen_clear(void)
{
	screen_clear_from(0);
	screen_goto(0, 0);
}

static void scroll(void)
{
	memmove(plane, plane + ROW_BYTES * 8, ROW_BYTES * 8 * (rows - 1));
	memset(plane + ROW_BYTES * 8 * (rows - 1), 0, ROW_BYTES * 8);
	hdmi_scroll(rows);
}

static void newline(void)
{
	cx = 0;
	if (++cy >= rows) {
		scroll();
		cy = rows - 1;
	}
}

void screen_putc(char c)
{
	const uint8_t *glyph;
	uint8_t *dst;
	int i;

	if (!rows)
		return;
	if (c == '\n') {
		newline();
		hdmi_flush();
		return;
	}
	if (c == '\r') {
		cx = 0;
		return;
	}
	if (c == '\t') {
		do
			screen_putc(' ');
		while (cx & 7);
		return;
	}
	glyph = &font_8x8[(uint8_t)c * 8];
	dst = plane + cy * 8 * ROW_BYTES + cx;
	for (i = 0; i < 8; i++)
		dst[i * ROW_BYTES] = glyph[i] ^ invert;
	hdmi_cell(cx, cy, c, invert);
	if (++cx >= COLS)
		newline();
}
