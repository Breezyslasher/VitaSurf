/*
 * Start menu: bookmarks, history, settings, quit.
 *
 * Bookmarks are kept in a plain text file (one "url<TAB>title" per line)
 * under ux0:data/VitaSurf and shown as a generated HTML page, as is the
 * history from NetSurf's URL database. Settings changes are written to a
 * user Choices file that the frontend reads after the bundled one.
 *
 * This file is part of VitaSurf, a PS Vita port of NetSurf.
 * Licensed under the GNU General Public License version 2.
 */

#include <limits.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <time.h>
#include <dirent.h>
#include <sys/stat.h>

#include <psp2/kernel/processmgr.h>

#include <libnsfb.h>
#include <libnsfb_event.h>

#include "utils/errors.h"
#include "utils/nsoption.h"
/* the load timeline the Log screen draws its waterfall from */
#include "utils/utils.h"
#include "utils/nsurl.h"
#include "netsurf/types.h"
#include "netsurf/browser_window.h"
#include "content/urldb.h"
#include "desktop/browser_private.h"
#include "netsurf/url_db.h"
#include "netsurf/cookie_db.h"
#include "framebuffer/gui.h"
#include "framebuffer/fbtk.h"

#include "vita_platform.h"
#include "vita_surface.h"
#include "vita_input.h"
#include "vita_autofill.h"
#include "vita_logins.h"
#include "vita_menu.h"
#include "vita_picker.h"
#include "vita_sitetest.h"
#include "vita_settings.h"

extern fbtk_widget_t *fbtk;

/* The menu fills the screen: rows a finger can hit, in two columns. */
#define MENU_WIDTH       920
#define MENU_HEADER      56
#define MENU_PITCH       68      /* a row and the gap under it */
#define MENU_ROWS        7
#define MENU_SLOTS       (2 * MENU_ROWS)
#define LIST_ROWS        (MENU_ROWS - 1)  /* the last is Back and paging */
#define MENU_PAD         8
/* how much of a title fits a full row */
#define TITLE_BYTES      60
#define MAX_DOWNLOADS    100

#define COLOUR_BG        0xFF303030
#define COLOUR_ROW       0xFFF0F0F0
#define COLOUR_ROW_TEXT  0xFF202020
#define COLOUR_HEAD_TEXT 0xFFFFFFFF
/* the same menu with the dark mode option on: it stayed light rows on
 * a grey window when every page had gone dark */
#define COLOUR_DARK_BG       0xFF1B1B1B
#define COLOUR_DARK_ROW      0xFF2C2C2C
#define COLOUR_DARK_ROW_TEXT 0xFFE8E8E8

/* the selected button, in both modes (NetSurf colours are 0xAABBGGRR) */
#define COLOUR_SELECTED      0xFFC86A2A
#define COLOUR_SELECTED_TEXT 0xFFFFFFFF

#define MAX_BOOKMARKS    200
#define MAX_HISTORY      20

/* Autosave cookies and the URL database at most this often (us). */
#define AUTOSAVE_INTERVAL_US 30000000ull

enum item {
	ITEM_BOOKMARKS,
	ITEM_TOGGLE_BOOKMARK,
	ITEM_HISTORY,
	ITEM_DOWNLOADS,
	ITEM_SAVE_IMAGE,
	ITEM_FIND,
	ITEM_VIDEO_FULL,	/**< in its place, on a page with a video */
	ITEM_FILES,
	ITEM_VIDEOS,
	ITEM_HOME,
	ITEM_SET_HOME,
	ITEM_WIFI_LOGIN,
	ITEM_ZOOM,
	ITEM_SETTINGS,
	ITEM_TOOLS,
	ITEM_ZOOM_IN,
	ITEM_ZOOM_OUT,
	ITEM_ZOOM_RESET,
	ITEM_CLEAR_COOKIES,
	ITEM_SITE_TEST,
	ITEM_LOG,
	ITEM_DUMP_LAYOUT,
	ITEM_QUIT,
	ITEM_CLOSE,
	ITEM_BACK,
	ITEM_PREVIOUS,
	ITEM_NEXT,
	ITEM_GIVE_FILES,         /* the files chosen, to the page */
	ITEM_WINDOWS,
	ITEM_NEW_WINDOW,
	ITEM_CLOSE_WINDOW,
	ITEM_PRIVATE,
	ITEM_LOGINS,
	ITEM_BUTTONS,
	ITEM_ENTRY               /* a row of a list */
};

enum view {
	VIEW_MAIN,
	VIEW_ZOOM,
	VIEW_TOOLS,
	VIEW_BOOKMARKS,
	VIEW_HISTORY,
	VIEW_DOWNLOADS,
	VIEW_WINDOWS,
	VIEW_LOGINS,             /* the logins kept for sites */
	VIEW_FILES,              /* vita_picker.c's, for a page */
	VIEW_SUGGEST             /* what a field's <datalist> offers */
};

/* what the field asks to choose from, and how many */
static char *suggested[VITA_SUGGEST_MAX];
static char *suggested_label[VITA_SUGGEST_MAX];
static int nsuggested;

/* the login of the list a prompt is about */
static int forgetting;
static void forget_prompt(int i);

/* A button on the screen: what it does, and where it is. */
struct slot {
	enum item item;
	int entry;               /* which list entry */
	int x, y, w, h;
};

struct bookmark {
	char *url;
	char *title;
};

/* vita/js/qjs.c */
extern bool vita_js_video_fullscreen(struct browser_window *bw, bool go);

/** Whether the page shown has a video for the whole screen; go puts it there. */
static bool video_full(bool go)
{
	struct gui_window *gw = vita_input_window();

	return gw != NULL && vita_js_video_fullscreen(gw->bw, go);
}

static fbtk_widget_t *menu;
static bool menu_open;
static int selected;
static enum view view;
static int page;
static struct slot slots[MENU_SLOTS];
static int nslots;

static fbtk_widget_t *heading;

static struct bookmark bookmarks[MAX_BOOKMARKS];
static int nbookmarks;
static bool bookmarks_loaded;

static uint64_t last_autosave_us;

static void update_labels(void);
static bool open_view(enum view which);
static void show(enum view which);
static bool build(void);
static void save_choices(void);
static char *current_url(void);
static bool sets_home(const char *url);

/* ------------------------------------------------------------------------ */
/* Bookmarks file                                                           */

static void bookmarks_free(void)
{
	int i;

	for (i = 0; i < nbookmarks; i++) {
		free(bookmarks[i].url);
		free(bookmarks[i].title);
	}
	nbookmarks = 0;
}

static void bookmarks_load(void)
{
	char *data = NULL;
	size_t len = 0;
	char *line, *next;

	if (bookmarks_loaded) {
		return;
	}
	bookmarks_loaded = true;
	bookmarks_free();

	if (vita_read_file(VITASURF_BOOKMARKS_PATH, &data, &len) != 0) {
		return;
	}
	for (line = data; line != NULL && *line != '\0'; line = next) {
		char *tab;

		next = strchr(line, '\n');
		if (next != NULL) {
			*next++ = '\0';
		}
		if (*line == '\0' || *line == '#' || nbookmarks >= MAX_BOOKMARKS) {
			continue;
		}
		tab = strchr(line, '\t');
		if (tab != NULL) {
			*tab++ = '\0';
		}
		bookmarks[nbookmarks].url = strdup(line);
		bookmarks[nbookmarks].title = strdup(tab != NULL && *tab ? tab : line);
		if (bookmarks[nbookmarks].url != NULL &&
		    bookmarks[nbookmarks].title != NULL) {
			nbookmarks++;
		}
	}
	free(data);
	vita_log("menu: %d bookmarks loaded", nbookmarks);
}

static void bookmarks_save(void)
{
	FILE *f = fopen(VITASURF_BOOKMARKS_PATH, "w");
	int i;

	if (f == NULL) {
		vita_log("menu: cannot write %s", VITASURF_BOOKMARKS_PATH);
		return;
	}
	fputs("# VitaSurf bookmarks: url<TAB>title\n", f);
	for (i = 0; i < nbookmarks; i++) {
		fprintf(f, "%s\t%s\n", bookmarks[i].url, bookmarks[i].title);
	}
	fclose(f);
}

static int bookmark_find(const char *url)
{
	int i;

	bookmarks_load();
	for (i = 0; i < nbookmarks; i++) {
		if (strcmp(bookmarks[i].url, url) == 0) {
			return i;
		}
	}
	return -1;
}

/* ------------------------------------------------------------------------ */
/* Generated pages                                                          */

