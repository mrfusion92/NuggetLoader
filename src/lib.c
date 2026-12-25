// SPDX-License-Identifier: GPL-2.0
/* NuggetLoader: freestanding string functions and a small printf. */
#include "nl.h"

void *memset(void *s, int c, size_t n)
{
	uint8_t *p = s;

	while (n--)
		*p++ = (uint8_t)c;
	return s;
}

void *memcpy(void *d, const void *s, size_t n)
{
	uint8_t *dp = d;
	const uint8_t *sp = s;

	if (!(((uintptr_t)dp | (uintptr_t)sp) & 3)) {
		uint32_t *dl = (uint32_t *)dp;
		const uint32_t *sl = (const uint32_t *)sp;

		for (; n >= 4; n -= 4)
			*dl++ = *sl++;
		dp = (uint8_t *)dl;
		sp = (const uint8_t *)sl;
	}
	while (n--)
		*dp++ = *sp++;
	return d;
}

void *memmove(void *d, const void *s, size_t n)
{
	uint8_t *dp = d;
	const uint8_t *sp = s;

	if (dp <= sp || dp >= sp + n)
		return memcpy(d, s, n);
	dp += n;
	sp += n;
	while (n--)
		*--dp = *--sp;
	return d;
}

void *memchr(const void *s, int c, size_t n)
{
	const unsigned char *p = s;

	for (; n; n--, p++)
		if (*p == (unsigned char)c)
			return (void *)p;
	return NULL;
}

size_t strlen(const char *s)
{
	size_t n = 0;

	while (s[n])
		n++;
	return n;
}

int strcmp(const char *a, const char *b)
{
	while (*a && *a == *b) {
		a++;
		b++;
	}
	return (uint8_t)*a - (uint8_t)*b;
}

int strncmp(const char *a, const char *b, size_t n)
{
	while (n && *a && *a == *b) {
		a++;
		b++;
		n--;
	}
	return n ? (uint8_t)*a - (uint8_t)*b : 0;
}

static void put_num(uint32_t v, unsigned base, int width, char pad, int upper)
{
	const char *digits = upper ? "0123456789ABCDEF" : "0123456789abcdef";
	char buf[12];
	int i = 0;

	do {
		buf[i++] = digits[v % base];
		v /= base;
	} while (v);
	while (i < width--)
		console_putc(pad);
	while (i)
		console_putc(buf[--i]);
}

/* Supports %c %s %d %u %x %X %p %%, with '0', width and 'l' (ignored). */
void nl_vprintf(const char *fmt, va_list ap)
{
	for (; *fmt; fmt++) {
		char pad = ' ';
		int width = 0;

		if (*fmt != '%') {
			console_putc(*fmt);
			continue;
		}
		fmt++;
		if (*fmt == '0')
			pad = '0';
		while (*fmt >= '0' && *fmt <= '9')
			width = width * 10 + (*fmt++ - '0');
		while (*fmt == 'l')
			fmt++;
		switch (*fmt) {
		case 'c':
			console_putc((char)va_arg(ap, int));
			break;
		case 's': {
			const char *s = va_arg(ap, const char *);
			int n = (int)strlen(s);

			while (n < width--)
				console_putc(' ');
			while (*s)
				console_putc(*s++);
			break;
		}
		case 'd': {
			int v = va_arg(ap, int);

			if (v < 0) {
				console_putc('-');
				v = -v;
				width--;
			}
			put_num((uint32_t)v, 10, width, pad, 0);
			break;
		}
		case 'u':
			put_num(va_arg(ap, uint32_t), 10, width, pad, 0);
			break;
		case 'x':
		case 'X':
			put_num(va_arg(ap, uint32_t), 16, width, pad, *fmt == 'X');
			break;
		case 'p':
			console_putc('0');
			console_putc('x');
			put_num((uint32_t)va_arg(ap, void *), 16, 8, '0', 0);
			break;
		case '%':
			console_putc('%');
			break;
		case 0:
			return;
		default:
			console_putc('%');
			console_putc(*fmt);
		}
	}
}

void nl_printf(const char *fmt, ...)
{
	va_list ap;

	va_start(ap, fmt);
	nl_vprintf(fmt, ap);
	va_end(ap);
}
