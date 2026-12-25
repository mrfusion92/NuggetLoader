// SPDX-License-Identifier: GPL-2.0
/* NuggetLoader: Paula serial port, polled, 8N1. */
#include "nl.h"

#ifndef NL_BAUD
#define NL_BAUD		115200
#endif

#define CLOCK_PAL	3546895
#define CLOCK_NTSC	3579545
#define SERDATR_TBE	(1 << 13)

void serial_init(int pal)
{
	uint32_t clock = pal ? CLOCK_PAL : CLOCK_NTSC;

	/* baud = clock / (SERPER + 1), rounded to the nearest divisor */
	REG16(SERPER) = (uint16_t)((clock + NL_BAUD / 2) / NL_BAUD - 1);
}

void serial_putc(char c)
{
	if (c == '\n')
		serial_putc('\r');
	while (!(REG16(SERDATR) & SERDATR_TBE))
		;
	REG16(SERDAT) = 0x100 | (uint8_t)c;	/* one stop bit */
}
