// SPDX-License-Identifier: GPL-2.0
/*
 * Test of NuggetLoader's SD reads (sdhost.c, fat.c) on a made-up sdhost
 * controller with an SD card that makes errors on demand. Runs as a Linux
 * program under qemu-m68k (run.sh), so with the byte order of the ROM.
 *
 * The card keeps to the rules: a command in the wrong state gets no answer,
 * a different number of data lines on both sides gives CRC errors, only CMD0
 * takes the card back to one line. "Rule" failures are mistakes of the driver
 * (card clock too high, commands or widths that the card has not offered, a
 * read of an empty FIFO).
 */
#include "nl.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define PERIPH		0x01000000u
#define HOST		(PERIPH + 0x202000)
#define CARD_BLOCKS	24576u

enum { SDCMD = 0, SDARG = 4, SDTOUT = 8, SDCDIV = 0xc, SDRSP0 = 0x10, SDHSTS = 0x20,
       SDVDD = 0x30, SDEDM = 0x34, SDHCFG = 0x38, SDHBCT = 0x3c, SDDATA = 0x40, SDHBLC = 0x50 };

/* What goes wrong, at the fault_at-th chance */
enum fault { NONE, CMD_TIMEOUT, CMD_CRC, CMD_STUCK, R1_ERROR, DATA_CRC, DATA_STALL, FIFO_ERROR,
	     ACMD6_REFUSED, ACMD6_LOST, CMD12_FAILED, SCR_BAD, CARD_DEAD, NFAULTS };
static const char *const fault_name[NFAULTS] = {
	"none", "command timeout", "command CRC", "command never ends", "error in the card status",
	"data CRC", "data stops", "FIFO error", "ACMD6 refused", "ACMD6 answer lost", "CMD12 failed",
	"SCR not readable", "card dead" };
static enum fault fault;
static int fault_at, fault_seen, fault_always;

static uint8_t *card;			/* contents */
static uint32_t now, reg_arg, reg_cmd, reg_hsts, reg_edm, reg_hcfg, reg_cdiv, reg_bct, reg_blc, rsp;
static int opt_sdhc, opt_wide, opt_cmd23;
static uint32_t opt_core;		/* real core clock */
static enum { IDLE, READY, IDENT, STBY, TRAN, DATA, RCV } state;
static int app, card_wide, dead, set_count, open_ended;
static const uint8_t *src;
static uint8_t scr[8], small[512];
static uint32_t words, stall_at, wpos, wlba;
static int data_crc;
static int rules, checks, failed;
static int n_cmd18, n_cmd23, n_cmd12, n_cmd17, n_cmd0, n_wide_reads;

char nl_log[NL_LOG_SIZE];
uint32_t nl_log_len;
static int verbose;

void console_putc(char c)
{
	if (nl_log_len < NL_LOG_SIZE - 1)
		nl_log[nl_log_len++] = c;
	if (verbose)
		putchar(c);
}

uint32_t emu68_cntfrq(void) { return 19200000; }
uint32_t emu68_cntval_lo(void) { return now += 20; }
void udelay(uint32_t us) { now += us * 20; }

static void rule(int ok, const char *what)
{
	if (ok)
		return;
	if (rules++ < 5)
		printf("  rule broken: %s (CMD%u, state %d)\n", what, reg_cmd & 63, state);
}

static void check(int ok, const char *what)
{
	checks++;
	if (ok)
		return;
	failed++;
	printf("FAIL %s (SDHC %d, 4 bit %d, CMD23 %d, core %u, fault \"%s\" at %d%s)\n", what, opt_sdhc,
	       opt_wide, opt_cmd23, opt_core, fault_name[fault], fault_at, fault_always ? " and later" : "");
}

/* One more chance for fault f: does it happen now? */
static int hit(enum fault f)
{
	if (fault != f)
		return 0;
	fault_seen++;
	return fault_always ? fault_seen > fault_at : fault_seen == fault_at + 1;
}

static uint32_t card_clock(void) { return opt_core / (reg_cdiv + 2); }

static void send(const uint8_t *p, uint32_t bytes)
{
	src = p;
	words = bytes / 4;
	data_crc = card_wide != !!(reg_hcfg & 4);
	stall_at = 0xffffffff;
	rule(card_wide || !(reg_hcfg & 4), "controller on 4 lines, card on 1");
	rule(reg_bct * reg_blc == bytes, "byte or block count");
	if (hit(DATA_CRC)) {
		data_crc = 1;
	} else if (hit(DATA_STALL)) {
		stall_at = words > 40 ? words - 37 : 1;
	}
	reg_edm = (reg_edm & ~15u) | 2;
}

