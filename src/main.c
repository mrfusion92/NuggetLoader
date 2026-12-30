// SPDX-License-Identifier: GPL-2.0
/*
 * NuggetLoader: the menu. An Amiga ROM starts by DMA, in the place of NuggetLoader (romswap.c); another system, a ROM
 * with option lines, and a ROM for which DMA fails, through one restart of the Pi (tryboot.c).
 *
 * Background: grey = reset code, green = RAM usable, black = text, red = exception.
 * The menu looks like the boot menu of Windows XP: grey text on black, the choice inverse.
 */
#include "nl.h"

#ifndef NL_VERSION
#define NL_VERSION "unknown"
#endif

#define BUFFER		0x01100000u	/* fast RAM; mbox.c uses its first page */
#ifdef TEST_CFG
static struct rom_file ROM_LIST[20];
#else
#define ROM_LIST	((struct rom_file *)0x01200000u)	/* fast RAM too */
#endif
#define ROM_BUFFER	((uint8_t *)0x01400000u)	/* fast RAM: 2 MB for a ROM and 8 KB */
#define LIST_ROW	3
#define LIST_ROWS	12		/* entries on the screen at the same time */
#define LINE_WIDTH	64

/* start.S */
void __attribute__((noreturn)) hand_over(uint32_t start);

static struct zorro_board boards[MAX_BOARDS];
static struct config cfg;
static char last[ROM_PATH_MAX];
static struct entry browsed;		/* the choice from the folder roms */
static int roms = -1;			/* how many are there, -1: no folder */
static const void *fdt;
static uint32_t periph;
static int pal, card;
static int swap_now, swap;		/* the drive that is swapped with DF0, 0: none. Of Emu68 now, and as chosen */
static const char *swap_note;		/* why F1 does nothing, or a warning */
static int swap_fixed;
static int boot_screen = -1;		/* F2: open the boot screen of the Kickstart. -1: as in the entry */

static void wait_frame(void)
{
	hdmi_flush();
	REG16(INTREQ) = 0x0020;
	REG16(INTREQ) = 0x0020;
	while (!(REG16(0x01e) & 0x0020))	/* INTREQR, vertical blank */
		;
}

/* An error before the menu */
static void __attribute__((noreturn)) no_menu(void)
{
	nl_printf("\nStopped. To start AmigaOS as before, put the old initramfs line back into config.txt.\n");
	if (card)
		sdlog_write(periph, 0);
	for (;;)
		__asm__ volatile("stop #0x2700");
}

/* Does the entry (NULL: a file of the folder roms) start with a restart of the Pi? */
static int needs_restart(const struct entry *en)
{
#ifndef TEST_CFG
	if (!rom_mapped_2mb())		/* another Emu68 */
		return 1;
#endif
	return (en && (en->boot || en->options[0])) || swap != swap_now;	/* other settings for Emu68 */
}

static int wants_boot_screen(const struct entry *en)
{
	return boot_screen < 0 ? en && en->bootmenu : boot_screen;
}

/* Comes back only after an error, with the reason on the screen */
static void start_entry(const struct entry *en)
{
	const char *key = en == &browsed ? en->path : en->name;

	if (same_name(en->name, en->path) || en == &browsed)
		nl_printf("Chosen: %s\n", en->path);
	else
		nl_printf("Chosen: %s (%s)\n", en->name, en->path);
	if (!en->boot && wants_boot_screen(en))
		nl_printf("The boot screen does not open after a restart of the Pi.\n");
	if (same_name(cfg.def, "last") && card && !same_name(last, key))
		last_write((char *)BUFFER, key);
#ifdef TEST_KICK_START		/* FS-UAE: a Kickstart lies at 0xF80000 already (test/fsuae/run.sh) */
	if (same_name(en->path, "kick.rom")) {
		nl_printf("Starting the ROM at %08x.\n", TEST_KICK_START);
		hand_over(TEST_KICK_START);
	}
#endif
	if (!card) {
		nl_printf("The SD card cannot be read.\n");
		return;
	}
	if (tryboot_write(en, swap == swap_now ? SWAP_KEEP : swap, (char *)BUFFER))
		return;
	nl_printf("Restarting the Pi.\n");
	sdlog_write(periph, 0);
	if (tryboot_flag()) {
		nl_printf("The Pi firmware does not take the one-shot flag: too old?\n");
		return;
	}
	pi_reboot();
}

