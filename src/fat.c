// SPDX-License-Identifier: GPL-2.0
/*
 * NuggetLoader: read-only FAT16/FAT32 on the SD card (sdhost.c), with long names.
 * Also gives sdlog.c the cluster arithmetic it needs. The first FAT partition
 * (or a card formatted without a partition table) is used.
 */
#include "nl.h"

static uint8_t sec[512] __attribute__((aligned(4)));
static uint8_t fatsec[512] __attribute__((aligned(4)));
static uint32_t fatsec_lba = 0xffffffff;

static uint32_t le16(const uint8_t *p)
{
	return p[0] | p[1] << 8;
}

static uint32_t le32(const uint8_t *p)
{
	return p[0] | p[1] << 8 | p[2] << 16 | (uint32_t)p[3] << 24;
}

static int is_fat_bpb(const uint8_t *b)
{
	uint32_t bps = le16(b + 11);

	return le16(b + 510) == 0xaa55 && bps == 512 && b[13] &&
	       !(b[13] & (b[13] - 1)) && le16(b + 14) && b[16];
}

int fat_mount(struct fat *f)
{
	static const uint8_t fat_types[] = { 0x01, 0x04, 0x06, 0x0b, 0x0c, 0x0e };
	uint32_t i, j, total, fatsz;

	fatsec_lba = 0xffffffff;
	if (sd_read(0, sec))
		return -1;
	f->part = 0;
	f->slot = 0;
	if (!is_fat_bpb(sec)) {
		if (le16(sec + 510) != 0xaa55) {
			nl_printf("fat: no partition table\n");
			return -1;
		}
		for (i = 0; i < 4 && !f->part; i++)
			for (j = 0; j < sizeof(fat_types); j++)
				if (sec[0x1be + i * 16 + 4] == fat_types[j]) {
					f->part = le32(sec + 0x1be + i * 16 + 8);
					f->slot = i + 1;
					break;
				}
		if (!f->part) {
			nl_printf("fat: no FAT partition\n");
			return -1;
		}
		if (sd_read(f->part, sec))
			return -1;
		if (!is_fat_bpb(sec)) {
			nl_printf("fat: partition at %u is not FAT\n", f->part);
			return -1;
		}
	}
	f->spc = sec[13];
	fatsz = le16(sec + 22) ? le16(sec + 22) : le32(sec + 36);
	total = le16(sec + 19) ? le16(sec + 19) : le32(sec + 32);
	f->fat_lba = f->part + le16(sec + 14);
	f->root_lba = f->fat_lba + sec[16] * fatsz;
	f->root_secs = (le16(sec + 17) * 32 + 511) / 512;
	f->data_lba = f->root_lba + f->root_secs;
	f->clusters = (total - (f->data_lba - f->part)) / f->spc;
	f->fat32 = f->root_secs == 0;
	f->root_cluster = f->fat32 ? le32(sec + 44) : 0;
	if (!f->fat32 && f->clusters < 4085) {
		nl_printf("fat: FAT12 not supported\n");
		return -1;
	}
	return 0;
}

uint32_t fat_cluster_lba(const struct fat *f, uint32_t c)
{
	return f->data_lba + (c - 2) * f->spc;
}

/* Next cluster in the chain, or 0 at the end / on error. */
uint32_t fat_next(const struct fat *f, uint32_t c)
{
	uint32_t off = c * (f->fat32 ? 4 : 2), lba = f->fat_lba + off / 512, n;

	if (lba != fatsec_lba) {
		if (sd_read(lba, fatsec))
			return 0;
		fatsec_lba = lba;
	}
	off %= 512;
	n = f->fat32 ? le32(fatsec + off) & 0x0fffffff : le16(fatsec + off);
	if (n < 2 || n >= f->clusters + 2)
		return 0;
	return n;
}

static char lower(char c) { return c >= 'A' && c <= 'Z' ? c + 32 : c; }

