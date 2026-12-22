/*
 * The glibc stand-ins (vita/cdm/glibc_shim.c) against glibc itself: printf on
 * formats and arguments made up, errno after functions this system's C
 * library answers, and the sizes and places of the structures filled in for
 * the module.
 *
 *   shim-test                             (32-bit ARM, under qemu-arm)
 *
 * vsnprintf is wrapped to refuse what newlib's does, a size past INT_MAX, so
 * that a stand-in which hands one on fails here as it would on a Vita.
 */
#include <errno.h>
#include <limits.h>
#include <link.h>
#include <math.h>
#include <pthread.h>
#include <stdarg.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

#include "elf_arm.h"
#include "glibc_shim.h"

int __real_vsnprintf(char *, size_t, const char *, va_list);
int __wrap_vsnprintf(char *, size_t, const char *, va_list);

int __wrap_vsnprintf(char *d, size_t n, const char *fmt, va_list ap)
{
	if (n > INT_MAX) {
		errno = EOVERFLOW;
		return -1;
	}
	return __real_vsnprintf(d, n, fmt, ap);
}

static int bad;

static void check(int ok, const char *what)
{
	printf("%s: %s\n", ok ? "PASS" : "FAIL", what);
	bad += !ok;
}

#define GET(name, type) ((type)glibc_shim_resolve(name, NULL))

typedef int (*sn_fn)(char *, size_t, const char *, ...);
typedef int (*s_chk_fn)(char *, int, size_t, const char *, ...);

static uint32_t rnd = 12345;

static uint32_t next(void)
{
	rnd ^= rnd << 13;
	rnd ^= rnd >> 17;
	rnd ^= rnd << 5;
	return rnd;
}

static int differ;

static void compare(const char *fmt, int w, int n, const char *a, int na,
		    const char *b, int nb)
{
	if (n == nb && na == nb && strcmp(a, b) == 0)
		return;
	if (differ++ < 10)
		printf("  [%s] %d: \"%s\" %d, glibc \"%s\" %d\n", fmt, w, a, na, b, nb);
}

static void printf_random(void)
{
	static const char *const lens[] = { "", "", "h", "hh", "l", "z", "t",
					    "ll", "j" };
	static const char ints[] = "diuoxX", floats[] = "fFeEgGaA";
	static const int64_t values[] = { 0, 1, -1, 7, 8, 255, 256, -128, 32767,
		-32768, 65536, INT32_MAX, INT32_MIN, 0xffffffffll, 1ll << 40,
		INT64_MAX, INT64_MIN, 1234567890123456789ll };
	static const double reals[] = { 0, -0.0, 1, 0.5, -1.5, 3.14159265358979,
		1e10, 1e-10, 1e300, 123456.789, 0.1, 9.9999999, 1e22 };
	sn_fn sn = GET("snprintf", sn_fn);
	int i;

	for (i = 0; i < 40000; i++) {
		char fmt[64], a[600], b[600];
		size_t cap = next() % 8 == 0 ? next() % 12 : sizeof(a);
		int at = 0, k, na, nb, kind = (int)(next() % 8);

		memset(a, 'Q', sizeof(a));
		memset(b, 'Q', sizeof(b));
		fmt[at++] = 'a';
		fmt[at++] = '%';
		for (k = 0; k < 3; k++)
			if (next() % 3 == 0)
				fmt[at++] = "-+ #0"[next() % 5];
		if (next() % 2)
			at += sprintf(fmt + at, "%u", (unsigned)(next() % 40 + 1));
		if (next() % 2)
			at += sprintf(fmt + at, ".%u", (unsigned)(next() % 30));
		if (kind < 4) {
			const char *len = lens[next() % 9];
			int64_t v = values[next() % 18];

			sprintf(fmt + at, "%s%c|", len, ints[next() % 6]);
			if (strcmp(len, "ll") == 0 || strcmp(len, "j") == 0) {
				na = sn(a, cap, fmt, v);
				nb = snprintf(b, cap, fmt, v);
			} else {
				na = sn(a, cap, fmt, (int32_t)v);
				nb = snprintf(b, cap, fmt, (int32_t)v);
			}
		} else if (kind < 6) {
			double v = reals[next() % 13];

			sprintf(fmt + at, "%c|", floats[next() % 8]);
			na = sn(a, cap, fmt, v);
			nb = snprintf(b, cap, fmt, v);
		} else if (kind == 6) {
			const char *v = next() % 5 ? "some text of a kind" : NULL;

			sprintf(fmt + at, "s|%%c%%%%");
			na = sn(a, cap, fmt, v, 'x');
			nb = snprintf(b, cap, fmt, v, 'x');
		} else {
			void *v = next() % 3 ? (void *)(uintptr_t)next() : NULL;
			char *dot = strpbrk(fmt, ".");

			/* a precision, or a 0 flag, means nothing with %p */
			if (dot != NULL && dot < fmt + at)
				at = (int)(dot - fmt);
			sprintf(fmt + at, "p|%%*.*d%%s");
			na = sn(a, cap, fmt, v, -9, 4, 55, "end");
			nb = snprintf(b, cap, fmt, v, -9, 4, 55, "end");
		}
		compare(fmt, (int)cap, na == nb ? nb : -2, cap ? a : "", na,
			cap ? b : "", nb);
		if (cap < sizeof(a) && a[cap] != 'Q')
			compare("past the end", (int)cap, 0, a, 0, b, 1);
	}
	check(differ == 0, "40000 random formats as glibc has them");
}