/*
 * Start by DMA: the ROM starts without a restart of the Pi. When that is not possible, or
 * the ROM in memory is not the right one afterwards, with a restart. Comes back only after an error.
 */
static void start(const struct entry *en)
{
	struct rom_go go;
	uint32_t t0;
	int size, diff;

	if (!card || needs_restart(en)) {
		start_entry(en);
		return;
	}
	t0 = emu68_cntval_lo();		/* Emu68 only: not before the check */
	nl_printf("Loading %s\n", en->path);
	size = rom_load(en->path, ROM_BUFFER);
	if (size == -1)
		return;
	if (size < 0) {
		start_entry(en);	/* let Emu68 try */
		return;
	}
	nl_printf("%u KB read in %u ms\n", size >> 10, (emu68_cntval_lo() - t0) / (emu68_cntfrq() / 1000));
	if (wants_boot_screen(en)) {
		uint32_t t1 = emu68_cntval_lo();
		int found = bootscreen_open(ROM_BUFFER, size);

		nl_printf(found ? "The ROM opens its boot screen (%u us)\n" : "No boot screen found in this ROM: it starts as usual (%u us)\n",
			  (emu68_cntval_lo() - t1) / (emu68_cntfrq() / 1000000 + 1));
	}
	diff = rom_swap(fdt, periph, ROM_BUFFER, size, &go);
	if (diff) {
		nl_printf("Start by DMA %s: now with a restart of the Pi.\n", diff < 0 ? "not possible" : "FAILED");
		start_entry(en);
		if (diff > 0)
			pi_reboot();	/* the ROM is half old, half new */
		return;
	}
	if (same_name(cfg.def, "last") && !same_name(last, en == &browsed ? en->path : en->name))
		last_write((char *)BUFFER, en == &browsed ? en->path : en->name);
	nl_printf("PASSED, ready after %u ms\n", (emu68_cntval_lo() - t0) / (emu68_cntfrq() / 1000));
	sdlog_write(periph, 1);
	hdmi_off();
	rom_go(&go);
}

/* WIDTH characters from column X on, the text one column further when it is a bar of the list */
static void draw_at(int x, int width, int row, int inverse, const char *fmt, const char *s, uint32_t n)
{
	unsigned int saved = console_mask;
	int i;

	console_mask = CON_SCREEN;
	screen_inverse(inverse);
	screen_goto(x, row);
	for (i = 0; i < width; i++)
		screen_putc(' ');
	screen_goto(width == LINE_WIDTH ? x + 1 : x, row);
	nl_printf(fmt, s, n);
	screen_inverse(0);
	console_mask = saved;
}

static void draw_line(int row, int inverse, const char *fmt, const char *s, uint32_t n)
{
	draw_at(4, LINE_WIDTH, row, inverse, fmt, s, n);
}

static void draw_text(int row, const char *fmt, const char *s, uint32_t n)
{
	draw_at(1, 78, row, 0, fmt, s, n);
}

/* Lines of a list: the entries, or the files of the folder roms */
static int in_folder;

static int list_count(void)
{
	return in_folder ? roms + 1 : cfg.count;
}

static void draw_item(int row, int i, int inverse)
{
	char text[LINE_WIDTH - 11];
	const char *p, *s = "";
	uint32_t n;

	if (in_folder && i) {
		p = ROM_LIST[i - 1].path + sizeof(ROMS_DIR);
		n = strlen(p);
		if (n < sizeof(text)) {
			s = p;
		} else {			/* the end of a name says more than its middle */
			memcpy(text, p, 24);
			memcpy(text + 24, "...", 3);
			memcpy(text + 27, p + n - (sizeof(text) - 28), sizeof(text) - 27);
			s = text;
		}
		draw_line(row, inverse, "%s", s, 0);
		screen_inverse(inverse);
		screen_goto(4 + LINE_WIDTH - 8, row);
		n = console_mask;
		console_mask = CON_SCREEN;
		nl_printf("%4u KB", ROM_LIST[i - 1].size >> 10);
		console_mask = n;
		screen_inverse(0);
	} else if (in_folder) {
		draw_line(row, inverse, "%s", "<- Back", 0);
	} else {
		draw_line(row, inverse, "%s", cfg.entry[i].name, 0);
	}
}

static int rows_of(int count)
{
	return count < LIST_ROWS ? count : LIST_ROWS;
}

static int drawn_at, drawn_top;

