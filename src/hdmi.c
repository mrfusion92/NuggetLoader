// SPDX-License-Identifier: GPL-2.0
/*
 * NuggetLoader: the text of the Amiga screen also on the HDMI output of the Pi.
 *
 * Emu68 has switched the display on for its logo and maps the memory of the VideoCore for the 68k. The same request
 * as Emu68's gives its framebuffer: same size, 16 bits, so the video mode never changes and nothing has to be put
 * back for the system that starts afterwards. Each pixel of the text becomes a block of SX x SY pixels.
 *
 * screen.c notes the characters here; hdmi_flush() draws only those that differ from what is on the display.
 * Without a display, or when anything looks strange, there is only the Amiga screen.
 */
#include "nl.h"

#define COLS		80
#define ROWS		32
#define MAX_SX		8
#define INVERSE		0x100
#define UNKNOWN		0xffff

#define TAG_VC_MEMORY	0x00010006
#define TAG_ALLOCATE	0x00040001
#define TAG_GET_SIZE	0x00040003
#define TAG_GET_PITCH	0x00040008
#define TAG_SET_SIZE	0x00048003
#define TAG_SET_VIRTUAL	0x00048004
#define TAG_SET_DEPTH	0x00048005

/*
 * Everything that drawing touches lies in fast RAM, the stack too: .bss and the usual stack are in chip RAM, where each
 * access waits for the Amiga bus, about a hundred times as long.
 */
struct state {
	uint16_t want[ROWS][COLS], drawn[ROWS][COLS];
	uint8_t dirty[ROWS];
	uint8_t *fb;
	uint32_t width, height, pitch, left, top, sx, sy;
	uint16_t back, front;		/* as the display wants them: RGB565, little endian */
	uint32_t nibble[2][16][2 * MAX_SX];	/* four pixels of a glyph, enlarged; [1]: inverse */
};
#define FAST		((struct state *)0x01010000u)	/* behind the page of mbox.c, below BUFFER of main.c */
#define FAST_STACK	0x01020000u

static uint16_t early[ROWS][COLS];	/* the text before there is HDMI */
static struct state *st;		/* NULL: no HDMI */
static int busy;
static uint32_t slowest;

static void on_fast_stack(void (*fn)(void))
{
	__asm__ volatile("move.l %%sp,%%a2\n\tmove.l %1,%%sp\n\tjsr (%0)\n\tmove.l %%a2,%%sp" : :
			 "a"(fn), "d"(FAST_STACK) : "a2", "a0", "a1", "d0", "d1", "cc", "memory");
}

static uint16_t rgb565(uint16_t c)	/* from an Amiga colour, 4 bits each */
{
	uint32_t r = c >> 8 & 15, g = c >> 4 & 15, b = c & 15;

	return __builtin_bswap16((r << 1 | r >> 3) << 11 | (g << 2 | g >> 2) << 5 | (b << 1 | b >> 3));
}

static void fill(void)
{
	struct state *s = FAST;
	uint32_t x, y, n = s->width / 2, two = (uint32_t)s->back << 16 | s->back;
	uint32_t *p;

	for (y = 0; y < s->height; y++) {
		p = (uint32_t *)(s->fb + y * s->pitch);
		for (x = n; x; x--)
			*p++ = two;
		if (s->width & 1)
			*(uint16_t *)p = s->back;
	}
}

static void draw_cell(const struct state *s, int x, int y, uint16_t cell)
{
	const uint8_t *glyph = &font_8x8[(cell & 0xff) * 8];
	uint8_t *line = s->fb + (s->top + y * 8 * s->sy) * s->pitch + (s->left + x * 8 * s->sx) * 2;
	const uint32_t (*nibble)[2 * MAX_SX] = s->nibble[!!(cell & INVERSE)];
	const uint32_t *l, *r;
	uint32_t i, j, k, n = 2 * s->sx, *dst;

	for (i = 0; i < 8; i++) {
		l = nibble[glyph[i] >> 4];
		r = nibble[glyph[i] & 15];
		for (j = s->sy; j; j--, line += s->pitch) {
			dst = (uint32_t *)line;
			for (k = 0; k < n; k++)
				*dst++ = l[k];
			for (k = 0; k < n; k++)
				*dst++ = r[k];
		}
	}
}

static void draw_changes(void)
{
	struct state *s = FAST;
	int x, y;

	for (y = 0; y < ROWS; y++) {
		if (!s->dirty[y])
			continue;
		s->dirty[y] = 0;
		for (x = 0; x < COLS; x++)
			if (s->want[y][x] != s->drawn[y][x]) {
				s->drawn[y][x] = s->want[y][x];
				draw_cell(s, x, y, s->want[y][x]);
			}
	}
}

void hdmi_flush(void)
{
	uint32_t t0;

	if (!st || busy)	/* busy: an exception came while drawing */
		return;
	busy = 1;
	t0 = emu68_cntval_lo();
	on_fast_stack(draw_changes);
	t0 = emu68_cntval_lo() - t0;
	if (t0 > slowest)
		slowest = t0;
	busy = 0;
}

