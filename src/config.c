// SPDX-License-Identifier: GPL-2.0
/*
 * NuggetLoader: NUGGET.CFG and the text of TRYBOOT.TXT. No hardware: test/config_test.c
 * runs this file on the build machine.
 */
#include "nl.h"

static int blank(char c) { return c == ' ' || c == '\t'; }
static char lower(char c) { return c >= 'A' && c <= 'Z' ? c + 32 : c; }

/* S up to END starts with WORD and a blank, "=" or the end of the line: the text behind it, or NULL */
static const char *after_word(const char *s, const char *end, const char *word)
{
	while (s < end && blank(*s))
		s++;
	for (; *word; s++, word++)
		if (s >= end || lower(*s) != *word)
			return NULL;
	if (s < end && !blank(*s) && *s != '=' && *s != '\r')
		return NULL;
	while (s < end && (blank(*s) || *s == '='))
		s++;
	return s;
}

static const char *line_end(const char *s, const char *end)
{
	while (s < end && *s != '\n')
		s++;
	return s;
}

int same_name(const char *a, const char *b)
{
	while (*a && lower(*a) == lower(*b)) {
		a++;
		b++;
	}
	return !*a && !*b;
}

/* S..END without blanks at the end to DST; -1 when it is empty or does not fit */
static int value(const char *s, const char *end, char *dst, uint32_t max)
{
	uint32_t n;

	while (end > s && (blank(end[-1]) || end[-1] == '\r'))
		end--;
	n = end - s;
	if (!n || n >= max)
		return -1;
	memcpy(dst, s, n);
	dst[n] = 0;
	return 0;
}

static struct entry *new_entry(struct config *c)
{
	struct entry *e = &c->entry[c->count];

	if (c->count == MAX_ENTRIES)
		return NULL;
	c->count++;
	memset(e, 0, sizeof(*e));
	return e;
}

/* One line without its comment. 0 or -1 when it is not understood */
static int parse_line(struct config *c, const char *s, const char *end, int *open)
{
	struct entry *e = c->count ? &c->entry[c->count - 1] : NULL;
	const char *v;
	uint32_t n, len;
	int boot = 0;

	if ((v = after_word(s, end, "timeout"))) {
		for (n = 0; v < end && *v >= '0' && *v <= '9' && n < 1000; v++)
			n = n * 10 + *v - '0';
		while (v < end && (blank(*v) || *v == '\r'))
			v++;
		if (v < end || n > 999)
			return -1;
		c->timeout = n;
		return 0;
	}
	if ((v = after_word(s, end, "default")))
		return value(v, end, c->def, sizeof(c->def));
	if ((v = after_word(s, end, "entry"))) {
		*open = 0;
		if (e && !e->path[0])		/* an entry without a file: use its place */
			c->count--;
		e = new_entry(c);
		if (!e)
			return -1;
		if (value(v, end, e->name, sizeof(e->name))) {
			c->count--;
			return -1;
		}
		*open = 1;
		return 0;
	}
	if ((v = after_word(s, end, "option"))) {
		if (!e || !e->path[0] || e->boot)
			return -1;
		n = strlen(e->options);
		if (value(v, end, e->options + n, sizeof(e->options) - n - 1)) {
			e->options[n] = 0;
			return -1;
		}
		len = strlen(e->options);
		e->options[len] = '\n';
		e->options[len + 1] = 0;
		return 0;
	}
	if ((v = after_word(s, end, "bootmenu"))) {
		while (v < end && (blank(*v) || *v == '\r'))
			v++;
		if (v < end || !e || !e->path[0] || e->boot)
			return -1;
		e->bootmenu = 1;
		return 0;
	}
	v = after_word(s, end, "rom");
	if (!v) {
		v = after_word(s, end, "boot");
		boot = 1;
	}
	if (!v)
		return -1;
	/* A file without "entry" before it is an entry of its own, with the name of the file */
	if (!*open)
		e = new_entry(c);
	if (!e)
		return -1;
	if (value(v, end, e->path, sizeof(e->path))) {
		e->path[0] = 0;
		if (!*open)
			c->count--;
		return -1;
	}
	if (!*open)
		value(v, end, e->name, sizeof(e->name));
	if (!e->name[0])
		memcpy(e->name, e->path, sizeof(e->name) - 1);
	e->boot = boot;
	*open = 0;
	return 0;
}