static void html_escape(FILE *f, const char *s)
{
	for (; *s != '\0'; s++) {
		switch (*s) {
		case '&': fputs("&amp;", f); break;
		case '<': fputs("&lt;", f); break;
		case '>': fputs("&gt;", f); break;
		case '"': fputs("&quot;", f); break;
		default: fputc(*s, f); break;
		}
	}
}

static void page_head(FILE *f, const char *title)
{
	/*
	 * The bookmarks, history and downloads pages are written by the
	 * browser, so they follow its own dark mode setting rather than
	 * waiting for a site to be asked (VitaSurf). They stayed light
	 * when everything else went dark.
	 */
	fprintf(f, "<!DOCTYPE html>\n<html><head><meta charset=\"utf-8\">\n"
		"<title>%s</title>\n<style>\n"
		"body{font-family:sans-serif;margin:16px;background:#f4f4f4;color:#222}\n"
		"h1{font-size:22px}\nli{margin:6px 0}\n"
		".u{color:#777;font-size:13px}\n.t{color:#777;font-size:13px}\n"
		"@media (prefers-color-scheme: dark){\n"
		"body{background:#1b1b1b;color:#e8e8e8}\n"
		"a{color:#79b8ff}\na:visited{color:#c8a2ff}\n"
		".u,.t{color:#a0a0a0}\n}\n"
		"</style></head><body>\n<h1>%s</h1>\n", title, title);
}

static void page_foot(FILE *f)
{
	fputs("<p><a href=\"file:///resources/vitasurf.html\">Home page</a></p>\n"
	      "</body></html>\n", f);
}

struct visited {
	nsurl *url;
	char *title;
	time_t last_visit;
	unsigned int visits;
};

static struct visited history[MAX_HISTORY];
static int nhistory;

/** urldb iteration callback: keep the most recently visited entries. */
static bool history_collect(nsurl *url, const struct url_data *data)
{
	int i, slot;

	if (data == NULL || data->visits == 0 ||
	    /* generated and bundled pages, and the browser's own (the file
	     * browser refuses a link from here): they take no place */
	    strncmp(nsurl_access(url), "file:", 5) == 0 ||
	    strncmp(nsurl_access(url), "about:", 6) == 0) {
		return true;
	}
	if (nhistory < MAX_HISTORY) {
		slot = nhistory++;
	} else {
		/* replace the oldest if this one is newer */
		slot = 0;
		for (i = 1; i < nhistory; i++) {
			if (history[i].last_visit < history[slot].last_visit) {
				slot = i;
			}
		}
		if (history[slot].last_visit >= data->last_visit) {
			return true;
		}
		nsurl_unref(history[slot].url);
	}
	history[slot].url = nsurl_ref(url);
	/* borrowed until history_load has collected them all */
	history[slot].title = (char *)data->title;
	history[slot].last_visit = data->last_visit;
	history[slot].visits = data->visits;
	return true;
}

static int history_compare(const void *a, const void *b)
{
	const struct visited *ha = a, *hb = b;

	if (ha->last_visit == hb->last_visit) return 0;
	return (ha->last_visit < hb->last_visit) ? 1 : -1;
}

static void history_free(void)
{
	int i;

	for (i = 0; i < nhistory; i++) {
		nsurl_unref(history[i].url);
		free(history[i].title);
	}
	nhistory = 0;
}

/** The latest web pages, newest first. */
static void history_load(void)
{
	int i;

	history_free();
	urldb_iterate_entries(history_collect);
	qsort(history, (size_t)nhistory, sizeof(history[0]), history_compare);
	/* the database's titles may change under an open menu */
	for (i = 0; i < nhistory; i++) {
		const char *title = history[i].title;

		history[i].title = strdup(title != NULL && title[0] != '\0' ?
				title : nsurl_access(history[i].url));
	}
}

/* ------------------------------------------------------------------------ */

/* ------------------------------------------------------------------------ */
/* The Log screen                                                            */

/** How much of the log's tail the page shows. */
#define LOG_TAIL_BYTES 24000

/** The colour of a waterfall bar, by what the fetch came to. */
static const char *fetch_colour(const struct vitasurf_fetch *f, bool pale)
{
	switch (f->state) {
	case VITASURF_FETCH_ERROR:
		return pale ? "#e7a49c" : "#c0392b";
	case VITASURF_FETCH_ABORTED:
		return pale ? "#c9c9c9" : "#8a8a8a";
	case VITASURF_FETCH_RUNNING:
		return pale ? "#f0cf94" : "#d98a00";
	case VITASURF_FETCH_DONE:
	default:
		if (f->status >= 400) {
			return pale ? "#e7a49c" : "#c0392b";
		}
		return pale ? "#a9c4ea" : "#2f6fd0";
	}
}


/**
 * Draw the last page load as a waterfall.
 *
 * One row a fetch: the url, then a track in which the bar starts where
 * the request went out and ends where the last byte arrived, so the
 * shape of the load is the shape of the picture. The pale part of a bar
 * is the wait before the first header, which is the part a slow server
 * owns; the solid part is the transfer, which is the part the network
 * owns.
 *
 * The bars are spacer and bar elements side by side rather than boxes
 * positioned over a track, because plain inline-blocks are the thing
 * most certain to lay out the same here as anywhere.
 */
static void write_waterfall(FILE *f)
{
	unsigned int count = vitasurf_timeline_count();
	unsigned int seen = vitasurf_timeline_seen();
	unsigned int span = vitasurf_timeline_span();
	unsigned int total_bytes = 0;
	unsigned int i;

	fputs("<h2>Last page load</h2>\n", f);
	{
		/*
		 * Which page these figures belong to: the one that was on
		 * screen when the Log screen was asked for, since opening
		 * it starts a load of its own that clears the timeline.
		 */
		struct gui_window *gw = vita_input_window();
		nsurl *url = NULL;

		if (gw != NULL && browser_window_get_url(gw->bw, false,
				&url) == NSERROR_OK && url != NULL) {
			fputs("<p class=\"n\">", f);
			html_escape(f, nsurl_access(url));
			fputs("</p>\n", f);
			nsurl_unref(url);
		}
	}
	if (count == 0) {
		fputs("<p class=\"u\">No fetches recorded yet. Load a page, "
		      "then open this screen again.</p>\n", f);
		return;
	}

	for (i = 0; i < count; i++) {
		total_bytes += vitasurf_timeline_get(i)->bytes;
	}
	if (span == 0) {
		span = 1;
	}

	fprintf(f, "<p class=\"u\">%u fetches%s, %u KB, %u.%01u s from the "
		"first request to the last byte.</p>\n",
		seen,
		seen > count ? " (only the first are timed)" : "",
		total_bytes / 1024, span / 1000, (span % 1000) / 100);

	fputs("<div class=\"wf\">\n", f);
	for (i = 0; i < count; i++) {
		const struct vitasurf_fetch *fe = vitasurf_timeline_get(i);
		/* a fetch still running is drawn as far as the load got */
		unsigned int end = fe->state != VITASURF_FETCH_RUNNING ?
				fe->end_ms : span;
		unsigned int head = fe->had_header ? fe->header_ms : end;
		unsigned int lead, wait, body;

		if (end < fe->start_ms) {
			end = fe->start_ms;
		}
		if (head < fe->start_ms || head > end) {
			head = end;
		}

		/* in hundredths of the track, so a short fetch still shows */
		lead = fe->start_ms * 100 / span;
		wait = (head - fe->start_ms) * 100 / span;
		body = (end - head) * 100 / span;
		if (wait + body == 0) {
			body = 1;
		}
		if (lead > 99) {
			lead = 99;
		}

		fputs("<div class=\"r\"><div class=\"n\">", f);
		/*
		 * Not everything the engine fetches is a request over the
		 * network: an inline <style> and a bundled file go through
		 * the same path and would otherwise be a row of scheme
		 * noise in a list meant to be read at a glance.
		 */
		if (strncmp(fe->url, "x-ns-css:", 9) == 0) {
			fprintf(f, "inline stylesheet %s", fe->url + 9);
		} else if (strncmp(fe->url, "resource:", 9) == 0) {
			fprintf(f, "bundled %s", fe->url + 9);
		} else {
			html_escape(f, fe->url);
		}
		fputs("</div><div class=\"t\">", f);
		fprintf(f, "<span style=\"width:%u%%\"></span>", lead);
		if (wait > 0) {
			fprintf(f, "<span style=\"width:%u%%;background:%s\">"
				"</span>", wait, fetch_colour(fe, true));
		}
		if (body > 0) {
			fprintf(f, "<span style=\"width:%u%%;background:%s\">"
				"</span>", body, fetch_colour(fe, false));
		}
		fputs("</div><div class=\"m\">", f);
		fprintf(f, "%u ms", end - fe->start_ms);
		if (fe->bytes >= 1024) {
			fprintf(f, " &middot; %u KB", fe->bytes / 1024);
		} else if (fe->bytes > 0) {
			fprintf(f, " &middot; %u B", fe->bytes);
		}
		if (fe->status > 0) {
			fprintf(f, " &middot; %d", fe->status);
		}
		switch (fe->state) {
		case VITASURF_FETCH_ERROR:
			fputs(" &middot; failed", f);
			break;
		case VITASURF_FETCH_ABORTED:
			fputs(" &middot; abandoned", f);
			break;
		case VITASURF_FETCH_RUNNING:
			fputs(" &middot; still running", f);
			break;
		default:
			break;
		}
		fputs("</div></div>\n", f);
	}
	fputs("</div>\n", f);
}


