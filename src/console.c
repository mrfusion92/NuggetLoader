// SPDX-License-Identifier: GPL-2.0
/*
 * NuggetLoader: console output goes to the serial port, the screen and the
 * log buffer in RAM (written to nugget.log on the SD card, see sdlog.c).
 */
#include "nl.h"

unsigned int console_mask = CON_ALL;

char nl_log[NL_LOG_SIZE];
uint32_t nl_log_len;

void console_putc(char c)
{
	if (console_mask & CON_SERIAL)
		serial_putc(c);
	if (console_mask & CON_SCREEN)
		screen_putc(c);
	if ((console_mask & CON_LOG) && nl_log_len < NL_LOG_SIZE)
		nl_log[nl_log_len++] = c;
}
