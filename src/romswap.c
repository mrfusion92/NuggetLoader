// SPDX-License-Identifier: GPL-2.0
/*
 * NuggetLoader: put another ROM in the place of the one that Emu68 has mapped, NuggetLoader itself included, and start
 * it.
 *
 * Emu68 maps its copy read-only for the 68k. The copy is Pi RAM at the same physical address, which the DMA
 * controller reaches. Emu68 never looks again at translated code of this range, not even after a flush of the
 * instruction cache; it frees all translations only when CACR switches that cache from on to off.
 */
#include "nl.h"

#define DMA_OFF		0x7000
#define DMA_CS		0x00
#define DMA_CONBLK_AD	0x04
#define DMA_ENABLE	0xff0
#define CS_ACTIVE	(1u << 0)
#define CS_END		(1u << 1)
#define CS_INT		(1u << 2)
#define CS_ERROR	(1u << 8)
#define CS_WAIT_WRITES	(1u << 28)
#define CS_ABORT	(1u << 30)
#define CS_RESET	(1u << 31)
#define TI_WAIT_RESP	(1u << 3)
#define TI_D_INC	(1u << 4)
#define TI_S_INC	(1u << 8)

#define CACR_IE		0x8000
#define PAGE		4096u

struct cb {			/* little-endian words */
	uint32_t ti, src, dst, len, stride, next, pad[2];
};

#define FILL_MARK	0x4e4c3246	/* "NL2F": tools/mkrom.py, 2 MB image */

struct finish {			/* for the code in RAM */
	uint32_t dma, cb_bus, src, stack, start;
};

static uint32_t rd(uint32_t a) { return __builtin_bswap32(*(volatile uint32_t *)a); }
static void wr(uint32_t a, uint32_t v) { *(volatile uint32_t *)a = __builtin_bswap32(v); }

/* Clean and invalidate, never CINV: the target is mapped read-only */
static void push_pages(uint32_t a, uint32_t len)
{
	uint32_t end = a + len;

	for (a &= ~(PAGE - 1); a < end; a += PAGE)
		__asm__ volatile("cpushp %%dc,(%0)" : : "a"(a) : "memory");
}

static void drop_translations(void)
{
	uint32_t old;

	__asm__ volatile("cpusha %%bc\n\tmovec %%cacr,%0" : "=d"(old) : : "memory");
	__asm__ volatile("movec %0,%%cacr" : : "d"(CACR_IE) : "memory");
	__asm__ volatile("movec %0,%%cacr" : : "d"(0) : "memory");
	__asm__ volatile("movec %0,%%cacr" : : "d"(old) : "memory");
}

/*
 * Can a 68k start at PC after a reset? Emu68 asks nothing: it takes the first two longwords of the block, seen at 0
 * through the overlay. Below 512 KB the overlay itself is meant.
 */
static int start_ok(uint32_t pc, uint32_t size)
{
	uint32_t page = pc & ~(ROM_SIZE - 1);

	return !(pc & 1) && ((pc >= 8 && !page) || page == ROM_LOW || page == ROM_BASE ||
			     (size == 4 * ROM_SIZE && (page == 0x00a80000 || page == 0x00b00000)));
}

/*
 * A ROM of any size that Emu68 loads, from the card (sd_init() was called) to DST, 2 MB of room. 256 KB are doubled, as
 * by Emu68, and a byte-swapped ROM is put right. Its size in memory, -1, or -2 for a ROM with a strange start
 */
int rom_load(const char *path, uint8_t *dst)
{
	struct fat f;
	uint32_t cluster, size, i;
	const uint8_t *kick;
	uint8_t t;

	if (fat_mount(&f) || fat_find(&f, path, &cluster, &size)) {
		nl_printf("%s not found on the card\n", path);
		return -1;
	}
	if (!rom_size_ok(size)) {
		nl_printf("%s has %u bytes: Emu68 loads only 256 KB, 512 KB, 1 MB and 2 MB\n", path, size);
		return -1;
	}
	if (fat_read_file(&f, cluster, size, dst, 4 * ROM_SIZE, 0) < 0) {
		nl_printf("%s cannot be read\n", path);
		return -1;
	}
	if (size == ROM_SIZE / 2) {
		memcpy(dst + size, dst, size);
		size = ROM_SIZE;
	}
	kick = dst + size - ROM_SIZE;		/* the part for 0xF80000: Emu68 looks there for swapped bytes */
	if (kick[2] == 0xf9 && kick[3] == 0x4e)
		for (i = 0; i < size; i += 2) {
			t = dst[i];
			dst[i] = dst[i + 1];
			dst[i + 1] = t;
		}
	i = *(const uint32_t *)(dst + 4);
	nl_printf("First longwords: %08x %08x\n", *(const uint32_t *)dst, i);
	if (!start_ok(i, size)) {
		nl_printf("%s has no start address in a ROM\n", path);
		return -2;
	}
	return size;
}

