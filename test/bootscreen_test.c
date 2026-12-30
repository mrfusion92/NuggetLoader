// SPDX-License-Identifier: GPL-2.0
/*
 * bootscreen.c on the build machine, with made-up ROMs. With IN OUT: change a real Kickstart of 512 KB or more, to start
 * it in an emulator.
 */
#include <stdio.h>
#include "nl.h"

int memcmp(const void *a, const void *b, size_t n);	/* string.h and nl.h do not go together */

static int checks, failed;
static uint8_t rom[4 * ROM_SIZE], old[4 * ROM_SIZE];
#define OK(x) (checks++, (x) ? 0 : (failed++, printf("line %d: %s\n", __LINE__, #x)))

#define LEFT	"\x20\x7c\x00\xbf\xe0\x01\x08\x10\x00\x06"
#define RIGHT	"\x20\x7c\x00\xdf\xf0\x16\x08\x10\x00"
static const char k204[] = LEFT "\x66\x00\x00\xda\x4e\x71" RIGHT "\x02\x66\x00\x00\xb8";
static const char k31[] = LEFT "\x67\x04\x42\x2f\x00\x32" RIGHT "\x0a\x67\x04\x42\x2f\x00\x32";
static const char k47[] = "\x72\x60\xe1\x89\xc0\x81\x0c\x80\x00\x00\x60\x00\x67\x0e";

static const char k44[] = "\x72\x60\xe1\x89\xce\x81\x0c\x87\x00\x00\x60\x00\x57\xc1\x44\x01\x48\x81";

static uint32_t sum(const uint8_t *p)
{
	uint64_t s = 0;
	uint32_t i;

	for (i = 0; i < ROM_SIZE; i += 4)
		s += (uint32_t)p[i] << 24 | p[i + 1] << 16 | p[i + 2] << 8 | p[i + 3];
	while (s >> 32)
		s = (s & 0xffffffff) + (s >> 32);
	return s;
}

static void fill(void)
{
	uint32_t i, k, v;

	for (i = 0; i < sizeof(rom); i++)
		rom[i] = i * 7 + (i >> 8);
	for (k = 0; k < 4; k++) {		/* a good checksum in each part */
		uint8_t *p = rom + k * ROM_SIZE + ROM_SIZE - 24;

		memset(p, 0, 4);
		v = ~sum(rom + k * ROM_SIZE);
		for (i = 0; i < 4; i++)
			p[i] = v >> (24 - 8 * i);
	}
}

static void set32(uint8_t *p, uint32_t v)
{
	int i;

	for (i = 0; i < 4; i++)
		p[i] = v >> (24 - 8 * i);
}

static void header(uint8_t *kick, uint32_t at, uint32_t skip, uint32_t name, uint32_t init)
{
	kick[at] = 0x4a;
	kick[at + 1] = 0xfc;
	set32(kick + at + 2, ROM_BASE + at);
	set32(kick + at + 6, ROM_BASE + skip);
	set32(kick + at + 14, ROM_BASE + name);
	set32(kick + at + 22, ROM_BASE + init);
}

/* In part PART: exec at 0xb6, "bootmenu" at 0x24290 behind it, with the code AT bytes after its start; a good checksum */
static void put(int part, uint32_t at, const char *code, uint32_t n)
{
	uint8_t *kick = rom + part * ROM_SIZE;

	header(kick, 0xb6, 0x24280, 0x100, 0x200);
	memcpy(kick + 0x100, "exec.library", 13);
	header(kick, 0x24290, 0x26000, 0x24300, 0x25000);
	memcpy(kick + 0x24300, "bootmenu", 9);
	memcpy(kick + 0x25000 + at, code, n);
	memset(kick + ROM_SIZE - 24, 0, 4);
	set32(kick + ROM_SIZE - 24, ~sum(kick));
	memcpy(old, rom, sizeof(rom));
}
#define PUT(part, at, code) put(part, at, code, sizeof(code) - 1)
#define CODE(part) (rom + (part) * ROM_SIZE + 0x25000)

static int changed(uint32_t from, uint32_t to)
{
	uint32_t i;
	int n = 0;

	for (i = from; i < to; i++)
		n += rom[i] != old[i];
	return n;
}

static int patch_file(const char *in, const char *out)
{
	FILE *f = fopen(in, "rb");
	size_t n = f ? fread(rom, 1, sizeof(rom), f) : 0;

	if (f)
		fclose(f);
	if (!n || n % ROM_SIZE || !bootscreen_open(rom, n)) {
		printf("%s: no boot screen\n", in);
		return 1;
	}
	f = fopen(out, "wb");
	if (!f || fwrite(rom, 1, n, f) != n || fclose(f))
		return 1;
	printf("%s: changed\n", in);
	return 0;
}

int main(int argc, char **argv)
{
	if (argc == 3)
		return patch_file(argv[1], argv[2]);

	fill();
	memcpy(old, rom, sizeof(rom));
	OK(!bootscreen_open(rom, ROM_SIZE) && !changed(0, sizeof(rom)));	/* no modules: DiagROM */

	PUT(0, 0x4c, k204);
	OK(bootscreen_open(rom, ROM_SIZE) && sum(rom) == 0xffffffff && changed(0, ROM_SIZE - 24) == 8);
	OK(!memcmp(CODE(0) + 0x4c + 10, "\x4e\x71\x4e\x71", 4) && !memcmp(CODE(0) + 0x4c + 26, "\x4e\x71\x4e\x71", 4));
	memcpy(old, rom, sizeof(rom));
	OK(!bootscreen_open(rom, ROM_SIZE) && !changed(0, sizeof(rom)));	/* a second time */

	fill();
	PUT(3, 0x42, k31);			/* 2 MB: only the last part changes */
	OK(bootscreen_open(rom, 4 * ROM_SIZE) && sum(rom + 3 * ROM_SIZE) == 0xffffffff && !changed(0, 3 * ROM_SIZE));
	OK(CODE(3)[0x42 + 10] == 0x60 && CODE(3)[0x42 + 26] == 0x60 && changed(3 * ROM_SIZE, 4 * ROM_SIZE - 24) == 2);

	fill();
	PUT(1, 0xfa, k47);
	OK(bootscreen_open(rom, 2 * ROM_SIZE) && CODE(1)[0xfa + 12] == 0x60 && sum(rom + ROM_SIZE) == 0xffffffff);
	OK(changed(0, 2 * ROM_SIZE - 24) == 1);

	fill();
	PUT(3, 0xca, k44);
	OK(bootscreen_open(rom, 4 * ROM_SIZE) && CODE(3)[0xca + 12] == 0x50 && sum(rom + 3 * ROM_SIZE) == 0xffffffff);
	OK(changed(0, 4 * ROM_SIZE - 24) == 1);

	fill();
	PUT(0, 0x1000, k31);			/* not at the start of the module */
	OK(!bootscreen_open(rom, ROM_SIZE) && !changed(0, sizeof(rom)));

	fill();
	put(0, 0x42, k31, 16);			/* the left button alone */
	OK(!bootscreen_open(rom, ROM_SIZE) && !changed(0, sizeof(rom)));

	fill();
	PUT(0, 0x42, k31);			/* headers that point outside */
	set32(rom + 0xb6 + 6, 0xffffffff);
	set32(rom + 0xb6 + 14, 0);
	OK(!bootscreen_open(rom, ROM_SIZE));
	PUT(0, 0x42, k31);
	set32(rom + 0x24290 + 22, 0x00fffffe);
	OK(!bootscreen_open(rom, ROM_SIZE));

	printf("boot screen: %d checks, %d failed\n", checks, failed);
	return !!failed;
}