static void draw_list(int at, int top)
{
	int i, count = list_count(), rows = rows_of(count);

	drawn_at = at;
	drawn_top = top;
	for (i = 0; i < rows; i++)
		draw_item(LIST_ROW + i, top + i, top + i == at);
	draw_line(LIST_ROW + rows, 0, "%s", top + rows < count ? "..." : "", 0);
}

/* The line for F2; empty when the choice starts with a restart of the Pi, because Emu68 then loads the ROM itself */
static int drawn_f2;

static int f2_works(int at)
{
	return in_folder ? at && !needs_restart(NULL) : !needs_restart(&cfg.entry[at]);
}

static void draw_f2(int at)
{
	uint32_t addr, w, h, pitch, depth;
	int now = !f2_works(at) ? 0 : wants_boot_screen(in_folder ? NULL : &cfg.entry[at]) ? 2 : 1;

	if (now == drawn_f2)
		return;
	drawn_f2 = now;
	screen_info(&addr, &w, &h, &pitch, &depth);
	draw_text(h / 8 - 4, "%s", !now ? "" : now == 2 ? "F2: open the boot screen of the Kickstart. Now: yes" :
		  "F2: open the boot screen of the Kickstart. Now: no", 0);
}

/* After a move of the bar: only its two lines, unless the list scrolls */
static void move_bar(int at, int top)
{
	if (top != drawn_top) {
		draw_list(at, top);
	} else if (at != drawn_at) {
		draw_item(LIST_ROW + drawn_at - top, drawn_at, 0);
		draw_item(LIST_ROW + at - top, at, 1);
		drawn_at = at;
	}
}

static void draw_swap(void)
{
	uint32_t addr, w, h, pitch, depth;
	const char *how = swap == swap_now ? "" : " (the Pi will restart)";

	screen_info(&addr, &w, &h, &pitch, &depth);
	if (swap)
		draw_text(h / 8 - 3, swap == 1 ? "F1: DF0 and DF1 are swapped%s" : swap == 2 ? "F1: DF0 and DF2 are swapped%s" :
			  "F1: DF0 and DF3 are swapped%s", how, 0);
	else
		draw_text(h / 8 - 3, "F1: swap DF0 with another drive. Now: no swap%s", how, 0);
}

/* Title, list and help on an empty screen; the row for messages */
static int draw_page(int at, int top)
{
	int rows = rows_of(list_count());
	uint32_t addr, w, h, pitch, depth;

	screen_info(&addr, &w, &h, &pitch, &depth);
	screen_clear();
	draw_text(1, "%s", "Please select the ROM to start:", 0);
	draw_text(LIST_ROW + rows + 1, "%s", "Use the up and down arrow keys to move the highlight to your choice.", 0);
	draw_text(LIST_ROW + rows + 2, "%s", in_folder ? "Press RETURN to choose, ESC to go back." : "Press RETURN to choose.", 0);
	draw_text(h / 8 - 2, "%s", in_folder ? "F10: back.  NuggetLoader " NL_VERSION : roms > 0 ?
		  "F10: all ROMs in the folder " ROMS_DIR ".  NuggetLoader " NL_VERSION : "NuggetLoader " NL_VERSION, 0);
	draw_swap();
	drawn_f2 = -1;
	draw_f2(at);
	draw_list(at, top);
	screen_goto(0, LIST_ROW + rows + 5);
	return LIST_ROW + rows + 5;
}

