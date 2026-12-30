/* SPDX-License-Identifier: GPL-2.0 */
/* NuggetLoader: common declarations. */
#ifndef NL_H
#define NL_H

#include <stdarg.h>
#include <stddef.h>
#include <stdint.h>
#include "hw.h"

#define REG16(off)	(*(volatile uint16_t *)(CUSTOM + (off)))
#define REG8(addr)	(*(volatile uint8_t *)(addr))

/* lib.c */
void *memset(void *s, int c, size_t n);
void *memcpy(void *d, const void *s, size_t n);
void *memmove(void *d, const void *s, size_t n);
void *memchr(const void *s, int c, size_t n);
size_t strlen(const char *s);
int strcmp(const char *a, const char *b);
int strncmp(const char *a, const char *b, size_t n);
void nl_vprintf(const char *fmt, va_list ap);
void nl_printf(const char *fmt, ...) __attribute__((format(printf, 1, 2)));

/* serial.c: Paula UART */
void serial_init(int pal);
void serial_putc(char c);

/* screen.c: 640xN hires, one bitplane, 8x8 text */
void screen_init(int pal);
void screen_putc(char c);
void screen_goto(int x, int y);
void screen_inverse(int on);
void screen_clear(void);
void screen_clear_from(int row);
void screen_color(uint16_t bg, uint16_t fg);
void screen_info(uint32_t *addr, uint32_t *w, uint32_t *h, uint32_t *pitch,
		 uint32_t *depth);
void screen_hdmi(void);
extern const uint8_t font_8x8[256 * 8];	/* generated from tools/font_8x8.c */

/* hdmi.c: the same text on the HDMI output of the Pi */
int hdmi_init(int rows, uint16_t bg, uint16_t fg);
void hdmi_color(uint16_t bg, uint16_t fg);
void hdmi_cell(int x, int y, uint8_t c, int inverse);
void hdmi_clear_from(int row);
void hdmi_scroll(int rows);
void hdmi_flush(void);
void hdmi_off(void);
void hdmi_time(void);

/* console.c: serial, screen and the RAM log */
#define CON_SERIAL	1
#define CON_SCREEN	2
#define CON_LOG		4
#define CON_ALL		(CON_SERIAL | CON_SCREEN | CON_LOG)
#define NL_LOG_SIZE	(60 * 1024)
extern unsigned int console_mask;
extern char nl_log[NL_LOG_SIZE];
extern uint32_t nl_log_len;
void console_putc(char c);

/* emu68.c: Emu68 control registers (MOVEC), only valid on Emu68 */
uint32_t emu68_cntfrq(void);
uint32_t emu68_cntval_lo(void);
void udelay(uint32_t us);

/* sdhost.c: BCM2835 SD host controller, polled, 512-byte blocks */
#define SD_MAX_BLOCKS	256	/* in one command; the block count register has 9 bits */
void sd_core_clock(uint32_t hz, uint32_t max_hz);	/* before sd_init() */
int sd_init(uint32_t periph_base);
void sd_print_mode(void);
int sd_read(uint32_t lba, void *buf);
int sd_read_blocks(uint32_t lba, void *buf, uint32_t count);
int sd_write(uint32_t lba, const void *buf);

/* fat.c: read-only FAT16/FAT32 on the SD card */
#define FAT_PATH_MAX	89	/* with "initramfs " the 98 characters that the firmware reads of a line */
struct fat {
	uint32_t part, slot;	/* slot: 1-4 in the partition table, 0 without one */
	uint32_t fat_lba, data_lba, root_lba, root_secs;
	uint32_t spc, root_cluster, clusters;
	int fat32;
};
struct fat_entry {
	const char *name;	/* the long name; only valid during the call */
	char alias[13];		/* the short one */
	uint32_t cluster, size;
	int isdir;
};
int fat_mount(struct fat *f);
int fat_dir(const struct fat *f, uint32_t dir, int (*visit)(void *ctx, const struct fat_entry *e), void *ctx);
int fat_plain(const char *name);
int fat_resolve(const struct fat *f, const char *path, uint32_t *cluster, uint32_t *size, char *out, uint32_t max);
uint32_t fat_cluster_lba(const struct fat *f, uint32_t c);
uint32_t fat_next(const struct fat *f, uint32_t c);
int fat_find(const struct fat *f, const char *path, uint32_t *cluster,
	     uint32_t *size);
int fat_read_file(const struct fat *f, uint32_t cluster, uint32_t size,
		  void *dst, uint32_t max, uint32_t progress_step);

/* sdlog.c: write the RAM log into NUGGET.LOG on the SD card's FAT partition */
#define SDLOG_SLOT_SIZE	(64 * 1024)
#define SDLOG_SLOTS	2	/* 0: start, 1: start by DMA */
int sdlog_write(uint32_t periph_base, int slot);

