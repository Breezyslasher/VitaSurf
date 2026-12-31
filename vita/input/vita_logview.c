/*
 * The Log screen (VitaSurf): vita_logview.h.
 *
 * It had been a web page the browser wrote and opened, so looking at it was
 * a page load of its own, which took the place of the page and of the
 * figures it was to show.
 *
 * This file is part of VitaSurf, a PS Vita port of NetSurf.
 * Licensed under the GNU General Public License version 2.
 */

#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <libnsfb.h>
#include <libnsfb_event.h>

#include "utils/nsoption.h"
#include "utils/utils.h"
#include "netsurf/types.h"

#include "framebuffer/gui.h"
#include "framebuffer/fbtk.h"

#include "vita_platform.h"
#include "vita_logview.h"

/** How much of the log's end can be read here. */
#define LOG_TAIL_BYTES (64 * 1024)
/** The most rows its lines make: past it the oldest are left out. */
#define LOG_LINES_MAX 4000

#define TEXT_H		24
#define TEXT_ROWS	17
#define FETCH_H		34
#define FETCH_ROWS	12
#define NAME_W		430	/* of a request's address */
#define FIGURES_W	220	/* of what it came to */
#define BAR_H		14
#define PAD		8

/* 0xAABBGGRR, as NetSurf's */
#define COLOUR_BG	  0xFF303030
#define COLOUR_DARK_BG	  0xFF1B1B1B
#define COLOUR_TEXT	  0xFFF0F0F0
#define COLOUR_FAINT	  0xFFB8B8B8
#define COLOUR_TRACK	  0xFF4A4A4A
#define COLOUR_DARK_TRACK 0xFF333333

static fbtk_widget_t *lines[TEXT_ROWS];
static struct {
	fbtk_widget_t *name;
	fbtk_widget_t *track;
	fbtk_widget_t *wait;	/* until its first header */
	fbtk_widget_t *body;	/* and its data */
	fbtk_widget_t *figures;
} fetches[FETCH_ROWS];
static int left, top, track_x, track_w;

static enum vita_logview showing;

static char *text;
/* where each row of it starts, and how long it is */
static struct {
	uint32_t at;
	uint16_t len;
} *line;
static int n_lines;
static unsigned log_kb;

/* ------------------------------------------------------------------------ */
/* The log's text                                                           */

static void text_free(void)
{
	free(text);
	text = NULL;
	free(line);
	line = NULL;
	n_lines = 0;
}

/** How many of len bytes fit a row, not cutting a character. */
static size_t row_fits(const char *s, size_t len)
{
	size_t lo = 1, hi = len;
	int room;

	if (len > UINT16_MAX) {
		len = hi = UINT16_MAX;
	}
	if (fbtk_text_width(lines[0], s, len, &room) <= room) {
		return len;
	}
	/* the longest that does */
	while (hi - lo > 1) {
		size_t mid = lo + (hi - lo) / 2;

		if (fbtk_text_width(lines[0], s, mid, &room) <= room) {
			lo = mid;
		} else {
			hi = mid;
		}
	}
	while (lo > 1 && ((unsigned char) s[lo] & 0xC0) == 0x80) {
		lo--;
	}
	/* at a space, where there is one near the end */
	for (hi = lo; hi > lo - lo / 4 && hi > 1; hi--) {
		if (s[hi - 1] == ' ') {
			return hi;
		}
	}
	return lo;
}

static void row_add(uint32_t at, size_t len)
{
	if (n_lines == LOG_LINES_MAX) {
		memmove(line, line + LOG_LINES_MAX / 4,
			(LOG_LINES_MAX - LOG_LINES_MAX / 4) * sizeof(*line));
		n_lines -= LOG_LINES_MAX / 4;
	}
	line[n_lines].at = at;
	line[n_lines++].len = (uint16_t) len;
}