/* Has Emu68 mapped 0xA80000 and 0xB00000? Yes, unless nugget.rom was cut to 512 KB */
int rom_mapped_2mb(void)
{
	return *(const uint32_t *)0x00a80000 == FILL_MARK && *(const uint32_t *)0x00b00000 == FILL_MARK;
}

static __attribute__((always_inline)) inline uint32_t dma_run(uint32_t dma, uint32_t cb_bus)
{
	volatile uint32_t *cs = (volatile uint32_t *)(dma + DMA_CS);
	uint32_t v, n = 0;

	*cs = __builtin_bswap32(CS_RESET);
	*cs = __builtin_bswap32(CS_END | CS_INT);
	*(volatile uint32_t *)(dma + DMA_CONBLK_AD) = __builtin_bswap32(cb_bus);
	*cs = __builtin_bswap32(CS_ACTIVE | CS_WAIT_WRITES);
	do
		v = __builtin_bswap32(*cs);
	while ((v & CS_ACTIVE) && !(v & CS_ERROR) && ++n < 20000000);
	if (v & (CS_ACTIVE | CS_ERROR)) {
		*cs = __builtin_bswap32(CS_ABORT);
		*cs = __builtin_bswap32(CS_RESET);
	}
	return v;
}

/*
 * The last part, 0xE00000: NuggetLoader itself goes. This function runs as a copy in fast RAM, so it calls nothing and
 * has no constants outside. Different: red screen, the machine has to be switched off. Else RESET, and the new ROM starts.
 */
#define FINISH_SIZE	1024
static void __attribute__((noreturn, noinline, used, optimize("no-tree-loop-distribute-patterns", "no-jump-tables")))
rom_finish(const struct finish *f)
{
	register const uint32_t *a __asm__("a2") = (const uint32_t *)f->src;
	uint32_t p, old, i;

	__asm__ volatile("move.w #0x2700,%%sr" : : : "memory");
	dma_run(f->dma, f->cb_bus);
	for (p = ROM_LOW; p < ROM_LOW + ROM_SIZE; p += PAGE)
		__asm__ volatile("cpushp %%dc,(%0)" : : "a"(p) : "memory");
	__asm__ volatile("cpusha %%bc\n\tmovec %%cacr,%0" : "=d"(old) : : "memory");
	__asm__ volatile("movec %0,%%cacr" : : "d"(CACR_IE) : "memory");
	__asm__ volatile("movec %0,%%cacr" : : "d"(0) : "memory");
	(void)old;
	for (i = 0; i < ROM_SIZE / 4; i++)
		if (a[i] != ((const uint32_t *)ROM_LOW)[i])
			for (;;)
				REG16(COLOR00) = 0x0f00;
	REG16(DMACON) = 0x7fff;
	REG16(COLOR00) = 0;
	__asm__ volatile("movec %0,%%vbr\n\treset\n\tmove.l %2,%%sp\n\tjmp (%1)" : :
			 "d"(0), "a"(f->start), "d"(f->stack) : "memory");
	__builtin_unreachable();
}

/*
 * SRC: the ROM from rom_load() in fast RAM, on a page, with 8 KB free behind 2 MB. Places as in Emu68's start.c. All parts but
 * 0xE00000 are changed and compared here. Returns the number of longwords that differ, or < 0 when nothing was written;
 * with 0, START is what rom_go() needs.
 */
