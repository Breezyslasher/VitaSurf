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
#include <unistd.h>
#include "quickjs.h"
#include "vita_dialog.h"
#include "cdm_eme.h"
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
/* The answers of VITASURF_DIALOGS in turn, one a line: "ok", "cancel", or a
 * prompt's text after a "="; cancel once they are used up. What is asked is
 * said on stdout. */
bool vita_dialog_ask(enum vita_dialog_kind kind, const char *text,
		     const char *initial, char *out, size_t outlen)
{
	static const char *at;
	static bool begun;
	const char *end;
	bool yes;

	if (!begun) { begun = true; at = getenv("VITASURF_DIALOGS"); }
	printf("DIALOG %d [%s] [%s]\n", (int)kind, text, initial != NULL ? initial : "");
	fflush(stdout);
	if (at == NULL || *at == '\0') return false;
	end = strchr(at, '\n');
	if (end == NULL) end = at + strlen(at);
	yes = *at == '=' || strncmp(at, "ok", 2) == 0;
	if (*at == '=' && outlen > 0) {
		size_t n = (size_t)(end - at - 1);
		if (n >= outlen) n = outlen - 1;
		memcpy(out, at + 1, n);
		out[n] = '\0';
	}
	at = *end != '\0' ? end + 1 : end;
	return yes;
}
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
	/* and VITASURF_HEAP_SHORT_FILE that it is from when a file is there */
	{
		const char *f = getenv("VITASURF_HEAP_SHORT_FILE");
		if (f != NULL && access(f, F_OK) == 0)
			return 1000;
	}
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

/* the files a page asks for (vita_picker.c): VITASURF_FILES names them, a
 * newline between, or is empty for a user who gives up */
#include "vita_picker.h"
#include "utils/errors.h"
#include "netsurf/misc.h"
#include "desktop/gui_internal.h"
static struct { vita_picker_done done; void *pw; } picking;
static void picker_answer(void *p)
{
	vita_picker_done done = picking.done;
	char *list = strdup(getenv("VITASURF_FILES")), *paths[16], *at;
	int n = 0;

	(void)p;
	for (at = strtok(list, "\n"); at != NULL && n < 16;
	     at = strtok(NULL, "\n"))
		paths[n++] = at;
	picking.done = NULL;
	done(picking.pw, paths, n);
	free(list);
}
bool vita_picker_open(const char *accept, bool multiple,
		      vita_picker_done done, void *pw)
{
	printf("PICKER [%s] %d\n", accept, (int)multiple);
	fflush(stdout);
	if (picking.done != NULL || getenv("VITASURF_FILES") == NULL)
		return false;
	picking.done = done;
	picking.pw = pw;
	guit->misc->schedule(20, picker_answer, NULL);
	return true;
}
const char *vita_picker_type(const char *name)
{
	const char *dot = strrchr(name, '.');

	return dot == NULL ? "" : strcmp(dot, ".txt") == 0 ? "text/plain" :
		strcmp(dot, ".png") == 0 ? "image/png" : "";
}

/* a window put in front of the others: which is said, as there is no screen */
void vita_window_front(struct gui_window *gw);
void vita_window_front(struct gui_window *gw)
{
	(void)gw;
	printf("WINDOW FRONT\n");
	fflush(stdout);
}

/* a gamepad, for tests/input/gamepad-test.sh: VITASURF_PAD names a file of
 * "buttons lx ly rx ry", and there is one while the file is there. Pages are
 * told as it comes and goes, once one has asked. */
struct browser_window *browser_window_by_id(unsigned int id);
void vita_js_gamepad(struct browser_window *bw, bool there);
bool vita_gamepad_read(unsigned int *buttons, int axes[4]);
static bool pad_there;

static void pad_poll(void *p)
{
	const char *path = getenv("VITASURF_PAD");
	bool there = path != NULL && access(path, R_OK) == 0;
	uint32_t i;

	if (there != pad_there) {
		pad_there = there;
		for (i = 0; i < 16; i++) {
			struct browser_window *bw = browser_window_by_id(i);

			if (bw != NULL)
				vita_js_gamepad(bw, there);
		}
	}
	guit->misc->schedule(50, pad_poll, p);
}

bool vita_gamepad_read(unsigned int *buttons, int axes[4])
{
	static bool polling;
	const char *path = getenv("VITASURF_PAD");
	FILE *f = path != NULL ? fopen(path, "r") : NULL;
	bool ok;

	if (path != NULL && !polling) {
		polling = true;
		guit->misc->schedule(50, pad_poll, NULL);
	}
	if (f == NULL)
		return false;
	ok = fscanf(f, "%u %d %d %d %d", buttons, &axes[0], &axes[1],
			&axes[2], &axes[3]) == 5;
	fclose(f);
	return ok;
}

/* A content decryption module (vita/cdm/cdm_eme.cpp): there is none here,
 * as on a Vita without one, so a page is told that its key system is not
 * supported and none of the rest is reached. */
static bool no_cdm(struct vita_cdm_result *out)
{
	memset(out, 0, sizeof(*out));
	return false;
}