/** Read the end of the log and cut it into rows. */
static void text_load(void)
{
	FILE *in;
	long size, from;
	size_t got, at = 0;

	text_free();
	/* the last moment of it is not on the card yet */
	vita_log_flush();
	in = fopen(VITASURF_LOG_PATH, "rb");
	if (in == NULL) {
		return;
	}
	if (fseek(in, 0, SEEK_END) != 0 || (size = ftell(in)) < 0) {
		fclose(in);
		return;
	}
	log_kb = (unsigned) (size / 1024);
	from = size > LOG_TAIL_BYTES ? size - LOG_TAIL_BYTES : 0;
	text = malloc(LOG_TAIL_BYTES + 1);
	line = malloc(LOG_LINES_MAX * sizeof(*line));
	if (text == NULL || line == NULL || fseek(in, from, SEEK_SET) != 0) {
		fclose(in);
		text_free();
		return;
	}
	got = fread(text, 1, LOG_TAIL_BYTES, in);
	fclose(in);
	text[got] = '\0';
	/* from a whole line */
	if (from > 0) {
		const char *nl = memchr(text, '\n', got);

		at = nl != NULL ? (size_t) (nl - text) + 1 : 0;
	}
	while (at < got) {
		const char *nl = memchr(text + at, '\n', got - at);
		size_t end = nl != NULL ? (size_t) (nl - text) : got;

		if (end > at && text[end - 1] == '\r') {
			end--;
		}
		do {
			size_t n = end > at ? row_fits(text + at, end - at) : 0;

			row_add((uint32_t) at, n);
			at += n;
		} while (at < end);
		at = nl != NULL ? (size_t) (nl - text) + 1 : got;
	}
}

static void text_show(int page)
{
	/* whole pages from the end, so the last one is full */
	int pages = vita_logview_pages();
	int first = n_lines - (pages - page) * TEXT_ROWS, i;

	for (i = 0; i < TEXT_ROWS; i++) {
		char buf[1024];
		int at = first + i;
		size_t n;

		if (at < 0 || at >= n_lines) {
			fbtk_set_text(lines[i], n_lines == 0 && i == 0 ?
				      "The log could not be read." : "");
		} else {
			n = line[at].len;
			if (n > sizeof(buf) - 1) {
				n = sizeof(buf) - 1;
			}
			memcpy(buf, text + line[at].at, n);
			buf[n] = '\0';
			fbtk_set_text(lines[i], buf);
		}
		fbtk_set_mapping(lines[i], true);
	}
}

/* ------------------------------------------------------------------------ */
/* The last page load                                                       */

/** The colour of a bar, by what the request came to. */
static colour fetch_colour(const struct vitasurf_fetch *f, bool pale)
{
	if (f->state == VITASURF_FETCH_ERROR || (f->status >= 400 &&
			f->state == VITASURF_FETCH_DONE)) {
		return pale ? 0xFF7078B0 : 0xFF3C4CE0;
	}
	if (f->state == VITASURF_FETCH_ABORTED) {
		return pale ? 0xFF808080 : 0xFFA8A8A8;
	}
	if (f->state == VITASURF_FETCH_RUNNING) {
		return pale ? 0xFF4C86B0 : 0xFF20A0F0;
	}
	return pale ? 0xFFB08A60 : 0xFFF0A040;
}

/** A request's address, without what every one has. */
static void fetch_name(const struct vitasurf_fetch *f, char *buf, size_t len)
{
	const char *url = f->url;
	int room;
	size_t n;

	/* not all that is fetched is over the network */
	if (strncmp(url, "x-ns-css:", 9) == 0) {
		snprintf(buf, len, "a <style> of the page's");
	} else if (strncmp(url, "resource:", 9) == 0) {
		snprintf(buf, len, "VitaSurf's %s", url + 9);
	} else if (strncmp(url, "data:", 5) == 0) {
		snprintf(buf, len, "%.40s", url);
	} else {
		const char *host = strstr(url, "://");

		snprintf(buf, len, "%s", host != NULL ? host + 3 : url);
	}
	/* the ends say more than the middle does */
	n = strlen(buf);
	if (n > 8 && fbtk_text_width(fetches[0].name, buf, n, &room) > room) {
		size_t head = 26, tail = n - head;

		while (tail > 4) {
			char cut[160];

			snprintf(cut, sizeof(cut), "%.*s...%s", (int) head, buf,
				 buf + n - tail);
			if (fbtk_text_width(fetches[0].name, cut, strlen(cut),
					    &room) <= room) {
				snprintf(buf, len, "%s", cut);
				return;
			}
			tail -= tail > 12 ? 4 : 1;
		}
	}
}