/* LEN bytes at TEXT. A line that is not understood is left out; C->bad_line is the first of them, 0 if none */
void config_parse(struct config *c, const char *text, uint32_t len)
{
	const char *end = text + len, *e, *s, *stop;
	int open = 0, line = 0;

	memset(c, 0, sizeof(*c));
	c->timeout = 5;
	for (; text < end; text = e + 1) {
		line++;
		e = line_end(text, end);
		/* A comment starts at "#", at the start of the line or behind a blank */
		for (stop = text; stop < e; stop++)
			if (*stop == '#' && (stop == text || blank(stop[-1])))
				break;
		for (s = text; s < stop && (blank(*s) || *s == '\r'); s++)
			;
		if (s < stop && parse_line(c, s, stop, &open) && !c->bad_line)
			c->bad_line = line;
	}
	if (c->count && !c->entry[c->count - 1].path[0])
		c->count--;
}

/* The entry that starts by itself. LAST: name of the last choice, or "" */
int config_default(const struct config *c, const char *last)
{
	const char *want = same_name(c->def, "last") ? last : c->def, *p;
	uint32_t n = 0;
	int i;

	for (i = 0; i < c->count; i++)
		if (same_name(want, c->entry[i].name))
			return i;
	for (i = 0; i < c->count; i++)
		if (same_name(want, c->entry[i].path))
			return i;
	for (p = want; *p >= '0' && *p <= '9' && n < 1000; p++)
		n = n * 10 + *p - '0';
	return !*p && n >= 1 && n <= (uint32_t)c->count ? (int)n - 1 : 0;
}

/* Emu68's overlay that swaps DF0 with another drive: dtoverlay=swap_df0,with_df1 (or with_df2, with_df3) */
#define SWAP_OVERLAY	"swap_df0"
#define SWAP_PARAM	"with_df"

static int starts(const char *s, const char *end, const char *word)
{
	uint32_t n = strlen(word);

	return (uint32_t)(end - s) >= n && !strncmp(s, word, n);
}

enum { LINE_OTHER, LINE_OVERLAY, LINE_SWAP, LINE_SWAP_PARAM };

/* What a line of config.txt has to do with the swap. *DRIVE: the highest drive it names, or 0 */
static int swap_line(const char *s, const char *end, int *drive)
{
	const char *v = after_word(s, end, "dtoverlay");
	int kind = LINE_OVERLAY;

	*drive = 0;
	if (v) {
		if (starts(v, end, SWAP_OVERLAY)) {
			v += sizeof(SWAP_OVERLAY) - 1;
			if (v == end || *v == ',' || *v == ':' || *v == '\r' || blank(*v))
				kind = LINE_SWAP;
		}
	} else {
		v = after_word(s, end, "dtparam");
		kind = v && starts(v, end, SWAP_PARAM) ? LINE_SWAP_PARAM : LINE_OTHER;
	}
	if (kind == LINE_SWAP || kind == LINE_SWAP_PARAM)
		for (; v < end; v++)
			if (starts(v, end, SWAP_PARAM) && v + sizeof(SWAP_PARAM) - 1 < end) {
				int d = v[sizeof(SWAP_PARAM) - 1] - '0';

				if (d >= 1 && d <= 3 && d > *drive)
					*drive = d;
			}
	return kind;
}

