// SPDX-License-Identifier: GPL-2.0
/*
 * NuggetLoader: keyboard (CIA-A, polled), mouse in port 1 and joystick in port 2. Call input_poll() once in each frame.
 *
 * The keyboard sends the next key only after SP was low for 85 us (CRA bit 6). The time is counted in raster lines,
 * so that this also runs without Emu68.
 */
#include "nl.h"

#define VHPOSR		0x006
#define JOY0DAT		0x00a
#define JOY1DAT		0x00c
#define CIAA_SDR	0xbfec01
#define ICR_SP		0x08
#define CRA_SPMODE	0x40

#define MOUSE_STEP	10	/* counts for one line of the menu */
#define REPEAT_FIRST	25	/* frames */
#define REPEAT_NEXT	6

static uint8_t mouse_y;
static int mouse_sum, joy_last, joy_time, key_dir, key_time, button_last;

static void handshake(void)
{
	uint8_t line, last;
	int n, limit = 100000;

	REG8(CIAA_CRA) = CRA_SPMODE;
	last = REG16(VHPOSR) >> 8;
	for (n = 0; n < 3 && limit; limit--) {		/* more than two whole lines: 128 us */
		line = REG16(VHPOSR) >> 8;
		if (line != last)
			n++;
		last = line;
	}
	REG8(CIAA_CRA) = 0;
}

static int button(void)
{
	return (REG8(CIAA_PRA) & 0xc0) != 0xc0;		/* left mouse button, or fire in port 2 */
}

int input_button_held(void)
{
	return button();
}

void input_init(void)
{
	(void)REG8(CIAA_ICR);
	handshake();
	mouse_y = REG16(JOY0DAT) >> 8;
	mouse_sum = joy_last = joy_time = key_dir = 0;
	button_last = 1;	/* a button that is held from before does not count */
}

static int key(void)
{
	uint8_t raw;

	if (!(REG8(CIAA_ICR) & ICR_SP))
		return 0;
	raw = ~REG8(CIAA_SDR);
	handshake();
	key_dir = 0;
	if (raw & 1)		/* released */
		return 0;
	raw >>= 1;
	key_time = REPEAT_FIRST;
	switch (raw) {
	case 0x4c: return key_dir = IN_UP;
	case 0x4d: return key_dir = IN_DOWN;
	case 0x41: case 0x45: case 0x4f: return IN_BACK;	/* Backspace, Esc, left */
	case 0x40: case 0x43: case 0x44: return IN_START;	/* space, Enter, Return */
	case 0x50: return IN_F1;
	case 0x51: return IN_F2;
	case 0x59: return IN_F10;
	}
	if (raw >= 0x01 && raw <= 0x09)
		return IN_DIGIT + raw;
	return raw < 0x78 ? IN_OTHER : 0;
}

int input_poll(void)
{
	uint16_t j = REG16(JOY1DAT);
	uint8_t y = REG16(JOY0DAT) >> 8;
	int k = key(), b = button(), dir;

	mouse_sum += (int8_t)(y - mouse_y);
	mouse_y = y;
	if (k)
		return k;
	if (key_dir && --key_time <= 0) {	/* the keyboard itself does not repeat */
		key_time = REPEAT_NEXT;
		return key_dir;
	}
	if (b && !button_last) {
		button_last = b;
		return IN_START;
	}
	button_last = b;
	dir = (j >> 9 ^ j >> 8) & 1 ? IN_UP : (j >> 1 ^ j) & 1 ? IN_DOWN : 0;
	if (dir != joy_last) {
		joy_last = dir;
		joy_time = REPEAT_FIRST;
		if (dir)
			return dir;
	} else if (dir && --joy_time <= 0) {
		joy_time = REPEAT_NEXT;
		return dir;
	}
	if (mouse_sum >= MOUSE_STEP || mouse_sum <= -MOUSE_STEP) {
		dir = mouse_sum > 0 ? IN_DOWN : IN_UP;
		mouse_sum = 0;
		return dir;
	}
	return 0;
}
