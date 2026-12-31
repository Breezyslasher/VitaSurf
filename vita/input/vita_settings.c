/*
 * Settings (VitaSurf): every switch the browser has, by category, on a
 * screen of its own opened from the Start menu.
 *
 * The page options (JavaScript, images, dark mode, phone layouts, mobile
 * sites) are NetSurf options saved in the user's Choices file, as the
 * menu's rows for them had been. The rest had been flag files that the
 * user made or deleted in ux0:data/VitaSurf from a PC; they are still
 * those files, so a file dropped there still counts, and the screen makes
 * and removes them (vita_flag_save). Each setting says when it takes
 * effect: now, on new pages or requests, or at the next start for the one
 * that runs as the browser starts, in memory set aside before the heap is
 * taken; a setting changed for the next start shows what this run uses.
 *
 * The screen is fbtk widgets like the menu's, made once and only mapped
 * and unmapped: no web page can reach it, as one could an about: page
 * whose address changed a setting.
 *
 * This file is part of VitaSurf, a PS Vita port of NetSurf.
 * Licensed under the GNU General Public License version 2.
 */

#include <limits.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include <libnsfb.h>
#include <libnsfb_event.h>

#include "utils/errors.h"
#include "utils/log.h"
#include "utils/nsoption.h"
#include "content/handlers/image/image_cache.h"
#include "netsurf/types.h"
#include "framebuffer/gui.h"
#include "framebuffer/fbtk.h"
#include "framebuffer/schedule.h"

#include "vita_platform.h"
#include "vita_surface.h"
#include "vita_menu.h"
#include "vita_settings.h"
#include "vita_cdm.h"
#include "cdm_fetch.h"

extern fbtk_widget_t *fbtk;

/* sized for a finger, as the menu's: a category longer than a page of rows
 * has its others on the next */
#define SET_WIDTH      920
#define SET_HEADER     56
#define SET_TAB_H      58
#define SET_ROW_H      64
#define SET_ROWS       4
#define SET_ABOUT_H    22
#define SET_ABOUT_ROWS 4
#define SET_PAD        8

#define COLOUR_BG        0xFF303030
#define COLOUR_ROW       0xFFF0F0F0
#define COLOUR_ROW_TEXT  0xFF202020
#define COLOUR_HEAD_TEXT 0xFFFFFFFF
#define COLOUR_TAB       0xFF505050
#define COLOUR_DARK_BG       0xFF1B1B1B
#define COLOUR_DARK_ROW      0xFF2C2C2C
#define COLOUR_DARK_ROW_TEXT 0xFFE8E8E8
#define COLOUR_DARK_TAB      0xFF3A3A3A
/* the selected row and the shown category, as the menu's own selection */
#define COLOUR_SELECTED      0xFFC86A2A
#define COLOUR_SELECTED_TEXT 0xFFFFFFFF

enum category {
	CAT_PAGES,
	CAT_NETWORK,
	CAT_MEDIA,
	CAT_LOG,
	CAT_COUNT
};

static const char *const category_names[CAT_COUNT] = {
	"Pages",
	"Network",
	"Images and video",
	"Log",
};

/* what a tab shows where its name does not fit */
static const char *const category_short[CAT_COUNT] = {
	"Pages",
	"Network",
	"Video",
	"Log",
};

enum when {
	WHEN_NOW,		/* at once */
	WHEN_NEW_PAGES,		/* pages opened from now on */
	WHEN_RELOAD,		/* requests from now on: reload to see it */
	WHEN_CONNECTIONS,	/* connections made from now on */
	WHEN_NET_IDLE,		/* the first request with none in progress */
	WHEN_NEXT_LOAD,		/* the next page that finishes loading */
	WHEN_RESTART,		/* the next time the browser starts */
};

