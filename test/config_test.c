// SPDX-License-Identifier: GPL-2.0
/* config.c on the build machine: good, bad and random NUGGET.CFG files, and the text of TRYBOOT.TXT */
#include <stdio.h>
#include <stdlib.h>
#include "nl.h"

char *strstr(const char *s, const char *what);	/* string.h and nl.h do not go together */

static int checks, failed;
static struct config c;
#define OK(x) (checks++, (x) ? 0 : (failed++, printf("line %d: %s\n", __LINE__, #x)))

static void parse(const char *s) { config_parse(&c, s, strlen(s)); }

int main(void)
{
	static char out[TRYBOOT_SIZE + 1], big[TRYBOOT_SIZE];
	const char *t = "kernel=Emu68\r\n#initramfs a\r\n initramfs nugget.rom, roms/k.rom\r\n[pi3]\r\narm_freq=1";
	struct entry *e = c.entry;
	int i, j;

	parse("# x\r\ntimeout 12  # s\r\ndefault roms/B.rom\r\n\r\nentry Kick 3.1 #1\r\nrom a.rom\r\noption x=1\r\noption y=2 # c\r\n"
	      "\r\nentry Two\r\n rom ROMS/b.rom\r\nentry Linux\r\nboot chicken/LINUX.TXT\r\n");
	OK(c.count == 3 && !c.bad_line && c.timeout == 12);
	OK(!strcmp(e[0].name, "Kick 3.1") && !strcmp(e[0].path, "a.rom") && !strcmp(e[0].options, "x=1\ny=2\n") && !e[0].boot);
	OK(!strcmp(e[1].path, "ROMS/b.rom") && !e[1].options[0]);
	OK(e[2].boot && !strcmp(e[2].path, "chicken/LINUX.TXT"));
	OK(config_default(&c, "") == 1);

	parse("rom a.rom\nrom b.rom\nrom c.rom");		/* no names: the file names */
	OK(c.count == 3 && c.timeout == 5 && !strcmp(e[2].name, "c.rom") && config_default(&c, "") == 0);
	parse("default last\nentry A\nrom a\nentry B\nrom a\noption z");
	OK(config_default(&c, "b") == 1 && config_default(&c, "gone") == 0 && config_default(&c, "") == 0);
	parse("default 2\nrom a\nrom b");
	OK(config_default(&c, "") == 1);
	parse("default 3\nrom a\nrom b");
	OK(config_default(&c, "") == 0);
	parse("timeout x\nrom a");
	OK(c.bad_line == 1 && c.timeout == 5 && c.count == 1);
	parse("timeout 0\nentry empty\nentry A\nrom a\nfoo\nbar\nentry end");
	OK(c.timeout == 0 && c.count == 1 && c.bad_line == 5 && !strcmp(e[0].name, "A"));
	parse("option x\nrom\nboot x\noption y");
	OK(c.bad_line == 1 && c.count == 1 && !e[0].options[0]);
	parse("");
	OK(!c.count && !c.bad_line);
	for (i = j = 0; i < 40; i++)
		j += sprintf(big + j, "rom r%d\n", i);
	parse(big);
	OK(c.count == MAX_ENTRIES && c.bad_line == MAX_ENTRIES + 1);

	parse("rom r.rom\noption o=1\nboot b");
	OK(!tryboot_text(&e[0], e[0].path, t, strlen(t), out));
	OK(!strncmp(out, TRYBOOT_MARKER, strlen(TRYBOOT_MARKER)) && out[TRYBOOT_SIZE - 1] == '\n');
	OK(strstr(out, "kernel=Emu68\r\n#initramfs a\r\n[pi3]\r\narm_freq=1\n\n[all]\no=1\ninitramfs r.rom\n") != NULL);
	OK(!tryboot_text(&e[1], e[1].path, "# mark\ninitramfs n\n", 19, out) && strstr(out, "# mark\ninitramfs n\n\n") && !strstr(out, "[all]"));
	memset(big, 'x', sizeof(big));
	OK(tryboot_text(&e[0], e[0].path, big, sizeof(big), out) < 0);
	OK(tryboot_text(&e[1], e[1].path, "a\0b", 3, out) < 0);

	/* Random text of our words: no crash, nothing outside (built with the sanitizers) */
	srand(1);
	for (i = 0; i < 20000; i++) {
		static const char * const w[] = { "rom ", "boot ", "entry ", "option ", "default ", "timeout ", "\n", "\n", "#", " ",
			"a.rom", "99999999999", "last", "=", "\r\n", "0123456789012345678901234567890123456789012345678901234567890123456789" };
		int n = 0, k = rand() % 60;
		char *s;

		while (k--)
			n += sprintf(big + n, "%s", w[rand() % 16]);
		s = malloc(n + 1);
		memcpy(s, big, n);
		config_parse(&c, s, n);
		for (j = 0; j < c.count; j++)
			if (!e[j].path[0] || !e[j].name[0] || tryboot_text(&e[j], e[j].path, s, n, out))
				failed++;
		if (c.count)
			k = config_default(&c, "last");
		if (c.count && (k < 0 || k >= c.count))
			failed++;
		free(s);
		checks++;
	}
	printf("config: %d checks, %d failed\n", checks, failed);
	return !!failed;
}