static int chk(char *d, size_t dn, const char *fmt, ...)
{
	int (*fn)(char *, int, size_t, const char *, va_list) =
		GET("__vsprintf_chk", int (*)(char *, int, size_t, const char *, va_list));
	va_list ap;
	int r;

	va_start(ap, fmt);
	r = fn(d, 1, dn, fmt, ap);
	va_end(ap);
	return r;
}

/* nothing in it to load a module for: what dl_iterate_phdr hands over is
 * filled by the stand-in's own walk, checked in the module (fake-cdm.cpp) */
int main(void)
{
	char buf[200];
	int *(*eloc)(void) = GET("__errno_location", int *(*)(void));

	memset(buf, 0, sizeof(buf));
	check(GET("sprintf", int (*)(char *, const char *, ...))
	      (buf, "%s-%d", "a", 5) == 3 && strcmp(buf, "a-5") == 0, "sprintf");
	memset(buf, 0, sizeof(buf));
	check(GET("__sprintf_chk", s_chk_fn)(buf, 1, (size_t)-1, "%s-%d", "b", 6) == 3 &&
	      strcmp(buf, "b-6") == 0, "__sprintf_chk of a buffer of no known size");
	memset(buf, 0, sizeof(buf));
	check(chk(buf, sizeof(buf), "%llu %zu", 1ull << 40, (size_t)9) == 15 &&
	      strcmp(buf, "1099511627776 9") == 0, "__vsprintf_chk, 64 bits");
	check(GET("snprintf", sn_fn)(buf, (size_t)-1, "%ls %lc", L"wide", L'c') == 6 &&
	      strcmp(buf, "wide c") == 0, "snprintf of an unlimited size, wide text");
	check(GET("snprintf", sn_fn)(buf, 50, "%2$s %1$d", 4, "x") == 3 &&
	      strcmp(buf, "x 4") == 0, "numbered arguments");
	printf_random();

	*eloc() = 0;
	check(GET("strtol", long (*)(const char *, char **, int))
	      ("99999999999", NULL, 10) == LONG_MAX && *eloc() == ERANGE,
	      "strtol past a long sets the module's errno");
	*eloc() = 0;
	GET("pow", double (*)(double, double))(1e300, 10);
	check(*eloc() == ERANGE, "pow past a double sets it");
	*eloc() = 0;
	check(GET("malloc", void *(*)(size_t))((size_t)-64) == NULL &&
	      *eloc() == ENOMEM, "malloc of too much sets it");
	*eloc() = 0;
	check(GET("open", int (*)(const char *, int, ...))("/etc/passwd", 0) == -1 &&
	      *eloc() == ENOENT, "a refused open sets it");

	{
		/* struct stat is 88 bytes, struct stat64 104 */
		static const struct { const char *name; int n; } st[] = {
			{ "fstat", 88 }, { "fstat64", 104 } };
		size_t i;

		for (i = 0; i < 2; i++) {
			unsigned char s[120];
			uint32_t mode;
			int k, ok, fd = GET("open", int (*)(const char *, int, ...))
				("/dev/urandom", 0);

			memset(s, 0xaa, sizeof(s));
			ok = GET(st[i].name, int (*)(int, void *))(fd, s) == 0;
			for (k = st[i].n; k < 120; k++)
				ok = ok && s[k] == 0xaa;
			for (k = 24; k < st[i].n; k++)
				ok = ok && s[k] == 0;
			memcpy(&mode, s + 16, 4);
			check(ok && S_ISCHR(mode), st[i].name);
		}
	}
	{
		uint64_t lim[3] = { 1, 1, 1 };

		GET("getrlimit64", int (*)(int, void *))(3, lim);
		check(lim[0] == UINT64_MAX && lim[1] == UINT64_MAX && lim[2] == 1,
		      "getrlimit64");
	}
	{
		char *(*se)(int, char *, size_t) =
			GET("strerror_r", char *(*)(int, char *, size_t));
		char *t = se(2, buf, sizeof(buf));

		check(t != NULL && t[0] != '\0', "strerror_r gives the text");
		check(GET("__xpg_strerror_r", int (*)(int, char *, size_t))
		      (2, buf, sizeof(buf)) == 0, "__xpg_strerror_r gives 0");
	}
	return bad != 0;
}