/* The drive that config.txt swaps with DF0, or 0. The highest one, as in Emu68. Sections such as [pi4] are not looked at */
int swap_in_text(const char *text, uint32_t len)
{
	const char *end = text + len, *e;
	int in_swap = 0, found = 0, kind, d;

	for (; text < end; text = e + 1) {
		e = line_end(text, end);
		kind = swap_line(text, e, &d);
		if (kind == LINE_OVERLAY || kind == LINE_SWAP)
			in_swap = kind == LINE_SWAP;
		if (in_swap && d > found)
			found = d;
	}
	return found;
}

/*
 * TEXT to OUT at N, at most up to ROOM, each line with its end; without the lines for the ROM (NO_ROM) and for the swap
 * (NO_SWAP). An empty dtoverlay takes the place of the swap's, so that a dtparam behind it does not go to the overlay
 * before. The new N, or 0 when it does not fit.
 */
static uint32_t copy_lines(char *out, uint32_t n, uint32_t room, const char *text, uint32_t len, int no_rom, int no_swap)
{
	static const char none[] = "dtoverlay=";
	const char *end = text + len, *e, *s;
	uint32_t l;
	int kind, d;

	for (; text < end; text = e + 1) {
		e = line_end(text, end);
		if (no_rom && (after_word(text, e, "initramfs") || after_word(text, e, "ramfsfile")))
			continue;
		kind = no_swap ? swap_line(text, e, &d) : LINE_OTHER;
		if (kind == LINE_SWAP_PARAM)
			continue;
		s = kind == LINE_SWAP ? none : text;
		l = kind == LINE_SWAP ? sizeof(none) - 1 : (uint32_t)(e - text);
		if (n + l + 1 > room)
			return 0;
		memcpy(out + n, s, l);
		n += l;
		out[n++] = '\n';
	}
	return n;
}

/*
 * TRYBOOT_SIZE bytes for TRYBOOT.TXT at OUT. For a ROM, TEXT is config.txt, and the initramfs line changes; for another
 * system it is the file of the entry, taken as it is. PATH: the ROM for the firmware (fat_resolve()). SWAP: SWAP_KEEP, or
 * the drive that takes the place of any swap in config.txt and in the options. A swap in the options takes the place of
 * the one in config.txt: Emu68 would use the higher drive of both. 0, or -1 when it does not fit or is no text.
 */
int tryboot_text(const struct entry *en, const char *path, const char *text, uint32_t len, int swap, char *out)
{
	static const char head[] = TRYBOOT_MARKER "# Written at each start, do not edit.\n";
	static const char all[] = "\n[all]\n", ramfs[] = "initramfs ";
	static const char overlay[] = "dtoverlay=" SWAP_OVERLAY "," SWAP_PARAM;
	uint32_t n = sizeof(head) - 1, i, opts = strlen(en->options);
	uint32_t room = TRYBOOT_SIZE - sizeof(all) - sizeof(ramfs) - sizeof(overlay) - 2 - opts - strlen(path) - 2;

	for (i = 0; i < len; i++)
		if (!text[i])
			return -1;
	memcpy(out, head, n);
	n = copy_lines(out, n, room, text, len, !en->boot, !en->boot && (swap != SWAP_KEEP || swap_in_text(en->options, opts)));
	if (!n)
		return -1;
	if (!en->boot) {
		memcpy(out + n, all, sizeof(all) - 1);
		n += sizeof(all) - 1;
		n = copy_lines(out, n, TRYBOOT_SIZE, en->options, opts, 0, swap != SWAP_KEEP);
		if (swap > 0) {
			memcpy(out + n, overlay, sizeof(overlay) - 1);
			n += sizeof(overlay) - 1;
			out[n++] = '0' + swap;
			out[n++] = '\n';
		}
		memcpy(out + n, ramfs, sizeof(ramfs) - 1);
		n += sizeof(ramfs) - 1;
		memcpy(out + n, path, strlen(path));
		n += strlen(path);
	}
	memset(out + n, '\n', TRYBOOT_SIZE - n);
	return 0;
}