/**
 * Copy the tail of the log file into the page.
 *
 * The whole log is too much to lay out on a handheld, and the end is
 * the part worth reading, so the last few thousand bytes go in from the
 * first line break after the cut.
 */
static void write_log_tail(FILE *f)
{
	FILE *in;
	long size, from;
	char *buf;
	size_t got;

	fputs("<h2>Log</h2>\n", f);
	/* the log is buffered, so the last moment of it is not on the
	 * card yet and the screen would end short of what just happened */
	vita_log_flush();
	in = fopen(VITASURF_LOG_PATH, "rb");
	if (in == NULL) {
		fputs("<p class=\"u\">The log could not be opened.</p>\n", f);
		return;
	}
	if (fseek(in, 0, SEEK_END) != 0 || (size = ftell(in)) < 0) {
		fclose(in);
		fputs("<p class=\"u\">The log could not be read.</p>\n", f);
		return;
	}

	from = size > LOG_TAIL_BYTES ? size - LOG_TAIL_BYTES : 0;
	if (fseek(in, from, SEEK_SET) != 0) {
		fclose(in);
		fputs("<p class=\"u\">The log could not be read.</p>\n", f);
		return;
	}

	buf = malloc(LOG_TAIL_BYTES + 1);
	if (buf == NULL) {
		fclose(in);
		fputs("<p class=\"u\">No room to read the log.</p>\n", f);
		return;
	}
	got = fread(buf, 1, LOG_TAIL_BYTES, in);
	fclose(in);
	buf[got] = '\0';

	fprintf(f, "<p class=\"u\">%s of ux0:data/VitaSurf/log.txt "
		"(%u KB in all).</p>\n",
		from > 0 ? "The tail" : "All", (unsigned) (size / 1024));

	fputs("<pre>", f);
	{
		const char *p = buf;

		if (from > 0) {
			const char *nl = strchr(buf, '\n');

			/* start at a whole line, not mid-word */
			if (nl != NULL) {
				p = nl + 1;
			}
		}
		html_escape(f, p);
	}
	fputs("</pre>\n", f);
	free(buf);
}


/**
 * Write the Log screen: what the last page load spent its time on, and
 * what the log has to say about it.
 *
 * A report from the device used to mean copying log.txt off the memory
 * card, and nothing at all showed where a slow page's seconds went.
 */
static bool write_log_page(void)
{
	FILE *f = fopen(VITASURF_LOG_PAGE, "w");

	if (f == NULL) {
		vita_log("menu: cannot write %s", VITASURF_LOG_PAGE);
		return false;
	}

	page_head(f, "Log");
	fputs("<style>\n"
	      ".wf{font-size:12px}\n"
	      ".r{margin:0 0 6px 0}\n"
	      ".n{word-break:break-all;color:#333}\n"
	      ".t{height:10px;background:#e3e3e3;font-size:0;line-height:0}\n"
	      ".t span{display:inline-block;height:10px;vertical-align:top}\n"
	      ".m{color:#777;font-size:12px}\n"
	      "pre{white-space:pre-wrap;word-break:break-all;font-size:12px;"
	      "background:#fff;padding:8px}\n"
	      "@media (prefers-color-scheme: dark){\n"
	      ".n{color:#ddd}\n.t{background:#3a3a3a}\n"
	      ".m{color:#a0a0a0}\npre{background:#111}\n}\n"
	      "</style>\n", f);

	write_waterfall(f);
	write_log_tail(f);

	page_foot(f);
	fclose(f);

	return true;
}


struct download {
	char name[256];
	unsigned int kb;
};

static struct download downloads[MAX_DOWNLOADS];
static int ndownloads;

static void downloads_load(void)
{
	DIR *d = opendir(VITASURF_DOWNLOADS_DIR);
	struct dirent *e;

	ndownloads = 0;
	if (d == NULL) {
		return;
	}
	while (ndownloads < MAX_DOWNLOADS && (e = readdir(d)) != NULL) {
		char path[520];
		struct stat st;

		if (e->d_name[0] == '.') {
			continue;
		}
		snprintf(path, sizeof(path), "%s/%s", VITASURF_DOWNLOADS_DIR,
			 e->d_name);
		if (stat(path, &st) != 0 || !S_ISREG(st.st_mode)) {
			continue;
		}
		snprintf(downloads[ndownloads].name,
			 sizeof(downloads[0].name), "%s", e->d_name);
		downloads[ndownloads].kb = (unsigned int)(st.st_size / 1024);
		ndownloads++;
	}
	closedir(d);
}

/* ------------------------------------------------------------------------ */
/* Zoom                                                                     */

static int zoom_percent(void)
{
	struct gui_window *gw = vita_input_window();

	if (gw == NULL) {
		return nsoption_int(scale);
	}
	/* the user's zoom, not the page's own scale (VitaSurf) */
	return (int)(browser_window_get_zoom(gw->bw) * 100.0f + 0.5f);
}

/** Change the page scale by delta percent (0 resets to 100). */
static void zoom(int delta)
{
	struct gui_window *gw = vita_input_window();
	int pct;

	if (gw == NULL) {
		return;
	}
	if (delta == 0) {
		browser_window_set_zoom(gw->bw, 1.0f);
	} else {
		pct = zoom_percent() + delta;
		if (pct < 50) pct = 50;
		if (pct > 300) pct = 300;
		browser_window_set_zoom(gw->bw, (float)pct / 100.0f);
	}
	/* new windows and the next start use the same scale */
	nsoption_set_int(scale, zoom_percent());
	save_choices();
	vita_log("menu: zoom %d%%", nsoption_int(scale));
	update_labels();
}

static void go(const char *url_text)
{
	struct gui_window *gw = vita_input_window();
	nsurl *url;

	if (gw == NULL) {
		return;
	}
	if (nsurl_create(url_text, &url) != NSERROR_OK) {
		vita_log("menu: bad url %s", url_text);
		return;
	}
	browser_window_navigate(gw->bw, url, NULL, BW_NAVIGATE_HISTORY,
				NULL, NULL, NULL);
	nsurl_unref(url);
}

static void go_home(void)
{
	go(nsoption_charp(homepage_url) != NULL ?
	   nsoption_charp(homepage_url) : GUIDE_URL);
}

/** The current page's URL as a string, or NULL for local pages. */
static char *current_url(void)
{
	struct gui_window *gw = vita_input_window();
	nsurl *url = NULL;
	char *out = NULL;

	if (gw == NULL) {
		return NULL;
	}
	if (browser_window_get_url(gw->bw, false, &url) != NSERROR_OK || url == NULL) {
		return NULL;
	}
	if (strncmp(nsurl_access(url), "file:", 5) != 0 &&
	    strncmp(nsurl_access(url), "about:", 6) != 0) {
		out = strdup(nsurl_access(url));
	}
	nsurl_unref(url);
	return out;
}

void vita_menu_save_choices(void)
{
	save_choices();
}

static void save_choices(void)
{
	nserror err = nsoption_write(VITASURF_USER_CHOICES, nsoptions,
				     nsoptions_default);

	vita_log("menu: wrote %s (%d)", VITASURF_USER_CHOICES, (int)err);
}

/** Whether the menu item makes this page the home page, or resets it. */
static bool sets_home(const char *url)
{
	const char *home = nsoption_charp(homepage_url);

	return url != NULL && (home == NULL || strcmp(url, home) != 0);
}

static void set_home(void)
{
	char *url = current_url();
	const char *to = sets_home(url) ? url : GUIDE_URL;
	char *copy = strdup(to);

	if (copy != NULL) {
		nsoption_set_charp(homepage_url, copy);
		save_choices();
		vita_log("menu: home page %s", to);
	}
	free(url);
}