static void __attribute__((noreturn)) menu(void)
{
	int at = config_default(&cfg, last), top = 0, shown = -1, hz = pal ? 50 : 60;
	int frames = cfg.count ? cfg.timeout * hz : 0, k, by_time, i, rows, msg;
	struct entry *en;

	if (cfg.count && !cfg.timeout && !input_button_held())
		start(&cfg.entry[at]);
	if (!cfg.count) {		/* nothing but the folder */
		in_folder = 1;
		at = 1;
	}
	input_init();
	nl_printf("Menu: %d entries, default %d, folder: %d\n", cfg.count, at + 1, roms);
	rows = rows_of(list_count());
	if (at >= rows)
		top = at - rows + 1;
	console_mask |= CON_SCREEN;
	msg = draw_page(at, top);
	if (cfg.bad_line)
		nl_printf("NUGGET.CFG, line %d is not understood and is left out.\n", cfg.bad_line);
	if (swap_note)
		nl_printf("%s\n", swap_note);
	for (;;) {
		for (k = by_time = 0; !k; ) {
			if (frames > 0) {
				i = (frames + hz - 1) / hz;
				if (i != shown)
					draw_text(LIST_ROW + rows + 3,
						  "Seconds until highlighted choice will be started automatically: %s%u", "", i);
				shown = i;
				if (!--frames) {
					k = IN_START;
					by_time = 1;
					break;
				}
			}
			wait_frame();
			k = input_poll();
		}
		if (frames > 0 || by_time) {
			frames = 0;
			draw_text(LIST_ROW + rows + 3, "%s", "", 0);
		}
		if (k > IN_DIGIT && k <= IN_DIGIT + list_count() - in_folder) {
			at = k - IN_DIGIT - 1 + in_folder;
			k = IN_START;
		} else if (k == IN_UP) {
			at = at ? at - 1 : list_count() - 1;
		} else if (k == IN_DOWN) {
			at = at + 1 < list_count() ? at + 1 : 0;
		}
		if (k == IN_F1) {
			if (swap_fixed) {
				draw_page(at, top);	/* without older messages */
				screen_goto(0, msg);
				nl_printf("%s\n", swap_note ? swap_note : "overlays/swap_df0.dtbo of Emu68 is not on the card: no swap.");
			} else {
				swap = (swap + 1) & 3;
				draw_swap();
				draw_f2(at);
			}
			continue;
		}
		if (k == IN_F2) {
			if (f2_works(at))
				boot_screen = !wants_boot_screen(in_folder ? NULL : &cfg.entry[at]);
			draw_f2(at);
			continue;
		}
		if (at < top)
			top = at;
		if (at >= top + rows)
			top = at - rows + 1;
		if ((k == IN_BACK && in_folder) || (k == IN_F10 && roms > 0) || (k == IN_START && in_folder && !at)) {
			if (!cfg.count)		/* no menu to go back to */
				continue;
			in_folder = !in_folder;
			at = in_folder ? 1 : config_default(&cfg, last);
			rows = rows_of(list_count());
			top = at >= rows ? at - rows + 1 : 0;
			screen_inverse(0);
			msg = draw_page(at, top);
			continue;
		}
		move_bar(at, top);
		draw_f2(at);
		if (k != IN_START)
			continue;
		en = &cfg.entry[at];
		if (in_folder) {
			en = &browsed;
			memset(en, 0, sizeof(*en));
			memcpy(en->path, ROM_LIST[at - 1].path, ROM_PATH_MAX);
		}
		console_mask &= ~CON_SCREEN;
		hdmi_time();
		console_mask |= CON_SCREEN;
		draw_page(at, top);	/* without older messages */
		screen_goto(0, msg);
		start(en);
		nl_printf("Not started. Choose again.\n");
	}
}

/* The last choice came from the folder roms: an entry of its own, so that it can be the default */
static void __attribute__((unused)) add_last(void)
{
	struct entry *e = &cfg.entry[cfg.count];
	uint32_t cluster, size, n = strlen(last);
	struct fat f;
	int i;

	for (i = 0; i < cfg.count; i++)
		if (same_name(last, cfg.entry[i].name) || same_name(last, cfg.entry[i].path))
			return;
	if (cfg.count == MAX_ENTRIES || strncmp(last, ROMS_DIR "/", sizeof(ROMS_DIR)) || fat_mount(&f) ||
	    fat_find(&f, last, &cluster, &size))
		return;
	memset(e, 0, sizeof(*e));
	memcpy(e->path, last, n + 1);
	memcpy(e->name, last + sizeof(ROMS_DIR), n - sizeof(ROMS_DIR) < NAME_MAX ? n - sizeof(ROMS_DIR) : NAME_MAX - 1);
	cfg.count++;
}

/*
 * The swap of DF0 that Emu68 has made at its start, and the one in config.txt. Emu68 is right when they differ, but then
 * a change in a copy of config.txt may not help. WORK: TRYBOOT_SIZE bytes
 */
