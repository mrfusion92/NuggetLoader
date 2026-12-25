// SPDX-License-Identifier: GPL-2.0
/*
 * NuggetLoader: BCM2835 "sdhost" SD controller (the Pi 3's SD card slot),
 * polled. Register layout from Linux drivers/mmc/host/bcm2835.c.
 *
 * Two modes. The safe one: 1-bit bus, one block per command, at most 20 MHz.
 * The fast one, only for what the card reports in its SCR: 4-bit bus, many
 * blocks per command, up to 25 MHz (default speed; the CPU cannot empty the
 * FIFO faster than about 10 MB/s, so high speed would gain nothing). At the
 * first problem in the fast mode, controller and card start again from CMD0
 * in the safe mode, for the rest of this boot, and the blocks are read again.
 *
 * Registers are little-endian 32-bit. The data FIFO is not swapped: a plain
 * 68k long access moves four bytes in card order.
 */
#include "nl.h"

#define SDHOST_OFF	0x202000
#define GPIO_OFF	0x200000
#define GPFSEL4		0x10
#define GPFSEL5		0x14

#define SDCMD	0x00
#define SDARG	0x04
#define SDTOUT	0x08
#define SDCDIV	0x0c
#define SDRSP0	0x10
#define SDHSTS	0x20
#define SDVDD	0x30
#define SDEDM	0x34
#define SDHCFG	0x38
#define SDHBCT	0x3c
#define SDDATA	0x40
#define SDHBLC	0x50

#define SDCMD_NEW		0x8000
#define SDCMD_FAIL		0x4000
#define SDCMD_BUSYWAIT		0x0800
#define SDCMD_NO_RESPONSE	0x0400
#define SDCMD_LONG_RESPONSE	0x0200
#define SDCMD_WRITE		0x0080
#define SDCMD_READ		0x0040

#define SDHSTS_CLEAR		0x7f8
#define SDHSTS_ERRORS		0x0f8	/* timeouts, CRC, FIFO */

#define SDHCFG_SLOW_CARD	(1 << 3)	/* SDCDIV counts in data mode too */
#define SDHCFG_WIDE_EXT_BUS	(1 << 2)	/* 4 data lines */
#define SDHCFG_WIDE_INT_BUS	(1 << 1)

#define SDEDM_FSM_MASK		0xf
#define SDEDM_FSM_IDENTMODE	0x0
#define SDEDM_FSM_DATAMODE	0x1
#define SDEDM_FSM_READWAIT	0x4
#define SDEDM_FORCE_DATA_MODE	(1 << 19)

#define R1_ERRORS		0xfff9a000	/* error bits of the card status */
#define R1_APP_CMD		(1 << 5)

/*
 * SDCDIV holds divider - 2 of the core clock (250-400 MHz on the Pi 3):
 * 1000 gives at most 400 kHz for identification, 18 at most 20 MHz after.
 */
#define CDIV_IDENT	1000
#define CDIV_DATA	18
#define FAST_HZ		25000000	/* limit of the default speed */

#ifdef SDHOST_TEST	/* nuggetboot/test: a made-up controller */
uint32_t mmio_read(uint32_t addr);
void mmio_write(uint32_t addr, uint32_t v);
#else
static inline uint32_t mmio_read(uint32_t addr)
{
	return *(volatile uint32_t *)addr;
}

static inline void mmio_write(uint32_t addr, uint32_t v)
{
	*(volatile uint32_t *)addr = v;
}
#endif

static uint32_t base, gpio;
static int block_addressing;
static uint32_t rca;
static uint32_t core_hz, core_max_hz;	/* 0: not known */
static uint32_t cdiv;			/* SDCDIV for data */
static int fast;			/* fast mode in use */
static int fast_failed;			/* not again in this boot */
static int wide, multi, cmd23;		/* what the fast mode uses */

static uint32_t rd(uint32_t off)
{
	return __builtin_bswap32(mmio_read(base + off));
}

static void wr(uint32_t off, uint32_t v)
{
	mmio_write(base + off, __builtin_bswap32(v));
}