static void data_end(void)
{
	if (data_crc)
		reg_hsts |= 0x20;
	if (hit(FIFO_ERROR))
		reg_hsts |= 0x08;
	reg_edm = (reg_edm & ~15u) | (open_ended ? 4 : 1);
	if (state == DATA && !open_ended)
		state = TRAN;
}

static void command(uint32_t v)
{
	uint32_t c = v & 63, arg = reg_arg, blocks;
	int was_app = app, ok = 0, scr_cmd = 0;

	reg_cmd = v & ~0x8000u;
	app = 0;
	rule(state >= STBY || card_clock() <= 400000, "identification clock");
	rule(state < STBY || card_clock() <= 25000000, "data clock");
	if (hit(CARD_DEAD))
		dead = 1;
	if (dead)
		goto timeout;
	if (c != 0 && c != 8 && c != 55 && c != 41) {
		if (hit(CMD_STUCK)) {
			reg_cmd |= 0x8000;
			return;
		}
		if (hit(CMD_TIMEOUT))
			goto timeout;
	}
	rsp = state << 9 | 1 << 8;
	if (was_app && c != 41)
		rsp |= 1 << 5;
	switch (c) {
	case 0:
		n_cmd0++;
		state = IDLE;
		card_wide = set_count = open_ended = 0;
		words = 0;
		return;
	case 8:
		ok = state == IDLE;
		rsp = arg;
		break;
	case 55:
		ok = state == IDLE || state == TRAN;
		app = ok;
		break;
	case 41:
		ok = was_app && state == IDLE;
		rsp = 0x80ff8000 | (opt_sdhc ? 1u << 30 : 0);
		if (ok)
			state = READY;
		reg_hsts |= 0x10;		/* R3 has no CRC */
		reg_cmd |= 0x4000;
		if (ok)
			return;
		break;
	case 2:
		ok = state == READY;
		state = ok ? IDENT : state;
		break;
	case 3:
		ok = state == IDENT;
		state = ok ? STBY : state;
		rsp = 0x12340000;
		break;
	case 7:
		ok = state == STBY && arg >> 16 == 0x1234;
		state = ok ? TRAN : state;
		break;
	case 13:
		ok = state >= STBY && arg >> 16 == 0x1234;
		break;
	case 16:
		ok = state == TRAN && arg == 512;
		break;
	case 51:
		ok = was_app && state == TRAN;
		if (ok && hit(SCR_BAD))
			goto timeout;
		scr_cmd = 1;
		break;
	case 6:
		rule(was_app, "CMD6 is not ACMD6");
		rule(opt_wide, "ACMD6 to a card without 4-bit bus");
		ok = was_app && state == TRAN;
		if (ok && hit(ACMD6_REFUSED)) {
			rsp = (rsp & ~(1u << 5)) | 1 << 22;
			return;
		}
		if (ok)
			card_wide = arg == 2;
		if (ok && hit(ACMD6_LOST))
			goto timeout;
		break;
	case 23:
		rule(opt_cmd23, "CMD23 to a card without it");
		n_cmd23++;
		ok = state == TRAN;
		set_count = arg;
		break;
	case 17:
	case 18:
		ok = state == TRAN;
		if (!ok)
			break;
		if (hit(R1_ERROR)) {
			rsp |= 1u << 19;
			return;
		}
		blocks = c == 18 ? reg_blc : 1;
		rule(reg_blc && reg_blc < 512, "block count register");
		rule(c == 17 || !set_count || set_count == (int)blocks, "CMD23 count");
		if (!opt_sdhc) {
			rule(!(arg & 511), "byte address");
			arg /= 512;
		}
		rule(arg + blocks <= CARD_BLOCKS, "address");
		rule(v & 0x40, "read flag");
		open_ended = c == 18 && !set_count;
		set_count = 0;
		*(c == 18 ? &n_cmd18 : &n_cmd17) += 1;
		n_wide_reads += card_wide;
		state = DATA;
		send(card + arg * 512, blocks * 512);
		break;
	case 24:
		ok = state == TRAN;
		if (!ok)
			break;
		wlba = opt_sdhc ? arg : arg / 512;
		wpos = 0;
		state = RCV;
		reg_edm = (reg_edm & ~15u) | 3;
		break;
	case 12:
		n_cmd12++;
		ok = state == DATA;
		if (ok && hit(CMD12_FAILED))
			goto timeout;
		if (ok) {
			state = TRAN;
			open_ended = 0;
			words = 0;
		}
		break;
	default:
		rule(0, "unknown command");
	}
	if (!ok)
		goto timeout;
	if (scr_cmd) {
		memset(scr, 0, sizeof(scr));
		scr[0] = 2;
		scr[1] = 0x30 | (opt_wide ? 5 : 1);
		scr[2] = 0x80;
		scr[3] = opt_cmd23 ? 2 : 0;
		state = DATA;
		send(scr, 8);
	}
	if (c != 8 && c != 55 && hit(CMD_CRC)) {
		reg_hsts |= 0x10;
		reg_cmd |= 0x4000;
	}
	return;
timeout:
	reg_hsts |= 0x40;
	reg_cmd |= 0x4000;
}

