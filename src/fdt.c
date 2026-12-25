// SPDX-License-Identifier: GPL-2.0
/*
 * NuggetLoader: find the flattened device tree in the Emu68 ROM board and
 * print the nodes the boot loader needs: /memory, /emu68 (with its
 * children) and /soc (its own properties and the number of children).
 */
#include "nl.h"

#define FDT_MAGIC	0xd00dfeed
#define FDT_BEGIN_NODE	1
#define FDT_END_NODE	2
#define FDT_PROP	3
#define FDT_NOP		4
#define FDT_END		9

struct fdt_header {
	uint32_t magic, totalsize, off_dt_struct, off_dt_strings;
	uint32_t off_mem_rsvmap, version, last_comp_version;
	uint32_t boot_cpuid_phys, size_dt_strings, size_dt_struct;
};

int fdt_valid(const void *fdt)
{
	const struct fdt_header *h = fdt;

	return h->magic == FDT_MAGIC && h->version >= 16 &&
	       h->last_comp_version <= 17 &&
	       h->totalsize >= sizeof(*h) && h->totalsize < (16 << 20) &&
	       h->off_dt_struct < h->totalsize &&
	       h->off_dt_strings < h->totalsize;
}

/* Scan [start, end) on 4-byte boundaries, as devicetree.resource does. */
const void *fdt_find_in(uint32_t start, uint32_t end)
{
	uint32_t a;

	for (a = start; a + sizeof(struct fdt_header) <= end; a += 4)
		if (*(const uint32_t *)a == FDT_MAGIC && fdt_valid((const void *)a))
			return (const void *)a;
	return NULL;
}

static void indent(int depth)
{
	while (depth-- > 0)
		nl_printf("  ");
}

static int is_string_list(const uint8_t *p, uint32_t len)
{
	uint32_t i;

	if (!len || p[len - 1])
		return 0;
	for (i = 0; i < len - 1; i++) {
		if (!p[i] && (i == 0 || !p[i - 1]))
			return 0;
		if (p[i] && (p[i] < 0x20 || p[i] > 0x7e))
			return 0;
	}
	return 1;
}

static void print_prop(int depth, const char *name, const uint8_t *v, uint32_t len)
{
	uint32_t i;

	indent(depth);
	nl_printf("%s", name);
	if (!len) {
		nl_printf("\n");
		return;
	}
	nl_printf(" = ");
	if (is_string_list(v, len)) {
		nl_printf("\"");
		for (i = 0; i < len - 1; i++) {
			if (v[i])
				console_putc((char)v[i]);
			else
				nl_printf("\", \"");
		}
		nl_printf("\"");
	} else if (!(len & 3)) {
		nl_printf("<");
		for (i = 0; i < len && i < 48; i += 4)
			nl_printf(i ? " %08x" : "%08x", *(const uint32_t *)(v + i));
		nl_printf(len > 48 ? " ...>" : ">");
	} else {
		nl_printf("[");
		for (i = 0; i < len && i < 16; i++)
			nl_printf(i ? " %02x" : "%02x", v[i]);
		nl_printf(len > 16 ? " ...]" : "]");
	}
	nl_printf("\n");
}

void fdt_print_all(const void *fdt)
{
	const struct fdt_header *h = fdt;
	const char *strings = (const char *)fdt + h->off_dt_strings;
	const uint32_t *p = (const uint32_t *)((const uint8_t *)fdt + h->off_dt_struct);
	const uint32_t *end = (const uint32_t *)((const uint8_t *)fdt + h->totalsize);
	int depth = 0;

	while (p < end) {
		uint32_t tag = *p++;

		if (tag == FDT_BEGIN_NODE) {
			const char *name = (const char *)p;

			p += (strlen(name) + 4) / 4;
			if (++depth >= 2) {
				indent(depth - 2);
				nl_printf(depth == 2 ? "/%s {\n" : "%s {\n", name);
			}
		} else if (tag == FDT_END_NODE) {
			if (depth >= 2) {
				indent(depth - 2);
				nl_printf("}\n");
			}
			if (--depth <= 0)
				break;
		} else if (tag == FDT_PROP) {
			uint32_t len = *p++;
			const char *name = strings + *p++;

			print_prop(depth - 1, name, (const uint8_t *)p, len);
			p += (len + 3) / 4;
		} else if (tag != FDT_NOP) {
			if (tag != FDT_END)
				nl_printf("bad FDT tag %08x\n", tag);
			break;
		}
	}
}