static uint32_t elapsed_ms(uint32_t t0)
{
	static uint32_t per_ms;

	if (!per_ms)
		per_ms = emu68_cntfrq() / 1000 + 1;
	return (emu68_cntval_lo() - t0) / per_ms;
}

static int sd_cmd(uint32_t cmd, uint32_t arg, uint32_t flags, uint32_t *rsp)
{
	uint32_t t0 = emu68_cntval_lo(), c;

	while (rd(SDCMD) & SDCMD_NEW)
		if (elapsed_ms(t0) > 500) {
			nl_printf("sd: CMD%u: controller busy\n", cmd);
			return -1;
		}
	wr(SDHSTS, SDHSTS_CLEAR);
	wr(SDARG, arg);
	wr(SDCMD, cmd | flags | SDCMD_NEW);

	t0 = emu68_cntval_lo();
	while ((c = rd(SDCMD)) & SDCMD_NEW)
		if (elapsed_ms(t0) > 2000) {
			nl_printf("sd: CMD%u: timeout\n", cmd);
			return -1;
		}
	if (c & SDCMD_FAIL) {
		uint32_t hsts = rd(SDHSTS);

		wr(SDHSTS, SDHSTS_CLEAR);
		return -(int)(hsts | 0x10000);	/* caller decides if it matters */
	}
	if (rsp)
		*rsp = rd(SDRSP0);
	return 0;
}

static int app_cmd(uint32_t cmd, uint32_t arg, uint32_t flags, uint32_t *rsp)
{
	int err = sd_cmd(55, rca << 16, 0, NULL);

	return err ? err : sd_cmd(cmd, arg, flags, rsp);
}

/* Wait until the card is back in the transfer state, ready for data. */
static int wait_ready(void)
{
	uint32_t t0 = emu68_cntval_lo(), st;

	do {
		if (!sd_cmd(13, rca << 16, 0, &st) &&
		    ((st >> 9) & 0xf) == 4 && (st & (1 << 8)))
			return 0;
	} while (elapsed_ms(t0) < 1000);
	nl_printf("sd: card not ready, status %08x\n", st);
	return -1;
}

/* As bcm2835_reset_internal() in Linux; also empties the FIFO */
static void host_reset(void)
{
	uint32_t v;

	wr(SDVDD, 0);
	wr(SDCMD, 0);
	wr(SDARG, 0);
	wr(SDTOUT, 0xf00000);
	wr(SDCDIV, 0);
	wr(SDHSTS, SDHSTS_CLEAR);
	wr(SDHCFG, 0);
	wr(SDHBCT, 0);
	wr(SDHBLC, 0);
	v = rd(SDEDM);
	v &= ~((0x1f << 14) | (0x1f << 9));
	v |= (4 << 14) | (4 << 9);		/* FIFO thresholds (silicon bug) */
	wr(SDEDM, v);
	udelay(20000);
	wr(SDVDD, 1);
	udelay(20000);
}