int rom_swap(const void *fdt, uint32_t periph, const uint8_t *src, uint32_t size, struct rom_go *go)
{
	static const uint32_t two[4] = { ROM_LOW, 0x00a80000, 0x00b00000, ROM_BASE };
	volatile struct cb *cb = (volatile struct cb *)(src + 4 * ROM_SIZE);
	struct finish *fin = (struct finish *)(src + 4 * ROM_SIZE + 512);
	uint32_t mask, dma, cs, t0, i, k, parts = size / ROM_SIZE, bus[4], bus_src, bus_cb, dst[4];
	const uint32_t *a, *b;
	int ch, diff = 0;

	if (parts == 4 && !rom_mapped_2mb()) {
		nl_printf("nugget.rom on the card is not the whole file of 2 MB\n");
		return -1;
	}
	for (i = 0; i < 4; i++)
		dst[i] = parts == 4 ? two[i] : i ? ROM_BASE : ROM_LOW;
	if (parts == 1)		/* the same part in both places */
		parts = 2;
	bus_src = fdt_translate(fdt, "/soc", "dma-ranges", (uint32_t)src, 0, 0);
	bus_cb = fdt_translate(fdt, "/soc", "dma-ranges", (uint32_t)cb, 0, 0);
	for (i = k = 0; i < parts; i++) {
		/* from SRC: since 31/12/2026 Emu68 lists only the fast RAM in dma-ranges, not the ROM below it */
		bus[i] = bus_src ? bus_src + (dst[i] - (uint32_t)src) : 0;
		k |= !bus[i];
	}
	mask = fdt_getprop_u32(fdt, "/soc/dma-controller", "brcm,dma-channel-mask", 0) & 0x35;
	if (!mask)
		mask = fdt_getprop_u32(fdt, "/soc/dma", "brcm,dma-channel-mask", 0) & 0x35;
	if (!bus_src || k || !bus_cb || !mask || ((uint32_t)src & (PAGE - 1))) {
		nl_printf("DMA: no bus address or no free channel (mask %x)\n", mask);
		return -1;
	}
	for (ch = 0; !(mask & (1u << ch)); ch++)	/* 0, 2, 4, 5: full channels */
		;
	dma = periph + DMA_OFF + ch * 0x100;
	for (i = 0; i < parts; i++) {
		cb[i].ti = __builtin_bswap32(TI_S_INC | TI_D_INC | TI_WAIT_RESP);
		cb[i].src = __builtin_bswap32(bus_src + (size == ROM_SIZE ? 0 : i * ROM_SIZE));
		cb[i].dst = __builtin_bswap32(bus[i]);
		cb[i].len = __builtin_bswap32(ROM_SIZE);
		cb[i].stride = cb[i].next = cb[i].pad[0] = cb[i].pad[1] = 0;
	}
	fin->dma = dma;
	fin->cb_bus = bus_cb;
	fin->src = (uint32_t)src;
	fin->stack = *(const uint32_t *)src;
	fin->start = *(const uint32_t *)(src + 4);
	memcpy((uint8_t *)src + 4 * ROM_SIZE + 1024, (const void *)rom_finish, FINISH_SIZE);
	push_pages((uint32_t)src, 4 * ROM_SIZE + PAGE);
	for (i = 0; i < parts; i++)
		push_pages(dst[i], ROM_SIZE);

	wr(periph + DMA_OFF + DMA_ENABLE, rd(periph + DMA_OFF + DMA_ENABLE) | 1u << ch);
	for (i = 1; i < parts; i++) {
		t0 = emu68_cntval_lo();
		cs = dma_run(dma, bus_cb + i * sizeof(*cb));
		t0 = (emu68_cntval_lo() - t0) / (emu68_cntfrq() / 1000000 + 1);
		push_pages(dst[i], ROM_SIZE);
		a = (const uint32_t *)(src + (size == ROM_SIZE ? 0 : i * ROM_SIZE));
		b = (const uint32_t *)dst[i];
		for (k = 0, ch = 0; k < ROM_SIZE / 4; k++)
			ch += a[k] != b[k];
		diff += ch;
		nl_printf("DMA to %08x: CS %08x, %u us, %d longwords differ\n", bus[i], cs, t0, ch);
	}
	drop_translations();
	go->code = (uint32_t)src + 4 * ROM_SIZE + 1024;
	go->arg = (uint32_t)fin;
	return diff;
}

void rom_go(const struct rom_go *go)
{
	((void (*)(const struct finish *))go->code)((const struct finish *)go->arg);
}