/* "KERNEL  BIN" -> "KERNEL.BIN"; byte 12 says that Windows shows the name or the extension in small letters */
static void short_name(const uint8_t *e, char out[13])
{
	int i, n = 0;

	for (i = 0; i < 8 && e[i] != ' '; i++)
		out[n++] = !i && e[0] == 0x05 ? (char)0xe5 : e[12] & 0x08 ? lower(e[i]) : (char)e[i];
	for (i = 8; i < 11 && e[i] != ' '; i++) {
		if (i == 8)
			out[n++] = '.';
		out[n++] = e[12] & 0x10 ? lower(e[i]) : (char)e[i];
	}
	out[n] = 0;
}

/*
 * All files and folders of a directory (cluster 0 = the root), each with its long name; characters that are not ASCII
 * become '?'. Ends when VISIT returns not 0, with that value; 0 at the end, -1 on an error. VISIT must not use fat.c.
 */
int fat_dir(const struct fat *f, uint32_t dir, int (*visit)(void *ctx, const struct fat_entry *e), void *ctx)
{
	static const uint8_t at[13] = { 1, 3, 5, 7, 9, 14, 16, 18, 20, 22, 24, 28, 30 };
	static char name[20 * 13 + 1];
	uint32_t c = dir ? dir : f->root_cluster, s, i, left = 65536;	/* left: against a chain that is a ring */
	int want = 0, k, r;			/* want: number of the long name's next part, 0 = no long name */
	uint8_t sum = 0, own;
	struct fat_entry out;

	for (; left; left--) {
		uint32_t lba = f->fat32 || dir ? fat_cluster_lba(f, c) : f->root_lba;
		uint32_t secs = f->fat32 || dir ? f->spc : f->root_secs;

		for (s = 0; s < secs; s++) {
			if (sd_read(lba + s, sec))
				return -1;
			for (i = 0; i < 512; i += 32) {
				const uint8_t *e = sec + i;

				if (e[0] == 0)
					return 0;
				if (e[0] != 0xe5 && e[11] == 0x0f) {	/* a part, the last one first */
					int part = e[0] & 0x3f;

					if (e[0] & 0x40) {
						want = part <= 20 ? part : 0;
						sum = e[13];
						name[want * 13] = 0;
					}
					if (!want || part != want || e[13] != sum) {
						want = 0;
						continue;
					}
					for (k = 0; k < 13; k++) {
						uint32_t u = le16(e + at[k]);

						name[(part - 1) * 13 + k] = u < 0x80 ? u : '?';
					}
					want = part > 1 ? part - 1 : -1;	/* -1: complete */
					continue;
				}
				if (e[0] == 0xe5 || (e[11] & 0x08)) {
					want = 0;
					continue;
				}
				for (own = 0, k = 0; k < 11; k++)
					own = (own << 7 | own >> 1) + e[k];
				short_name(e, out.alias);
				out.name = want == -1 && own == sum && name[0] ? name : out.alias;
				want = 0;
				out.cluster = le16(e + 26) | (f->fat32 ? le16(e + 20) << 16 : 0);
				out.size = le32(e + 28);
				out.isdir = !!(e[11] & 0x10);
				r = visit(ctx, &out);
				if (r)
					return r;
			}
		}
		if ((!f->fat32 && !dir) || !(c = fat_next(f, c)))
			return 0;
	}
	return -1;
}

struct lookup {
	const char *name;	/* LEN characters */
	int len;
	struct fat_entry found;
	int plain;		/* the long name can stand in config.txt */
	char full[FAT_PATH_MAX];
};

static int same(const char *a, const char *b, int len)
{
	int i;

	for (i = 0; i < len; i++)
		if (!b[i] || lower(a[i]) != lower(b[i]))
			return 0;
	return !b[len];
}

/* The Pi firmware ends the name at a blank or a comma, and '?' stands for a character that is not ASCII */
int fat_plain(const char *name)
{
	for (; *name; name++)
		if (*name <= ' ' || *name == ',' || *name == '?' || *name == '#')
			return 0;
	return 1;
}