static void toggle_bookmark(void)
{
	struct gui_window *gw = vita_input_window();
	char *url = current_url();
	int i;

	if (url == NULL || gw == NULL) {
		free(url);
		return;
	}
	i = bookmark_find(url);
	if (i >= 0) {
		free(bookmarks[i].url);
		free(bookmarks[i].title);
		memmove(&bookmarks[i], &bookmarks[i + 1],
			sizeof(bookmarks[0]) * (size_t)(nbookmarks - i - 1));
		nbookmarks--;
		vita_log("menu: removed bookmark %s", url);
	} else if (nbookmarks < MAX_BOOKMARKS) {
		const char *title = browser_window_get_title(gw->bw);

		bookmarks[nbookmarks].url = strdup(url);
		bookmarks[nbookmarks].title =
			strdup((title != NULL && title[0]) ? title : url);
		if (bookmarks[nbookmarks].url != NULL &&
		    bookmarks[nbookmarks].title != NULL) {
			nbookmarks++;
		}
		vita_log("menu: added bookmark %s", url);
	}
	bookmarks_save();
	free(url);
}

/*
 * Clear the cookies a request to this page's host would carry, as a
 * browser's "clear this site's cookies" does: its own, and the domain
 * cookies of the domains above it. A stale one otherwise stays a year,
 * and goes out ahead of the one that replaced it.
 */
struct site_cookie {
	char *domain;
	char *path;
	char *name;
};

static struct site_cookie *site_cookies;
static int nsite_cookies;
static int site_cookies_cap;
static const char *site_cookies_host;

static bool cookie_domain_covers(const char *domain, const char *host)
{
	size_t dl, hl;

	if (domain[0] != '.') {
		return strcasecmp(domain, host) == 0;
	}
	domain++;
	dl = strlen(domain);
	hl = strlen(host);
	if (hl == dl) {
		return strcasecmp(domain, host) == 0;
	}
	return hl > dl && host[hl - dl - 1] == '.' &&
	       strcasecmp(host + hl - dl, domain) == 0;
}

static bool site_cookie_collect(const struct cookie_data *c)
{
	struct site_cookie *sc;

	if (c->domain == NULL || c->path == NULL || c->name == NULL ||
	    !cookie_domain_covers(c->domain, site_cookies_host)) {
		return true;
	}
	if (nsite_cookies == site_cookies_cap) {
		int cap = site_cookies_cap ? site_cookies_cap * 2 : 32;
		struct site_cookie *n = realloc(site_cookies,
						sizeof(*n) * (size_t)cap);

		if (n == NULL) {
			return false;
		}
		site_cookies = n;
		site_cookies_cap = cap;
	}
	sc = &site_cookies[nsite_cookies];
	sc->domain = strdup(c->domain);
	sc->path = strdup(c->path);
	sc->name = strdup(c->name);
	if (sc->domain == NULL || sc->path == NULL || sc->name == NULL) {
		free(sc->domain);
		free(sc->path);
		free(sc->name);
		return false;
	}
	nsite_cookies++;
	return true;
}

static void clear_site_cookies(void)
{
	struct gui_window *gw = vita_input_window();
	nsurl *url = NULL;
	lwc_string *host;
	int i;

	if (gw == NULL ||
	    browser_window_get_url(gw->bw, false, &url) != NSERROR_OK ||
	    url == NULL) {
		return;
	}
	host = nsurl_get_component(url, NSURL_HOST);
	nsurl_unref(url);
	if (host == NULL) {
		vita_log("menu: this page has no host, so no cookies to clear");
		return;
	}
	site_cookies_host = lwc_string_data(host);
	nsite_cookies = 0;
	/* collected first: deleting inside the walk would free the
	 * cookie it is standing on */
	urldb_iterate_cookies(site_cookie_collect);
	for (i = 0; i < nsite_cookies; i++) {
		vita_log("menu: cleared cookie %s (domain %s, path %s) for %s",
			 site_cookies[i].name, site_cookies[i].domain,
			 site_cookies[i].path, site_cookies_host);
		urldb_delete_cookie(site_cookies[i].domain,
				    site_cookies[i].path,
				    site_cookies[i].name);
		free(site_cookies[i].domain);
		free(site_cookies[i].path);
		free(site_cookies[i].name);
	}
	vita_log("menu: cleared %d cookies for %s", nsite_cookies,
		 site_cookies_host);
	free(site_cookies);
	site_cookies = NULL;
	nsite_cookies = 0;
	site_cookies_cap = 0;
	site_cookies_host = NULL;
	lwc_string_unref(host);
	urldb_save_cookies(VITASURF_COOKIES_PATH);
}

/** How many rows the list on the screen has in all. */
static int list_length(void)
{
	int n;

	switch (view) {
	case VIEW_BOOKMARKS:
		return nbookmarks + 1;  /* the start guide, and then them */
	case VIEW_HISTORY:
		return nhistory;
	case VIEW_DOWNLOADS:
		return ndownloads;
	case VIEW_WINDOWS:
		for (n = 0; vita_window_nth(n) != NULL; n++) {
			;
		}
		return n;
	case VIEW_LOGINS:
		for (n = 0; vita_login(n) != NULL; n++) {
			;
		}
		return n;
	case VIEW_FILES:
		return vita_picker_length();
	case VIEW_SUGGEST:
		return nsuggested + 1;	/* the keyboard, and then them */
	default:
		return 0;
	}
}

static int page_count(void)
{
	int n = list_length();

	return n > 0 ? (n + LIST_ROWS - 1) / LIST_ROWS : 1;
}

static void turn_page(int by)
{
	int to = page + by;

	if (to >= 0 && to < page_count()) {
		page = to;
		update_labels();
	}
}

/* exported interface documented in vita_menu.h */
bool vita_menu_suggest(char **values, char **labels, int n)
{
	int i;

	for (i = 0; i < nsuggested; i++) {
		free(suggested[i]);
		free(suggested_label[i]);
	}
	for (i = 0; i < n; i++) {
		suggested[i] = values[i];
		suggested_label[i] = labels[i];
	}
	nsuggested = n;
	return n > 0 && open_view(VIEW_SUGGEST);
}

/** The file list goes, and the page is told what was chosen. */
static void files_done(bool ok)
{
	view = VIEW_MAIN;	/* so closing it does not tell it first */
	vita_menu_close();
	vita_picker_finish(ok);
}

/** Out of a folder, or at the first list out of it all. */
static void files_back(void)
{
	if (vita_picker_up()) {
		show(VIEW_FILES);
	} else {
		files_done(false);
	}
}

static void open_entry(int i)
{
	const char *url = NULL;
	char *copy;

	if (view == VIEW_FILES) {
		switch (vita_picker_choose(i)) {
		case VITA_PICKER_DONE:
			files_done(true);
			break;
		case VITA_PICKER_FOLDER:
			show(VIEW_FILES);
			break;
		default:
			update_labels();
			break;
		}
		return;
	}

	if (view == VIEW_SUGGEST) {
		vita_menu_close();
		vita_input_field_give(i == 0 ? NULL : suggested[i - 1]);
		return;
	}
	if (view == VIEW_BOOKMARKS) {
		url = i == 0 ? GUIDE_URL : bookmarks[i - 1].url;
	} else if (view == VIEW_HISTORY) {
		url = nsurl_access(history[i].url);
	} else if (view == VIEW_WINDOWS) {
		struct browser_window *bw = vita_window_nth(i);

		vita_menu_close();
		if (bw != NULL) {
			vita_window_front(bw->window);
		}
		return;
	} else if (view == VIEW_LOGINS) {
		forget_prompt(i);
		return;
	}
	if (url == NULL) {
		return;  /* a download is only listed */
	}
	copy = strdup(url);
	vita_menu_close();
	if (copy != NULL) {
		go(copy);
		free(copy);
	}
}