/* How many words the FIFO shows: changes from read to read */
static uint32_t level(void)
{
	static uint32_t x = 1;
	uint32_t n = words;

	if (stall_at != 0xffffffff)
		n = words > stall_at ? words - stall_at : 0;
	if (state == RCV)
		return x++ % 17;
	x = x * 1103515245 + 12345;
	return n > (x >> 16) % 17 ? (x >> 16) % 17 : n;
}

static uint32_t shown;

uint32_t mmio_read(uint32_t addr)
{
	uint32_t v = 0;

	now += 8;			/* 0.4 us */
	if (addr < HOST)
		return 0;
	switch (addr - HOST) {
	case SDCMD: v = reg_cmd; break;
	case SDRSP0: v = rsp; break;
	case SDHSTS: v = reg_hsts; break;
	case SDEDM: shown = level(); v = (reg_edm & ~0x1f0u) | shown << 4; break;
	case SDDATA:
		rule(shown && words, "read of an empty FIFO");
		if (!words)
			return 0;
		shown--;
		memcpy(&v, src, 4);
		if (data_crc && words == 1)
			v ^= 0x10;		/* a wrong bit */
		src += 4;
		if (!--words)
			data_end();
		return v;			/* in card order */
	}
	return __builtin_bswap32(v);
}

void mmio_write(uint32_t addr, uint32_t raw)
{
	uint32_t v = __builtin_bswap32(raw);

	now += 8;
	if (addr < HOST)
		return;
	switch (addr - HOST) {
	case SDCMD:
		if (v & 0x8000)
			command(v);
		else
			reg_cmd = 0;
		break;
	case SDARG: reg_arg = v; break;
	case SDCDIV: reg_cdiv = v; break;
	case SDHSTS: reg_hsts &= ~v; break;
	case SDVDD:
		if (!v)
			words = 0;
		if (v && (reg_edm & 15) > 1)
			reg_edm &= ~15u;
		break;
	case SDEDM:
		if (v & 1 << 19)
			v = (v & ~15u) | 1;
		reg_edm = v & ~(1u << 19);
		break;
	case SDHCFG: reg_hcfg = v; break;
	case SDHBCT: reg_bct = v; break;
	case SDHBLC: reg_blc = v; break;
	case SDDATA:
		rule(state == RCV && shown < 16, "write to a full FIFO");
		shown++;
		if (state != RCV)
			break;
		memcpy(small + wpos, &raw, 4);
		wpos += 4;
		if (wpos == 512) {
			state = TRAN;
			reg_edm = (reg_edm & ~15u) | 1;
			if (hit(DATA_CRC) || card_wide != !!(reg_hcfg & 4))
				reg_hsts |= 0x20;
			else
				memcpy(card + wlba * 512, small, 512);
		}
		break;
	}
}

/* --- a FAT32 file system without partition table */
#define NFILES	9
static const uint32_t size_of[NFILES] = { 1, 511, 512, 513, 65536, 200000, 1500001, 262144, 700 * 512 + 3 };
static const uint32_t frag_of[NFILES] = { 0, 0, 0, 0, 1, 3, 0, 100, 257 };	/* clusters in a row, 0: all */

static void le(uint8_t *p, uint32_t v, int n)
{
	while (n--) {
		*p++ = v;
		v >>= 8;
	}
}

