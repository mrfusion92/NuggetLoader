// SPDX-License-Identifier: GPL-2.0
/*
 * NuggetLoader: Emu68's documented control registers (MOVEC, see
 * docs/internals/ControlRegisters.md in Emu68). Call only on Emu68: on other
 * 68040s these MOVECs are illegal instructions.
 */
#include "nl.h"

/* MOVEC Rc,D0 encoded by hand: binutils does not know Emu68's registers. */
#define MOVEC_TO_D0(ctrl, out) \
	__asm__ volatile(".short 0x4e7a, " #ctrl "\n\tmove.l %%d0,%0" \
			 : "=d"(out) : : "d0")

uint32_t emu68_cntfrq(void)
{
	uint32_t v;

	MOVEC_TO_D0(0x00e0, v);
	return v;
}

uint32_t emu68_cntval_lo(void)
{
	uint32_t v;

	MOVEC_TO_D0(0x00e1, v);
	return v;
}

void udelay(uint32_t us)
{
	uint32_t per_us = (emu68_cntfrq() + 999999) / 1000000;
	uint32_t t0 = emu68_cntval_lo();

	while (emu68_cntval_lo() - t0 < us * per_us)
		;
}