static void activate(enum item item, int entry)
{
	switch (item) {
	case ITEM_SAVE_IMAGE:
		vita_menu_close();
		vita_input_save_image();
		break;
	case ITEM_VIDEO_FULL:
		vita_menu_close();
		video_full(true);
		break;
	case ITEM_BOOKMARKS:
		bookmarks_load();
		show(VIEW_BOOKMARKS);
		break;
	case ITEM_TOGGLE_BOOKMARK:
		toggle_bookmark();
		vita_menu_close();
		break;
	case ITEM_SET_HOME:
		set_home();
		vita_menu_close();
		break;
	case ITEM_HISTORY:
		history_load();
		show(VIEW_HISTORY);
		break;
	case ITEM_DOWNLOADS:
		downloads_load();
		show(VIEW_DOWNLOADS);
		break;
	case ITEM_FIND:
		vita_menu_close();
		vita_input_find();
		break;
	case ITEM_ZOOM:
		show(VIEW_ZOOM);
		break;
	case ITEM_SETTINGS:
		/* the switches, by category (vita_settings.c): JavaScript,
		 * images, dark mode, phone layouts, mobile sites, the cache
		 * and what had been flag files */
		vita_menu_close();
		vita_settings_open();
		break;
	case ITEM_TOOLS:
		show(VIEW_TOOLS);
		break;
	case ITEM_BACK:
		if (view == VIEW_FILES) {
			files_back();
		} else if (view == VIEW_SUGGEST) {
			vita_menu_close();
		} else {
			show(VIEW_MAIN);
		}
		break;
	case ITEM_GIVE_FILES:
		files_done(true);
		break;
	case ITEM_LOGINS:
		show(VIEW_LOGINS);
		break;
	case ITEM_BUTTONS: {
		bool given = !vita_input_page_buttons();

		vita_input_give_buttons(given);
		if (given) {
			vita_menu_close();
		}
		break;
	}
	case ITEM_WINDOWS:
		show(VIEW_WINDOWS);
		break;
	case ITEM_NEW_WINDOW:
		if (vita_window_new(GUIDE_URL)) {
			vita_menu_close();
		} else {
			fbtk_set_text(heading, "No room for another window: "
				      "close one first");
		}
		break;
	case ITEM_PRIVATE:
		if (vita_private_set(!urldb_is_private())) {
			vita_menu_close();
		} else {
			fbtk_set_text(heading, "No room for private browsing: "
				      "close a window first");
		}
		break;
	case ITEM_CLOSE_WINDOW:
		vita_menu_close();
		vita_window_close(vita_input_window());
		break;
	case ITEM_PREVIOUS:
		turn_page(-1);
		break;
	case ITEM_NEXT:
		turn_page(1);
		break;
	case ITEM_ENTRY:
		open_entry(entry);
		break;
	case ITEM_FILES:
		/* the browser's own page, about:files (patch 0321) */
		vita_menu_close();
		go("about:files");
		break;
	case ITEM_VIDEOS:
		vita_menu_close();
		go("about:files?videos=1");
		break;
	case ITEM_HOME:
		vita_menu_close();
		go_home();
		break;
	case ITEM_WIFI_LOGIN:
		/*
		 * A captive portal can only take over a plain HTTP page:
		 * an HTTPS one fails its certificate check instead, which
		 * is what every https:// home page does on a hotel
		 * network until the sign-in is done. This page is fetched
		 * over HTTP and answers "Success" when the network is
		 * open, so the portal's redirect, if any, lands here.
		 */
		vita_menu_close();
		go("http://captive.apple.com/hotspot-detect.html");
		break;
	case ITEM_ZOOM_IN:
		zoom(10);
		break;
	case ITEM_ZOOM_OUT:
		zoom(-10);
		break;
	case ITEM_ZOOM_RESET:
		zoom(0);
		break;
	case ITEM_CLEAR_COOKIES:
		clear_site_cookies();
		vita_menu_close();
		break;
	case ITEM_SITE_TEST:
		vita_menu_close();
		if (vita_sitetest_running(NULL, NULL)) {
			vita_sitetest_stop();
		} else {
			vita_sitetest_start();
		}
		break;
	case ITEM_LOG:
		vita_menu_close();
		if (write_log_page()) {
			go(VITASURF_LOG_URL);
		}
		break;
	case ITEM_DUMP_LAYOUT:
		/* the log is the only way a page that comes out wrong on
		 * the device can be read here, so close first and let the
		 * dump describe the page rather than the menu over it */
		vita_menu_close();
		vita_input_dump_layout_now();
		break;
	case ITEM_QUIT:
		vita_menu_close();
		vita_menu_autosave(true);
		vita_surface_request_quit();
		break;
	case ITEM_CLOSE:
	default:
		vita_menu_close();
		break;
	}
}

/* ------------------------------------------------------------------------ */
/* Widgets                                                                  */

/** Colour a button by whether it is the selected one. */
static void mark(fbtk_widget_t *button, bool chosen)
{
	bool dark = nsoption_bool(prefer_dark_mode);

	if (chosen) {
		fbtk_set_colours(button, COLOUR_SELECTED, COLOUR_SELECTED_TEXT);
	} else {
		fbtk_set_colours(button, dark ? COLOUR_DARK_ROW : COLOUR_ROW,
				 dark ? COLOUR_DARK_ROW_TEXT : COLOUR_ROW_TEXT);
	}
}

/*
 * The widgets are created once and only ever mapped, moved and unmapped,
 * like NetSurf's on-screen keyboard. fbtk remembers the widget under the
 * pointer and the one with input focus, so destroying widgets while they
 * may still be referenced crashes on the next pointer move.
 */
static fbtk_widget_t *rows[MENU_SLOTS];

static int row_click(fbtk_widget_t *widget, fbtk_callback_info *cbi)
{
	int i = (int)(intptr_t)cbi->context;

	(void)widget;
	if (cbi->event->type != NSFB_EVENT_KEY_UP) {
		return 0;
	}
	if (i < nslots) {
		selected = i;
		activate(slots[i].item, slots[i].entry);
	}
	return 1;
}

static void item_label(enum item item, char *buf, size_t len)
{
	char *url;

	switch (item) {
	case ITEM_BOOKMARKS:
		snprintf(buf, len, "Bookmarks");
		break;
	case ITEM_TOGGLE_BOOKMARK:
		url = current_url();
		if (url == NULL) {
			snprintf(buf, len, "Bookmark page (not this one)");
		} else if (bookmark_find(url) >= 0) {
			snprintf(buf, len, "Remove bookmark");
		} else {
			snprintf(buf, len, "Bookmark this page");
		}
		free(url);
		break;
	case ITEM_HISTORY:
		snprintf(buf, len, "History");
		break;
	case ITEM_VIDEO_FULL:
		snprintf(buf, len, "Video full screen");
		break;
	case ITEM_SAVE_IMAGE:
		snprintf(buf, len, "%s", vita_input_image_chosen() ?
			 "Save image" : "Save image (none chosen)");
		break;
	case ITEM_SET_HOME: {
		char *url = current_url();

		snprintf(buf, len, "%s", sets_home(url) ?
			 "Set as home page" : "Reset home page");
		free(url);
		break;
	}
	case ITEM_DOWNLOADS:
		snprintf(buf, len, "Downloads");
		break;
	case ITEM_FILES:
		snprintf(buf, len, "Files");
		break;
	case ITEM_VIDEOS:
		snprintf(buf, len, "Videos");
		break;
	case ITEM_HOME:
		snprintf(buf, len, "Home page");
		break;
	case ITEM_WIFI_LOGIN:
		snprintf(buf, len, "Sign in to Wi-Fi");
		break;
	case ITEM_FIND:
		snprintf(buf, len, "Find in page");
		break;
	case ITEM_ZOOM:
		snprintf(buf, len, "Zoom: %d%%", zoom_percent());
		break;
	case ITEM_SETTINGS:
		snprintf(buf, len, "Settings");
		break;
	case ITEM_TOOLS:
		snprintf(buf, len, "Tools");
		break;
	case ITEM_BACK:
		snprintf(buf, len, "Back");
		break;
	case ITEM_WINDOWS: {
		int n = 0;

		while (vita_window_nth(n) != NULL) {
			n++;
		}
		snprintf(buf, len, "Windows (%d)", n);
		break;
	}
	case ITEM_NEW_WINDOW:
		snprintf(buf, len, "New window");
		break;
	case ITEM_CLOSE_WINDOW:
		snprintf(buf, len, "Close this one");
		break;
	case ITEM_LOGINS:
		snprintf(buf, len, "Saved logins");
		break;
	case ITEM_BUTTONS:
		snprintf(buf, len, vita_input_page_buttons() ?
			 "Take the buttons back" : "Buttons to the page");
		break;
	case ITEM_PRIVATE:
		snprintf(buf, len, urldb_is_private() ?
			 "End private" : "Private");
		break;
	case ITEM_GIVE_FILES: {
		int chosen;

		vita_picker_several(&chosen);
		snprintf(buf, len, "Use %d", chosen);
		break;
	}
	case ITEM_PREVIOUS:
		snprintf(buf, len, "Previous (L)");
		break;
	case ITEM_NEXT:
		snprintf(buf, len, "Next (R)");
		break;
	case ITEM_ZOOM_IN:
		snprintf(buf, len, "Zoom in (now %d%%)", zoom_percent());
		break;
	case ITEM_ZOOM_OUT:
		snprintf(buf, len, "Zoom out (now %d%%)", zoom_percent());
		break;
	case ITEM_ZOOM_RESET:
		snprintf(buf, len, "Reset zoom to 100%%");
		break;
	case ITEM_CLEAR_COOKIES:
		snprintf(buf, len, "Clear this site's cookies");
		break;
	case ITEM_SITE_TEST: {
		int done, total;

		if (vita_sitetest_running(&done, &total)) {
			snprintf(buf, len, "Site test: stop (%d of %d)",
				 done + 1, total);
		} else if (vita_sitetest_resumable()) {
			snprintf(buf, len, "Site test: carry on after the crash");
		} else {
			snprintf(buf, len, "Site test");
		}
		break;
	}
	case ITEM_LOG:
		snprintf(buf, len, "Log");
		break;
	case ITEM_DUMP_LAYOUT:
		snprintf(buf, len, "Page layout to log");
		break;
	case ITEM_QUIT:
		snprintf(buf, len, "Quit VitaSurf");
		break;
	case ITEM_CLOSE:
	default:
		snprintf(buf, len, "Close menu");
		break;
	}
}