static void __attribute__((unused)) swap_read(char *work)
{
	static const char * const prop[] = { "swap-df0-with-df1", "swap-df0-with-df2", "swap-df0-with-df3" };
	uint32_t cluster, size;
	struct fat f;
	int i, n, text;

	for (i = 0; i < 3; i++)
		if (fdt_getprop(fdt, "/emu68", prop[i], NULL))
			swap_now = i + 1;	/* the last one counts, as in Emu68 */
	swap = swap_now;
	n = read_text("CONFIG.TXT", work);
	text = n < 0 ? 0 : swap_in_text(work, n);
	nl_printf("Swap of DF0: %d in config.txt, %d in Emu68\n", text, swap_now);
	if (n < 0) {
		swap_fixed = 1;
		swap_note = "config.txt cannot be read: no swap of DF0 here.";
	} else if (fat_mount(&f) || fat_find(&f, "overlays/swap_df0.dtbo", &cluster, &size)) {
		swap_fixed = 1;
		swap_note = text ? "config.txt swaps DF0, but overlays/swap_df0.dtbo is not on the card." : NULL;
	} else if (swap_now && !text) {
		swap_fixed = 1;
		swap_note = "The swap of DF0 is not set in config.txt itself: it cannot be changed here.";
	} else if (swap_now != text) {
		swap_note = "config.txt has another swap of DF0 than Emu68: is it in a section for another Pi?";
	}
}

void nl_exception(uint32_t vector, const uint16_t *frame)
{
	console_mask |= CON_SCREEN;
	screen_color(0x0f00, 0x0fff);
	nl_printf("\n*** exception: vector %u, SR %04x, PC %08x\n", vector, frame[0],
		  (uint32_t)frame[1] << 16 | frame[2]);
}

void __attribute__((noreturn)) nl_main(void)
{
	char *work = (char *)BUFFER;
	int i, n;

	pal = !(REG16(VPOSR) & 0x1000);
	serial_init(pal);
	screen_init(pal);
	screen_color(0x0000, 0x0bbb);
	nl_printf("NuggetLoader " NL_VERSION "\n");
	n = autoconfig(boards, MAX_BOARDS);
	for (i = 0; i < n; i++)
		if (boards[i].manufacturer == EMU68_MANUFACTURER && boards[i].product == EMU68_ROM_PRODUCT && boards[i].base)
			fdt = fdt_find_in(boards[i].base + 0x1000, boards[i].base + boards[i].size);
#ifdef TEST_CFG			/* FS-UAE: no card */
	config_parse(&cfg, TEST_CFG, sizeof(TEST_CFG) - 1);
	(void)work;
	for (roms = 0; roms < 20; roms++) {
		static const char name[] = ROMS_DIR "/Kickstart 3.1 (A500, A600, A2000) with a very long name, number A.rom";

		memcpy(ROM_LIST[roms].path, roms & 1 ? "roms/a500/kickA.rom" : name, roms & 1 ? 20 : sizeof(name));
		ROM_LIST[roms].path[strlen(ROM_LIST[roms].path) - 5] += roms;
		ROM_LIST[roms].size = 0x40000 << (roms & 3);
	}
#else
	if (!fdt) {
		nl_printf("No device tree of Emu68: is z3_disable or a like option in config.txt?\n");
		no_menu();
	}
	console_mask &= ~CON_SCREEN;		/* the details only in the log */
	periph = fdt_periph_base(fdt);
	nl_printf("Counter %u ms, PM_RSTS %08x, tryboot %u\n", emu68_cntval_lo() / (emu68_cntfrq() / 1000),
		  pi_rsts(periph), fdt_getprop_u32(fdt, "/chosen/bootloader", "tryboot", 0));
	if (!mbox_init(fdt))
		screen_hdmi();
	card = !sd_init(periph);
	console_mask |= CON_SCREEN;
	if (!card) {
		nl_printf("The SD card cannot be read.\n");
		no_menu();
	}
	console_mask &= ~CON_SCREEN;
	swap_read(work);
	console_mask |= CON_SCREEN;
	n = read_text("NUGGET.CFG", work);
	config_parse(&cfg, work, n < 0 ? 0 : n);	/* without it the folder roms is enough */
	if (same_name(cfg.def, "last"))
		last_read(work, last);
	if (last[0])
		add_last();
	console_mask &= ~CON_SCREEN;
	roms = browse_read(ROM_LIST);
	console_mask |= CON_SCREEN;
#endif
	if (!cfg.count && roms <= 0) {
		nl_printf("NUGGET.CFG has no line \"rom FILE\" or \"boot FILE\", and there is no ROM in the folder " ROMS_DIR ".\n");
		no_menu();
	}
	console_mask &= ~CON_SCREEN;
	if (card)
		nl_printf("Menu at %u ms\n", emu68_cntval_lo() / (emu68_cntfrq() / 1000));
	menu();
}