static const char *const when_text[] = {
	"Takes effect at once.",
	"Takes effect on pages opened from now on.",
	"Takes effect on requests from now on; reload a page to see it.",
	"Takes effect on connections made from now on.",
	"Takes effect once nothing is being fetched.",
	"Takes effect on the next page that finishes loading.",
	"Takes effect the next time VitaSurf starts.",
};

enum setting {
	SET_JAVASCRIPT,
	SET_JIT,
	SET_IMAGES,
	SET_DARK_MODE,
	SET_ANIMATIONS,
	SET_PHONE_LAYOUT,
	SET_MOBILE_SITES,
	SET_LOGINS,
	SET_CACHE,
	SET_PUMP,
	SET_RCVBUF,
	SET_NET_THREAD,
	SET_GPU_VIDEO,
	SET_DECODE_THREAD,
	SET_CDM_TEST,
	SET_CDM_FETCH,
	SET_VERBOSE,
	SET_NETLOG,
	SET_DUMP_LAYOUT,
	SET_CDM_TRACE,
	SET_REMOTE,
	SET_ADBLOCK,
	SET_COUNT
};

struct setting_info {
	enum category category;
	const char *name;
	enum when when;
	/* a flag file that turns the setting off when it is there (true),
	 * or on (false); VITA_FLAG_COUNT for a NetSurf option */
	enum vita_flag flag;
	bool flag_means_off;
	const char *about;
};