static void add_slot(enum item item, int entry, int column, int row,
		     int columns)
{
	struct slot *s = &slots[nslots++];
	int width = (MENU_WIDTH - (columns + 1) * MENU_PAD) / columns;

	s->item = item;
	s->entry = entry;
	s->x = MENU_PAD + column * (width + MENU_PAD);
	s->y = MENU_HEADER + row * MENU_PITCH;
	s->w = width;
	s->h = MENU_PITCH - MENU_PAD;
}

/** Lay out the current view's buttons. */
static void lay_out(void)
{
	static const enum item main_items[] = {
		ITEM_BOOKMARKS, ITEM_HISTORY,
		ITEM_TOGGLE_BOOKMARK, ITEM_DOWNLOADS,
		ITEM_HOME, ITEM_WINDOWS,
		ITEM_FIND, ITEM_ZOOM,
		ITEM_SAVE_IMAGE, ITEM_FILES,
		ITEM_SETTINGS, ITEM_TOOLS,
		ITEM_CLOSE, ITEM_QUIT
	};
	static const enum item zoom_items[] = {
		ITEM_ZOOM_IN, ITEM_ZOOM_OUT, ITEM_ZOOM_RESET, ITEM_BACK
	};
	static const enum item tools_items[] = {
		ITEM_SET_HOME, ITEM_WIFI_LOGIN, ITEM_VIDEOS,
		ITEM_SITE_TEST, ITEM_LOG,
		ITEM_DUMP_LAYOUT, ITEM_CLEAR_COOKIES, ITEM_LOGINS,
		ITEM_BUTTONS, ITEM_BACK
	};
	const enum item *items = NULL;
	int n = 0, i, columns, chosen = 0;

	nslots = 0;
	switch (view) {
	case VIEW_MAIN:
		items = main_items;
		n = (int)(sizeof(main_items) / sizeof(main_items[0]));
		break;
	case VIEW_ZOOM:
		items = zoom_items;
		n = (int)(sizeof(zoom_items) / sizeof(zoom_items[0]));
		break;
	case VIEW_TOOLS:
		items = tools_items;
		n = (int)(sizeof(tools_items) / sizeof(tools_items[0]));
		break;
	default:
		columns = view == VIEW_WINDOWS || (view == VIEW_FILES &&
			vita_picker_several(&chosen)) ? 4 : 3;
		for (i = 0; i < LIST_ROWS &&
		     page * LIST_ROWS + i < list_length(); i++) {
			add_slot(ITEM_ENTRY, page * LIST_ROWS + i, 0, i, 1);
		}
		add_slot(ITEM_BACK, 0, 0, LIST_ROWS, columns);
		if (view == VIEW_WINDOWS) {
			add_slot(ITEM_NEW_WINDOW, 0, 1, LIST_ROWS, columns);
			if (list_length() > 1) {
				add_slot(ITEM_CLOSE_WINDOW, 0, 2, LIST_ROWS,
					 columns);
			}
			add_slot(ITEM_PRIVATE, 0, 3, LIST_ROWS, columns);
			return;
		}
		if (page > 0) {
			add_slot(ITEM_PREVIOUS, 0, 1, LIST_ROWS, columns);
		}
		if (page + 1 < page_count()) {
			add_slot(ITEM_NEXT, 0, 2, LIST_ROWS, columns);
		}
		if (columns == 4 && chosen > 0) {
			add_slot(ITEM_GIVE_FILES, 0, 3, LIST_ROWS, columns);
		}
		return;
	}
	for (i = 0; i < n; i++) {
		enum item item = items[i];

		if (item == ITEM_SAVE_IMAGE && !vita_input_image_chosen() &&
		    video_full(false)) {
			item = ITEM_VIDEO_FULL;
		}
		add_slot(item, 0, i % 2, i / 2, 2);
	}
}

/** Cut a title to what a row holds, between characters. */
static void shorten(char *out, size_t len, const char *text)
{
	size_t n = strlen(text);

	if (n <= TITLE_BYTES) {
		snprintf(out, len, "%s", text);
		return;
	}
	n = TITLE_BYTES;
	while (n > 0 && ((unsigned char)text[n] & 0xC0) == 0x80) {
		n--;
	}
	snprintf(out, len, "%.*s...", (int)n, text);
}

static void entry_label(int i, char *buf, size_t len)
{
	if (view == VIEW_FILES) {
		vita_picker_label(i, buf, len);
		return;
	}
	if (view == VIEW_SUGGEST) {
		char text[TITLE_BYTES + 8];

		if (i == 0) {
			snprintf(buf, len, "Type something else");
			return;
		}
		shorten(text, sizeof(text), suggested[i - 1]);
		if (suggested_label[i - 1][0] != '\0' &&
		    strlen(text) < TITLE_BYTES - 3) {
			snprintf(buf, len, "%s - %.*s", text,
				 (int)(TITLE_BYTES - 3 - strlen(text)),
				 suggested_label[i - 1]);
		} else {
			snprintf(buf, len, "%s", text);
		}
		return;
	}
	if (view == VIEW_WINDOWS) {
		struct browser_window *bw = vita_window_nth(i);
		const char *title = bw != NULL ?
			browser_window_get_title(bw) : NULL;
		char name[TITLE_BYTES + 8];

		shorten(name, sizeof(name), title != NULL ? title :
			"A window with no page yet");
		snprintf(buf, len, "%s%s", bw != NULL && bw->window ==
			 vita_input_window() ? "> " : "", name);
		return;
	}
	if (view == VIEW_LOGINS) {
		const struct vita_login *l = vita_login(i);
		const char *host = l != NULL ? strstr(l->origin, "://") : NULL;
		char name[TITLE_BYTES + 8];

		if (l == NULL) {
			return;
		}
		snprintf(name, sizeof(name), "%.40s  %s", host != NULL ?
			 host + 3 : l->origin, l->user);
		shorten(buf, len, name);
		return;
	}
	if (view == VIEW_BOOKMARKS) {
		shorten(buf, len, i == 0 ? "VitaSurf start guide" :
			bookmarks[i - 1].title);
	} else if (view == VIEW_HISTORY) {
		shorten(buf, len, history[i].title != NULL ? history[i].title :
			nsurl_access(history[i].url));
	} else {
		char name[TITLE_BYTES + 8];

		shorten(name, sizeof(name), downloads[i].name);
		snprintf(buf, len, "%s  (%u KB)", name, downloads[i].kb);
	}
}

static void heading_label(char *buf, size_t len)
{
	static const char *const names[] = {
		"VitaSurf", "Zoom", "Tools",
		"Bookmarks", "History", "Downloads", "Windows", "Saved logins"
	};

	if (view == VIEW_FILES) {
		size_t n;

		vita_picker_heading(buf, len);
		n = strlen(buf);
		if (page_count() > 1 && n < len) {
			snprintf(buf + n, len - n, ", page %d of %d", page + 1,
				 page_count());
		}
	} else if (view == VIEW_SUGGEST) {
		snprintf(buf, len, page_count() > 1 ?
			 "Choose, page %d of %d" : "Choose", page + 1,
			 page_count());
	} else if (view < VIEW_BOOKMARKS) {
		snprintf(buf, len, "%s", view == 0 && urldb_is_private() ?
			 "VitaSurf, private browsing" : names[view]);
	} else if (list_length() == 0) {
		snprintf(buf, len, "%s: nothing here yet", names[view]);
	} else {
		snprintf(buf, len, "%s%s, page %d of %d", names[view],
			 view == VIEW_DOWNLOADS ?
			 " in ux0:data/VitaSurf/downloads" : "",
			 page + 1, page_count());
	}
}