static uint8_t pattern(int file, uint32_t i) { return (i * 7 + (i >> 9) * 13 + file * 31) ^ (i >> 16); }

static void make_card(uint32_t spc)
{
	uint32_t fatsz = (CARD_BLOCKS / spc * 4 + 511) / 512, fat = 32, data = fat + fatsz, next = 3, i;
	uint8_t *f = card + fat * 512, *root = card + data * 512;
	int n;

	memset(card, 0xe5, CARD_BLOCKS * 512);
	memset(card, 0, (data + spc) * 512);
	le(card + 11, 512, 2);
	card[13] = spc;
	le(card + 14, fat, 2);
	card[16] = 1;
	le(card + 32, CARD_BLOCKS, 4);
	le(card + 36, fatsz, 4);
	le(card + 44, 2, 4);
	le(card + 510, 0xaa55, 2);
	le(f + 8, 0x0fffffff, 4);
	for (n = 0; n < NFILES; n++) {
		uint32_t left = size_of[n], pos = 0, prev = 0, run = 0;

		memcpy(root + n * 32, "FILE0   BIN", 11);
		root[n * 32 + 4] += n;
		le(root + n * 32 + 20, next >> 16, 2);
		le(root + n * 32 + 26, next, 2);
		le(root + n * 32 + 28, left, 4);
		while (pos < left) {
			if (frag_of[n] && run == frag_of[n]) {
				next++;
				run = 0;
			}
			if (prev)
				le(f + prev * 4, next, 4);
			for (i = 0; i < spc * 512 && pos < left; i++, pos++)
				card[(data + (next - 2) * spc) * 512 + i] = pattern(n, pos);
			prev = next++;
			run++;
		}
		le(f + prev * 4, 0x0fffffff, 4);
	}
}

/* Read one file and compare; the bytes behind it must stay */
static int read_file(const struct fat *fs, int n)
{
	static uint8_t *buf;
	uint32_t cluster, size, i;
	char name[] = "file0.bin";

	if (!buf)
		buf = malloc(2 << 20);
	name[4] += n;
	memset(buf, 0xa5, size_of[n] + 1024);
	if (fat_find(fs, name, &cluster, &size) || size != size_of[n] ||
	    fat_read_file(fs, cluster, size, buf, 2 << 20, 0) != (int)size)
		return 0;
	for (i = 0; i < size; i++)
		if (buf[i] != pattern(n, i))
			return 0;
	for (; i < size + 1024; i++)
		if (buf[i] != 0xa5)
			return 0;
	return 1;
}

static int said(const char *s)
{
	nl_log[nl_log_len] = 0;
	return !!strstr(nl_log, s);
}

#include "../src/sdhost.c"

static void power_on(enum fault f, int at, int always)
{
	fault = f;
	fault_at = at;
	fault_always = always;
	fault_seen = 0;
	dead = app = set_count = open_ended = 0;
	/* As a kernel leaves the card before a reset: selected, 4 lines */
	state = TRAN;
	card_wide = 1;
	reg_hcfg = 4;
	reg_edm = 1;
	words = 0;
	fast_failed = fast = 0;
	nl_log_len = 0;
	n_cmd0 = n_cmd12 = n_cmd17 = n_cmd18 = n_cmd23 = n_wide_reads = 0;
}