bool vita_cdm_widevine_available(void) { return false; }
int vita_cdm_media_keys_new(void) { return 0; }
void vita_cdm_media_keys_free(int mk) { (void)mk; }
void vita_cdm_result_free(struct vita_cdm_result *r) { (void)r; }
void vita_cdm_free(void *p) { free(p); }

bool vita_cdm_generate(int mk, bool persistent_license,
		       const char *init_type, const uint8_t *init,
		       uint32_t init_len, struct vita_cdm_result *out)
{
	(void)mk; (void)persistent_license; (void)init_type; (void)init;
	(void)init_len;
	return no_cdm(out);
}

bool vita_cdm_update(int mk, const char *sid, uint32_t sid_len,
		     const uint8_t *response, uint32_t response_len,
		     struct vita_cdm_result *out)
{
	(void)mk; (void)sid; (void)sid_len; (void)response; (void)response_len;
	return no_cdm(out);
}

bool vita_cdm_close(int mk, const char *sid, uint32_t sid_len,
		    struct vita_cdm_result *out)
{
	(void)mk; (void)sid; (void)sid_len;
	return no_cdm(out);
}

bool vita_cdm_load(int mk, const char *sid, uint32_t sid_len,
		   struct vita_cdm_result *out)
{
	(void)mk; (void)sid; (void)sid_len;
	return no_cdm(out);
}

bool vita_cdm_remove(int mk, const char *sid, uint32_t sid_len,
		     struct vita_cdm_result *out)
{
	(void)mk; (void)sid; (void)sid_len;
	return no_cdm(out);
}

bool vita_cdm_set_server_certificate(int mk, const uint8_t *cert,
				     uint32_t cert_len,
				     struct vita_cdm_result *out)
{
	(void)mk; (void)cert; (void)cert_len;
	return no_cdm(out);
}

bool vita_cdm_poll(int mk, struct vita_cdm_result *out)
{
	(void)mk;
	return no_cdm(out);
}

uint32_t vita_cdm_start_generate(int mk, bool persistent_license,
				 const char *init_type, const uint8_t *init,
				 uint32_t init_len)
{
	(void)mk; (void)persistent_license; (void)init_type; (void)init;
	(void)init_len;
	return 0;
}

uint32_t vita_cdm_start_update(int mk, const char *sid, uint32_t sid_len,
			       const uint8_t *response,
			       uint32_t response_len)
{
	(void)mk; (void)sid; (void)sid_len; (void)response;
	(void)response_len;
	return 0;
}

uint32_t vita_cdm_start_close(int mk, const char *sid, uint32_t sid_len)
{
	(void)mk; (void)sid; (void)sid_len;
	return 0;
}

uint32_t vita_cdm_start_set_server_certificate(int mk, const uint8_t *cert,
					       uint32_t cert_len)
{
	(void)mk; (void)cert; (void)cert_len;
	return 0;
}

uint32_t vita_cdm_start_load(int mk, const char *sid, uint32_t sid_len)
{
	(void)mk; (void)sid; (void)sid_len;
	return 0;
}

uint32_t vita_cdm_start_remove(int mk, const char *sid, uint32_t sid_len)
{
	(void)mk; (void)sid; (void)sid_len;
	return 0;
}

bool vita_cdm_key_usable(int mk, const uint8_t kid[16])
{
	(void)mk; (void)kid;
	return false;
}

bool vita_cdm_video_open(int mk, const struct media_track_info *info,
			 char *why, size_t why_len)
{
	(void)mk; (void)info;
	if (why != NULL && why_len > 0)
		snprintf(why, why_len, "no Widevine module");
	return false;
}

int vita_cdm_video_decode(int mk, const struct media_crypt *crypt,
			  const uint8_t *data, uint32_t size,
			  const uint8_t *iv, uint32_t iv_size,
			  const uint8_t *subs, uint32_t n_subs,
			  int64_t timestamp, struct vita_cdm_frame *out)
{
	(void)mk; (void)crypt; (void)data; (void)size; (void)iv;
	(void)iv_size; (void)subs; (void)n_subs; (void)timestamp;
	if (out != NULL)
		memset(out, 0, sizeof(*out));
	return -1;
}

void vita_cdm_video_reset(int mk) { (void)mk; }
void vita_cdm_video_close(int mk) { (void)mk; }
void vita_cdm_frame_free(struct vita_cdm_frame *f)
{
	if (f != NULL) {
		free(f->data);
		memset(f, 0, sizeof(*f));
	}
}

bool vita_cdm_decrypt(int mk, const struct media_crypt *crypt, uint8_t *data,
		      uint32_t size, const uint8_t *iv, uint32_t iv_size,
		      const uint8_t *subs, uint32_t n_subs, int64_t timestamp,
		      uint8_t **out, uint32_t *out_len)
{
	(void)mk; (void)crypt; (void)data; (void)size; (void)iv; (void)iv_size;
	(void)subs; (void)n_subs; (void)timestamp;
	*out = NULL;
	*out_len = 0;
	return false;
}
