// SPDX-License-Identifier: GPL-2.0
/*
 * NuggetLoader: list of the files in the folder roms, and its subfolders, that have the size of a ROM.
 */
#include "nl.h"

#define MAX_DIRS	64

struct found {
	struct rom_file *list;
	int count, dirs, at;
	struct {
		char path[ROM_PATH_MAX];
		uint32_t cluster;
	} dir[MAX_DIRS];	/* a queue: fat_dir() does not nest */
};

static char upper(char c) { return c >= 'a' && c <= 'z' ? c - 32 : c; }

static int after(const char *a, const char *b)
{
	for (; *a && upper(*a) == upper(*b); a++, b++)
		;
	return (uint8_t)upper(*a) > (uint8_t)upper(*b);
}

/* DIR/NAME; a name with a character that is not ASCII by its short name. 0 or -1 when it is too long */
static int join(char *out, const char *dir, const struct fat_entry *e)
{
	const char *name = e->name, *p;
	uint32_t n = strlen(dir), k;

	for (p = name; *p; p++)
		if (*p == '?')
			name = e->alias;
	k = strlen(name);
	if (n + k + 2 > ROM_PATH_MAX) {
		name = e->alias;
		k = strlen(name);
		if (n + k + 2 > ROM_PATH_MAX)
			return -1;
	}
	memcpy(out, dir, n);
	out[n] = '/';
	memcpy(out + n + 1, name, k + 1);
	return 0;
}

static int visit(void *ctx, const struct fat_entry *e)
{
	struct found *f = ctx;

	if (e->name[0] == '.')			/* also "." and "..", and the shadow files of a Mac */
		return 0;
	if (e->isdir) {
		if (f->dirs < MAX_DIRS && e->cluster >= 2 && !join(f->dir[f->dirs].path, f->dir[f->at].path, e))
			f->dir[f->dirs++].cluster = e->cluster;
		return 0;
	}
	if (rom_size_ok(e->size) && f->count < MAX_ROMS && !join(f->list[f->count].path, f->dir[f->at].path, e))
		f->list[f->count++].size = e->size;
	return 0;
}

static int is_roms(void *ctx, const struct fat_entry *e)
{
	if (!e->isdir || !same_name(e->name, ROMS_DIR))
		return 0;
	*(uint32_t *)ctx = e->cluster;
	return 1;
}

/* LIST: MAX_ROMS places and room for struct found behind them. The number of ROMs, sorted; -1 without the folder */
int browse_read(struct rom_file *list)
{
	struct found *f = (struct found *)(list + MAX_ROMS);
	struct rom_file t;
	struct fat fs;
	uint32_t cluster;
	int i, j;

	if (fat_mount(&fs) || fat_dir(&fs, 0, is_roms, &cluster) != 1 || cluster < 2)
		return -1;
	f->list = list;
	f->count = 0;
	f->dirs = 1;
	memcpy(f->dir[0].path, ROMS_DIR, sizeof(ROMS_DIR));
	f->dir[0].cluster = cluster;
	for (f->at = 0; f->at < f->dirs; f->at++)
		if (fat_dir(&fs, f->dir[f->at].cluster, visit, f) < 0)
			nl_printf("%s cannot be read completely\n", f->dir[f->at].path);
	for (i = 1; i < f->count; i++) {
		memcpy(&t, &list[i], sizeof(t));
		for (j = i; j && after(list[j - 1].path, t.path); j--)
			memcpy(&list[j], &list[j - 1], sizeof(t));
		memcpy(&list[j], &t, sizeof(t));
	}
	return f->count;
}