int main(int argc, char **argv)
{
	static const uint32_t cores[] = { 250000000, 350000000, 400000000, 0 };
	static const uint32_t spcs[] = { 1, 8, 32 };
	uint32_t before[128], block[128], i;
	struct fat fs;
	int n, k, mode, at, fallbacks = 0;

	verbose = argc > 1 && !strcmp(argv[1], "-v");
	card = malloc(CARD_BLOCKS * 512);

	/* Without errors: every kind of card, clock and cluster size */
	for (k = 0; k < 3; k++) {
		make_card(spcs[k]);
		for (mode = 0; mode < 32; mode++) {
			opt_sdhc = mode & 1;
			opt_wide = !!(mode & 2);
			opt_cmd23 = !!(mode & 4);
			opt_core = cores[mode >> 3];
			sd_core_clock(opt_core, opt_core);
			if (!opt_core)
				opt_core = 400000000;	/* the driver does not know it */
			power_on(NONE, 0, 0);
			check(!sd_init(PERIPH) && !fat_mount(&fs), "mount");
			for (n = 0; n < NFILES; n++)
				check(read_file(&fs, n), "file contents");
			check(!said("fail") && n_cmd18 > 0, "no fallback, multi-block used");
			check(opt_wide ? n_wide_reads == n_cmd17 + n_cmd18 : !n_wide_reads, "bus width");
			check(opt_cmd23 ? !n_cmd12 && n_cmd23 == n_cmd18 : n_cmd12 == n_cmd18, "CMD12 or CMD23");
			memset(block, 0x5a + mode, 512);
			check(!sd_write(CARD_BLOCKS - 1, block) &&
			      !memcmp(card + (CARD_BLOCKS - 1) * 512, block, 512), "write");
			/* Again from the state it leaves, as sdlog.c and the kernel do */
			check(!sd_init(PERIPH) && !fat_mount(&fs) && read_file(&fs, 5), "second start");
		}
	}

	/* The core clock can rise after it was asked */
	power_on(NONE, 0, 0);
	opt_core = 400000000;
	opt_wide = 1;
	sd_core_clock(250000000, 400000000);
	check(!sd_init(PERIPH) && !fat_mount(&fs) && read_file(&fs, 6), "clock for the highest rate");

	/* Every error at every place: the right bytes all the same */
	make_card(8);
	for (mode = 0; mode < 4; mode++) {
		opt_sdhc = !(mode & 1);
		opt_cmd23 = !!(mode & 2);
		opt_wide = 1;
		for (fault = CMD_TIMEOUT; fault < CARD_DEAD; fault++) {
			enum fault f = fault;

			for (at = 0;; at++) {
				int ok;

				power_on(f, at, 0);
				ok = !sd_init(PERIPH) && !fat_mount(&fs) && read_file(&fs, 5) && read_file(&fs, 8);
				if (fault_seen <= at) {
					check(ok && !fast_failed, "fault beyond the end");
					break;
				}
				if (!ok) {
					/* only where the safe mode fails as before: identification */
					check(!fast_failed && !n_wide_reads && !n_cmd17 &&
					      (said("identification failed") || said("select failed") ||
					       said("set block length failed")),
					      "file contents after an error");
					continue;
				}
				check(fast_failed && !fast && !card_wide && !(reg_hcfg & 4) && reg_cdiv == 18 &&
				      said("going on with 1 bit, single blocks"), "safe mode after an error");
				fallbacks++;
				/* stays there at the next start, and can write the log */
				n_cmd18 = n_wide_reads = 0;
				memset(block, at, 512);
				check(!sd_init(PERIPH) && !fat_mount(&fs) && read_file(&fs, 5) &&
				      !sd_write(CARD_BLOCKS - 1, block) &&
				      !memcmp(card + (CARD_BLOCKS - 1) * 512, block, 512) &&
				      !n_cmd18 && !n_wide_reads, "later start in the safe mode");
			}
		}
	}
	check(fallbacks > 100, "errors were made");

	/* Errors that stay: an error for the caller, no endless loop, nothing wrong passed as right */
	for (fault = CMD_TIMEOUT; fault < NFAULTS; fault++) {
		enum fault f = fault;

		if (f == ACMD6_REFUSED || f == ACMD6_LOST || f == CMD12_FAILED || f == SCR_BAD)
			continue;
		for (at = 0; at < 60; at++) {
			power_on(f, at, 1);
			if (!sd_init(PERIPH) && !fat_mount(&fs) && read_file(&fs, 5) && read_file(&fs, 8))
				check(fault_seen <= at, "an error that stays is reported");
			else
				check(1, "");
		}
	}

	/* A write that fails in the fast mode is made again in the safe one */
	power_on(DATA_CRC, 1, 0);		/* chance 0 is the SCR */
	memcpy(before, card + (CARD_BLOCKS - 2) * 512, 512);
	for (i = 0; i < 128; i++)
		block[i] = i * 0x01010101 ^ before[i] ^ 0xffffffff;
	check(!sd_init(PERIPH) && fast && !sd_write(CARD_BLOCKS - 2, block) && fast_failed &&
	      !memcmp(card + (CARD_BLOCKS - 2) * 512, block, 512), "write again after an error");

	check(!rules, "rules of card and controller");
	printf("%d checks, %d failed, %d fallbacks\n", checks, failed, fallbacks);
	return failed != 0;
}