/* Controller and card from the start, up to the transfer state in the safe mode */
static int sd_start(void)
{
	uint32_t v, r, t0;
	int err;

	rca = 0;
	fast = wide = multi = cmd23 = 0;

	/*
	 * GPIO 48-53 to ALT0 (sdhost). The Pi firmware has already done this
	 * (it boots from the card through sdhost); QEMU needs it to route
	 * its SD card to this controller.
	 */
	v = __builtin_bswap32(mmio_read(gpio + GPFSEL4));
	v = (v & ~(077 << 24)) | (044 << 24);
	mmio_write(gpio + GPFSEL4, __builtin_bswap32(v));
	v = __builtin_bswap32(mmio_read(gpio + GPFSEL5));
	v = (v & ~07777) | 04444;
	mmio_write(gpio + GPFSEL5, __builtin_bswap32(v));

	host_reset();
	wr(SDHCFG, SDHCFG_SLOW_CARD | SDHCFG_WIDE_INT_BUS);
	wr(SDCDIV, CDIV_IDENT);
	udelay(1000);

	sd_cmd(0, 0, SDCMD_NO_RESPONSE, NULL);
	udelay(2000);
	err = sd_cmd(8, 0x1aa, 0, &r);
	int v2 = !err && (r & 0xfff) == 0x1aa;

	t0 = emu68_cntval_lo();
	for (;;) {
		err = app_cmd(41, v2 ? 0x40ff8000 : 0x00ff8000, 0, &r);
		/* R3 has no valid CRC: a CRC7 error alone is not a failure */
		if (err && (-err & SDHSTS_ERRORS & ~0x10)) {
			nl_printf("sd: ACMD41 failed (%x): no card?\n", -err);
			return -1;
		}
		if (!err || (-err & 0x10)) {
			r = rd(SDRSP0);
			if (r & 0x80000000)
				break;
		}
		if (elapsed_ms(t0) > 1500) {
			nl_printf("sd: card does not leave idle (OCR %08x)\n", r);
			return -1;
		}
		udelay(10000);
	}
	block_addressing = !!(r & 0x40000000);

	if ((err = sd_cmd(2, 0, SDCMD_LONG_RESPONSE, NULL)) ||
	    (err = sd_cmd(3, 0, 0, &r))) {
		nl_printf("sd: identification failed (%x)\n", -err);
		return -1;
	}
	rca = r >> 16;
	if ((err = sd_cmd(7, rca << 16, SDCMD_BUSYWAIT, NULL))) {
		nl_printf("sd: select failed (%x)\n", -err);
		return -1;
	}
	if (!block_addressing && (err = sd_cmd(16, 512, 0, NULL))) {
		nl_printf("sd: set block length failed (%x)\n", -err);
		return -1;
	}
	cdiv = CDIV_DATA;
	wr(SDCDIV, cdiv);
	nl_printf("sd: card ready, %s, RCA %04x\n",
		  block_addressing ? "SDHC/SDXC" : "SDSC", rca);
	return 0;
}

static int fifo_words(void)
{
	return (rd(SDEDM) >> 4) & 0x1f;
}

/* The controller is idle again after a read */
static int wait_idle(void)
{
	uint32_t t0 = emu68_cntval_lo(), edm, fsm;

	for (;;) {
		edm = rd(SDEDM);
		fsm = edm & SDEDM_FSM_MASK;
		if (fsm == SDEDM_FSM_IDENTMODE || fsm == SDEDM_FSM_DATAMODE)
			return 0;
		if (fsm == SDEDM_FSM_READWAIT) {
			wr(SDEDM, edm | SDEDM_FORCE_DATA_MODE);
			return 0;
		}
		if (elapsed_ms(t0) > 1000)
			return -1;
	}
}

/*
 * Data phase of a read: n words from the FIFO. One read of the fill level,
 * then that many words with nothing between them: each access to a register
 * takes about 0.4 us on the A500, as long as a word on 4 lines at 22 MHz. The
 * controller stops the card clock while the FIFO is full; should it overflow
 * all the same, SDHSTS says so (FIFO error, CRC16).
 */
static int read_words(uint32_t *p, uint32_t n)
{
	uint32_t t0 = 0, spins = 0;

	while (n) {
		uint32_t w = fifo_words();

		if (!w) {
			if (!spins++)
				t0 = emu68_cntval_lo();
			else if (!(spins & 15) &&
				 ((rd(SDHSTS) & SDHSTS_ERRORS) || elapsed_ms(t0) > 500))
				return -1;
			continue;
		}
		spins = 0;
		if (w > n)
			w = n;
		n -= w;
		while (w--)
			*p++ = mmio_read(base + SDDATA);
	}
	return 0;
}