static const struct setting_info settings[SET_COUNT] = {
	[SET_JAVASCRIPT] = { CAT_PAGES, "JavaScript", WHEN_NEW_PAGES,
		VITA_FLAG_COUNT, false,
		"Run the scripts pages carry. Most sites need them to work: "
		"menus, logins, video and every web app." },
	[SET_JIT] = { CAT_PAGES, "Machine code for scripts", WHEN_NEW_PAGES,
		VITA_FLAG_JIT, false,
		"An experiment: make a script's busiest loops ARM code. It "
		"helps scripts that work mostly on numbers and few others. "
		"Turn it off if a page goes wrong." },
	[SET_IMAGES] = { CAT_PAGES, "Images", WHEN_NEW_PAGES,
		VITA_FLAG_COUNT, false,
		"Fetch and show pictures and CSS background images. Off "
		"saves time and memory on pages full of them." },
	[SET_DARK_MODE] = { CAT_PAGES, "Dark mode", WHEN_NEW_PAGES,
		VITA_FLAG_COUNT, false,
		"Ask pages for their dark theme, where they have one "
		"(prefers-color-scheme), and draw the browser dark." },
	[SET_ANIMATIONS] = { CAT_PAGES, "Animations", WHEN_NEW_PAGES,
		VITA_FLAG_COUNT, false,
		"Draw the frames of a page's animations and transitions. Off "
		"shows each where it ends, and asks pages to move less "
		"(prefers-reduced-motion), which leaves more time for the "
		"rest." },
	[SET_PHONE_LAYOUT] = { CAT_PAGES, "Phone layouts", WHEN_NEW_PAGES,
		VITA_FLAG_COUNT, false,
		"Lay out a page that asks for the device's width as a phone "
		"does: 640 CSS pixels, each 1.5 screen pixels. Off lays every "
		"page out at the screen's 960 pixels, as a desktop browser." },
	[SET_MOBILE_SITES] = { CAT_PAGES, "Ask for mobile sites",
		WHEN_RELOAD, VITA_FLAG_COUNT, false,
		"Send Chrome for Android's user agent, so that sites which "
		"choose their mobile site from a list of phone browsers "
		"(YouTube, Wikipedia) send it. Sites take VitaSurf for "
		"Chrome while it is on." },
	[SET_LOGINS] = { CAT_PAGES, "Save passwords and entries", WHEN_NOW,
		VITA_FLAG_NO_LOGINS, true,
		"Offer to save the logins you use, and remember the names and "
		"addresses you type, for the next form. They are kept on the "
		"card, encrypted for this console. The Start menu's Tools has "
		"the list." },
	[SET_ADBLOCK] = { CAT_NETWORK, "Block ads and trackers", WHEN_RELOAD,
		VITA_FLAG_NO_ADBLOCK, false,
		"Refuse connections to known advertising, analytics and "
		"bot-detection hosts, whose heavy scripts hold the Vita's one "
		"core for a long time. On by default; off loads them." },
	[SET_CACHE] = { CAT_NETWORK, "Cache", WHEN_NOW,
		VITA_FLAG_NOCACHE, true,
		"Keep fetched pages, pictures and compiled scripts on the "
		"memory card for next time. Off fetches everything from the "
		"network, to time a page loading fresh." },
	[SET_PUMP] = { CAT_NETWORK, "Keep fetching while scripts run",
		WHEN_NOW, VITA_FLAG_NO_PUMP, true,
		"Let data keep arriving while a long script runs, handed to "
		"the page once it ends. Off leaves transfers waiting until "
		"the script is done." },
	[SET_RCVBUF] = { CAT_NETWORK, "Large receive buffers",
		WHEN_CONNECTIONS, VITA_FLAG_NO_RCVBUF, true,
		"Give each connection a 128 KB receive buffer, for faster "
		"downloads where the server is far away. Off leaves the "
		"system's own size." },
	[SET_NET_THREAD] = { CAT_NETWORK, "Network on its own thread",
		WHEN_NET_IDLE, VITA_FLAG_NO_NET_THREAD, true,
		"Run the network, TLS included, on the second and third "
		"cores beside the page. Off runs it on the page's thread." },
	[SET_GPU_VIDEO] = { CAT_MEDIA, "Draw video with the GPU",
		WHEN_NEW_PAGES, VITA_FLAG_NO_GPU_VIDEO, true,
		"Draw a playing video's pictures with the GPU over the page. "
		"Off copies each picture into the page, which costs the "
		"page's thread far more." },
	[SET_DECODE_THREAD] = { CAT_MEDIA, "Decode images on other cores",
		WHEN_NOW, VITA_FLAG_NO_DECODE_THREAD, true,
		"Decode large JPEG, PNG and WebP pictures on threads of their "
		"own. Off decodes them on the page's thread." },
	[SET_CDM_TEST] = { CAT_MEDIA, "Test a content decryption module",
		WHEN_RESTART, VITA_FLAG_CDM_TEST, false,
		"Load the module you put at ux0:data/VitaSurf/cdm/"
		"libwidevinecdm.so as VitaSurf starts, and write to the log "
		"what it needed and whether it answered. It runs once, then "
		"turns itself off. None comes with VitaSurf. Its use is "
		"yours." },
	/* an action, not a switch: vita_cdm_fetch_describe says the rest */
	[SET_CDM_FETCH] = { CAT_MEDIA, "Get the Widevine module", WHEN_NOW,
		VITA_FLAG_COUNT, false, "" },
	[SET_VERBOSE] = { CAT_LOG, "Detailed log", WHEN_NOW,
		VITA_FLAG_VERBOSE, false,
		"Write much more to ux0:data/VitaSurf/log.txt: every fetch, "
		"script and layout step. Slows the browser; for finding "
		"what went wrong." },
	[SET_NETLOG] = { CAT_LOG, "Log every request", WHEN_NOW,
		VITA_FLAG_NETLOG, false,
		"Write a line to the log for each request as it ends: its "
		"method, address without the query, status, bytes sent and "
		"received and time, as a browser's network panel lists them. "
		"No header values or bodies." },
	[SET_REMOTE] = { CAT_LOG, "Take commands from a file", WHEN_NOW,
		VITA_FLAG_REMOTE, false,
		"For testing from a PC: open an address, tap, or run the site "
		"test when ux0:data/VitaSurf/remote.cmd says to. Anything that "
		"can write that file can then drive the browser." },
	[SET_DUMP_LAYOUT] = { CAT_LOG, "Log each page's layout",
		WHEN_NEXT_LOAD, VITA_FLAG_DUMP_LAYOUT, false,
		"Write every page's boxes to the log once it has loaded, to "
		"see why a page comes out wrong. Long, and slow on large "
		"pages. The menu's row writes the page shown now." },
	[SET_CDM_TRACE] = { CAT_LOG, "Trace the module test's calls",
		WHEN_RESTART, VITA_FLAG_CDM_TRACE, false,
		"With the module test on, write every call the module makes "
		"into VitaSurf, and what each returned, to "
		"ux0:data/VitaSurf/cdm/trace.txt as it happens. Slows the "
		"test a great deal." },
};

