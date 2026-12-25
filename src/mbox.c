// SPDX-License-Identifier: GPL-2.0
/*
 * NuggetLoader: VideoCore mailbox property interface (channel 8) and the
 * PM watchdog reset, from 68k code.
 *
 * The message buffer must be in Pi RAM (fast RAM from /memory), not in chip
 * RAM: the VideoCore reaches it at its bus address, taken from /soc
 * dma-ranges (0xC0000000 + CPU address on the Pi 3). The ARM data cache is
 * pushed before the call and invalidated after it with 68040 CPUSH/CINV,
 * which Emu68 turns into AArch64 cache maintenance.
 *
 * Register layout as in Linux drivers/mailbox/bcm2835-mailbox.c and
 * drivers/watchdog/bcm2835_wdt.c.
 */
#include "nl.h"

#define MBOX_OFF	0xb880
#define MAIL0_RD	0x00
#define MAIL0_STA	0x18
#define MAIL1_WRT	0x20
#define MAIL1_STA	0x38
#define MBOX_FULL	0x80000000
#define MBOX_EMPTY	0x40000000
#define MBOX_CHAN_PROP	8

#define PM_OFF		0x100000
#define PM_RSTC		0x1c
#define PM_RSTS		0x20
#define PM_WDOG		0x24
#define PM_PASSWORD	0x5a000000
#define PM_RSTC_WRCFG_CLR	0xffffffcf
#define PM_RSTC_WRCFG_FULL_RESET 0x00000020

static uint32_t periph;
static volatile uint32_t *buf;	/* one 4 KB page of fast RAM */
static uint32_t buf_bus;

static uint32_t rd(uint32_t off)
{
	return __builtin_bswap32(*(volatile uint32_t *)(periph + off));
}

static void wr(uint32_t off, uint32_t v)
{
	*(volatile uint32_t *)(periph + off) = __builtin_bswap32(v);
}

int mbox_init(const void *fdt)
{
	uint32_t ram = fdt_getprop_u32(fdt, "/memory", "reg", 0xffffffff);

	periph = fdt_periph_base(fdt);
	if (ram == 0xffffffff) {
		nl_printf("mbox: no /memory in the device tree\n");
		return -1;
	}
	/*
	 * First page of fast RAM (it starts at 16 MB on PiStorm); NuggetLoader
	 * uses no fast RAM otherwise yet. Never below 16 MB: on Emu68 without
	 * PiStorm (QEMU tests) RAM starts at 0, where the 68k vectors are.
	 */
	if (ram < 0x01000000)
		ram = 0x01000000;
	buf = (volatile uint32_t *)((ram + 4095) & ~4095);
	buf_bus = fdt_translate(fdt, "/soc", "dma-ranges", (uint32_t)buf, 0, 0);
	if (!buf_bus) {
		nl_printf("mbox: no bus address for %p in /soc dma-ranges\n", buf);
		return -1;
	}
	return 0;
}

static void cache_push(void)
{
	__asm__ volatile("cpushp %%dc,(%0)" : : "a"(buf) : "memory");
}

static void cache_invalidate(void)
{
	__asm__ volatile("cinvp %%dc,(%0)" : : "a"(buf) : "memory");
}

/*
 * A message with WORDS words of tags: for each one its number, the bytes of its values, 0, the values. The answer
 * comes back in the same place. 0, or < 0.
 */
int mbox_message(uint32_t *tags, uint32_t words)
{
	uint32_t i, t0, r;

	if (!buf || words > 64)
		return -1;
	buf[0] = __builtin_bswap32((words + 3) * 4);
	buf[1] = 0;			/* process request */
	for (i = 0; i < words; i++)
		buf[2 + i] = __builtin_bswap32(tags[i]);
	buf[2 + words] = 0;		/* end tag */
	cache_push();

	t0 = emu68_cntval_lo();
	while (rd(MBOX_OFF + MAIL1_STA) & MBOX_FULL)
		if (emu68_cntval_lo() - t0 > emu68_cntfrq() / 2) {
			nl_printf("mbox: mailbox full\n");
			return -2;
		}
	wr(MBOX_OFF + MAIL1_WRT, (buf_bus & ~15) | MBOX_CHAN_PROP);
	for (;;) {
		while (rd(MBOX_OFF + MAIL0_STA) & MBOX_EMPTY)
			if (emu68_cntval_lo() - t0 > emu68_cntfrq()) {
				nl_printf("mbox: no answer to tag %08x\n", tags[0]);
				return -3;
			}
		r = rd(MBOX_OFF + MAIL0_RD);
		if ((r & 15) == MBOX_CHAN_PROP && (r & ~15) == (buf_bus & ~15))
			break;
	}
	cache_invalidate();

	if (__builtin_bswap32(buf[1]) != 0x80000000) {
		nl_printf("mbox: tag %08x: buffer code %08x\n", tags[0],
			  __builtin_bswap32(buf[1]));
		return -4;
	}
	for (i = 0; i < words; i++)
		tags[i] = __builtin_bswap32(buf[2 + i]);
	return 0;
}

/*
 * One property tag. val holds req_words request words on entry and gets
 * resp_words response words. Returns the response length in bytes, or < 0.
 */
int mbox_property(uint32_t tag, uint32_t *val, uint32_t req_words, uint32_t resp_words)
{
	uint32_t words = req_words > resp_words ? req_words : resp_words, m[3 + 32], i, r;
	int err;

	if (words > 32)
		return -1;
	m[0] = tag;
	m[1] = words * 4;
	m[2] = 0;			/* request */
	for (i = 0; i < words; i++)
		m[3 + i] = i < req_words ? val[i] : 0;
	err = mbox_message(m, 3 + words);
	if (err)
		return err;
	r = m[2];
	if (!(r & 0x80000000)) {
		nl_printf("mbox: tag %08x not answered (%08x)\n", tag, r);
		return -5;
	}
	r &= 0x7fffffff;
	for (i = 0; i < resp_words && i * 4 < r; i++)
		val[i] = m[3 + i];
	return r;
}

/*
 * PM_RSTS: reset status and boot partition. It survives a watchdog reset (a power
 * cycle clears it): bit 0 = power-on reset, bit 12 = watchdog full reset. Logged at
 * every boot to tell how the machine got here.
 */
uint32_t pi_rsts(uint32_t periph_base)
{
	return __builtin_bswap32(*(volatile uint32_t *)(periph_base + PM_OFF + PM_RSTS));
}

/* Full reset of the Pi through the PM watchdog, as bcm2835_restart() */
void pi_reboot(void)
{
	uint32_t v;

	v = rd(PM_OFF + PM_RSTC);
	v &= PM_RSTC_WRCFG_CLR;
	v |= PM_PASSWORD | PM_RSTC_WRCFG_FULL_RESET;
	wr(PM_OFF + PM_WDOG, PM_PASSWORD | 10);
	wr(PM_OFF + PM_RSTC, v);
	for (;;)
		;
}