/* mbox.c: VideoCore mailbox property calls and the PM watchdog reset */
#define MBOX_GET_CLOCK_RATE	0x00030002
#define MBOX_GET_MAX_CLOCK_RATE	0x00030004
#define MBOX_CLOCK_CORE		4
int mbox_init(const void *fdt);
int mbox_message(uint32_t *tags, uint32_t words);
int mbox_property(uint32_t tag, uint32_t *val, uint32_t req_words, uint32_t resp_words);
void pi_reboot(void);
uint32_t pi_rsts(uint32_t periph_base);

/* config.c: NUGGET.CFG and the text of TRYBOOT.TXT */
#define TRYBOOT_SIZE	16384u
#define TRYBOOT_MARKER	"# NuggetLoader boot file\n"
#define LAST_MARKER	"# NuggetLoader last choice\n"
#define ROM_PATH_MAX	200	/* as written; FAT_PATH_MAX for the firmware */
#undef NAME_MAX
#define NAME_MAX	48
#define MAX_ENTRIES	32
struct entry {
	char name[NAME_MAX];
	char path[ROM_PATH_MAX];
	char options[256];	/* lines for TRYBOOT.TXT */
	int bootmenu;		/* open the boot screen of the Kickstart */
	int boot;		/* path is a ready text for TRYBOOT.TXT, not a ROM */
};
struct config {
	int timeout;		/* seconds; 0: no menu unless a button is held */
	char def[ROM_PATH_MAX];	/* "last", number, name or path */
	int count, bad_line;
	struct entry entry[MAX_ENTRIES];
};
int same_name(const char *a, const char *b);
void config_parse(struct config *c, const char *text, uint32_t len);
int config_default(const struct config *c, const char *last);
#define SWAP_KEEP	-1	/* as in config.txt and the options of the entry; else 0 (no swap) to 3 (DF0 with DF3) */
int swap_in_text(const char *text, uint32_t len);
int tryboot_text(const struct entry *en, const char *path, const char *text, uint32_t len, int swap, char *out);

/* tryboot.c: files on the card, start through one restart of the Pi */
int read_text(const char *name, char *dst);
int rom_there(const char *path, char out[FAT_PATH_MAX]);
int rom_size_ok(uint32_t size);
int tryboot_write(const struct entry *en, int swap, char *work);
int tryboot_flag(void);
void last_read(char *work, char name[ROM_PATH_MAX]);
void last_write(char *work, const char *name);

/* browse.c: the ROM files in the folder roms */
#define ROMS_DIR	"roms"
#define MAX_ROMS	500
struct rom_file {
	char path[ROM_PATH_MAX];
	uint32_t size;
};
int browse_read(struct rom_file *list);

/* input.c: keyboard, mouse, joystick */
enum { IN_UP = 1, IN_DOWN, IN_START, IN_BACK, IN_F1, IN_F2, IN_F10, IN_OTHER, IN_DIGIT = 16 };	/* IN_DIGIT + 1 to 9 */
void input_init(void);
int input_button_held(void);
int input_poll(void);

/* romswap.c: another ROM in the place of the one Emu68 has loaded, by the Pi's DMA */
#define ROM_BASE	0x00f80000u
#define ROM_LOW		0x00e00000u	/* NuggetLoader itself */
#define ROM_SIZE	(512u * 1024)
struct rom_go { uint32_t code, arg; };
int rom_load(const char *path, uint8_t *dst);
int rom_mapped_2mb(void);
int rom_swap(const void *fdt, uint32_t periph, const uint8_t *src, uint32_t size, struct rom_go *go);
void rom_go(const struct rom_go *go);

/* bootscreen.c: the Kickstart opens its boot screen without the mouse buttons */
int bootscreen_open(uint8_t *rom, uint32_t size);

/* autoconfig.c */
struct zorro_board {
	uint8_t  type;		/* er_Type */
	uint8_t  product;
	uint8_t  flags;		/* er_Flags */
	uint16_t manufacturer;
	uint32_t serial;
	uint32_t base;
	uint32_t size;
	int      zorro3;
};
#define MAX_BOARDS	16
int autoconfig(struct zorro_board *boards, int max);

/* fdt.c */
const void *fdt_find_in(uint32_t start, uint32_t end);
int fdt_valid(const void *fdt);
void fdt_print_all(const void *fdt);
const void *fdt_getprop(const void *fdt, const char *node, const char *prop,
			uint32_t *len);
uint32_t fdt_getprop_u32(const void *fdt, const char *path, const char *prop,
			 uint32_t def);
uint32_t fdt_translate(const void *fdt, const char *path, const char *prop,
		       uint32_t addr, int to_parent, uint32_t def);
uint32_t fdt_periph_base(const void *fdt);

/* Emu68 ROM board (src/boards/emu68rom.c in Emu68) */
#define EMU68_MANUFACTURER	0x6d73
#define EMU68_ROM_PRODUCT	0x02

#endif