/* the buttons under the settings */
enum nav {
	NAV_BACK,
	NAV_PREVIOUS,
	NAV_NEXT,
	NAV_COUNT
};

static fbtk_widget_t *window;
static fbtk_widget_t *heading;
static fbtk_widget_t *tabs[CAT_COUNT];
static fbtk_widget_t *rows[SET_ROWS];
static fbtk_widget_t *navs[NAV_COUNT];
static fbtk_widget_t *about[SET_ABOUT_ROWS];
static bool open_now;
static enum category category;
/* the settings of the category shown, in their order, and how many */
static enum setting shown[SET_COUNT];
static int nshown;
/* the page of them on the screen */
static int page;
/* which of them is chosen, or past them nshown and one of enum nav */
static int selected;
/* the first press of "Get the Widevine module" asks; the second starts */
static bool fetch_armed;

static void update(void);

/* ------------------------------------------------------------------------ */
/* Values                                                                   */

/** The value saved: what the setting will be from when it takes effect. */
static bool value_of(enum setting s)
{
	const struct setting_info *i = &settings[s];

	switch (s) {
	case SET_JAVASCRIPT:
		return nsoption_bool(enable_javascript);
	case SET_IMAGES:
		return nsoption_bool(foreground_images);
	case SET_DARK_MODE:
		return nsoption_bool(prefer_dark_mode);
	case SET_ANIMATIONS:
		return nsoption_bool(css_animations);
	case SET_PHONE_LAYOUT:
		return nsoption_int(device_scale) != 100;
	case SET_MOBILE_SITES:
		return nsoption_bool(request_mobile_sites);
	default:
		break;
	}
	if (i->flag >= VITA_FLAG_COUNT)
		return false;
	return vita_flag_saved(i->flag) != i->flag_means_off;
}

/** What this run still uses, for one that waits for a restart. */
static bool value_running(enum setting s)
{
	const struct setting_info *i = &settings[s];

	if (i->when != WHEN_RESTART || i->flag >= VITA_FLAG_COUNT)
		return value_of(s);
	return vita_flag_at_start(i->flag) != i->flag_means_off;
}

static void change(enum setting s)
{
	const struct setting_info *i = &settings[s];
	bool on = !value_of(s);

	switch (s) {
	case SET_JAVASCRIPT:
		nsoption_set_bool(enable_javascript, on);
		break;
	case SET_IMAGES:
		nsoption_set_bool(foreground_images, on);
		nsoption_set_bool(background_images, on);
		break;
	case SET_DARK_MODE:
		nsoption_set_bool(prefer_dark_mode, on);
		break;
	case SET_ANIMATIONS:
		nsoption_set_bool(css_animations, on);
		break;
	case SET_PHONE_LAYOUT:
		/* a page takes it as it is created (content_viewport_factor) */
		nsoption_set_int(device_scale, on ? 150 : 100);
		break;
	case SET_MOBILE_SITES:
		/* every fetch from now on carries it (useragent.c) */
		nsoption_set_bool(request_mobile_sites, on);
		break;
	case SET_CACHE:
		vitasurf_set_cache_disabled(!on);
		break;
	default:
		if (i->flag < VITA_FLAG_COUNT)
			vita_flag_save(i->flag, on != i->flag_means_off);
		break;
	}
	switch (s) {
	case SET_VERBOSE:
		verbose_log = on;
		nslog_set_filter_by_options();
		break;
	case SET_DECODE_THREAD:
		image_cache_use_decoder(on);
		if (on)
			image_cache_start_decoder(2,
						  vita_decode_thread_started);
		break;
	default:
		break;
	}
	if (i->flag >= VITA_FLAG_COUNT)
		vita_menu_save_choices();
	vita_log("settings: %s %s", i->name, on ? "on" : "off");
}