static void bar_place(fbtk_widget_t *bar, int row, int from, int to,
		colour c)
{
	fbtk_set_mapping(bar, to > from);
	if (to <= from) {
		return;
	}
	fbtk_set_pos_and_size(bar, track_x + from, top + row * FETCH_H +
			      (FETCH_H - BAR_H) / 2, to - from, BAR_H);
	fbtk_set_colours(bar, c, c);
}

static void fetches_show(int page)
{
	unsigned count = vitasurf_timeline_count();
	unsigned span = vitasurf_timeline_span();
	int i;

	if (span == 0) {
		span = 1;
	}
	for (i = 0; i < FETCH_ROWS; i++) {
		unsigned at = (unsigned) (page * FETCH_ROWS + i);
		const struct vitasurf_fetch *f = at < count ?
				vitasurf_timeline_get(at) : NULL;
		char buf[160];
		unsigned end, head;
		int x0, x1, x2;
		size_t n;

		fbtk_set_mapping(fetches[i].name, f != NULL ||
				 (count == 0 && i == 0));
		fbtk_set_mapping(fetches[i].track, f != NULL);
		fbtk_set_mapping(fetches[i].figures, f != NULL);
		if (f == NULL) {
			fbtk_set_mapping(fetches[i].wait, false);
			fbtk_set_mapping(fetches[i].body, false);
			if (count == 0 && i == 0) {
				fbtk_set_text(fetches[i].name,
					      "No page has been loaded yet.");
			}
			continue;
		}
		fetch_name(f, buf, sizeof(buf));
		fbtk_set_text(fetches[i].name, buf);

		/* one still running is drawn as far as the load got */
		end = f->state != VITASURF_FETCH_RUNNING ? f->end_ms : span;
		if (end < f->start_ms) {
			end = f->start_ms;
		}
		head = f->had_header ? f->header_ms : end;
		if (head < f->start_ms || head > end) {
			head = end;
		}
		x0 = (int) ((uint64_t) f->start_ms * (unsigned) track_w / span);
		x1 = (int) ((uint64_t) head * (unsigned) track_w / span);
		x2 = (int) ((uint64_t) end * (unsigned) track_w / span);
		/* a short one still shows */
		if (x2 < x0 + 3) {
			x2 = x0 + 3;
		}
		if (x2 > track_w) {
			x2 = track_w;
			x0 = x0 > track_w - 3 ? track_w - 3 : x0;
		}
		if (x1 < x0) {
			x1 = x0;
		}
		bar_place(fetches[i].wait, i, x0, x1, fetch_colour(f, true));
		bar_place(fetches[i].body, i, x1, x2, fetch_colour(f, false));

		n = (size_t) snprintf(buf, sizeof(buf), "%u.%02u s",
				(end - f->start_ms) / 1000,
				(end - f->start_ms) % 1000 / 10);
		if (f->bytes > 0) {
			n += (size_t) snprintf(buf + n, sizeof(buf) - n,
					", %u KB", (f->bytes + 1023) / 1024);
		}
		snprintf(buf + n, sizeof(buf) - n, "%s",
			 f->state == VITASURF_FETCH_ERROR ? ", failed" :
			 f->state == VITASURF_FETCH_ABORTED ? ", let go" :
			 f->state == VITASURF_FETCH_RUNNING ? ", going" : "");
		if (f->state == VITASURF_FETCH_DONE && f->status >= 400) {
			snprintf(buf + n, sizeof(buf) - n, ", %d", f->status);
		}
		fbtk_set_text(fetches[i].figures, buf);
	}
}

/* ------------------------------------------------------------------------ */
/* vita_logview.h                                                           */

