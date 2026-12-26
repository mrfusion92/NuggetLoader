// SPDX-License-Identifier: GPL-2.0
/*
 * NuggetLoader: the files on the card, and the start of an entry through one restart of the Pi.
 *
 * TRYBOOT.TXT gets the text of config.c; the one-shot flag of the Pi firmware makes the next start read it in place of
 * config.txt. TRYBOOT.TXT and NUGGET.SAV exist already, with a fixed size and our marker in the first line: only their
 * data sectors are written, never the FAT or the directory.
 */
#include "nl.h"

#define TAG_GET_REBOOT_FLAGS	0x00030064
#define TAG_SET_REBOOT_FLAGS	0x00038064
#define FLAG_TRYBOOT		1

static uint8_t sec[512] __attribute__((aligned(4)));

/* A file of at most TRYBOOT_SIZE bytes: its size or -1 */
int read_text(const char *name, char *dst)
{
	struct fat f;
	uint32_t cluster, size;

	if (fat_mount(&f) || fat_find(&f, name, &cluster, &size)) {
		nl_printf("%s not found on the card\n", name);
		return -1;
	}
	if (size > TRYBOOT_SIZE || (size && fat_read_file(&f, cluster, size, dst, TRYBOOT_SIZE, 0) < 0)) {
		nl_printf("%s cannot be read or is bigger than %u bytes\n", name, TRYBOOT_SIZE);
		return -1;
	}
	return size;
}

int rom_size_ok(uint32_t size)
{
	return size == 256 * 1024 || size == 512 * 1024 || size == 1024 * 1024 || size == 2048 * 1024;
}

/* Is the ROM on the card, with a size that Emu68 loads? Its path for config.txt. 0 or -1 */
int rom_there(const char *path, char out[FAT_PATH_MAX])
{
	struct fat f;
	uint32_t cluster, size;

	if (fat_mount(&f) || fat_resolve(&f, path, &cluster, &size, out, FAT_PATH_MAX)) {
		nl_printf("%s not found on the card\n", path);
		return -1;
	}
	if (!rom_size_ok(size)) {
		nl_printf("%s has %u bytes: Emu68 loads only 256 KB, 512 KB, 1 MB and 2 MB\n", path, size);
		return -1;
	}
	return 0;
}

static int differs(const char *a, const char *b)
{
	int i;

	for (i = 0; i < 512; i++)
		if (a[i] != b[i])
			return 1;
	return 0;
}

/* SIZE bytes, whole sectors, into a file that has this size and starts with MARKER. 0 or -1 */
static int write_file(const char *name, const char *marker, const char *data, uint32_t size)
{
	struct fat f;
	uint32_t first, cluster, have, pos, s;
	int pass;

	if (fat_mount(&f) || fat_find(&f, name, &first, &have)) {
		nl_printf("%s not found on the card\n", name);
		return -1;
	}
	if (have != size || first < 2 || sd_read(fat_cluster_lba(&f, first), sec) ||
	    strncmp((const char *)sec, marker, strlen(marker))) {
		nl_printf("%s is not the one of NuggetLoader: not changed\n", name);
		return -1;
	}
	/* Pass 0: is the whole cluster chain there? 1: write, 2: compare */
	for (pass = 0; pass < 3; pass++)
		for (pos = 0, cluster = first; pos < size; cluster = fat_next(&f, cluster)) {
			if (cluster < 2) {
				nl_printf("%s: the file system is damaged\n", name);
				return -1;
			}
			for (s = 0; s < f.spc && pos < size; s++, pos += 512) {
				if ((pass == 1 && sd_write(fat_cluster_lba(&f, cluster) + s, data + pos)) ||
				    (pass == 2 && (sd_read(fat_cluster_lba(&f, cluster) + s, sec) ||
						   differs((const char *)sec, data + pos)))) {
					nl_printf("%s cannot be written\n", name);
					return -1;
				}
			}
		}
	return 0;
}

/* TRYBOOT.TXT for the entry, with DF0 swapped as in SWAP; WORK: 2 * TRYBOOT_SIZE bytes. 0 or -1 */
int tryboot_write(const struct entry *en, int swap, char *work)
{
	const char *from = en->boot ? en->path : "CONFIG.TXT";
	char path[FAT_PATH_MAX] = "";
	int n;

	if ((!en->boot && rom_there(en->path, path)) || (n = read_text(from, work)) < 0)
		return -1;
	if (tryboot_text(en, path, work, n, swap, work + TRYBOOT_SIZE)) {
		nl_printf("%s is too long or is no text file\n", from);
		return -1;
	}
	return write_file("TRYBOOT.TXT", TRYBOOT_MARKER, work + TRYBOOT_SIZE, TRYBOOT_SIZE);
}

/* The next start of the Pi reads TRYBOOT.TXT. 0 or -1 */
int tryboot_flag(void)
{
	uint32_t v = FLAG_TRYBOOT;

	if (mbox_property(TAG_SET_REBOOT_FLAGS, &v, 1, 1) < 0)
		return -1;
	v = 0;
	return mbox_property(TAG_GET_REBOOT_FLAGS, &v, 1, 1) < 0 || v != FLAG_TRYBOOT ? -1 : 0;
}

/* The name of the last choice (the path when it came from the folder roms) in NUGGET.SAV, or "" */
void last_read(char *work, char name[ROM_PATH_MAX])
{
	const uint32_t skip = sizeof(LAST_MARKER) - 1;
	int n = read_text("NUGGET.SAV", work), i;

	name[0] = 0;
	if (n < 512 || strncmp(work, LAST_MARKER, skip))
		return;
	for (i = 0; i < ROM_PATH_MAX - 1 && work[skip + i] && work[skip + i] != '\n'; i++)
		name[i] = work[skip + i];
	name[i] = 0;
}

void last_write(char *work, const char *name)
{
	memset(work, '\n', 512);
	memcpy(work, LAST_MARKER, sizeof(LAST_MARKER) - 1);
	memcpy(work + sizeof(LAST_MARKER) - 1, name, strlen(name));
	write_file("NUGGET.SAV", LAST_MARKER, work, 512);
}