/* ------------------------------------------------------------------------ */
/* Widgets                                                                  */

static int page_count(void)
{
	return nshown > 0 ? (nshown + SET_ROWS - 1) / SET_ROWS : 1;
}

/** Choose one, with the page it is on. */
static void choose(int which)
{
	selected = which;
	if (which < nshown)
		page = which / SET_ROWS;
}

static void choose_category(enum category c)
{
	int s;

	category = c;
	nshown = 0;
	for (s = 0; s < SET_COUNT; s++) {
		if (settings[s].category == c)
			shown[nshown++] = (enum setting)s;
	}
	page = 0;
	selected = 0;
}

static void back_to_menu(void)
{
	vita_settings_close();
	vita_menu_open_at_settings();
}

static bool build(void);

/* This screen in the new colours, from the scheduler: the row tapped is a
 * widget of it, and its click is still being handled. */
static void make_again(void *unused)
{
	bool open = vita_settings_is_open();

	(void)unused;
	if (window != NULL) {
		fbtk_destroy_widget(window);
		window = NULL;
	}
	vita_menu_restyle();
	vitasurf_apply_theme();
	if (open && build()) {
		fbtk_set_zorder(window, INT_MIN);
		fbtk_set_mapping(window, true);
		fbtk_request_redraw(fbtk);
		update();
	}
}

static bool nav_shown(int nav)
{
	return nav == NAV_BACK || (nav == NAV_PREVIOUS && page > 0) ||
			(nav == NAV_NEXT && page + 1 < page_count());
}

static void nav_press(int nav)
{
	if (!nav_shown(nav))
		return;
	if (nav == NAV_BACK) {
		back_to_menu();
		return;
	}
	page += nav == NAV_NEXT ? 1 : -1;
	/* the button may be gone from the page come to */
	selected = nav_shown(nav) ? nshown + nav : page * SET_ROWS;
	update();
}

static void activate(int row)
{
	if (row >= nshown) {
		nav_press(row - nshown);
		return;
	}
	if (row < 0)
		return;
	choose(row);
	if (shown[row] == SET_CDM_FETCH) {
		if (cdm_fetch_running() || fetch_armed) {
			fetch_armed = false;
			vita_cdm_fetch_toggle();
		} else {
			fetch_armed = true;
		}
		update();
		return;
	}
	change(shown[row]);
	if (shown[row] == SET_DARK_MODE) {
		/* this screen and the menu follow the option: made again
		 * in the new colours, and shown again where they were */
		framebuffer_schedule(0, make_again, NULL);
	}
	update();
}

static int row_click(fbtk_widget_t *widget, fbtk_callback_info *cbi)
{
	(void)widget;
	if (cbi->event->type != NSFB_EVENT_KEY_UP)
		return 0;
	if (page * SET_ROWS + (int)(intptr_t)cbi->context < nshown)
		activate(page * SET_ROWS + (int)(intptr_t)cbi->context);
	return 1;
}

static int nav_click(fbtk_widget_t *widget, fbtk_callback_info *cbi)
{
	(void)widget;
	if (cbi->event->type != NSFB_EVENT_KEY_UP)
		return 0;
	nav_press((int)(intptr_t)cbi->context);
	return 1;
}

static int tab_click(fbtk_widget_t *widget, fbtk_callback_info *cbi)
{
	(void)widget;
	if (cbi->event->type != NSFB_EVENT_KEY_UP)
		return 0;
	choose_category((enum category)(intptr_t)cbi->context);
	update();
	return 1;
}