/** Put the current view on the screen; the selected button is marked. */
static void update_labels(void)
{
	char label[96];
	int i;

	lay_out();
	if (selected >= nslots) {
		selected = nslots - 1;
	}
	heading_label(label, sizeof(label));
	fbtk_set_text(heading, label);
	for (i = 0; i < MENU_SLOTS; i++) {
		if (i >= nslots) {
			fbtk_set_mapping(rows[i], false);
			continue;
		}
		if (slots[i].item == ITEM_ENTRY) {
			entry_label(slots[i].entry, label, sizeof(label));
		} else {
			item_label(slots[i].item, label, sizeof(label));
		}
		mark(rows[i], i == selected);
		fbtk_set_pos_and_size(rows[i], slots[i].x, slots[i].y,
				      slots[i].w, slots[i].h);
		fbtk_set_text(rows[i], label);
		fbtk_set_mapping(rows[i], true);
	}
	/* the window clears what a button left behind */
	fbtk_request_redraw(menu);
}

static void show(enum view which)
{
	view = which;
	page = 0;
	selected = 0;
	update_labels();
}

/** Move the selection a button over, wrapping at the edges. */
static void move_selection(int dx, int dy)
{
	const struct slot *from = &slots[selected];
	int best = -1, best_score = 0, i;

	for (i = 0; i < nslots; i++) {
		int along = (slots[i].x - from->x) * dx +
			    (slots[i].y - from->y) * dy;
		int across = dx != 0 ? abs(slots[i].y - from->y) :
				       abs(slots[i].x - from->x);
		int score;

		if (i == selected || along == 0 ||
		    (dx != 0 && across != 0)) {
			continue;
		}
		/* the nearest ahead; with none ahead, the furthest back */
		score = (along > 0 ? along : 100000 + along) * 10 + across;
		if (best < 0 || score < best_score) {
			best = i;
			best_score = score;
		}
	}
	if (best >= 0) {
		selected = best;
		update_labels();
	}
}

static bool build(void)
{
	int rh = fbtk_get_height(fbtk);
	int height = MENU_HEADER + MENU_ROWS * MENU_PITCH;
	int x = (fbtk_get_width(fbtk) - MENU_WIDTH) / 2;
	int i;

	if (menu != NULL) {
		return true;
	}

	bool dark = nsoption_bool(prefer_dark_mode);
	colour bg = dark ? COLOUR_DARK_BG : COLOUR_BG;
	colour row = dark ? COLOUR_DARK_ROW : COLOUR_ROW;
	colour row_text = dark ? COLOUR_DARK_ROW_TEXT : COLOUR_ROW_TEXT;

	menu = fbtk_create_window(fbtk, x, (rh - height) / 2, MENU_WIDTH,
				  height, bg);
	if (menu == NULL) {
		return false;
	}

	heading = fbtk_create_text(menu, MENU_PAD, MENU_PAD,
				   MENU_WIDTH - 2 * MENU_PAD,
				   MENU_HEADER - 2 * MENU_PAD, bg,
				   COLOUR_HEAD_TEXT, false);

	for (i = 0; i < MENU_SLOTS; i++) {
		rows[i] = fbtk_create_text_button(menu, MENU_PAD, MENU_HEADER,
						  MENU_WIDTH - 2 * MENU_PAD,
						  MENU_PITCH - MENU_PAD,
						  row, row_text,
						  row_click, (void *)(intptr_t)i);
	}

	fbtk_set_zorder(menu, INT_MIN);
	fbtk_set_mapping(menu, false);
	return true;
}

/* ------------------------------------------------------------------------ */
/* Prompts: the long press's, and a check that is not passing               */

#define PROMPT_WIDTH   360
#define PROMPT_ROW     64

#define PROMPT_ROWS    4

/* what a prompt asks: a heading, or none, over its buttons */
struct prompt {
	const char *heading;
	const char *answers[PROMPT_ROWS];
	int n;
	fbtk_widget_t *window;
	fbtk_widget_t *text;		/* the heading's */
	fbtk_widget_t *rows[PROMPT_ROWS];
};

enum {
	PROMPT_IMAGE, PROMPT_LINK, PROMPT_LINK_IMAGE, PROMPT_TEXT, PROMPT_CHECK,
	PROMPT_LOGIN, PROMPT_FORGET,
	PROMPT_COUNT
};
static struct prompt prompts[PROMPT_COUNT] = {
	[PROMPT_IMAGE] = { .answers = { "Save image", "Cancel" }, .n = 2 },
	[PROMPT_LINK] = { .answers = { "Open in a new window", "Copy link",
				       "Cancel" }, .n = 3 },
	[PROMPT_LINK_IMAGE] = { .answers = { "Open in a new window",
					     "Copy link", "Save image",
					     "Cancel" }, .n = 4 },
	[PROMPT_TEXT] = { .answers = { "Copy", "Select all", "Cancel" },
			  .n = 3 },
	[PROMPT_CHECK] = { .heading = "Check not passing",
			   .answers = { "Retry", "Clear cookies, retry",
					"Go back" }, .n = 3 },
	[PROMPT_LOGIN] = { .heading = "Save this password?",
			   .answers = { "Save", "Not now",
					"Never for this site" }, .n = 3 },
	[PROMPT_FORGET] = { .heading = "Forget this login?",
			    .answers = { "Forget", "Forget them all",
					 "Cancel" }, .n = 3 },
};

static struct prompt *asking; /* the prompt on the screen, or NULL */
static int prompt_selected;

static void prompt_show(struct prompt *p);

/* row -1 is the prompt closed with no answer, as its Cancel */
static void prompt_answer(int row)
{
	int which = (int)(asking - prompts);

	vita_menu_close();
	switch (which) {
	case PROMPT_IMAGE:
		if (row == 0) {
			vita_input_save_image();
		}
		break;
	case PROMPT_LINK:
	case PROMPT_LINK_IMAGE:
		if (row == 0) {
			vita_input_open_link();
		} else if (row == 1) {
			vita_input_copy_link();
		} else if (row == 2 && which == PROMPT_LINK_IMAGE) {
			vita_input_save_image();
		}
		break;
	case PROMPT_TEXT:
		if (row == 0) {
			vita_input_copy_text();
		} else if (row == 1 && vita_input_select_all()) {
			prompt_show(&prompts[PROMPT_TEXT]);
		} else {
			vita_input_select_none();
		}
		break;
	case PROMPT_LOGIN:
		vita_autofill_answer(row >= 0 ? row : 1);
		break;
	case PROMPT_FORGET:
		if (row == 0) {
			vita_login_forget(forgetting);
		} else if (row == 1) {
			vita_logins_clear();
		}
		open_view(VIEW_LOGINS);
		break;
	case PROMPT_CHECK:
		/* a check failed once may be asked for on every visit the
		 * site's cookies are sent with: claude.ai gave one with
		 * them, and none in a private window a minute later */
		if (row == 1) {
			clear_site_cookies();
		}
		if (row >= 0 && !vita_input_check_answer(row != 2)) {
			go_home();
		}
		break;
	}
}

static int prompt_click(fbtk_widget_t *widget, fbtk_callback_info *cbi)
{
	(void)widget;
	if (cbi->event->type != NSFB_EVENT_KEY_UP) {
		return 0;
	}
	prompt_answer((int)(intptr_t)cbi->context);
	return 1;
}

static void prompt_labels(void)
{
	int i;

	for (i = 0; i < asking->n; i++) {
		mark(asking->rows[i], prompt_selected == i);
	}
}

static void prompt_show(struct prompt *p)
{
	bool dark = nsoption_bool(prefer_dark_mode);
	colour bg = dark ? COLOUR_DARK_BG : COLOUR_BG;
	int top = p->heading != NULL ? PROMPT_ROW : 0;
	int height = top + p->n * PROMPT_ROW + MENU_PAD;
	int i;

	if (vita_menu_is_open()) {
		return;
	}
	/* made once and kept, as the menu is */
	if (p->window == NULL) {
		p->window = fbtk_create_window(fbtk,
				(fbtk_get_width(fbtk) - PROMPT_WIDTH) / 2,
				(fbtk_get_height(fbtk) - height) / 2,
				PROMPT_WIDTH, height, bg);
		if (p->window == NULL) {
			return;
		}
		if (p->heading != NULL) {
			fbtk_widget_t *text = fbtk_create_text(p->window,
					MENU_PAD, MENU_PAD,
					PROMPT_WIDTH - 2 * MENU_PAD,
					PROMPT_ROW - MENU_PAD, bg,
					dark ? COLOUR_DARK_ROW_TEXT :
					COLOUR_ROW_TEXT, false);

			fbtk_set_text(text, p->heading);
			p->text = text;
		}
		for (i = 0; i < p->n; i++) {
			p->rows[i] = fbtk_create_text_button(p->window,
					MENU_PAD,
					top + MENU_PAD + i * PROMPT_ROW,
					PROMPT_WIDTH - 2 * MENU_PAD,
					PROMPT_ROW - MENU_PAD,
					dark ? COLOUR_DARK_ROW : COLOUR_ROW,
					dark ? COLOUR_DARK_ROW_TEXT :
					COLOUR_ROW_TEXT,
					prompt_click, (void *)(intptr_t)i);
			fbtk_set_text(p->rows[i], p->answers[i]);
		}
	}
	asking = p;
	prompt_selected = 0;
	prompt_labels();
	vita_surface_hold_progress(true);
	fbtk_set_zorder(p->window, INT_MIN);
	fbtk_set_mapping(p->window, true);
}

