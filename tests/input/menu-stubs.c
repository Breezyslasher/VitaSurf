/*
 * What the Start menu asks of the rest of the browser, for menu-test.c: a
 * page that is anywhere, flags kept in memory, a page load of made up
 * requests, and the last address gone to.
 */
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "utils/errors.h"
#include "utils/nsoption.h"
#include "utils/utils.h"

extern char went[1024];

static struct nsoption_s options[NSOPTION_LISTEND];
struct nsoption_s *nsoptions = options, *nsoptions_default = options;
bool verbose_log;

__attribute__((constructor)) static void set_options(void)
{
	options[NSOPTION_enable_javascript].value.b = true;
	options[NSOPTION_foreground_images].value.b = true;
	options[NSOPTION_css_animations].value.b = true;
	options[NSOPTION_device_scale].value.i = 150;
	options[NSOPTION_prefer_dark_mode].value.b = getenv("DARK") != NULL;
}

void vita_log(const char *f, ...) { (void) f; }
void vita_log_flush(void) { }

/* flags */
static bool flags[64];
bool vita_flag_saved(int f) { return flags[f]; }
bool vita_flag_at_start(int f) { return flags[f]; }
void vita_flag_save(int f, bool on) { flags[f] = on; }
bool vita_confirm_is_circle(void) { return false; }

/* the window, any pointer that is not NULL, and addresses that are text */
static struct { void *bw; } window = { &window };
void *vita_input_window(void) { return &window; }
void *vita_window_nth(int i) { return i == 0 ? &window : NULL; }
bool vita_window_new(const char *a) { (void) a; return true; }
void vita_window_front(void *w) { (void) w; }
void vita_window_close(void *w) { (void) w; }
bool vita_private_set(bool on) { (void) on; return true; }
float browser_window_get_zoom(void *w) { (void) w; return 1; }
int browser_window_set_zoom(void *w, float z) { (void) w; (void) z; return 0; }
const char *browser_window_get_title(void *w) { (void) w; return "A page"; }
nserror nsurl_create(const char *s, char **url)
{
	*url = strdup(s);
	return NSERROR_OK;
}
char *nsurl_ref(char *u) { return strdup(u); }
void nsurl_unref(char *u) { free(u); }
const char *nsurl_access(const char *u) { return u; }
void *nsurl_get_component(void *u, int c) { (void) u; (void) c; return NULL; }
nserror browser_window_get_url(void *w, bool f, char **url)
{
	(void) w; (void) f;
	return nsurl_create("https://example.com/a", url);
}
int browser_window_navigate(void *w, char *url, ...)
{
	(void) w;
	snprintf(went, sizeof(went), "%s", url);
	return 0;
}
nserror fetch_about_files_address(const char *path, char **url)
{
	char text[1000];

	snprintf(text, sizeof(text), "file %s", path);
	return nsurl_create(text, url);
}
void lwc_string_destroy(void *s) { (void) s; }

/* the rest is asked and does nothing */
bool cdm_fetch_running(void) { return false; }
void vita_cdm_fetch_toggle(void) { }
void vita_cdm_fetch_describe(char *l, size_t ln, char *a, size_t an)
{
	snprintf(l, ln, "Get the Widevine module");
	snprintf(a, an, "What it is.");
}
void framebuffer_schedule(int t, void *cb, void *p) { (void) t; (void) cb; (void) p; }
void image_cache_start_decoder(int n, void *cb) { (void) n; (void) cb; }
void image_cache_use_decoder(bool on) { (void) on; }
int nslog_set_filter_by_options(void) { return 0; }
void nslog_log(const char *f, const char *n, int l, const char *m, ...) { (void) f; (void) n; (void) l; (void) m; }
nserror nsoption_set_tbl_charp(struct nsoption_s *o, enum nsoption_e n, char *s)
{
	(void) o; (void) n;
	free(s);
	return NSERROR_OK;
}
nserror nsoption_write(const char *p, struct nsoption_s *a, struct nsoption_s *b)
{
	(void) p; (void) a; (void) b;
	return NSERROR_OK;
}
uint64_t sceKernelGetProcessTimeWide(void) { return 1; }
void urldb_delete_cookie(const char *d, const char *p, const char *n) { (void) d; (void) p; (void) n; }
bool urldb_is_private(void) { return false; }
void urldb_iterate_cookies(void *cb) { (void) cb; }
void urldb_iterate_entries(void *cb) { (void) cb; }
int urldb_save(const char *p) { (void) p; return 0; }
void urldb_save_cookies(const char *p) { (void) p; }
void vita_autofill_answer(int r) { (void) r; }
void vita_decode_thread_started(int i) { (void) i; }
bool vita_input_check_answer(bool r) { (void) r; return true; }
void vita_input_copy_link(void) { }
void vita_input_copy_text(void) { }
void vita_input_dump_layout_now(void) { }
void vita_input_field_give(const char *t) { (void) t; }
void vita_input_find(void) { }
void vita_input_give_buttons(bool g) { (void) g; }
bool vita_input_image_chosen(void) { return false; }
void vita_input_open_link(void) { }
bool vita_input_page_buttons(void) { return false; }
void vita_input_save_image(void) { }
bool vita_input_select_all(void) { return false; }
void vita_input_select_none(void) { }
bool vita_js_video_fullscreen(void *w, bool go) { (void) w; (void) go; return false; }
const void *vita_login(int i) { (void) i; return NULL; }
void vita_login_forget(int i) { (void) i; }
void vita_logins_clear(void) { }
int vita_read_file(const char *p, char **d, size_t *n) { (void) p; (void) d; (void) n; return -1; }
bool vita_sitetest_resumable(void) { return false; }
bool vita_sitetest_running(int *d, int *t) { (void) d; (void) t; return false; }
void vita_sitetest_start(void) { }
void vita_sitetest_stop(void) { }
void vita_surface_hold_progress(bool h) { (void) h; }
void vita_surface_request_quit(void) { }
void vitasurf_apply_theme(void) { }
void vitasurf_set_cache_disabled(bool d) { (void) d; }

/* the last page load */
#define FETCHES 20
unsigned int vitasurf_timeline_count(void) { return FETCHES; }
unsigned int vitasurf_timeline_seen(void) { return FETCHES + 13; }
unsigned int vitasurf_timeline_span(void) { return 18400; }
const struct vitasurf_fetch *vitasurf_timeline_get(unsigned int i)
{
	static const char *const urls[] = {
		"https://www.example.com/", "x-ns-css:3",
		"https://www.example.com/assets/index~CWTSFbAeD8.js",
		"https://cdn.example.net/a/very/long/way/down/to/the/picture-of-the-day-2026-12-31-large@2x.jpg?width=1280",
		"resource:default.css"
	};
	static struct vitasurf_fetch f;

	if (i >= FETCHES)
		return NULL;
	memset(&f, 0, sizeof(f));
	snprintf(f.url, sizeof(f.url), "%s", urls[i % 5]);
	f.start_ms = i * 800;
	f.header_ms = f.start_ms + 300 + i * 37 % 900;
	f.had_header = true;
	f.end_ms = f.header_ms + i * 531 % 2600;
	f.bytes = i * 40321 % 900000;
	f.status = i == 6 ? 404 : 200;
	f.state = i == 8 ? VITASURF_FETCH_ERROR : i == 11 ?
			VITASURF_FETCH_ABORTED : i == 19 ?
			VITASURF_FETCH_RUNNING : VITASURF_FETCH_DONE;
	return &f;
}
