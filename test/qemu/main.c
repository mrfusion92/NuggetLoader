// SPDX-License-Identifier: GPL-2.0
/*
 * romswap.c on Emu68 (raspi64 build) in QEMU: loads NLTEST.ROM from the card, puts it at 0xF80000 by DMA and calls
 * code there before and after. Then tryboot.c: the ROM of NUGGET.CFG, TRYBOOT.TXT written on the card (run.sh looks at it). This build has RAM at that address, so that Emu68 maps a ROM read-only, the ARM's data
 * cache and the Amiga are not covered.
 */
#include "nl.h"

__asm__(
"	.section .text.entry,\"ax\"\n"
"	move.l	%a6,-(%sp)\n"
"	jsr	test_main\n"
"1:	stop	#0x2700\n"
"	bra.s	1b\n"
);

#define BUFFER	((uint8_t *)0x01100000)
#define CODE	(ROM_BASE + 0x400)

unsigned int console_mask = CON_ALL;
char nl_log[NL_LOG_SIZE];
uint32_t nl_log_len;

static int to_screen;

void console_putc(char c)
{
	volatile uint32_t *uart = (volatile uint32_t *)0xf2201000;

	while (__builtin_bswap32(uart[6]) & 0x20)
		;
	uart[0] = __builtin_bswap32((uint8_t)c);
	if (to_screen)
		screen_putc(c);
}

/* The menu's kind of text through screen.c; run.sh takes a picture and looks at it */
static void hdmi_test(const void *fdt)
{
	int i;

	screen_init(1);
	screen_color(0x0000, 0x0bbb);
	to_screen = 1;
	for (i = 0; i < 40; i++)
		nl_printf("Line %d, before HDMI is there; the first ones scroll away\n", i);
	to_screen = 0;
	if (mbox_init(fdt)) {
		nl_printf("HDMI test FAILED\n");
		return;
	}
	screen_hdmi();
	screen_color(0x0f00, 0x0fff);	/* everything again, twice */
	screen_color(0x0000, 0x0bbb);
	screen_clear_from(20);
	screen_goto(4, 22);
	screen_inverse(1);
	for (i = 0; i < 64; i++)
		screen_putc(i < 10 ? '0' + i : ' ');
	screen_inverse(0);
	screen_goto(0, 31);
	to_screen = 1;
	nl_printf("The last line scrolls\n");
	to_screen = 0;
	hdmi_time();
	nl_printf("HDMI drawn\n");
	udelay(3000000);
	hdmi_off();
	nl_printf("HDMI black\n");
	udelay(2000000);
}

void test_main(const void *fdt)
{
	int (*volatile code)(void) = (int (*)(void))CODE;
	uint16_t *p = (uint16_t *)CODE;
	uint32_t periph = fdt_periph_base(fdt);
	static struct config cfg;
	static char name[ROM_PATH_MAX], real[FAT_PATH_MAX];
	struct rom_file *list = (struct rom_file *)(BUFFER + 0x100000);
	uint32_t cluster, size;
	struct fat fs;
	struct rom_go go;
	int roms, i, before = 0, diff, after, bad;

	nl_printf("NuggetLoader ROM test\n");
	hdmi_test(fdt);
	__asm__ volatile("movec %0,%%cacr" : : "d"(0x8000));	/* the case in which a flush is not enough */
	memset((void *)ROM_BASE, 0xff, ROM_SIZE);
	p[0] = 0x7001;			/* moveq #1,d0; 4 nops; rts */
	for (i = 1; i < 5; i++)
		p[i] = 0x4e71;
	p[5] = 0x4e75;
	__asm__ volatile("cpusha %%bc" ::: "memory");
	for (i = 0; i < 100; i++)
		before = code();
	if (sd_init(periph)) {
		nl_printf("ROM test FAILED: no card\n");
		return;
	}
	bad = !rom_load("NOTHERE.ROM", BUFFER);
	bad |= !rom_load("SHORT.ROM", BUFFER);
	bad |= rom_load("SWAPPED.ROM", BUFFER) != (int)ROM_SIZE;
	bad |= !rom_load("NOROM.ROM", BUFFER);
	bad |= rom_load("NLTEST.ROM", BUFFER) != (int)ROM_SIZE;
	for (i = 0; i < (int)ROM_SIZE / 2; i++)		/* 256 KB in the file, twice in the ROM */
		bad |= BUFFER[i] != BUFFER[i + ROM_SIZE / 2];
	diff = rom_swap(fdt, periph, BUFFER, ROM_SIZE, &go);
	after = code();
	config_parse(&cfg, (char *)BUFFER, read_text("NUGGET.CFG", (char *)BUFFER));
	bad |= cfg.count != 2 || cfg.bad_line;
	roms = browse_read(list);
	nl_printf("folder: %d ROMs\n", roms);
	for (i = 0; i < roms; i++) {
		if (rom_there(list[i].path, real))
			bad = 1;
		nl_printf("%u|%s|%s\n", list[i].size, list[i].path, real);
	}
	bad |= fat_mount(&fs) || !fat_find(&fs, "roms/Kick", &cluster, &size) || !fat_find(&fs, "roms", &cluster, &size) ||
	       fat_find(&fs, "ROMS/sub folder/LONGNA~1.ROM", &cluster, &size);
	bad |= !tryboot_write(&cfg.entry[1], SWAP_KEEP, (char *)BUFFER);		/* its file is missing */
	bad |= tryboot_write(&cfg.entry[0], 2, (char *)BUFFER);
	last_read((char *)BUFFER, name);
	bad |= name[0] != 0;
	last_write((char *)BUFFER, cfg.entry[1].name);
	last_read((char *)BUFFER, name);
	bad |= !same_name(name, "Linux");
	nl_printf("before %d, differing %d, after %d, bad %d\n", before, diff, after, bad);
	nl_printf("ROM test %s\n", before == 1 && !diff && after == 2 && !bad ? "PASSED" : "FAILED");
	/* A long log, then a short one in the same slot: run.sh looks for remains */
	memset(nl_log, 'A', 3000);
	nl_log_len = 3000;
	sdlog_write(periph, 1);
	memset(nl_log, 'B', 10);
	nl_log_len = 10;
	sdlog_write(periph, 1);

	/* 2 MB in all four places, NuggetLoader's own included; the ROM prints "ROMSTART" */
	i = rom_load("TWOMB.ROM", BUFFER);
	*(uint32_t *)0x00a80000 = *(uint32_t *)0x00b00000 = 0;
	bad = i != 4 * (int)ROM_SIZE || rom_swap(fdt, periph, BUFFER, i, &go) != -1;
	*(uint32_t *)0x00a80000 = *(uint32_t *)0x00b00000 = 0x4e4c3246;
	if (bad || rom_swap(fdt, periph, BUFFER, i, &go))
		nl_printf("ROM test FAILED: 2 MB\n");
	else
		rom_go(&go);
}