/* Does a node name match one path component ("soc" matches "soc@7e000000")? */
static int comp_match(const char *name, const char *comp, size_t n)
{
	return !strncmp(name, comp, n) &&
	       (name[n] == 0 || (name[n] == '@' && !memchr(comp, '@', n)));
}

/* Property at an absolute path: fdt_getprop(fdt, "/chosen/bootloader", "tryboot") */
const void *fdt_getprop(const void *fdt, const char *path, const char *prop,
			uint32_t *len)
{
	const struct fdt_header *h = fdt;
	const char *strings = (const char *)fdt + h->off_dt_strings;
	const uint32_t *p = (const uint32_t *)((const uint8_t *)fdt + h->off_dt_struct);
	const uint32_t *end = (const uint32_t *)((const uint8_t *)fdt + h->totalsize);
	const char *comp[8];
	size_t clen[8];
	int ncomp = 0, depth = 0, matched = 0;

	while (*path) {
		while (*path == '/')
			path++;
		if (!*path)
			break;
		if (ncomp == 8)
			return NULL;
		comp[ncomp] = path;
		while (*path && *path != '/')
			path++;
		clen[ncomp] = path - comp[ncomp];
		ncomp++;
	}

	while (p < end) {
		uint32_t tag = *p++;

		if (tag == FDT_BEGIN_NODE) {
			const char *name = (const char *)p;

			p += (strlen(name) + 4) / 4;
			depth++;
			if (depth == 1)
				matched = 1;
			else if (matched == depth - 1 && depth - 2 < ncomp &&
				 comp_match(name, comp[depth - 2], clen[depth - 2]))
				matched = depth;
		} else if (tag == FDT_END_NODE) {
			if (matched == depth)
				matched = depth - 1;
			if (--depth <= 0)
				break;
		} else if (tag == FDT_PROP) {
			uint32_t l = *p++;
			const char *name = strings + *p++;

			if (matched == depth && depth == ncomp + 1 && !strcmp(name, prop)) {
				if (len)
					*len = l;
				return p;
			}
			p += (l + 3) / 4;
		} else if (tag != FDT_NOP) {
			break;
		}
	}
	return NULL;
}

/* First cell of a property, or def */
uint32_t fdt_getprop_u32(const void *fdt, const char *path, const char *prop,
			 uint32_t def)
{
	uint32_t len;
	const uint32_t *v = fdt ? fdt_getprop(fdt, path, prop, &len) : NULL;

	return v && len >= 4 ? *v : def;
}

/*
 * Translate through a ranges-style property of (child, parent, size) triples
 * with one cell each, as on the Pi 3: to_parent = 1 maps child -> parent
 * ("ranges": bus -> CPU), 0 maps parent -> child ("dma-ranges": CPU -> bus).
 */
uint32_t fdt_translate(const void *fdt, const char *path, const char *prop,
		       uint32_t addr, int to_parent, uint32_t def)
{
	const uint32_t *r;
	uint32_t len, i;

	if (fdt && (r = fdt_getprop(fdt, path, prop, &len)))
		for (i = 0; i + 12 <= len; i += 12, r += 3) {
			uint32_t from = to_parent ? r[0] : r[1];
			uint32_t to = to_parent ? r[1] : r[0];

			if (addr >= from && addr - from < r[2])
				return to + (addr - from);
		}
	return def;
}

/* CPU address of the Pi peripherals (bus 0x7e000000) */
uint32_t fdt_periph_base(const void *fdt)
{
	return fdt_translate(fdt, "/soc", "ranges", 0x7e000000, 1, 0xf2000000);
}