void hdmi_cell(int x, int y, uint8_t c, int inverse)
{
	uint16_t v = c | (inverse ? INVERSE : 0);

	if (st) {
		st->want[y][x] = v;
		st->dirty[y] = 1;
	} else {
		early[y][x] = v;
	}
}

void hdmi_clear_from(int row)
{
	int x;

	for (; row < ROWS; row++)
		for (x = 0; x < COLS; x++)
			hdmi_cell(x, row, ' ', 0);
}

void hdmi_scroll(int rows)
{
	uint16_t (*text)[COLS] = st ? st->want : early;

	memmove(text[0], text[1], sizeof(text[0]) * (rows - 1));
	if (st)
		memset(st->dirty, 1, rows);
	hdmi_clear_from(rows - 1);
}

/* The whole display in the new colours; an empty cell is a part of the background */
void hdmi_color(uint16_t bg, uint16_t fg)
{
	int x, y, inv, n;

	if (!st || busy)
		return;
	st->back = rgb565(bg);
	st->front = rgb565(fg);
	for (inv = 0; inv < 2; inv++)
		for (n = 0; n < 16; n++)
			for (x = 0; x < 4 * (int)st->sx; x++)
				((uint16_t *)st->nibble[inv][n])[x] =
					((n & 8 >> x / (int)st->sx) != 0) != inv ? st->front : st->back;
	busy = 1;
	on_fast_stack(fill);
	busy = 0;
	for (y = 0; y < ROWS; y++) {
		st->dirty[y] = 1;
		for (x = 0; x < COLS; x++)
			st->drawn[y][x] = ' ';
	}
	hdmi_flush();
}

/* After mbox_init(). ROWS of text are on the Amiga screen */
int hdmi_init(int rows, uint16_t bg, uint16_t fg)
{
	uint32_t size[2] = { 0, 0 }, vc[2] = { 0, 0 }, base, width, height, pitch, sx, sy, t0;
	struct state *s = FAST;
	uint32_t m[] = {
		TAG_SET_SIZE, 8, 0, 0, 0,		/* 3, 4: size */
		TAG_SET_VIRTUAL, 8, 0, 0, 0,		/* 8, 9 */
		TAG_SET_DEPTH, 4, 0, 16,		/* 13 */
		TAG_ALLOCATE, 8, 0, 64, 0,		/* 17: address, 18: length */
		TAG_GET_PITCH, 4, 0, 0,			/* 22 */
	};

	if (mbox_property(TAG_GET_SIZE, size, 0, 2) < 8 || mbox_property(TAG_VC_MEMORY, vc, 0, 2) < 8)
		return -1;
	if (size[0] < COLS * 8 || size[1] < (uint32_t)rows * 8 || size[0] > 8192 || size[1] > 8192) {
		nl_printf("HDMI: no display (%ux%u)\n", size[0], size[1]);
		return -1;
	}
	m[3] = m[8] = size[0];
	m[4] = m[9] = size[1];
	if (mbox_message(m, sizeof(m) / 4))
		return -1;
	width = m[3];
	height = m[4];
	base = m[17] & 0x3fffffff;		/* bus address */
	pitch = m[22];
	nl_printf("HDMI: %ux%u, %u bits, pitch %u at %08x; VideoCore memory %08x, %u bytes\n", width, height, m[13],
		  pitch, base, vc[0], vc[1]);
	/* Only the memory of the VideoCore is mapped for the 68k */
	if (width != size[0] || height != size[1] || m[13] != 16 || pitch < width * 2 || pitch > 65536 || (pitch & 3) ||
	    !base || (base & 3) || base < vc[0] || base - vc[0] > vc[1] || pitch * height > vc[1] - (base - vc[0])) {
		nl_printf("HDMI: not used\n");
		return -1;
	}
	sx = width / (COLS * 8);
	if (sx > MAX_SX)
		sx = MAX_SX;
	sy = height / (rows * 8);
	if (sy > 2 * sx)			/* the pixels of the Amiga screen are twice as high as wide */
		sy = 2 * sx;
	t0 = emu68_cntval_lo();
	s->width = width;
	s->height = height;
	s->pitch = pitch;
	s->sx = sx;
	s->sy = sy;
	s->left = (width - COLS * 8 * sx) / 2 & ~1;
	s->top = (height - rows * 8 * sy) / 2;
	s->fb = (uint8_t *)base;
	memcpy(s->want, early, sizeof(early));
	st = s;
	hdmi_color(bg, fg);
	nl_printf("HDMI: first picture in %u us\n", (emu68_cntval_lo() - t0) / (emu68_cntfrq() / 1000000 + 1));
	slowest = 0;
	return 0;
}

/* For the log */
void hdmi_time(void)
{
	if (st)
		nl_printf("HDMI: slowest change %u us\n", slowest / (emu68_cntfrq() / 1000000 + 1));
}

/* Black, before another ROM starts without a restart of the Pi */
void hdmi_off(void)
{
	if (st) {
		st->back = 0;
		on_fast_stack(fill);
	}
	st = NULL;
}
