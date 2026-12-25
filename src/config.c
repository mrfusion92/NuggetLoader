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

/*
 * TRYBOOT_SIZE bytes for TRYBOOT.TXT at OUT. For a ROM, TEXT is config.txt, and the initramfs line changes; for another
 * system it is the file of the entry, taken as it is. PATH: the ROM for the firmware (fat_resolve()). 0, or -1 when it does not fit or is no text.
 */
int tryboot_text(const struct entry *en, const char *path, const char *text, uint32_t len, char *out)
{
	static const char head[] = TRYBOOT_MARKER "# Written at each start, do not edit.\n";
	static const char all[] = "\n[all]\n", ramfs[] = "initramfs ";
	const char *end = text + len, *e;
	uint32_t n = sizeof(head) - 1, i;
	uint32_t room = TRYBOOT_SIZE - sizeof(all) - sizeof(ramfs) - strlen(en->options) - strlen(path) - 2;

	for (i = 0; i < len; i++)
		if (!text[i])
			return -1;
	memcpy(out, head, n);
	for (; text < end; text = e + 1) {
		e = line_end(text, end);
		if (!en->boot && (after_word(text, e, "initramfs") || after_word(text, e, "ramfsfile")))
			continue;
		if (n + (e - text) + 1 > room)
			return -1;
		memcpy(out + n, text, e - text);
		n += e - text;
		out[n++] = '\n';
	}
	if (!en->boot) {
		memcpy(out + n, all, sizeof(all) - 1);
		n += sizeof(all) - 1;
		memcpy(out + n, en->options, strlen(en->options));
		n += strlen(en->options);
		memcpy(out + n, ramfs, sizeof(ramfs) - 1);
		n += sizeof(ramfs) - 1;
		memcpy(out + n, path, strlen(path));
		n += strlen(path);
	}
	memset(out + n, '\n', TRYBOOT_SIZE - n);
	return 0;
}