static int match(void *ctx, const struct fat_entry *e)
{
	struct lookup *l = ctx;

	if (!same(l->name, e->name, l->len) && !same(l->name, e->alias, l->len))
		return 0;
	l->found = *e;
	l->plain = strlen(e->name) < sizeof(l->full) && fat_plain(e->name);
	if (l->plain)
		memcpy(l->full, e->name, strlen(e->name) + 1);
	return 1;
}

/*
 * Path like "KERNEL.BIN" or "roms/Kickstart 3.1.rom", long or short names: first cluster and size. OUT, if not NULL, gets
 * the path for config.txt, at most MAX - 1 characters: a name that cannot stand there, and every name when the path
 * would be too long, is replaced by its short one ("KICKST~1.ROM"). 0 or -1
 */
int fat_resolve(const struct fat *f, const char *path, uint32_t *cluster, uint32_t *size, char *out, uint32_t max)
{
	static struct lookup l;
	const char *start = path, *add;
	int shorter = 0;
	uint32_t dir, n, k;

again:
	path = start;
	dir = n = 0;
	for (;;) {
		while (*path == '/')
			path++;
		l.name = path;
		while (*path && *path != '/')
			path++;
		l.len = path - l.name;
		if (!l.len || fat_dir(f, dir, match, &l) != 1)
			return -1;
		if (out) {
			add = l.plain && !shorter ? l.full : l.found.alias;
			k = strlen(add);
			if (n + k + 2 > max) {
				if (shorter)
					return -1;
				shorter = 1;
				goto again;
			}
			memcpy(out + n, add, k);
			n += k;
			out[n] = 0;
			if (*path)
				out[n++] = '/';
		}
		if (!*path)
			break;
		if (!l.found.isdir || l.found.cluster < 2)
			return -1;
		dir = l.found.cluster;
	}
	*cluster = l.found.cluster;
	*size = l.found.size;
	return l.found.isdir ? -1 : 0;
}

int fat_find(const struct fat *f, const char *path, uint32_t *cluster, uint32_t *size)
{
	return fat_resolve(f, path, cluster, size, NULL, 0);
}

/*
 * Read a whole file to dst (at most max bytes). The data goes straight from
 * the SD card into dst, clusters that follow each other on the card with one
 * request; a size not a multiple of 512 is handled through a bounce sector.
 * Returns the size or -1.
 */
int fat_read_file(const struct fat *f, uint32_t cluster, uint32_t size,
		  void *dst, uint32_t max, uint32_t progress_step)
{
	uint8_t *d = dst;
	uint32_t done = 0, next_report = progress_step;

	if (size > max) {
		nl_printf("fat: file of %u bytes does not fit in %u\n", size, max);
		return -1;
	}
	while (done < size) {
		uint32_t left = (size - done + 511) / 512, secs, whole, lba, next;

		if (cluster < 2)
			return -1;
		lba = fat_cluster_lba(f, cluster);
		if (left > SD_MAX_BLOCKS)
			left = SD_MAX_BLOCKS;
		/* Join clusters; next: the one after the run, once it is known */
		for (secs = f->spc, next = 0; secs < left; secs += f->spc) {
			next = fat_next(f, cluster);
			if (next != cluster + 1)
				break;
			cluster = next;
			next = 0;
		}
		if (secs > left)
			secs = left;
		whole = (size - done) / 512;
		if (whole > secs)
			whole = secs;
		if (sd_read_blocks(lba, d + done, whole))
			return -1;
		done += whole * 512;
		if (whole < secs) {
			if (sd_read(lba + whole, sec))
				return -1;
			memcpy(d + done, sec, size - done);
			done = size;
		}
		if (progress_step && done >= next_report) {
			nl_printf("\r  %u of %u KB", done >> 10, size >> 10);
			next_report += progress_step;
		}
		if (done < size)
			cluster = next ? next : fat_next(f, cluster);
	}
	if (progress_step)
		nl_printf("\r  %u KB read          \n", size >> 10);
	return size;
}