/** Whether text fits in a text widget as drawn there. */
static bool fits(fbtk_widget_t *w, const char *text, size_t len)
{
	int room;
	int width = fbtk_text_width(w, text, len, &room);

	return width <= room;
}

/**
 * Split text into the description's lines at spaces, each as long as the
 * widget shows it at its font: a guess of how many characters fit had
 * cut each line's end off on the Vita, whose font is wider than it took.
 */
static void set_about(const char *text)
{
	int line;
	size_t at = 0, len = strlen(text);

	for (line = 0; line < SET_ABOUT_ROWS; line++) {
		char buf[256];
		size_t n = 0, next;

		while (at < len && text[at] == ' ')
			at++;
		/* take words while the line still fits */
		for (;;) {
			next = n;
			while (at + next < len && text[at + next] == ' ')
				next++;
			while (at + next < len && text[at + next] != ' ')
				next++;
			if (next == n || next >= sizeof(buf) - 4)
				break;
			if (!fits(about[line], text + at, next))
				break;
			n = next;
		}
		if (n == 0 && at < len) {
			/* one word too long for the line: as much as fits */
			n = 1;
			while (at + n < len && n < sizeof(buf) - 4 &&
			       fits(about[line], text + at, n + 1))
				n++;
		}
		memcpy(buf, text + at, n);
		buf[n] = '\0';
		at += n;
		if (line == SET_ABOUT_ROWS - 1 && at < len) {
			/* more than the lines hold: end on an ellipsis */
			memcpy(buf + n, "...", 4);
			while (n > 0 && !fits(about[line], buf, n + 3)) {
				n--;
				memcpy(buf + n, "...", 4);
			}
		}
		fbtk_set_text(about[line], buf);
	}
}

/** A button in the colours of the chosen one, or of the rest. */
static void button_colours(fbtk_widget_t *button, bool chosen)
{
	bool dark = nsoption_bool(prefer_dark_mode);

	if (chosen)
		fbtk_set_colours(button, COLOUR_SELECTED, COLOUR_SELECTED_TEXT);
	else
		fbtk_set_colours(button, dark ? COLOUR_DARK_ROW : COLOUR_ROW,
				 dark ? COLOUR_DARK_ROW_TEXT : COLOUR_ROW_TEXT);
}

