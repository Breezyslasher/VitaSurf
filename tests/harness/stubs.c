/*
 * What the bindings and the media code ask of the Vita's platform layer and
 * input code, answered for the test harness. app0: is the repository
 * (VITASURF_ROOT, else the current directory) and ux0: is $HOME/ux0.
 */
#include <malloc.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdarg.h>
#include <stdbool.h>
#include <time.h>
#include "quickjs.h"
void vita_subtle_register(JSContext *ctx, JSValueConst global) { (void)ctx; (void)global; }
const char *volatile vita_c_where;
unsigned int vita_main_stack_bytes = 8u << 20;
void vita_js_report_profile(void);
static void harness_report(void) { if (getenv("HARNESS_PROFILE")) vita_js_report_profile(); }
void vita_log(const char *fmt, ...)
{
	static int reg;
	struct timespec ts;
	if (!reg) { reg = 1; atexit(harness_report); }
	va_list ap;
	clock_gettime(CLOCK_MONOTONIC, &ts);
	fprintf(stderr, "[%10.3f] ", ts.tv_sec + ts.tv_nsec / 1e9);
	va_start(ap, fmt);
	vfprintf(stderr, fmt, ap);
	va_end(ap);
	fputc('\n', stderr);
}
bool vita_busy_take_cancel(void) { return false; }
bool vita_sitetest_overdue(void) { return getenv("HARNESS_SITETEST_OVERDUE") != NULL; }
unsigned int vita_heap_free_kb(void)
{
	/* VITASURF_HEAP_FREE_KB pretends the heap is that short; each call
	   walks malloc's free lists under its lock, as newlib's does */
	static long fixed = -2;
	static volatile unsigned long calls;
	if (fixed == -2) {
		const char *e = getenv("VITASURF_HEAP_FREE_KB");
		fixed = e != NULL ? atol(e) : -1;
	}
	calls++;
	if (getenv("VITASURF_HEAP_CALLS") != NULL && (calls % 100000) == 0)
		fprintf(stderr, "heap_free_kb: %lu calls\n", calls);
	(void)mallinfo2();
	return fixed >= 0 ? (unsigned int)fixed : 200000;
}
unsigned int vita_heap_size_kb(void) { const char *e = getenv("VITASURF_HEAP_SIZE_KB"); return e != NULL ? (unsigned int)atoi(e) : 300000; }
void vita_input_dump_layout(void) { }
FILE *vita_fopen_buffered(const char *path, const char *mode)
{
	char buf[4096];
	const char *root = getenv("VITASURF_ROOT");
	FILE *f;
	if (strncmp(path, "app0:", 5) == 0) {
		const char *rest = path + 5;
		while (*rest == '/') rest++;
		snprintf(buf, sizeof(buf), "%s/%s", root != NULL ? root : ".", rest);
		path = buf;
	} else if (strncmp(path, "ux0:", 4) == 0) {
		const char *rest = path + 4;
		while (*rest == '/') rest++;
		snprintf(buf, sizeof(buf), "%s/ux0/%s", getenv("HOME") != NULL ? getenv("HOME") : ".", rest);
		path = buf;
	}
	f = fopen(path, mode);
	if (f != NULL) setvbuf(f, NULL, _IOFBF, 128 * 1024);
	return f;
}
int vita_verbose_requested(void) { return getenv("HARNESS_VERBOSE") != NULL; }
void vita_log_memory(const char *when) { (void)when; }
bool vitasurf_cache_disabled(void) { return getenv("HARNESS_CACHE") == NULL; }
const char *vitasurf_languages(void) { return "en-US,en"; }
bool vitasurf_browser_page(const char *url) { (void)url; return false; }
/* the harness's ux0: for the libc calls qjs.c makes on paths, as for
   vita_fopen_buffered */
#include <sys/stat.h>
static const char *harness_map(const char *path, char *buf, size_t n)
{
	if (strncmp(path, "ux0:", 4) == 0) {
		const char *rest = path + 4;
		while (*rest == '/') rest++;
		snprintf(buf, n, "%s/ux0/%s", getenv("HOME") != NULL ? getenv("HOME") : ".", rest);
		return buf;
	}
	return path;
}
int harness_rename(const char *a, const char *b)
{
	char x[4096], y[4096];
	return rename(harness_map(a, x, sizeof x), harness_map(b, y, sizeof y));
}
int harness_remove(const char *a)
{
	char x[4096];
	return remove(harness_map(a, x, sizeof x));
}
int harness_mkdir(const char *a, mode_t m)
{
	char x[4096];
	return mkdir(harness_map(a, x, sizeof x), m);
}
FILE *harness_fopen(const char *a, const char *m)
{
	char x[4096];
	return fopen(harness_map(a, x, sizeof x), m);
}
bool vita_adblock_wanted(void) { return getenv("VITASURF_ADBLOCK") != NULL; }