/* One read command of the fast mode; count > 1 only with multi */
static int read_fast(uint32_t lba, uint32_t *p, uint32_t count)
{
	uint32_t r = 0;
	const char *what = "command";
	int err;

	if (count > 1 && cmd23 &&
	    ((err = sd_cmd(23, count, 0, &r)) || (r & R1_ERRORS)))
		goto fail;
	wr(SDHBCT, 512);
	wr(SDHBLC, count);
	err = sd_cmd(count > 1 ? 18 : 17, block_addressing ? lba : lba * 512,
		     SDCMD_READ, &r);
	if (err || (r & R1_ERRORS))
		goto fail;
	what = "data";
	if (read_words(p, count * 128) || wait_idle() ||
	    (rd(SDHSTS) & SDHSTS_ERRORS))
		goto fail;
	what = "stop";
	if (count > 1 && !cmd23 &&
	    ((err = sd_cmd(12, 0, SDCMD_BUSYWAIT, &r)) || (r & R1_ERRORS)))
		goto fail;
	return 0;
fail:
	nl_printf("sd: fast read %u, %u blocks: %s failed (command %x, card %08x, SDHSTS %x, SDEDM %x)\n",
		  lba, count, what, -err, r, rd(SDHSTS), rd(SDEDM));
	return -1;
}

/*
 * Leave the fast mode after an error: stop the card with a controller that
 * works again, then start both from CMD0, which also puts the card back on
 * one data line.
 */
static int fall_back(void)
{
	uint32_t hcfg = SDHCFG_SLOW_CARD | SDHCFG_WIDE_INT_BUS |
			(wide ? SDHCFG_WIDE_EXT_BUS : 0);

	fast = 0;
	fast_failed = 1;
	nl_printf("sd: going on with 1 bit, single blocks\n");
	host_reset();
	wr(SDHCFG, hcfg);
	wr(SDCDIV, cdiv);
	udelay(1000);
	sd_cmd(12, 0, 0, NULL);		/* an error means: nothing to stop */
	udelay(1000);
	return sd_start() && sd_start() ? -1 : 0;
}

/*
 * After sd_start(): use what the card can do. The bus changes on the card
 * first (ACMD6), on the controller only when the card has accepted it.
 */
static int speed_up(void)
{
	uint32_t scr[2], r = 0, div;
	const char *what = "SCR";
	int err;

	/* SD configuration register, 8 bytes on DAT0, highest byte first */
	wr(SDHBCT, sizeof(scr));
	wr(SDHBLC, 1);
	err = app_cmd(51, 0, SDCMD_READ, &r);
	if (err || (r & R1_ERRORS) || read_words(scr, 2) || wait_idle() ||
	    (rd(SDHSTS) & SDHSTS_ERRORS))
		goto fail;

	if ((scr[0] >> 16) & 4) {	/* SD_BUS_WIDTHS: 4 bits */
		what = "4-bit bus";
		err = app_cmd(6, 2, 0, &r);
		if (err || (r & R1_ERRORS) || !(r & R1_APP_CMD))
			goto fail;
		wide = 1;
		wr(SDHCFG, SDHCFG_SLOW_CARD | SDHCFG_WIDE_INT_BUS | SDHCFG_WIDE_EXT_BUS);
	}
	/* CMD18 and CMD12 are mandatory; CMD23 is in CMD_SUPPORT, from SD 3.0 on */
	multi = 1;
	cmd23 = (scr[0] & 0x8002) == 0x8002;
	/*
	 * For the highest core clock: the firmware may raise it at any time.
	 * Not known: the divider of the safe mode stays.
	 */
	if (core_max_hz) {
		div = (core_max_hz + FAST_HZ - 1) / FAST_HZ;
		cdiv = div < 4 ? 2 : div - 2;
		wr(SDCDIV, cdiv);
	}
	udelay(100);
	fast = 1;
	return 0;
fail:
	nl_printf("sd: %s: not usable (command %x, card %08x, SDHSTS %x)\n",
		  what, -err, r, rd(SDHSTS));
	return fall_back();
}

/* Core clock of the VideoCore, which feeds the controller: now and at most */
void sd_core_clock(uint32_t hz, uint32_t max_hz)
{
	core_hz = hz;
	core_max_hz = max_hz > hz ? max_hz : hz;
}