static void update(void)
{
	char text[128];
	char about_text[512];
	bool dark = nsoption_bool(prefer_dark_mode);
	int i;

	if (window == NULL)
		return;
	for (i = 0; i < CAT_COUNT; i++) {
		const char *name = category_names[i];

		if (!fits(tabs[i], name, strlen(name)))
			name = category_short[i];
		fbtk_set_text(tabs[i], name);
		fbtk_set_colours(tabs[i], i == (int)category ?
				 COLOUR_SELECTED :
				 dark ? COLOUR_DARK_TAB : COLOUR_TAB,
				 COLOUR_HEAD_TEXT);
	}
	if (page_count() > 1)
		snprintf(text, sizeof(text), "Settings: %s, page %d of %d",
			 category_names[category], page + 1, page_count());
	else
		snprintf(text, sizeof(text), "Settings: %s",
			 category_names[category]);
	fbtk_set_text(heading, text);
	if (selected >= nshown || shown[selected] != SET_CDM_FETCH)
		fetch_armed = false;
	for (i = 0; i < SET_ROWS; i++) {
		int at = page * SET_ROWS + i;

		/* a page with fewer settings shows no empty bars */
		fbtk_set_mapping(rows[i], at < nshown);
		if (at >= nshown)
			continue;
		button_colours(rows[i], at == selected);
		if (shown[at] == SET_CDM_FETCH) {
			char label[112], about_unused[8];

			if (fetch_armed)
				snprintf(label, sizeof(label), "Press %s again "
					 "to download 1.2 GB from Google",
					 VITA_CONFIRM_NAME);
			else
				vita_cdm_fetch_describe(label, sizeof(label),
							about_unused,
							sizeof(about_unused));
			snprintf(text, sizeof(text), "%s", label);
		} else {
			enum setting s = shown[at];
			bool v = value_of(s);

			if (v != value_running(s))
				snprintf(text, sizeof(text), "%s: %s at the "
					 "next start (%s now)",
					 settings[s].name, v ? "on" : "off",
					 v ? "off" : "on");
			else
				snprintf(text, sizeof(text), "%s: %s",
					 settings[s].name, v ? "on" : "off");
		}
		fbtk_set_text(rows[i], text);
	}
	for (i = 0; i < NAV_COUNT; i++) {
		button_colours(navs[i], selected == nshown + i);
		fbtk_set_mapping(navs[i], nav_shown(i));
	}
	if (selected < nshown && shown[selected] == SET_CDM_FETCH) {
		char label_unused[112];

		vita_cdm_fetch_describe(label_unused, sizeof(label_unused),
					about_text, sizeof(about_text));
	} else if (selected < nshown) {
		const struct setting_info *s = &settings[shown[selected]];

		snprintf(about_text, sizeof(about_text), "%s %s", s->about,
			 when_text[s->when]);
	} else {
		snprintf(about_text, sizeof(about_text), "Left and Right, or "
			 "L and R, change the category. %s changes a "
			 "setting, %s goes back to the menu and Start "
			 "closes it. Settings are kept in ux0:data/VitaSurf.",
			 VITA_CONFIRM_NAME, VITA_CANCEL_NAME);
	}
	set_about(about_text);
	/* what a button gone or a shorter one left behind is cleared */
	fbtk_request_redraw(window);
}

static bool build(void)
{
	int rw = fbtk_get_width(fbtk);
	int rh = fbtk_get_height(fbtk);
	int height = SET_HEADER + SET_TAB_H + SET_ROWS * SET_ROW_H +
		SET_ABOUT_ROWS * SET_ABOUT_H + SET_ROW_H + SET_PAD;
	int x = (rw - SET_WIDTH) / 2, y = (rh - height) / 2;
	int tab_w = (SET_WIDTH - SET_PAD) / CAT_COUNT;
	int nav_w = (SET_WIDTH - SET_PAD) / NAV_COUNT;
	int top;
	bool dark = nsoption_bool(prefer_dark_mode);
	colour bg = dark ? COLOUR_DARK_BG : COLOUR_BG;
	colour row = dark ? COLOUR_DARK_ROW : COLOUR_ROW;
	colour row_text = dark ? COLOUR_DARK_ROW_TEXT : COLOUR_ROW_TEXT;
	colour tab = dark ? COLOUR_DARK_TAB : COLOUR_TAB;
	static const char *const nav_names[NAV_COUNT] = {
		"Back", "Previous", "Next"
	};
	int i;

	if (window != NULL)
		return true;
	window = fbtk_create_window(fbtk, x, y > 0 ? y : 0, SET_WIDTH, height,
				    bg);
	if (window == NULL)
		return false;

	heading = fbtk_create_text(window, SET_PAD, SET_PAD,
				   SET_WIDTH - 2 * SET_PAD,
				   SET_HEADER - 2 * SET_PAD, bg,
				   COLOUR_HEAD_TEXT, false);
	top = SET_HEADER;
	for (i = 0; i < CAT_COUNT; i++) {
		tabs[i] = fbtk_create_text_button(window,
						  SET_PAD + i * tab_w, top,
						  tab_w - SET_PAD,
						  SET_TAB_H - SET_PAD,
						  tab, COLOUR_HEAD_TEXT,
						  tab_click,
						  (void *)(intptr_t)i);
	}
	top += SET_TAB_H;
	for (i = 0; i < SET_ROWS; i++) {
		rows[i] = fbtk_create_text_button(window, SET_PAD,
						  top + i * SET_ROW_H,
						  SET_WIDTH - 2 * SET_PAD,
						  SET_ROW_H - SET_PAD, row,
						  row_text, row_click,
						  (void *)(intptr_t)i);
	}
	top += SET_ROWS * SET_ROW_H;
	for (i = 0; i < SET_ABOUT_ROWS; i++) {
		about[i] = fbtk_create_text(window, SET_PAD,
					    top + i * SET_ABOUT_H,
					    SET_WIDTH - 2 * SET_PAD,
					    SET_ABOUT_H, bg, COLOUR_HEAD_TEXT,
					    false);
	}
	top += SET_ABOUT_ROWS * SET_ABOUT_H + SET_PAD;
	for (i = 0; i < NAV_COUNT; i++) {
		navs[i] = fbtk_create_text_button(window,
						  SET_PAD + i * nav_w, top,
						  nav_w - SET_PAD,
						  SET_ROW_H - SET_PAD, row,
						  row_text, nav_click,
						  (void *)(intptr_t)i);
		fbtk_set_text(navs[i], nav_names[i]);
	}
	fbtk_set_zorder(window, INT_MIN);
	fbtk_set_mapping(window, false);
	return true;
}