/* exported interface documented in vita_logview.h */
bool vita_logview_build(fbtk_widget_t *window, int x, int y, int w, int h)
{
	bool dark = nsoption_bool(prefer_dark_mode);
	colour bg = dark ? COLOUR_DARK_BG : COLOUR_BG;
	colour track = dark ? COLOUR_DARK_TRACK : COLOUR_TRACK;
	int i;

	(void) h;
	left = x;
	top = y;
	track_x = x + NAME_W + PAD;
	track_w = w - NAME_W - FIGURES_W - 2 * PAD;
	for (i = 0; i < TEXT_ROWS; i++) {
		lines[i] = fbtk_create_text(window, x, y + i * TEXT_H, w,
				TEXT_H, bg, COLOUR_TEXT, false);
		if (lines[i] == NULL) {
			return false;
		}
	}
	for (i = 0; i < FETCH_ROWS; i++) {
		int at = y + i * FETCH_H;

		fetches[i].name = fbtk_create_text(window, x, at + 4, NAME_W,
				FETCH_H - 8, bg, COLOUR_TEXT, false);
		fetches[i].track = fbtk_create_fill(window, track_x,
				at + (FETCH_H - BAR_H) / 2, track_w, BAR_H,
				track);
		fetches[i].wait = fbtk_create_fill(window, track_x, at, 1, BAR_H,
				track);
		fetches[i].body = fbtk_create_fill(window, track_x, at, 1, BAR_H,
				track);
		fetches[i].figures = fbtk_create_text(window,
				track_x + track_w + PAD, at + 4, FIGURES_W,
				FETCH_H - 8, bg, COLOUR_FAINT, false);
		if (fetches[i].name == NULL || fetches[i].track == NULL ||
				fetches[i].wait == NULL ||
				fetches[i].body == NULL ||
				fetches[i].figures == NULL) {
			return false;
		}
	}
	vita_logview_hide();
	return true;
}

/* exported interface documented in vita_logview.h */
void vita_logview_open(enum vita_logview which)
{
	vita_logview_hide();
	showing = which;
	if (which == VITA_LOGVIEW_TEXT) {
		text_load();
	}
}

/* exported interface documented in vita_logview.h */
enum vita_logview vita_logview_which(void)
{
	return showing;
}

/* exported interface documented in vita_logview.h */
int vita_logview_pages(void)
{
	int n = showing == VITA_LOGVIEW_TEXT ? n_lines :
			(int) vitasurf_timeline_count();
	int rows = showing == VITA_LOGVIEW_TEXT ? TEXT_ROWS : FETCH_ROWS;

	return n > 0 ? (n + rows - 1) / rows : 1;
}

/* exported interface documented in vita_logview.h */
void vita_logview_show(int page)
{
	if (showing == VITA_LOGVIEW_TEXT) {
		text_show(page);
	} else {
		fetches_show(page);
	}
}

/* exported interface documented in vita_logview.h */
void vita_logview_heading(int page, char *buf, size_t len)
{
	unsigned count = vitasurf_timeline_count(), bytes = 0, i;
	unsigned span = vitasurf_timeline_span();

	if (showing == VITA_LOGVIEW_TEXT) {
		snprintf(buf, len, "The end of ux0:data/VitaSurf/log.txt "
			 "(%u KB in all), page %d of %d", log_kb, page + 1,
			 vita_logview_pages());
		return;
	}
	for (i = 0; i < count; i++) {
		bytes += vitasurf_timeline_get(i)->bytes;
	}
	snprintf(buf, len, "Last page load: %u requests, %u KB, %u.%u s, "
		 "page %d of %d", vitasurf_timeline_seen(), bytes / 1024,
		 span / 1000, span % 1000 / 100, page + 1,
		 vita_logview_pages());
}

/* exported interface documented in vita_logview.h */
void vita_logview_hide(void)
{
	int i;

	for (i = 0; i < TEXT_ROWS; i++) {
		fbtk_set_mapping(lines[i], false);
	}
	for (i = 0; i < FETCH_ROWS; i++) {
		fbtk_set_mapping(fetches[i].name, false);
		fbtk_set_mapping(fetches[i].track, false);
		fbtk_set_mapping(fetches[i].wait, false);
		fbtk_set_mapping(fetches[i].body, false);
		fbtk_set_mapping(fetches[i].figures, false);
	}
	text_free();
}