/* Mode for the log, without a newline */
void sd_print_mode(void)
{
	nl_printf("%d bit, %s", fast && wide ? 4 : 1,
		  !fast || !multi ? "single blocks" :
		  cmd23 ? "multi-block (CMD23)" : "multi-block (CMD12)");
	if (core_hz)
		nl_printf(", %u kHz", core_hz / (cdiv + 2) / 1000);
	else
		nl_printf(", core clock / %u", cdiv + 2);
	if (fast_failed)
		nl_printf(", fast mode failed");
}

int sd_init(uint32_t periph_base)
{
	base = periph_base + SDHOST_OFF;
	gpio = periph_base + GPIO_OFF;
	if (sd_start() || (!fast_failed && speed_up()))
		return -1;
	nl_printf("sd: ");
	sd_print_mode();
	nl_printf("\n");
	return 0;
}

/* One block in the safe mode */
static int read_safe(uint32_t lba, void *buf)
{
	int err;

	wr(SDHBCT, 512);
	wr(SDHBLC, 1);
	err = sd_cmd(17, block_addressing ? lba : lba * 512, SDCMD_READ, NULL);
	if (err) {
		nl_printf("sd: read %u failed (%x)\n", lba, -err);
		return -1;
	}
	if (read_words(buf, 128)) {
		nl_printf("sd: read %u: no data, status %x\n", lba, rd(SDHSTS));
		return -1;
	}
	if (rd(SDHSTS) & SDHSTS_ERRORS) {
		nl_printf("sd: read %u: status %x\n", lba, rd(SDHSTS));
		return -1;
	}
	return 0;
}

int sd_read_blocks(uint32_t lba, void *buf, uint32_t count)
{
	uint8_t *p = buf;

	while (count) {
		uint32_t n = !fast || !multi ? 1 :
			     count > SD_MAX_BLOCKS ? SD_MAX_BLOCKS : count;

		if (fast) {
			if (read_fast(lba, (uint32_t *)p, n)) {
				if (fall_back())
					return -1;
				continue;	/* the same blocks again */
			}
		} else if (read_safe(lba, p)) {
			return -1;
		}
		lba += n;
		p += n * 512;
		count -= n;
	}
	return 0;
}

int sd_read(uint32_t lba, void *buf)
{
	return sd_read_blocks(lba, buf, 1);
}

static int write_block(uint32_t lba, const void *buf)
{
	const uint32_t *p = buf;
	uint32_t t0;
	int n = 128, err;

	wr(SDHBCT, 512);
	wr(SDHBLC, 1);
	err = sd_cmd(24, block_addressing ? lba : lba * 512, SDCMD_WRITE, NULL);
	if (err) {
		nl_printf("sd: write %u failed (%x)\n", lba, -err);
		return -1;
	}
	t0 = emu68_cntval_lo();
	while (n) {
		int w = 16 - fifo_words();

		if (w <= 0) {
			if (elapsed_ms(t0) > 500) {
				nl_printf("sd: write %u: data timeout\n", lba);
				return -1;
			}
			continue;
		}
		for (; w && n; w--, n--)
			mmio_write(base + SDDATA, *p++);
	}
	/* Wait for the controller to finish the block, then for the card */
	t0 = emu68_cntval_lo();
	while ((rd(SDEDM) & SDEDM_FSM_MASK) != SDEDM_FSM_DATAMODE)
		if (elapsed_ms(t0) > 1000) {
			nl_printf("sd: write %u: controller stuck (EDM %x)\n",
				  lba, rd(SDEDM));
			return -1;
		}
	if (rd(SDHSTS) & SDHSTS_ERRORS) {
		nl_printf("sd: write %u: status %x\n", lba, rd(SDHSTS));
		return -1;
	}
	return wait_ready();
}

/* Always one block per command, on the bus of the mode in use */
int sd_write(uint32_t lba, const void *buf)
{
	if (!write_block(lba, buf))
		return 0;
	if (!fast || fall_back())
		return -1;
	return write_block(lba, buf);
}