void vita_menu_hold_prompt(bool link, bool image)
{
	prompt_show(&prompts[!link ? PROMPT_IMAGE :
			image ? PROMPT_LINK_IMAGE : PROMPT_LINK]);
}

void vita_menu_login_prompt(const char *host)
{
	char heading[64];

	prompt_show(&prompts[PROMPT_LOGIN]);
	if (asking != &prompts[PROMPT_LOGIN]) {
		vita_autofill_answer(1);	/* it could not be shown */
		return;
	}
	snprintf(heading, sizeof(heading), "Save password? %.40s", host);
	fbtk_set_text(asking->text, heading);
}

static void forget_prompt(int i)
{
	vita_menu_close();
	forgetting = i;
	prompt_show(&prompts[PROMPT_FORGET]);
}

void vita_menu_text_prompt(void)
{
	prompt_show(&prompts[PROMPT_TEXT]);
}

void vita_menu_check_prompt(void)
{
	prompt_show(&prompts[PROMPT_CHECK]);
}

void vita_menu_check_dismiss(void)
{
	if (asking == &prompts[PROMPT_CHECK]) {
		vita_menu_close();
	}
}

/* ------------------------------------------------------------------------ */
/* The progress bar                                                         */

#define BAR_WIDTH   300
#define BAR_HEIGHT  44
#define BAR_TRACK   (BAR_WIDTH - 2 * MENU_PAD)

static fbtk_widget_t *bar, *bar_label, *bar_fill;

void vita_menu_progress(const char *label, int percent)
{
	bool dark = nsoption_bool(prefer_dark_mode);
	colour bg = dark ? COLOUR_DARK_BG : COLOUR_BG;
	int width;

	if (percent < 0) {
		if (bar != NULL) {
			fbtk_set_mapping(bar, false);
			fbtk_request_redraw(fbtk);
		}
		return;
	}
	if (bar == NULL) {
		if (fbtk == NULL) {
			return;
		}
		/* above the status line */
		bar = fbtk_create_window(fbtk, MENU_PAD,
				fbtk_get_height(fbtk) - BAR_HEIGHT - 32,
				BAR_WIDTH, BAR_HEIGHT, bg);
		if (bar == NULL) {
			return;
		}
		bar_label = fbtk_create_text(bar, MENU_PAD, 2, BAR_TRACK, 24,
				bg, dark ? COLOUR_DARK_ROW_TEXT :
				COLOUR_ROW_TEXT, false);
		fbtk_create_fill(bar, MENU_PAD, 30, BAR_TRACK, 8,
				dark ? COLOUR_DARK_ROW : COLOUR_ROW);
		bar_fill = fbtk_create_fill(bar, MENU_PAD, 30, 1, 8,
				0xFFE08030);
	}
	width = BAR_TRACK * percent / 100;
	fbtk_set_pos_and_size(bar_fill, MENU_PAD, 30, width > 0 ? width : 1, 8);
	fbtk_set_text(bar_label, label);
	fbtk_set_zorder(bar, INT_MIN);
	fbtk_set_mapping(bar, true);
	fbtk_request_redraw(bar);
}

/* ------------------------------------------------------------------------ */
/* Entry points                                                             */

bool vita_menu_is_open(void)
{
	/* the settings screen is the menu's too: it takes the buttons
	 * and holds the page still while it is up */
	return menu_open || asking != NULL || vita_settings_is_open();
}

void vita_menu_refresh(void)
{
	if (menu_open && menu != NULL) {
		fbtk_request_redraw(menu);
	}
	vita_settings_refresh();
}

/* The menu, the prompts and the progress bar are made again in the new
 * colours when they are next shown. */
void vita_menu_restyle(void)
{
	if (menu != NULL && !menu_open) {
		fbtk_destroy_widget(menu);
		menu = NULL;
	}
	if (asking == NULL) {
		int i;

		for (i = 0; i < PROMPT_COUNT; i++) {
			if (prompts[i].window != NULL) {
				fbtk_destroy_widget(prompts[i].window);
				prompts[i].window = NULL;
			}
		}
	}
	if (bar != NULL) {
		fbtk_destroy_widget(bar);
		bar = NULL;
	}
}

void vita_menu_open_at_settings(void)
{
	int i;

	vita_menu_toggle();
	for (i = 0; menu_open && i < nslots; i++) {
		if (slots[i].item == ITEM_SETTINGS) {
			selected = i;
			update_labels();
			break;
		}
	}
}

void vita_menu_close(void)
{
	vita_settings_close();
	if (asking != NULL) {
		vita_surface_hold_progress(false);
		fbtk_set_mapping(asking->window, false);
		asking = NULL;
		fbtk_request_redraw(fbtk);
	}
	if (menu_open) {
		if (view == VIEW_FILES) {
			files_done(false);	/* which comes back here */
			return;
		}
		history_free();
		menu_open = false;
		vita_surface_hold_progress(false);
		fbtk_set_mapping(menu, false);
		fbtk_request_redraw(fbtk);
	}
}

/** Open the menu at a list a page asked for. */
static bool open_view(enum view which)
{
	if (vita_menu_is_open() || !build()) {
		return false;
	}
	show(which);
	menu_open = true;
	vita_surface_hold_progress(true);
	fbtk_set_zorder(menu, INT_MIN);
	fbtk_set_mapping(menu, true);
	return true;
}

/* exported interface documented in vita_menu.h */
bool vita_menu_open_files(void)
{
	return open_view(VIEW_FILES);
}

void vita_menu_toggle(void)
{
	if (vita_settings_is_open()) {
		vita_settings_close();
		return;
	}
	if (asking != NULL) {
		prompt_answer(-1);
		return;
	}
	if (menu_open) {
		vita_menu_close();
		return;
	}
	if (!build()) {
		return;
	}
	show(VIEW_MAIN);
	menu_open = true;
	vita_surface_hold_progress(true);
	fbtk_set_zorder(menu, INT_MIN);
	fbtk_set_mapping(menu, true);
}

bool vita_menu_key(enum nsfb_key_code_e key, bool down)
{
	if (vita_settings_is_open()) {
		return vita_settings_key(key, down);
	}
	if (!menu_open && asking == NULL) {
		return false;
	}
	if (!down) {
		return true;
	}
	if (asking != NULL) {
		if (key == VITA_KEY_UP || key == VITA_KEY_DOWN) {
			prompt_selected = (prompt_selected + asking->n +
					(key == VITA_KEY_UP ? -1 : 1)) %
					asking->n;
			prompt_labels();
		} else if (key == VITA_KEY_CONFIRM) {
			prompt_answer(prompt_selected);
		} else if (key == VITA_KEY_CANCEL || key == VITA_KEY_START) {
			prompt_answer(-1);
		}
		return true;
	}
	switch (key) {
	case VITA_KEY_UP:
		move_selection(0, -1);
		return true;
	case VITA_KEY_DOWN:
		move_selection(0, 1);
		return true;
	case VITA_KEY_LEFT:
		move_selection(-1, 0);
		return true;
	case VITA_KEY_RIGHT:
		move_selection(1, 0);
		return true;
	case VITA_KEY_L:
		turn_page(-1);
		return true;
	case VITA_KEY_R:
		turn_page(1);
		return true;
	case VITA_KEY_CONFIRM:
		activate(slots[selected].item, slots[selected].entry);
		return true;
	case VITA_KEY_CANCEL:
		if (view == VIEW_FILES) {
			files_back();
		} else if (view != VIEW_MAIN && view != VIEW_SUGGEST) {
			show(VIEW_MAIN);
		} else {
			vita_menu_close();
		}
		return true;
	case VITA_KEY_START:
		vita_menu_close();
		return true;
	default:
		return true;
	}
}

void vita_menu_autosave(bool force)
{
	uint64_t now = sceKernelGetProcessTimeWide();

	if (!force && last_autosave_us != 0 &&
	    now - last_autosave_us < AUTOSAVE_INTERVAL_US) {
		return;
	}
	last_autosave_us = now;
	urldb_save_cookies(VITASURF_COOKIES_PATH);
	urldb_save(VITASURF_URLS_PATH);
}