/* ------------------------------------------------------------------------ */
/* Entry points                                                             */

bool vita_settings_is_open(void)
{
	return open_now;
}

void vita_settings_open(void)
{
	if (open_now)
		return;
	if (!build())
		return;
	choose_category(category);
	update();
	open_now = true;
	vita_surface_hold_progress(true);
	fbtk_set_zorder(window, INT_MIN);
	fbtk_set_mapping(window, true);
	fbtk_request_redraw(fbtk);
}

void vita_settings_close(void)
{
	if (!open_now)
		return;
	open_now = false;
	vita_surface_hold_progress(false);
	fbtk_set_mapping(window, false);
	fbtk_request_redraw(fbtk);
}

void vita_settings_refresh(void)
{
	if (!open_now || window == NULL)
		return;
	/* the rows' text first: a redraw alone draws what they held, so a
	 * download's progress showed only once Settings was opened again */
	update();
	fbtk_request_redraw(window);
}

bool vita_settings_key(enum nsfb_key_code_e key, bool down)
{
	if (!open_now)
		return false;
	if (!down)
		return true;
	switch (key) {
	case VITA_KEY_UP:
		if (selected >= nshown) {
			/* up from the buttons to the last of the page */
			selected = (page + 1) * SET_ROWS;
			if (selected > nshown)
				selected = nshown;
			choose(selected - 1);
		} else if (selected > 0) {
			choose(selected - 1);
		} else {
			selected = nshown + NAV_BACK;
		}
		update();
		break;
	case VITA_KEY_DOWN:
		choose(selected >= nshown ? 0 : selected + 1);
		update();
		break;
	case VITA_KEY_LEFT:
	case VITA_KEY_RIGHT:
		if (selected >= nshown) {
			int by = key == VITA_KEY_RIGHT ? 1 : -1;
			int to = selected - nshown + by;

			while (to >= 0 && to < NAV_COUNT && !nav_shown(to))
				to += by;
			if (to >= 0 && to < NAV_COUNT)
				selected = nshown + to;
			update();
			break;
		}
		choose_category((enum category)((category + CAT_COUNT +
				(key == VITA_KEY_RIGHT ? 1 : -1)) % CAT_COUNT));
		update();
		break;
	case VITA_KEY_L:
		choose_category((enum category)((category + CAT_COUNT - 1) %
						CAT_COUNT));
		update();
		break;
	case VITA_KEY_R:
		choose_category((enum category)((category + 1) % CAT_COUNT));
		update();
		break;
	case VITA_KEY_CONFIRM:
		activate(selected);
		break;
	case VITA_KEY_CANCEL:
		back_to_menu();
		break;
	case VITA_KEY_START:
		vita_settings_close();
		break;
	default:
		break;
	}
	return true;
}
