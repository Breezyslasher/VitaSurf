/*
 * VitaSurf input layer.
 *
 * The libnsfb surface delivers buttons as key events and exposes the
 * sticks and touch drags as state. This file decides what they mean:
 *
 *   D-pad        move a focus rectangle between links and form fields,
 *                or nudge the pointer in pointer mode
 *   Cross        activate the focused element, or press at the pointer:
 *                held, the right stick drags what it pressed
 *   Circle       stop loading, drop focus, return input to the page
 *   L / R        history back / forward
 *   Triangle     enter a URL or search terms (system IME, or NetSurf's
 *                on-screen keyboard if the IME cannot start)
 *   text field   tapping or activating a form field opens the system
 *                keyboard for it and types the result into the field
 *   Square       reload
 *   Select       toggle pointer mode
 *   Start        menu: bookmarks, history, settings, quit (vita_menu.c)
 *   Left stick   scroll, speed follows deflection
 *   Right stick  move the pointer (handled in the surface)
 *   Touch        tap to click, drag to scroll (a box under the finger
 *                first) with a fling, or drag what the page lets a
 *                finger drag; hold for contextmenu; pinch to zoom
 *
 * Link focus walks the HTML box tree of the current page, so it needs
 * the html handler's headers; nothing here modifies the tree.
 *
 * This file is part of VitaSurf, a PS Vita port of NetSurf.
 * Licensed under the GNU General Public License version 2.
 */

#include <ctype.h>
#include <math.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <psp2/kernel/processmgr.h>

#include <libnsfb.h>
#include <libnsfb_event.h>
#include <libnsfb_plot.h>
#include <libnsfb_plot_util.h>
#include <libnsfb_cursor.h>

#include <dom/dom.h>

#include "utils/errors.h"
#include "utils/utils.h"
#include "content/hlcache.h"
#include "desktop/textarea.h"
#include "utils/nsurl.h"
#include "netsurf/types.h"
#include "netsurf/browser_window.h"
#include "netsurf/content.h"
#include "netsurf/content_type.h"
#include "netsurf/keypress.h"
#include "netsurf/mouse.h"
#include "netsurf/clipboard.h"
#include "netsurf/window.h"
#include "desktop/browser_history.h"
#include "framebuffer/gui.h"
#include "framebuffer/fbtk.h"
#include "framebuffer/local_history.h"
#include "content/urldb.h"
#include "desktop/browser_private.h"
#include "desktop/scrollbar.h"
#include "desktop/gui_internal.h"
#include "content/handlers/html/box.h"
#include "content/handlers/html/box_inspect.h"
#include "content/handlers/html/html_save.h"
#include "content/handlers/html/html.h"
#include "content/handlers/html/private.h"
#include "utils/corestrings.h"
#include "content/handlers/html/form_internal.h"
#include "framebuffer/gui.h"
#include "framebuffer/fbtk.h"
#include "framebuffer/schedule.h"

#include "vita_platform.h"
#include "vita_surface.h"
#include "content/handlers/javascript/js.h"
#include "vita_input.h"
#include "vita_autofill.h"
#include "vita_ime.h"
#include "vita_picture.h"
#include "vita_menu.h"
#include "vita_sitetest.h"

/* root toolkit widget, defined in the framebuffer frontend's gui.c */
extern fbtk_widget_t *fbtk;
/* on-screen keyboard, fbtk/osk.c (unmap_osk added by the input patch) */
void unmap_osk(void);

/* Scrolling timer period and the fastest stick scroll, pixels per tick. */
#define TICK_MS          16
#define SCROLL_MAX       18

/* How far D-pad presses nudge the pointer in pointer mode. */
#define POINTER_STEP     24

/* Keep this much space around a newly focused element when scrolling. */
#define REVEAL_MARGIN    40

/* Padding drawn around a focused element. */
#define FOCUS_PAD        2

/* Upper bound on focusable elements considered per page. */
#define MAX_TARGETS      4096

#define SEARCH_URL "https://lite.duckduckgo.com/lite/?q="

enum direction { DIR_UP, DIR_DOWN, DIR_LEFT, DIR_RIGHT };

/* A caret placed within this long after a tap or Cross opens the keyboard. */
#define ACTIVATION_WINDOW_US 500000

/** A focusable element: its bounds in content coordinates and identity. */
struct target {
	struct rect r;
	const void *key;   /**< href or gadget pointer; boxes of one link share it */
	struct form_control *gadget; /**< set for form controls */
	struct box *box;   /**< the box, valid until the boxes change */
};

/** What the open IME dialog is for. */
enum ime_target { IME_NONE, IME_URL, IME_FIELD, IME_GADGET, IME_EDIT, IME_FIND };

/* the control a dialog of ours gives a value to: a colour input */
static void *ime_gadget_node;

static struct gui_window *the_gw;
static bool pointer_mode;
static bool tick_running;

/* current focus, in content coordinates of focus_content */
static struct {
	bool valid;
	struct hlcache_handle *content;
	const void *key;
	struct rect r;
} focus;

/* what is currently drawn on the display */
static bool overlay_shown;
static nsfb_bbox_t overlay;

static struct target *targets;
static int ntargets;

static uint64_t load_started_us;   /**< when the current load began, 0 if idle */
/*
 * What the window showed when the load began, and the address it set out
 * for: a load stopped before its page was shown leaves the window on the
 * page before, whose address the report had given to the figures of the
 * one that never showed (ESPN's, under weather.gov's name).
 */
static struct hlcache_handle *load_from_content;
static nsurl *load_url;

static enum ime_target ime_for = IME_NONE;
static bool ime_field_multiline;
/* its address says that the keyboard was asked for over a field's list */
static int chose_keyboard;
/* the field's keyboard ends with Enter sent to the page */
static bool ime_field_submits;
static bool caret_active;          /**< a page text field has the caret */
static uint64_t last_activation_us; /**< last Cross click or pointer click */

/* ------------------------------------------------------------------------ */
/* Box tree walk                                                            */

/** The computed style that applies to a box, looking up for text boxes. */
static const css_computed_style *box_style(struct box *b)
{
	while (b != NULL && b->style == NULL) {
		b = b->parent;
	}
	return b != NULL ? b->style : NULL;
}

/**
 * Whether an element can actually be seen: not visibility:hidden, not
 * positioned off the page, and not clipped away by an overflow:hidden
 * ancestor (collapsed navigation menus are the usual case). Focusing an
 * invisible link looks like the focus vanished.
 */
static bool target_visible(struct box *b, int x, int y, int w, int h)
{
	const css_computed_style *style = box_style(b);
	struct box *a;

	if (x + w <= 0 || y + h <= 0) {
		return false;
	}
	if (style != NULL &&
	    css_computed_visibility(style) == CSS_VISIBILITY_HIDDEN) {
		return false;
	}
	for (a = b->parent; a != NULL; a = a->parent) {
		int ax, ay, aw, ah;
		uint8_t ox, oy;
		bool cx, cy;

		if (a->style == NULL) {
			continue;
		}
		/* clip cuts the content off as hidden does */
		ox = css_computed_overflow_x(a->style);
		oy = css_computed_overflow_y(a->style);
		cx = ox == CSS_OVERFLOW_HIDDEN || ox == CSS_OVERFLOW_CLIP;
		cy = oy == CSS_OVERFLOW_HIDDEN || oy == CSS_OVERFLOW_CLIP;
		if (!cx && !cy) {
			continue;
		}
		box_coords(a, &ax, &ay);
		aw = a->padding[LEFT] + a->width + a->padding[RIGHT];
		ah = a->padding[TOP] + a->height + a->padding[BOTTOM];
		if (cx && (x >= ax + aw || x + w <= ax)) {
			return false;
		}
		if (cy && (y >= ay + ah || y + h <= ay)) {
			return false;
		}
	}
	return true;
}

static void add_target(struct box *b, const void *key, struct form_control *gadget)
{
	struct target *t;
	int x, y, w, h;

	if (ntargets >= MAX_TARGETS) {
		return;
	}
	box_coords(b, &x, &y);
	w = b->padding[LEFT] + b->width + b->padding[RIGHT];
	h = b->padding[TOP] + b->height + b->padding[BOTTOM];
	if (w <= 0 || h <= 0 || !target_visible(b, x, y, w, h)) {
		return;
	}
	t = &targets[ntargets++];
	t->r.x0 = x;
	t->r.y0 = y;
	t->r.x1 = x + w;
	t->r.y1 = y + h;
	t->key = key;
	t->gadget = gadget;
	t->box = b;
}

/**
 * Collect links and form controls. NetSurf builds inline elements as
 * siblings in an inline container, so the text of a link is a run of
 * leaf boxes that each carry the link's href; images inside links are
 * inline boxes with an object. Block-level links are found through their
 * descendants the same way.
 */
static void collect_targets(struct box *b)
{
	for (; b != NULL; b = b->next) {
		if (b->type == BOX_INLINE_END) {
			continue;
		}
		if (b->gadget != NULL && b->gadget->type != GADGET_HIDDEN) {
			add_target(b, b->gadget, b->gadget);
		} else if (b->href != NULL &&
			   (b->children == NULL || b->object != NULL)) {
			add_target(b, b->href, NULL);
		}
		if (b->children != NULL) {
			collect_targets(b->children);
		}
		if (b->float_children != NULL) {
			collect_targets(b->float_children);
		}
	}
}

/** Rebuild the target list for the current page. Returns false if none. */
static bool gather_targets(struct hlcache_handle **content_out)
{
	struct hlcache_handle *h;
	struct box *root;

	ntargets = 0;
	if (the_gw == NULL || the_gw->bw == NULL) {
		return false;
	}
	h = browser_window_get_content(the_gw->bw);
	if (h == NULL || content_get_type(h) != CONTENT_HTML) {
		return false;
	}
	root = html_get_box_tree(h);
	if (root == NULL) {
		return false;
	}
	if (targets == NULL) {
		targets = malloc(sizeof(*targets) * MAX_TARGETS);
		if (targets == NULL) {
			return false;
		}
	}
	collect_targets(root);
	*content_out = h;
	return ntargets > 0;
}

/* ------------------------------------------------------------------------ */
/* Geometry helpers                                                         */

static void viewport(int *sx, int *sy, int *vw, int *vh)
{
	*sx = *sy = 0;
	*vw = *vh = 0;
	guit->window->get_scroll(the_gw, sx, sy);
	guit->window->get_dimensions(the_gw, vw, vh);
}

static float page_scale(void)
{
	float s = browser_window_get_scale(the_gw->bw);

	return (s > 0.0f) ? s : 1.0f;
}

/** Gap between two intervals, 0 if they overlap. */
static int gap(int a0, int a1, int b0, int b1)
{
	if (b1 <= a0) return a0 - b1;
	if (b0 >= a1) return b0 - a1;
	return 0;
}

/**
 * Score a candidate for movement in a direction from a rectangle. Lower is
 * better; -1 means the candidate is not in that direction.
 */
static int score(enum direction dir, const struct rect *from, const struct rect *c)
{
	int primary, secondary;

	switch (dir) {
	case DIR_DOWN:
		if (c->y0 < from->y1 - 2) return -1;
		primary = c->y0 - from->y1;
		secondary = gap(from->x0, from->x1, c->x0, c->x1);
		break;
	case DIR_UP:
		if (c->y1 > from->y0 + 2) return -1;
		primary = from->y0 - c->y1;
		secondary = gap(from->x0, from->x1, c->x0, c->x1);
		break;
	case DIR_RIGHT:
		if (c->x0 < from->x1 - 2) return -1;
		primary = c->x0 - from->x1;
		secondary = gap(from->y0, from->y1, c->y0, c->y1);
		break;
	case DIR_LEFT:
	default:
		if (c->x1 > from->x0 + 2) return -1;
		primary = from->x0 - c->x1;
		secondary = gap(from->y0, from->y1, c->y0, c->y1);
		break;
	}
	if (primary < 0) primary = 0;
	return primary + 2 * secondary;
}

/* ------------------------------------------------------------------------ */
/* Focus                                                                    */

static void clear_overlay(void)
{
	if (overlay_shown) {
		vita_surface_set_focus_rect(NULL);
		overlay_shown = false;
	}
}

/** Recompute where the focus rectangle sits on screen and redraw it. */
/* Find in page (VitaSurf): what was looked for, and where the match shown is
 * on the page, for as long as L and R go through them. */
static struct {
	bool on;
	char text[256];
	struct rect r;
	struct hlcache_handle *content;
} find;

static void refresh_overlay(void)
{
	int sx, sy, vw, vh;
	int bx, by;
	float scale;
	nsfb_bbox_t o, clip;
	struct rect at;

	if ((!focus.valid && !find.on) || the_gw == NULL) {
		clear_overlay();
		return;
	}
	at = focus.valid ? focus.r : find.r;

	viewport(&sx, &sy, &vw, &vh);
	scale = page_scale();
	bx = fbtk_get_absx(the_gw->browser);
	by = fbtk_get_absy(the_gw->browser);

	o.x0 = bx + (int)(at.x0 * scale) - sx - FOCUS_PAD;
	o.y0 = by + (int)(at.y0 * scale) - sy - FOCUS_PAD;
	o.x1 = bx + (int)(at.x1 * scale) - sx + FOCUS_PAD;
	o.y1 = by + (int)(at.y1 * scale) - sy + FOCUS_PAD;

	clip.x0 = bx;
	clip.y0 = by;
	clip.x1 = bx + vw;
	clip.y1 = by + vh;
	if (!nsfb_plot_clip(&clip, &o)) {
		clear_overlay();
		return;
	}

	if (!overlay_shown || memcmp(&o, &overlay, sizeof(o)) != 0) {
		overlay = o;
		overlay_shown = true;
		vita_surface_set_focus_rect(&o);
	}
}

static void set_focus_to(int index, struct hlcache_handle *content);

/** The index of the focused element's first box in a target list
 * gathered now, or -1 when it has gone. */
static int focus_index(void)
{
	struct hlcache_handle *h;
	int i;

	if (!focus.valid || !gather_targets(&h) || h != focus.content) {
		return -1;
	}
	for (i = 0; i < ntargets; i++) {
		if (targets[i].key == focus.key) {
			return i;
		}
	}
	return -1;
}

/**
 * Scroll the boxes around a focused element so that it shows in each,
 * innermost first, as Chrome scrolls a focused element into view
 * (VitaSurf): the D-pad moved focus to links scrolled out of a box,
 * such as the lower items of Audiobookshelf's side rail, and only the
 * page was scrolled to show them, which could not.
 */
static bool reveal_in_boxes(struct box *b)
{
	struct box *a;
	bool moved = false;
	int ew = b->padding[LEFT] + b->width + b->padding[RIGHT];
	int eh = b->padding[TOP] + b->height + b->padding[BOTTOM];

	for (a = b->parent; a != NULL; a = a->parent) {
		int ex, ey, ax, ay, aw, ah, d;

		if (a->scroll_x == NULL && a->scroll_y == NULL) {
			continue;
		}
		box_coords(b, &ex, &ey);
		box_coords(a, &ax, &ay);
		aw = a->padding[LEFT] + a->width + a->padding[RIGHT];
		ah = a->padding[TOP] + a->height + a->padding[BOTTOM];
		if (a->scroll_y != NULL) {
			int m = eh + 2 * REVEAL_MARGIN <= ah ? REVEAL_MARGIN : 0;

			d = 0;
			if (ey < ay + m || eh > ah) {
				d = ey - ay - m;
			} else if (ey + eh > ay + ah - m) {
				d = ey + eh - (ay + ah) + m;
			}
			if (d != 0 && scrollbar_scroll(a->scroll_y, d)) {
				moved = true;
			}
		}
		if (a->scroll_x != NULL) {
			int m = ew + 2 * REVEAL_MARGIN <= aw ? REVEAL_MARGIN : 0;

			d = 0;
			if (ex < ax + m || ew > aw) {
				d = ex - ax - m;
			} else if (ex + ew > ax + aw - m) {
				d = ex + ew - (ax + aw) + m;
			}
			if (d != 0 && scrollbar_scroll(a->scroll_x, d)) {
				moved = true;
			}
		}
	}
	return moved;
}

/**
 * The stick scrolls the box around the focused element first, the
 * innermost that can move that way, as arrow keys scroll the focused
 * element's box in Chrome (VitaSurf): it scrolled only the box under
 * the screen's middle, and Audiobookshelf's side rail could be scrolled
 * by a finger alone.
 */
static bool scroll_focus_boxes(int dx, int dy)
{
	struct box *a;
	bool moved = false;
	int i = focus_index();

	if (i < 0) {
		return false;
	}
	for (a = targets[i].box->parent; a != NULL && (dx != 0 || dy != 0);
	     a = a->parent) {
		if (dy != 0 && a->scroll_y != NULL &&
		    scrollbar_scroll(a->scroll_y, dy)) {
			dy = 0;
			moved = true;
		}
		if (dx != 0 && a->scroll_x != NULL &&
		    scrollbar_scroll(a->scroll_x, dx)) {
			dx = 0;
			moved = true;
		}
	}
	if (moved && (i = focus_index()) >= 0) {
		set_focus_to(i, focus.content);
	}
	return moved;
}

/** Scroll so the focused element is on screen with a margin. */
static void reveal_focus(void)
{
	int sx, sy, vw, vh;
	int nsx, nsy;
	float scale;
	struct rect r;
	int i = focus_index();

	if (i >= 0 && reveal_in_boxes(targets[i].box) &&
	    (i = focus_index()) >= 0) {
		set_focus_to(i, focus.content);
	}

	viewport(&sx, &sy, &vw, &vh);
	scale = page_scale();
	r.x0 = (int)(focus.r.x0 * scale);
	r.y0 = (int)(focus.r.y0 * scale);
	r.x1 = (int)(focus.r.x1 * scale);
	r.y1 = (int)(focus.r.y1 * scale);

	nsx = sx;
	nsy = sy;
	if (r.y0 < sy + REVEAL_MARGIN) {
		nsy = r.y0 - REVEAL_MARGIN;
	} else if (r.y1 > sy + vh - REVEAL_MARGIN) {
		nsy = r.y1 - vh + REVEAL_MARGIN;
	}
	if (r.x0 < sx + REVEAL_MARGIN) {
		nsx = r.x0 - REVEAL_MARGIN;
	} else if (r.x1 > sx + vw - REVEAL_MARGIN) {
		nsx = r.x1 - vw + REVEAL_MARGIN;
	}
	if (nsx < 0) nsx = 0;
	if (nsy < 0) nsy = 0;

	if (nsx != sx || nsy != sy) {
		struct rect want;

		want.x0 = nsx;
		want.y0 = nsy;
		want.x1 = nsx;
		want.y1 = nsy;
		guit->window->set_scroll(the_gw, &want);
	}
}

/** Union every box of the chosen element into the focus rectangle. */
static void set_focus_to(int index, struct hlcache_handle *content)
{
	int i;

	focus.valid = true;
	focus.content = content;
	focus.key = targets[index].key;
	focus.r = targets[index].r;
	for (i = 0; i < ntargets; i++) {
		if (targets[i].key != focus.key) {
			continue;
		}
		if (targets[i].r.x0 < focus.r.x0) focus.r.x0 = targets[i].r.x0;
		if (targets[i].r.y0 < focus.r.y0) focus.r.y0 = targets[i].r.y0;
		if (targets[i].r.x1 > focus.r.x1) focus.r.x1 = targets[i].r.x1;
		if (targets[i].r.y1 > focus.r.y1) focus.r.y1 = targets[i].r.y1;
	}
}

static void drop_focus(void)
{
	focus.valid = false;
	focus.key = NULL;
	clear_overlay();
}

/** Move the focus in a direction; picks a first element if none. */
static void move_focus(enum direction dir)
{
	struct hlcache_handle *content = NULL;
	struct rect from;
	const void *from_key = NULL;
	int sx, sy, vw, vh;
	float scale;
	int best = -1;
	int best_score = 0;
	int best_visible = -1;
	int best_visible_score = 0;
	int i;

	if (!gather_targets(&content)) {
		drop_focus();
		return;
	}

	viewport(&sx, &sy, &vw, &vh);
	scale = page_scale();

	if (focus.valid && focus.content == content) {
		from = focus.r;
		from_key = focus.key;
	} else {
		/* start from the edge of the viewport opposite the direction */
		int vx0 = (int)(sx / scale), vy0 = (int)(sy / scale);
		int vx1 = (int)((sx + vw) / scale), vy1 = (int)((sy + vh) / scale);

		switch (dir) {
		case DIR_DOWN:  from.x0 = vx0; from.x1 = vx1; from.y0 = from.y1 = vy0; break;
		case DIR_UP:    from.x0 = vx0; from.x1 = vx1; from.y0 = from.y1 = vy1; break;
		case DIR_RIGHT: from.y0 = vy0; from.y1 = vy1; from.x0 = from.x1 = vx0; break;
		case DIR_LEFT:
		default:        from.y0 = vy0; from.y1 = vy1; from.x0 = from.x1 = vx1; break;
		}
	}

	for (i = 0; i < ntargets; i++) {
		int s;
		bool visible;

		if (targets[i].key == from_key) {
			continue;
		}
		s = score(dir, &from, &targets[i].r);
		if (s < 0) {
			continue;
		}
		visible = (int)(targets[i].r.y1 * scale) > sy &&
			  (int)(targets[i].r.y0 * scale) < sy + vh;
		if (visible && (best_visible < 0 || s < best_visible_score)) {
			best_visible = i;
			best_visible_score = s;
		}
		if (best < 0 || s < best_score) {
			best = i;
			best_score = s;
		}
	}

	/* prefer something already on screen unless the best is much nearer */
	if (best_visible >= 0 && (best < 0 || best_visible_score <= best_score * 2)) {
		best = best_visible;
	}
	if (best < 0) {
		/* nothing further that way: scroll a little instead */
		struct rect want;

		want.x0 = sx;
		want.y0 = sy;
		if (dir == DIR_DOWN) want.y0 = sy + vh / 2;
		if (dir == DIR_UP) want.y0 = sy - vh / 2;
		if (dir == DIR_RIGHT) want.x0 = sx + vw / 2;
		if (dir == DIR_LEFT) want.x0 = sx - vw / 2;
		if (want.x0 < 0) want.x0 = 0;
		if (want.y0 < 0) want.y0 = 0;
		want.x1 = want.x0;
		want.y1 = want.y0;
		guit->window->set_scroll(the_gw, &want);
		return;
	}

	set_focus_to(best, content);
	reveal_focus();
	/* the page's own focus styles follow the D-pad (VitaSurf), at
	 * where the element is once a box around it has scrolled */
	html_focus_at_point(hlcache_handle_get_content(content),
			    (focus.r.x0 + focus.r.x1) / 2,
			    (focus.r.y0 + focus.r.y1) / 2);
	refresh_overlay();
}

/** The form control that has the focus, or NULL (VitaSurf). */
static struct form_control *focused_gadget(void)
{
	struct hlcache_handle *h = NULL;
	int i;

	if (!focus.valid || !gather_targets(&h) || h != focus.content) {
		return NULL;
	}
	for (i = 0; i < ntargets; i++) {
		if (targets[i].key == focus.key && targets[i].gadget != NULL) {
			return targets[i].gadget;
		}
	}
	return NULL;
}

/** Click the focused element: hover the pointer over it, then click. */
static void activate_focus(void)
{
	int sx, sy, vw, vh;
	int cx, cy;
	float scale;
	struct form_control *g;

	if (!focus.valid) {
		return;
	}
	/* a slider is moved by left and right, and a click in its middle
	 * would only put it there */
	g = focused_gadget();
	if (g != NULL && g->type == GADGET_RANGE) {
		return;
	}
	viewport(&sx, &sy, &vw, &vh);
	scale = page_scale();
	cx = (int)((focus.r.x0 + focus.r.x1) / 2 * scale);
	cy = (int)((focus.r.y0 + focus.r.y1) / 2 * scale);

	fbtk_warp_pointer(the_gw->browser,
			  fbtk_get_absx(the_gw->browser) + cx - sx,
			  fbtk_get_absy(the_gw->browser) + cy - sy, false);
	last_activation_us = sceKernelGetProcessTimeWide();
	browser_window_mouse_click(the_gw->bw, BROWSER_MOUSE_PRESS_1, cx, cy);
	browser_window_mouse_click(the_gw->bw, BROWSER_MOUSE_CLICK_1, cx, cy);
}

/** Click whatever is under the pointer, toolbar included. */
static void click_at_pointer(void)
{
	nsfb_event_t ev;

	memset(&ev, 0, sizeof(ev));
	ev.value.keycode = NSFB_KEY_MOUSE_1;
	ev.type = NSFB_EVENT_KEY_DOWN;
	last_activation_us = sceKernelGetProcessTimeWide();
	fbtk_click(fbtk, &ev);
	ev.type = NSFB_EVENT_KEY_UP;
	fbtk_click(fbtk, &ev);
}

/* ------------------------------------------------------------------------ */
/* URL entry                                                                */

static void url_encode(const char *in, char *out, size_t outlen)
{
	static const char hex[] = "0123456789ABCDEF";
	size_t o = 0;

	for (; *in != '\0' && o + 4 < outlen; in++) {
		unsigned char c = (unsigned char)*in;

		if (isalnum(c) || c == '-' || c == '_' || c == '.' || c == '~') {
			out[o++] = (char)c;
		} else if (c == ' ') {
			out[o++] = '+';
		} else {
			out[o++] = '%';
			out[o++] = hex[c >> 4];
			out[o++] = hex[c & 15];
		}
	}
	out[o] = '\0';
}

/*
 * Whether a typed host is somewhere on this network rather than out on
 * the internet (VitaSurf).
 *
 * It decides the scheme a bare host gets. Typing 198.18.2.1 for a box
 * on the LAN used to become https://198.18.2.1, and a server that only
 * listens on port 80 refuses that in twenty milliseconds: cURL code 7,
 * an error page, and nothing to say the address was fine and the
 * scheme was not. A private address is by definition not reachable
 * from the internet, so there is nothing for a downgrade to attack,
 * and http is what those servers almost always speak.
 *
 * The ranges are the private ones, loopback, link-local, the carrier
 * range Tailscale hands out, and the benchmarking range a VPN's fake
 * addresses come from. A name with no dot in it is a LAN name too, and
 * so are the usual local suffixes.
 */
static bool host_is_local(const char *host, size_t len)
{
	static const char *suffix[] = {
		".local", ".lan", ".home", ".internal", ".localdomain"
	};
	unsigned a, b, c, d;
	char name[256];
	size_t i;

	if (len == 0 || len >= sizeof(name)) {
		return false;
	}
	memcpy(name, host, len);
	name[len] = '\0';

	if (sscanf(name, "%u.%u.%u.%u", &a, &b, &c, &d) == 4 &&
			a < 256 && b < 256 && c < 256 && d < 256) {
		if (a == 10 || a == 127) {
			return true;
		}
		if (a == 172 && b >= 16 && b <= 31) {
			return true;
		}
		if (a == 192 && b == 168) {
			return true;
		}
		if (a == 169 && b == 254) {
			return true;
		}
		if (a == 100 && b >= 64 && b <= 127) {
			return true;
		}
		if (a == 198 && (b == 18 || b == 19)) {
			return true;
		}
		return false;
	}

	if (strcasecmp(name, "localhost") == 0) {
		return true;
	}
	if (strchr(name, '.') == NULL) {
		return true;	/* a single-label name is a LAN name */
	}
	for (i = 0; i < sizeof(suffix) / sizeof(suffix[0]); i++) {
		size_t sl = strlen(suffix[i]);

		if (len > sl && strcasecmp(name + len - sl, suffix[i]) == 0) {
			return true;
		}
	}

	return false;
}

/** The host part of what was typed: up to the first /, : or ? */
static size_t host_length(const char *p)
{
	size_t n = 0;

	while (p[n] != '\0' && p[n] != '/' && p[n] != ':' && p[n] != '?' &&
			p[n] != '#') {
		n++;
	}

	return n;
}

/** What the user last asked for, so an error page does not become the
 * starting point for the next thing they type (VitaSurf). */
static char last_typed[2048];

/** Go to what the user typed: a URL, or a search if it does not look like one. */
static void navigate_text(const char *text)
{
	char buf[2048];
	nsurl *url;
	nserror err;
	const char *p = text;
	bool has_space = false, has_dot = false, has_scheme = false;

	while (*p == ' ') p++;
	if (*p == '\0') {
		return;
	}
	for (const char *q = p; *q != '\0'; q++) {
		if (*q == ' ') has_space = true;
		if (*q == '.') has_dot = true;
	}
	has_scheme = strstr(p, "://") != NULL ||
		     strncmp(p, "about:", 6) == 0 ||
		     strncmp(p, "file:", 5) == 0 ||
		     strncmp(p, "data:", 5) == 0;

	if (has_scheme) {
		snprintf(buf, sizeof(buf), "%s", p);
	} else if (has_space || !has_dot) {
		char enc[1536];

		url_encode(p, enc, sizeof(enc));
		snprintf(buf, sizeof(buf), "%s%s", SEARCH_URL, enc);
	} else {
		snprintf(buf, sizeof(buf), "%s%s",
			 host_is_local(p, host_length(p)) ?
				"http://" : "https://", p);
	}
	/* trailing spaces */
	for (size_t n = strlen(buf); n > 0 && buf[n - 1] == ' '; n--) {
		buf[n - 1] = '\0';
	}

	err = nsurl_create(buf, &url);
	if (err != NSERROR_OK) {
		vita_log("input: bad url '%s'", buf);
		return;
	}
	vita_log("input: go to %s", buf);
	snprintf(last_typed, sizeof(last_typed), "%s", buf);
	drop_focus();
	browser_window_navigate(the_gw->bw, url, NULL, BW_NAVIGATE_HISTORY,
				NULL, NULL, NULL);
	nsurl_unref(url);
}

static void start_url_entry(void)
{
	nsurl *url = NULL;
	const char *initial = "";

	if (browser_window_get_url(the_gw->bw, true, &url) == NSERROR_OK &&
	    url != NULL) {
		initial = nsurl_access(url);
		/* the bundled home page is not a useful starting point */
		if (strncmp(initial, "file:", 5) == 0) {
			initial = "";
		}
		/*
		 * Nor is an error page: its address is about:query/...,
		 * and offering that to the keyboard means the next thing
		 * typed lands on the end of it. A log has someone reach
		 * for a page on their own server and arrive at
		 * "about:query/fetcherrorreg.php" three times running.
		 * Offer what they last asked for instead (VitaSurf).
		 */
		if (strncmp(initial, "about:", 6) == 0) {
			initial = last_typed;
		}
	}

	if (vita_ime_start("Web address or search", initial, false) == 0) {
		ime_for = IME_URL;
	} else {
		/* NetSurf's own keyboard on the URL bar */
		vita_log("input: IME unavailable, using the on-screen keyboard");
		fbtk_set_focus(the_gw->url);
		map_osk();
	}
	if (url != NULL) {
		nsurl_unref(url);
	}
}

/* ------------------------------------------------------------------------ */
/* Find in page                                                             */

/* qjs.c */
extern bool vita_js_find(struct browser_window *bw, const char *text, int way,
			 int out[6]) __attribute__((weak));

/** Say how a search goes in the status bar. */
static void find_say(const char *text)
{
	if (the_gw != NULL && guit->window->set_status != NULL) {
		guit->window->set_status(the_gw, text);
	}
}

/** Go to the first match in sight, the next or the one before. */
static void find_go(int way)
{
	char say[128];
	int at[6] = { 0, 0, 0, 0, 0, 0 };

	find.on = false;
	if (find.text[0] == '\0') {
		return;
	}
	if (vita_js_find == NULL ||
	    !vita_js_find(the_gw->bw, find.text, way, at)) {
		find_say("Nothing can be found in this page");
		return;
	}
	if (at[0] == 0) {
		snprintf(say, sizeof(say), "Not found: %.80s", find.text);
		find_say(say);
		refresh_overlay();
		return;
	}
	drop_focus();
	find.on = true;
	find.content = browser_window_get_content(the_gw->bw);
	find.r.x0 = at[2];
	find.r.y0 = at[3];
	find.r.x1 = at[2] + at[4];
	find.r.y1 = at[3] + at[5];
	snprintf(say, sizeof(say), "%d of %d: L and R go through them, %s "
		 "ends", at[1], at[0], VITA_CANCEL_NAME);
	find_say(say);
	refresh_overlay();
}

void vita_input_find(void)
{
	if (the_gw == NULL || vita_ime_running()) {
		return;
	}
	if (vita_ime_start("Find in this page", find.text, false) == 0) {
		ime_for = IME_FIND;
	}
}

/* ------------------------------------------------------------------------ */
/* Form field text entry                                                    */

/**
 * The form field that has the focus, in the frame that takes the keys, or
 * NULL. Asked of NetSurf rather than looked up by where the caret is, which
 * missed fields in frames and in fixed or moved boxes.
 */
static struct form_control *focused_field(void)
{
	struct browser_window *bw;
	html_content *html;

	if (the_gw == NULL || the_gw->bw == NULL) {
		return NULL;
	}
	bw = the_gw->bw->focus != NULL ? the_gw->bw->focus : the_gw->bw;
	if (bw->current_content == NULL ||
	    content_get_type(bw->current_content) != CONTENT_HTML) {
		return NULL;
	}
	html = (html_content *)hlcache_handle_get_content(bw->current_content);
	if (html->focus_type != HTML_FOCUS_TEXTAREA ||
	    html->focus_owner.textarea == NULL) {
		return NULL;
	}
	return html->focus_owner.textarea->gadget;
}

/* What is being typed in a field, as the keyboard gave it */
static struct {
	void *node;		/* the field's element, held */
	bool enter;		/* the field's Enter comes after it */
	char text[2048];
} typed;

static void field_entered(const char *text);

/** The keyboard's text has been typed. A page that has moved the focus on, as
 * each digit of a code went in a box of its own, does itself what comes next. */
static void field_typed(struct browser_window *bw, void *pw)
{
	struct form_control *gadget = focused_field();
	void *node = typed.node;

	(void)pw;
	typed.node = NULL;
	if (gadget != NULL && the_gw != NULL && bw == the_gw->bw &&
	    (node == NULL || form_control_vita_node(gadget) == node)) {
		field_entered(typed.text);
		if (typed.enter && focused_field() != NULL) {
			browser_window_key_press(bw,
				focused_field()->type == GADGET_TEXTAREA ?
				NS_KEY_NL : NS_KEY_CR);
		}
	}
	if (node != NULL) {
		dom_node_unref((dom_node *)node);
	}
}

/** Type text into the focused form field, replacing what it holds, and its
 * Enter after it if asked. */
static void type_into_field(const char *text, bool enter)
{
	const unsigned char *p = (const unsigned char *)text;
	struct form_control *gadget = focused_field();

	if (gadget == NULL || gadget->data.text.ta == NULL) {
		vita_log("input: the field lost the focus, text not entered");
		return;
	}
	form_gadget_sync_with_dom(gadget);
	browser_window_type_stop(the_gw->bw);
	if (typed.node != NULL) {
		dom_node_unref((dom_node *)typed.node);
	}
	typed.node = form_control_vita_node(gadget);
	if (typed.node != NULL) {
		dom_node_ref((dom_node *)typed.node);
	}
	typed.enter = enter;
	snprintf(typed.text, sizeof(typed.text), "%s", text);
	/* a password is not put in the keyboard, so nothing typed leaves it */
	if (gadget->type == GADGET_PASSWORD ? *p == '\0' :
	    gadget->value != NULL && strcmp(gadget->value, text) == 0) {
		field_typed(the_gw->bw, NULL);
		return;
	}
	/*
	 * Empty the field itself, not by a selection for the first key to
	 * replace, which left the old text with the new after it.
	 */
	browser_window_key_press(the_gw->bw, NS_KEY_CLEAR_SELECTION);
	textarea_set_text(gadget->data.text.ta, "");
	textarea_set_caret(gadget->data.text.ta, 0);
	if (*p == '\0') {
		/* a key and its removal, so the page hears it is empty */
		browser_window_key_press(the_gw->bw, ' ');
		browser_window_key_press(the_gw->bw, NS_KEY_DELETE_LEFT);
		field_typed(the_gw->bw, NULL);
		return;
	}
	browser_window_type(the_gw->bw, text,
			    ime_field_multiline ? NS_KEY_NL : ' ',
			    field_typed, NULL);
}

/* An attribute of a control's element, lower-cased into buf, or "". */
static const char *gadget_attr(struct form_control *g, const char *name,
			       char *buf, size_t size)
{
	dom_string *n = NULL, *v = NULL;
	size_t i, len;
	void *node = form_control_vita_node(g);

	buf[0] = '\0';
	if (node == NULL || dom_string_create((const uint8_t *)name,
				strlen(name), &n) != DOM_NO_ERR) {
		return buf;
	}
	if (dom_element_get_attribute(node, n, &v) == DOM_NO_ERR &&
	    v != NULL) {
		len = dom_string_byte_length(v);
		if (len < size) {
			for (i = 0; i < len; i++) {
				buf[i] = (char)tolower(
					(unsigned char)dom_string_data(v)[i]);
			}
			buf[len] = '\0';
		}
		dom_string_unref(v);
	}
	dom_string_unref(n);
	return buf;
}

/*
 * Whether a field is one line that Enter acts on (VitaSurf): a search box,
 * or a textarea a page made one line high and submits on Enter itself, as
 * search boxes that grow with their text are. The system's multi-line
 * keyboard only breaks the line with Enter, and has no key to run a search.
 */
static bool field_takes_enter(struct form_control *g)
{
	char value[24];

	if (g->type != GADGET_TEXTAREA && g->type != GADGET_TEXTBOX) {
		return false;
	}
	gadget_attr(g, "enterkeyhint", value, sizeof(value));
	if (strcmp(value, "search") == 0 || strcmp(value, "go") == 0 ||
	    strcmp(value, "send") == 0) {
		return true;
	}
	if (strcmp(value, "enter") == 0) {
		return false;
	}
	gadget_attr(g, "role", value, sizeof(value));
	if (strcmp(value, "searchbox") == 0 || strcmp(value, "combobox") == 0) {
		return true;
	}
	gadget_attr(g, "inputmode", value, sizeof(value));
	if (strcmp(value, "search") == 0) {
		return true;
	}
	if (g->type == GADGET_TEXTAREA) {
		gadget_attr(g, "rows", value, sizeof(value));
		return strcmp(value, "1") == 0;
	}
	gadget_attr(g, "type", value, sizeof(value));
	if (strcmp(value, "search") == 0) {
		return true;
	}
	gadget_attr(g, "name", value, sizeof(value));
	return strcmp(value, "q") == 0;
}

/*
 * The keyboard a field asks for (VitaSurf): its inputmode, else its
 * type, as a phone browser chooses its keyboard; and for a date or time
 * the form its text takes, in the dialog's title.
 */
/* Whether what a field takes is no words, by what it says of itself: the
 * keyboard's suggestions put a space after a password (VitaSurf). */
static bool field_is_exact(struct form_control *g)
{
	char is[48];

	if (g->type == GADGET_PASSWORD) return true;
	gadget_attr(g, "autocomplete", is, sizeof(is));
	if (strstr(is, "username") != NULL || strstr(is, "password") != NULL ||
	    strstr(is, "one-time-code") != NULL || strstr(is, "email") != NULL)
		return true;
	gadget_attr(g, "autocorrect", is, sizeof(is));
	return strcmp(is, "off") == 0;
}

static enum vita_ime_kind field_kind(struct form_control *g,
				     const char **title)
{
	char mode[16], type[24];

	gadget_attr(g, "inputmode", mode, sizeof(mode));
	gadget_attr(g, "type", type, sizeof(type));
	if (strcmp(type, "date") == 0) {
		*title = "Date (yyyy-mm-dd)";
	} else if (strcmp(type, "time") == 0) {
		*title = "Time (hh:mm)";
	} else if (strcmp(type, "month") == 0) {
		*title = "Month (yyyy-mm)";
	} else if (strcmp(type, "week") == 0) {
		*title = "Week (yyyy-Www)";
	} else if (strcmp(type, "datetime-local") == 0) {
		*title = "Date and time (yyyy-mm-ddThh:mm)";
	} else if (strcmp(type, "number") == 0) {
		*title = "Enter a number";
	}
	if (strcmp(mode, "numeric") == 0) return VITA_IME_DIGITS;
	if (strcmp(mode, "decimal") == 0 || strcmp(mode, "tel") == 0)
		return VITA_IME_NUMBER;
	if (strcmp(mode, "email") == 0) return VITA_IME_MAIL;
	if (strcmp(mode, "url") == 0) return VITA_IME_URL;
	if (strcmp(mode, "text") == 0 || strcmp(mode, "search") == 0)
		return VITA_IME_TEXT;
	if (strcmp(type, "number") == 0 || strcmp(type, "tel") == 0)
		return VITA_IME_NUMBER;
	if (strcmp(type, "email") == 0) return VITA_IME_MAIL;
	if (strcmp(type, "url") == 0) return VITA_IME_URL;
	if (strcmp(type, "date") == 0 || strcmp(type, "time") == 0 ||
	    strcmp(type, "month") == 0 || strcmp(type, "week") == 0 ||
	    strcmp(type, "datetime-local") == 0)
		return VITA_IME_LATIN;
	return VITA_IME_TEXT;
}

/*
 * A control asked for a value (VitaSurf): a colour input, given any CSS
 * colour through the keyboard, as no colour picker is drawn.
 */
void vita_input_gadget_open(struct gui_window *gw, struct form_control *g)
{
	void *node = form_control_vita_node(g);
	char initial[64] = "";

	if (gw != the_gw || node == NULL || g->type != GADGET_COLOR ||
	    vita_ime_running()) {
		return;
	}
	if (g->value != NULL && strlen(g->value) < sizeof(initial)) {
		strcpy(initial, g->value);
	}
	if (ime_gadget_node != NULL) {
		dom_node_unref(ime_gadget_node);
	}
	ime_gadget_node = dom_node_ref(node);
	if (vita_ime_start_kind("Colour (#rrggbb or a CSS colour)", initial,
				false, VITA_IME_LATIN) == 0) {
		ime_for = IME_GADGET;
	} else {
		dom_node_unref(ime_gadget_node);
		ime_gadget_node = NULL;
		vita_log("input: IME unavailable for the colour");
	}
}

/*
 * A page's editing host (contenteditable) asks for text (VitaSurf): the
 * keyboard opens when a tap or an activation led to it, offering the
 * host's text when it holds only text, and what comes back goes to the
 * host's realm (vita_js_edit_text), which inserts it with the page's
 * beforeinput and input events.
 */
extern bool vita_js_edit_text(const char *text);

void vita_input_edit_start(const char *initial, bool multiline)
{
	struct vita_input_state st;
	uint64_t now = sceKernelGetProcessTimeWide();
	bool activated;

	if (the_gw == NULL || vita_ime_running()) {
		return;
	}
	vita_surface_read_input(&st);
	activated = (now - last_activation_us < ACTIVATION_WINDOW_US) ||
		    (st.last_tap_us != 0 &&
		     now - st.last_tap_us < ACTIVATION_WINDOW_US);
	if (!activated) {
		return;
	}
	last_activation_us = 0;
	if (vita_ime_start_kind("Enter text", initial != NULL ? initial : "",
				multiline, VITA_IME_TEXT) == 0) {
		ime_for = IME_EDIT;
	} else {
		vita_log("input: IME unavailable for the editable text");
	}
}

/* qjs.c */
extern int vita_js_suggestions(void *field, char **values, char **labels,
			       int max) __attribute__((weak));

static void open_field_keyboard(void *p);

/** Show what the focused field's <datalist> offers, if it has one. */
static bool offer_suggestions(struct form_control *gadget)
{
	static char *values[VITA_SUGGEST_MAX], *labels[VITA_SUGGEST_MAX];
	int n;

	if (vita_js_suggestions == NULL) {
		return false;
	}
	n = vita_js_suggestions(form_control_vita_node(gadget), values, labels,
				VITA_SUGGEST_MAX);
	return n > 0 && vita_menu_suggest(values, labels, n);
}

void vita_input_field_hold(void *field)
{
	dom_node_ref((dom_node *)field);
}

void vita_input_field_drop(void *field)
{
	dom_node_unref((dom_node *)field);
}

/** What was typed, or chosen, is in the field: a login or an entry may be
 * kept of it. */
static void field_entered(const char *text)
{
	struct form_control *gadget = focused_field();

	if (gadget != NULL && (gadget->type == GADGET_TEXTBOX ||
			       gadget->type == GADGET_PASSWORD)) {
		vita_autofill_entered(the_gw->bw,
				      form_control_vita_node(gadget), text);
	}
}

void vita_input_field_give(const char *text)
{
	if (vita_autofill_choose(text)) {
		return;		/* a kept login, whose fields are filled */
	}
	if (text != NULL) {
		type_into_field(text, false);
	} else {
		open_field_keyboard(&chose_keyboard);
	}
}

/** Open the keyboard on the focused field, holding what the field holds; or
 * first its list, unless the keyboard was chosen from it (p). */
static void open_field_keyboard(void *p)
{
	struct form_control *gadget;
	const char *initial = "";
	const char *title = "Enter text";
	enum vita_ime_kind kind;

	gadget = vita_ime_running() ? NULL : focused_field();
	if (gadget == NULL) {
		return;
	}
	if (p != &chose_keyboard &&
	    (((gadget->type == GADGET_TEXTBOX ||
	       gadget->type == GADGET_PASSWORD) &&
	      vita_autofill_offer(the_gw->bw,
				  form_control_vita_node(gadget))) ||
	     (gadget->type == GADGET_TEXTBOX && offer_suggestions(gadget)))) {
		return;
	}
	/* a value the page's script set is not in the widget yet */
	form_gadget_sync_with_dom(gadget);
	ime_field_multiline = false;
	kind = field_kind(gadget, &title);
	if (kind == VITA_IME_TEXT && field_is_exact(gadget)) {
		kind = VITA_IME_EXACT;
	}
	ime_field_submits = field_takes_enter(gadget);
	switch (gadget->type) {
	case GADGET_TEXTAREA:
		ime_field_multiline = !ime_field_submits;
		break;
	case GADGET_PASSWORD:
		title = "Enter password";
		break;
	default:
		break;
	}
	if (gadget->value != NULL && gadget->type != GADGET_PASSWORD) {
		initial = gadget->value;
	}
	if (vita_ime_start_kind(title, initial, ime_field_multiline,
				kind) == 0) {
		ime_for = IME_FIELD;
	} else {
		vita_log("input: IME unavailable for the form field");
	}
}

void vita_input_caret(struct gui_window *gw, int x, int y, int height)
{
	struct vita_input_state st;
	uint64_t now = sceKernelGetProcessTimeWide();
	bool activated;

	(void)x; (void)y; (void)height;
	if (gw != the_gw || vita_ime_running()) {
		return;
	}

	/*
	 * The caret is re-placed on every keystroke and caret move, so only
	 * a caret that follows a tap or an activation means the user wants
	 * to type; a field that merely kept focus stays quiet.
	 */
	vita_surface_read_input(&st);
	activated = (now - last_activation_us < ACTIVATION_WINDOW_US) ||
		    (st.last_tap_us != 0 && now - st.last_tap_us < ACTIVATION_WINDOW_US);
	if (caret_active && !activated) {
		return;
	}
	caret_active = true;
	if (!activated) {
		return;
	}

	/* the tap and its caret land in the same poll; consume the tap */
	last_activation_us = 0;
	/* once the click is done with: the page's own handlers may change
	 * the field or move the focus */
	framebuffer_schedule(0, open_field_keyboard, NULL);
}

void vita_input_caret_removed(struct gui_window *gw)
{
	if (gw == the_gw) {
		caret_active = false;
	}
}

/* The image chosen to be saved: its address and where it was, not its
 * handle, which a navigation would free. */
static nsurl *chosen_url;
static int chosen_x, chosen_y;

/** The image at a screen point, or the page when it is an image. */
static struct hlcache_handle *image_at(int x, int y)
{
	struct browser_window_features found;
	struct hlcache_handle *page;
	int bx, by, sx, sy, vw, vh;

	if (the_gw == NULL || the_gw->bw == NULL) {
		return NULL;
	}
	page = browser_window_get_content(the_gw->bw);
	if (page == NULL) {
		return NULL;
	}
	if (content_get_type(page) == CONTENT_IMAGE) {
		return page;
	}
	viewport(&sx, &sy, &vw, &vh);
	bx = x - fbtk_get_absx(the_gw->browser);
	by = y - fbtk_get_absy(the_gw->browser);
	if (x < 0 || bx < 0 || by < 0 || bx >= vw || by >= vh ||
	    browser_window_get_features(the_gw->bw, bx + sx, by + sy,
					&found) != NSERROR_OK ||
	    found.object == NULL ||
	    content_get_type(found.object) != CONTENT_IMAGE) {
		return NULL;
	}
	return found.object;
}

bool vita_input_choose_image(int x, int y)
{
	struct hlcache_handle *image = image_at(x, y);

	if (chosen_url != NULL) {
		nsurl_unref(chosen_url);
		chosen_url = NULL;
	}
	if (image == NULL) {
		return false;
	}
	chosen_url = nsurl_ref(hlcache_handle_get_url(image));
	chosen_x = x;
	chosen_y = y;
	return true;
}

/* the link a finger was held on, for the prompt's answers */
static nsurl *chosen_link;

/** Note the link at x, y on the screen, if there is one. */
static bool choose_link(int x, int y)
{
	struct browser_window_features found;
	int bx, by, sx, sy, vw, vh;

	if (chosen_link != NULL) {
		nsurl_unref(chosen_link);
		chosen_link = NULL;
	}
	if (the_gw == NULL || the_gw->bw == NULL) {
		return false;
	}
	viewport(&sx, &sy, &vw, &vh);
	bx = x - fbtk_get_absx(the_gw->browser);
	by = y - fbtk_get_absy(the_gw->browser);
	if (bx < 0 || by < 0 || bx >= vw || by >= vh ||
	    browser_window_get_features(the_gw->bw, bx + sx, by + sy,
					&found) != NSERROR_OK ||
	    found.link == NULL) {
		return false;
	}
	chosen_link = nsurl_ref(found.link);
	return true;
}

void vita_input_open_link(void)
{
	if (chosen_link != NULL && !vita_window_new(nsurl_access(chosen_link))) {
		vita_log("input: no room for another window");
	}
}

void vita_input_copy_link(void)
{
	if (chosen_link != NULL) {
		guit->clipboard->set(nsurl_access(chosen_link),
				     nsurl_length(chosen_link), NULL, 0);
	}
}

/** What the text prompt answered: HTML_PAGE_DRAG_PICK_ALL and the rest.
 * true if text is selected, or was copied, after it. */
static bool pick(enum html_page_drag_phase what)
{
	return the_gw != NULL && the_gw->bw != NULL &&
		(html_page_drag(the_gw->bw, what, true, 0, 0) &
		 HTML_PAGE_DRAG_PICKED) != 0;
}

void vita_input_copy_text(void)
{
	vita_log("input: selected text %s", pick(HTML_PAGE_DRAG_PICK_COPY) ?
		 "copied" : "not copied: there is none, or the page took it");
	pick(HTML_PAGE_DRAG_PICK_NONE);
}

bool vita_input_select_all(void)
{
	return pick(HTML_PAGE_DRAG_PICK_ALL);
}

void vita_input_select_none(void)
{
	pick(HTML_PAGE_DRAG_PICK_NONE);
}

bool vita_input_image_chosen(void)
{
	return chosen_url != NULL;
}

void vita_input_save_image(void)
{
	struct hlcache_handle *image;

	if (chosen_url == NULL) {
		return;
	}
	image = image_at(chosen_x, chosen_y);
	if (image != NULL && nsurl_compare(hlcache_handle_get_url(image),
					   chosen_url, NSURL_COMPLETE)) {
		vita_picture_save(image, the_gw);
	} else {
		vita_log("input: the image to save has gone");
	}
}

void vita_input_url_entry(void)
{
	if (the_gw != NULL && !vita_ime_running()) {
		start_url_entry();
	}
}

/* ------------------------------------------------------------------------ */
/* Page load timing                                                         */

extern void vita_js_profile_before_load(void) __attribute__((weak));
/* the compile thread's figures for the page (vita/js/precompile.c) */
extern void precompile_stats_reset(void) __attribute__((weak));
extern void precompile_stats_log(void) __attribute__((weak));

/* when the page being loaded had its load event, from the load's start, or 0:
 * what a browser calls loaded, and what goes on after it, the advertisers'
 * scripts for the most part, is not the page's (js_fire_event) */
static unsigned int load_event_ms;

void vitasurf_load_event(void);
void vitasurf_load_event(void)
{
	if (load_started_us != 0 && load_event_ms == 0)
		load_event_ms = (unsigned int)((sceKernelGetProcessTimeWide() -
				load_started_us) / 1000);
}

unsigned int vita_input_load_event_ms(void)
{
	return load_event_ms;
}

void vita_input_load_started(struct gui_window *gw)
{
	/* NetSurf says so again whenever a frame starts loading, and a
	 * page still loading is one load: starting again there made an
	 * iframe's start, 35 s into youtube.com, the start of the page,
	 * which then "loaded in 441 ms" with its figures thrown away */
	if (gw == the_gw && load_started_us == 0) {
		load_started_us = sceKernelGetProcessTimeWide();
		load_event_ms = 0;
		vitasurf_profile_reset();
		if (precompile_stats_reset != NULL)
			precompile_stats_reset();
		if (vita_js_profile_before_load != NULL) {
			vita_js_profile_before_load();
		}
		vita_sitetest_load_started();
		if (load_url != NULL) {
			nsurl_unref(load_url);
			load_url = NULL;
		}
		load_from_content = gw->bw != NULL ?
			gw->bw->current_content : NULL;
		if (gw->bw != NULL && gw->bw->loading_content != NULL) {
			load_url = nsurl_ref(hlcache_handle_get_url(
					gw->bw->loading_content));
		}
	}
}

/* One FlareSolverr attempt per URL per minute, so a failure cannot loop. */
static char flaresolverr_last[512];
static uint64_t flaresolverr_last_us;

static bool flaresolverr_should_try(struct gui_window *gw)
{
	nsurl *url = NULL;
	uint64_t now = sceKernelGetProcessTimeWide();
	bool ok = false;

	if (browser_window_get_url(gw->bw, false, &url) != NSERROR_OK || url == NULL) {
		return false;
	}
	if (strcmp(nsurl_access(url), flaresolverr_last) != 0 ||
	    now - flaresolverr_last_us > 60000000ull) {
		strncpy(flaresolverr_last, nsurl_access(url), sizeof(flaresolverr_last) - 1);
		flaresolverr_last[sizeof(flaresolverr_last) - 1] = '\0';
		flaresolverr_last_us = now;
		ok = true;
	}
	nsurl_unref(url);
	return ok;
}

/* the page has the buttons, as the user chose in the menu, until it is
 * chosen again or VitaSurf ends */
static bool page_buttons;

/* qjs.c: a gamepad came to or went from the page of a window */
extern void vita_js_gamepad(struct browser_window *bw, bool there);

/*
 * A Cloudflare check ("Just a moment...") that is not passing: the check
 * page came back, or it is still there after a minute. Ask what to do
 * rather than leave it restarting. Asked once for each check page.
 */
#define CHECK_PATIENCE_MS 60000
#define SOLVER_POLL_MS 250
#define CHECK_ASK_MS 500
/** It works for minutes on this processor, and Retry throws that away: it
 * is asked about once it has done nothing, nor been tapped, for this long,
 * or after so much longer that it will not end. */
#define CHECK_QUIET_US 20000000ull
#define CHECK_LONGEST_US 300000000ull
#define CHECK_AGAIN_MS 2000

static uint64_t check_since_us;	/* when the check page on show came */
static bool check_ended;	/* it had come before, so it did not pass */
static uint64_t page_worked_us;	/* when the page was last seen at work */
static uint64_t page_seen_us;	/* and when it was last looked at */

static struct hlcache_handle *check_content; /* the check page last seen */

static bool check_showing(struct gui_window *gw)
{
	const char *title;

	if (gw != the_gw || gw->bw == NULL) {
		return false;
	}
	title = browser_window_get_title(gw->bw);
	return title != NULL && strncmp(title, "Just a moment", 13) == 0;
}

/* Ask what to do about the check on the screen: once nothing else is, as
 * a menu or the keyboard open when the time came had the question lost. */
static void check_ask(void *p)
{
	struct gui_window *gw = p;

	if (!check_showing(gw) || gw->bw->loading_content != NULL) {
		return;
	}
	if (vita_menu_is_open() || vita_ime_running()) {
		framebuffer_schedule(CHECK_ASK_MS, check_ask, gw);
		return;
	}
	vita_menu_check_prompt();
}

/** Whether the check on the screen is still being got on with. */
static bool check_working(void)
{
	uint64_t now = sceKernelGetProcessTimeWide();
	uint64_t last = page_worked_us;

	if (check_ended || now - check_since_us >= CHECK_LONGEST_US) {
		return false;
	}
	/* a long run of script has just ended, or is ending: how busy that
	 * was is not known yet */
	if (now - page_seen_us > CHECK_AGAIN_MS * 1000ull) {
		return true;
	}
	if (last_activation_us > last) {
		last = last_activation_us;
	}
	return now - last < CHECK_QUIET_US;
}

static void check_stuck(void *p)
{
	struct gui_window *gw = p;

	if (!check_showing(gw) || gw->bw->loading_content != NULL) {
		return;
	}
	if (check_working()) {
		framebuffer_schedule(CHECK_AGAIN_MS, check_stuck, gw);
		return;
	}
	vita_log("page: Cloudflare browser check not passing, asked what to do");
	if (guit->window->set_status != NULL) {
		guit->window->set_status(gw,
			"Cloudflare check is not passing on this browser");
	}
	check_ask(gw);
}

static void solver_poll(void *p)
{
	struct gui_window *gw = p;
	nsurl *asked = NULL, *now = NULL;
	enum vita_flaresolverr_state state = vita_flaresolverr_poll(&asked);

	if (state == VITA_FLARESOLVERR_RUNNING) {
		framebuffer_schedule(SOLVER_POLL_MS, solver_poll, gw);
		return;
	}
	if (state == VITA_FLARESOLVERR_IDLE) {
		return;
	}
	/* only if the user is still waiting on that page */
	if (check_showing(gw) &&
	    browser_window_get_url(gw->bw, false, &now) == NSERROR_OK &&
	    nsurl_compare(asked, now, NSURL_COMPLETE)) {
		if (state == VITA_FLARESOLVERR_PASSED) {
			if (guit->window->set_status != NULL) {
				guit->window->set_status(gw,
					"Cloudflare check passed by FlareSolverr, reloading");
			}
			browser_window_navigate(gw->bw, asked, NULL,
					BW_NAVIGATE_HISTORY, NULL, NULL, NULL);
		} else {
			check_ask(gw);
		}
	}
	if (now != NULL) {
		nsurl_unref(now);
	}
	nsurl_unref(asked);
}

/** A load ended: watch a check page, or forget the one there was. */
static void check_loaded(struct gui_window *gw)
{
	bool again;

	if (!check_showing(gw)) {
		check_content = NULL;
		framebuffer_schedule(-1, check_stuck, gw);
		framebuffer_schedule(-1, check_ask, gw);
		vita_menu_check_dismiss();
		return;
	}
	if (gw->bw->current_content == check_content) {
		return; /* a frame of it finished loading */
	}
	again = check_content != NULL;
	check_content = gw->bw->current_content;

	if (vita_flaresolverr_endpoint() != NULL && flaresolverr_should_try(gw)) {
		nsurl *url = NULL;
		bool started = false;

		if (browser_window_get_url(gw->bw, false, &url) == NSERROR_OK &&
		    url != NULL) {
			started = vita_flaresolverr_start(url);
			nsurl_unref(url);
		}
		if (started) {
			if (guit->window->set_status != NULL) {
				guit->window->set_status(gw,
					"Cloudflare check: asking FlareSolverr...");
			}
			framebuffer_schedule(SOLVER_POLL_MS, solver_poll, gw);
			return;
		}
	}
	if (again) {
		/* it came back, so it has ended: asked at once */
		framebuffer_schedule(-1, check_stuck, gw);
		check_ended = true;
		check_stuck(gw);
		return;
	}
	check_ended = false;
	check_since_us = sceKernelGetProcessTimeWide();
	vita_log("page: Cloudflare browser check, still running");
	if (guit->window->set_status != NULL) {
		guit->window->set_status(gw,
			"Cloudflare browser check running, please wait...");
	}
	framebuffer_schedule(CHECK_PATIENCE_MS, check_stuck, gw);
}

bool vita_input_check_answer(bool retry)
{
	if (the_gw == NULL || the_gw->bw == NULL) {
		return true;
	}
	check_content = NULL;
	framebuffer_schedule(-1, check_stuck, the_gw);
	framebuffer_schedule(-1, check_ask, the_gw);
	if (retry) {
		browser_window_reload(the_gw->bw, true);
		return true;
	}
	if (!browser_window_history_back_available(the_gw->bw)) {
		return false;
	}
	browser_window_history_back(the_gw->bw, false);
	return true;
}

/**
 * The name to print for a box in the layout dump (VitaSurf).
 */
static const char *dump_box_type(box_type type)
{
	switch (type) {
	case BOX_BLOCK:            return "block";
	case BOX_INLINE_CONTAINER: return "line";
	case BOX_INLINE:           return "inline";
	case BOX_TABLE:            return "table";
	case BOX_TABLE_ROW:        return "row";
	case BOX_TABLE_CELL:       return "cell";
	case BOX_TABLE_ROW_GROUP:  return "rowgroup";
	case BOX_FLOAT_LEFT:       return "floatleft";
	case BOX_FLOAT_RIGHT:      return "floatright";
	case BOX_INLINE_BLOCK:     return "inlineblock";
	case BOX_BR:               return "br";
	case BOX_TEXT:             return "text";
	case BOX_INLINE_END:       return "inlineend";
	case BOX_FLEX:             return "flex";
	case BOX_INLINE_FLEX:      return "inlineflex";
	default:                   return "box";
	}
}


/**
 * The element a box is for, as <name.class> (VitaSurf). The first class
 * is what tells one card's boxes from another's in a page built of
 * custom elements, where every name is a div.
 */
static void dump_box_name(struct box *box, char *what, size_t size)
{
	dom_string *name = NULL, *cls = NULL;
	const char *c = "";
	size_t cn = 0;

	what[0] = '\0';
	if (box->node == NULL ||
	    dom_node_get_node_name(box->node, &name) != DOM_NO_ERR ||
	    name == NULL) {
		return;
	}
	if (dom_element_get_attribute(box->node, corestring_dom_class,
				      &cls) == DOM_NO_ERR && cls != NULL) {
		c = dom_string_data(cls);
		cn = dom_string_byte_length(cls);
		while (cn > 0 && c[0] == ' ') {
			c++;
			cn--;
		}
		cn = strcspn(c, " ") < cn ? strcspn(c, " ") : cn;
		if (cn > 40) {
			cn = 40;
		}
	}
	snprintf(what, size, " <%.*s%s%.*s>",
		 (int)dom_string_byte_length(name), dom_string_data(name),
		 cn > 0 ? "." : "", (int)cn, c);
	dom_string_unref(name);
	if (cls != NULL) {
		dom_string_unref(cls);
	}
}

/** How a box is positioned, when it is not in the flow. */
static const char *dump_box_position(struct box *box)
{
	if (box->style == NULL) {
		return "";
	}
	switch (css_computed_position(box->style)) {
	case CSS_POSITION_ABSOLUTE: return " absolute";
	case CSS_POSITION_FIXED:    return " fixed";
	case CSS_POSITION_RELATIVE: return " relative";
	case CSS_POSITION_STICKY:   return " sticky";
	default:                    return "";
	}
}


/**
 * What about a box changes how it is painted, when anything does
 * (VitaSurf): an opacity below one, a filter, visibility: hidden, and the
 * colour of its text. A box laid out in the right place and not seen on
 * the screen is explained by one of these.
 */
static void dump_box_paint(struct box *box, char *out, size_t size)
{
	css_fixed op = 0;
	css_color c = 0;
	lwc_string *filter = NULL;
	size_t n = 0;

	out[0] = '\0';
	if (box->style == NULL) {
		return;
	}
	if (css_computed_opacity(box->style, &op) == CSS_OPACITY_SET &&
	    op < INTTOFIX(1)) {
		n += snprintf(out + n, size - n, " opacity %d%%",
			      (int)(FIXTOFLT(op) * 100));
	}
	if (n < size && css_computed_filter(box->style, &filter) ==
			CSS_FILTER_SET) {
		n += snprintf(out + n, size - n, " filter");
	}
	if (n < size && css_computed_visibility(box->style) ==
			CSS_VISIBILITY_HIDDEN) {
		n += snprintf(out + n, size - n, " hidden");
	}
	if (n < size && box->text != NULL && box->length > 0 &&
	    css_computed_color(box->style, &c) == CSS_COLOR_COLOR) {
		snprintf(out + n, size - n, " colour %08x", (unsigned)c);
	}
}


/**
 * Write one box and everything in it to the log (VitaSurf).
 *
 * A page that comes out wrong on the device cannot be opened in a
 * debugger and cannot be reproduced here without the site, so the
 * shape of the page goes in the log instead: what each box is, where
 * it ended up and how big it is. The count is capped, since a page of
 * any size has thousands of boxes and the log is read by a person.
 */
static void dump_frame(struct browser_window *bw, unsigned int depth);

static void dump_box(struct box *box, unsigned int depth, unsigned int *left)
{
	char what[96];
	char text[41];
	char paint[64];
	struct box *child;
	int x = 0, y = 0;
	size_t n = 0;

	if (box == NULL || *left == 0) {
		return;
	}
	(*left)--;

	dump_box_name(box, what, sizeof(what));

	text[0] = '\0';
	if (box->text != NULL && box->length > 0) {
		n = box->length < sizeof(text) - 1 ?
				box->length : sizeof(text) - 1;
		memcpy(text, box->text, n);
		text[n] = '\0';
	}

	box_coords(box, &x, &y);
	dump_box_paint(box, paint, sizeof(paint));
	vita_log("layout: %*s%s%s%s %dx%d at %d,%d%s%s%s",
		 (int)(depth * 2), "", dump_box_type(box->type), what,
		 dump_box_position(box), box->width, box->height, x, y,
		 paint, n > 0 ? " " : "", text);

	for (child = box->children; child != NULL; child = child->next) {
		dump_box(child, depth + 1, left);
	}
	for (child = box->float_children; child != NULL;
	     child = child->next_float) {
		dump_box(child, depth + 1, left);
	}
	if (box->iframe != NULL) {
		dump_frame(box->iframe, depth + 1);
	}
}

/* boxes each frame's document may write, and how deep frames nest */
#define FRAME_DUMP_BOXES 300
#define FRAME_DUMP_LEVELS 4
static unsigned int frame_dump_level;

/**
 * Write the document in a frame under the frame's box (VitaSurf).
 *
 * The page's dump stopped at the iframe, so a widget in a frame -- the
 * claude.ai Cloudflare check is one -- could not be read from a log at
 * all. Its boxes follow the frame's, in the frame's own coordinates,
 * with a count of their own so that a long page cannot leave them out.
 */
static void dump_frame(struct browser_window *bw, unsigned int depth)
{
	struct hlcache_handle *h = browser_window_get_content(bw);
	struct box *root = NULL;
	unsigned int left = FRAME_DUMP_BOXES;
	nsurl *url;

	if (frame_dump_level >= FRAME_DUMP_LEVELS) {
		vita_log("layout: %*sframe: nested too deep to write",
			 (int)(depth * 2), "");
		return;
	}
	if (h == NULL) {
		vita_log("layout: %*sframe: no document yet",
			 (int)(depth * 2), "");
		return;
	}
	if (content_get_type(h) == CONTENT_HTML) {
		root = html_get_box_tree(h);
	}
	url = hlcache_handle_get_url(h);
	if (root == NULL) {
		vita_log("layout: %*sframe: %s, not laid out",
			 (int)(depth * 2), "",
			 url != NULL ? nsurl_access(url) : "?");
		return;
	}
	vita_log("layout: %*sframe document %s, in its own coordinates",
		 (int)(depth * 2), "",
		 url != NULL ? nsurl_access(url) : "?");
	frame_dump_level++;
	dump_box(root, depth, &left);
	frame_dump_level--;
	vita_log("layout: %*send of the frame%s", (int)(depth * 2), "",
		 left == 0 ? " (there are more)" : "");
}


/**
 * Log the boxes of the page in the window, if the flag file asks.
 */
/*
 * The tally of Web APIs the page asked for that this build does not
 * have. It lives in the QuickJS bindings, which a build without
 * JavaScript does not compile, so the symbol is weak and the call is
 * skipped there.
 */
extern void vita_js_report_gaps(void) __attribute__((weak));
/* the script profile, from the same place and weak for the same reason */
extern void vita_js_report_profile(void) __attribute__((weak));
extern void html_dynamic_report(void) __attribute__((weak));
extern void html_memory_report(void) __attribute__((weak));
extern void vita_js_scrolled(struct browser_window *bw) __attribute__((weak));

/**
 * Write the fetches of the page now on screen to the log.
 *
 * The Log screen draws the same figures, but a picture has to be read
 * off a photograph of a handheld; these lines go into the file that a
 * report is made of. A page that is still waiting on something is
 * exactly the case where that matters, and it is the case where the
 * page cannot be navigated away from to see the waterfall either.
 */
static void dump_timeline(void)
{
	unsigned int count = vitasurf_timeline_count();
	unsigned int i;

	vita_log("fetches: %u of %u recorded, %u ms from the first request "
		 "to the last byte", count, vitasurf_timeline_seen(),
		 vitasurf_timeline_span());

	for (i = 0; i < count; i++) {
		const struct vitasurf_fetch *f = vitasurf_timeline_get(i);
		const char *how = "done";

		switch (f->state) {
		case VITASURF_FETCH_ERROR:   how = "failed"; break;
		case VITASURF_FETCH_ABORTED: how = "abandoned"; break;
		case VITASURF_FETCH_RUNNING: how = "still running"; break;
		default: break;
		}
		vita_log("fetches: %4u %6u ms + %6u ms  %7u B  %3d  %-13s %s",
			 i, f->start_ms,
			 (f->state != VITASURF_FETCH_RUNNING ?
				f->end_ms : vitasurf_timeline_span()) -
				f->start_ms,
			 f->bytes, f->status, how, f->url);
	}
}


static void dump_under_pointer(struct gui_window *gw, html_content *html,
			       struct box *root);

static void dump_layout(struct gui_window *gw, bool force)
{
	struct hlcache_handle *h;
	struct box *root;
	unsigned int left = 400;

	if (gw == NULL) {
		return;
	}
	if (force == false && vita_layout_dump_requested() == 0) {
		return;
	}
	h = browser_window_get_content(gw->bw);
	if (h == NULL || content_get_type(h) != CONTENT_HTML) {
		return;
	}
	root = html_get_box_tree(h);
	if (root == NULL) {
		return;
	}
	dump_timeline();
	if (vita_js_report_gaps != NULL) {
		vita_js_report_gaps();
	}
	vita_log("layout: the first %u boxes of the page, "
		 "size then position", left);
	dump_box(root, 0, &left);
	vita_log("layout: end of the boxes%s",
		 left == 0 ? " (there are more)" : "");
	if (force) {
		dump_under_pointer(gw,
			(html_content *)hlcache_handle_get_content(h), root);
	}
}


/**
 * Log the boxes under the pointer (VitaSurf).
 *
 * The page dump stops after its first few hundred boxes, and on a
 * dashboard the card that came out wrong is thousands of boxes in. So
 * the dump from the menu also follows the pointer down to the deepest
 * box under it, logging each box on the way, and then writes out the
 * boxes around that one: point at the part that is wrong, then dump.
 */
static void dump_under_pointer(struct gui_window *gw, html_content *html,
			       struct box *root)
{
	nsfb_bbox_t loc;
	struct box *b = root, *deepest = root, *around;
	int sx, sy, vw, vh, px, py, bx = 0, by = 0, x, y;
	unsigned int depth = 0, left = 200, up, level;
	float scale;
	char what[96];
	char paint[64];

	if (!nsfb_cursor_loc_get(fbtk_get_nsfb(gw->browser), &loc)) {
		return;
	}
	viewport(&sx, &sy, &vw, &vh);
	scale = page_scale();
	px = (int)((loc.x0 - fbtk_get_absx(gw->browser) + sx) / scale);
	py = (int)((loc.y0 - fbtk_get_absy(gw->browser) + sy) / scale);
	vita_log("layout: the boxes under the pointer at %d,%d on the page",
		 px, py);
	for (level = 0; ; level++) {
		struct hlcache_handle *fh;
		struct browser_window *frame;
		int fx = 0, fy = 0;
		float fscale;

		b = root;
		deepest = root;
		bx = by = 0;
		depth = 0;
		while ((b = box_at_point(&html->unit_len_ctx, b,
					 px, py, &bx, &by)) != NULL) {
			deepest = b;
		}
		/* the chain from the page down, outermost first */
		for (b = deepest; b != NULL; b = b->parent) {
			depth++;
		}
		while (depth > 0) {
			unsigned int i;

			b = deepest;
			for (i = 1; i < depth; i++) {
				b = b->parent;
			}
			box_coords(b, &x, &y);
			dump_box_name(b, what, sizeof(what));
			dump_box_paint(b, paint, sizeof(paint));
			vita_log("layout: under %s%s%s %dx%d at %d,%d%s",
				 dump_box_type(b->type), what,
				 dump_box_position(b), b->width, b->height,
				 x, y, paint);
			depth--;
		}
		/* on into a frame under the pointer, where its document
		 * puts the point, as a click there would (VitaSurf) */
		frame = deepest->iframe;
		if (frame == NULL || level + 1 >= FRAME_DUMP_LEVELS) {
			break;
		}
		fh = browser_window_get_content(frame);
		if (fh == NULL || content_get_type(fh) != CONTENT_HTML ||
		    html_get_box_tree(fh) == NULL) {
			break;
		}
		fscale = browser_window_get_scale(frame);
		browser_window_get_position(frame, false, &fx, &fy);
		px = (int)(px * fscale) - fx;
		py = (int)(py * fscale) - fy;
		html = (html_content *)hlcache_handle_get_content(fh);
		root = html_get_box_tree(fh);
		vita_log("layout: into the frame's document, at %d,%d in it",
			 px, py);
	}
	/* then what is around it: enough levels up to take in a card */
	around = deepest;
	for (up = 0; up < 8 && around->parent != NULL; up++) {
		around = around->parent;
	}
	vita_log("layout: the boxes around it");
	dump_box(around, 0, &left);
	vita_log("layout: end of the boxes under the pointer%s",
		 left == 0 ? " (there are more)" : "");
}


/* Exported: the scripts on a page build most of it after the load, so
 * the boxes worth reading are the ones the rebuild leaves behind. */
void vita_input_dump_layout(void)
{
	dump_layout(the_gw, false);
}


/* Exported: the same dump on demand, from the menu, with no flag file
 * to create first. */
void vita_input_dump_layout_now(void)
{
	dump_layout(the_gw, true);
}


/*
 * A page that builds itself after it has loaded (VitaSurf).
 *
 * The report fires when the document finishes, and on a page rendered
 * by its own JavaScript that is before the page exists. Build 400
 * reported a GitHub profile at 21545 ms over 711 elements, and then
 * spent another forty-six seconds on it -- a callback of 21204 ms, one
 * of 12577, and a layout declined at 3602 elements -- none of it in
 * the report, and none of it comparable with build 398's 60533 ms over
 * 6270 elements, which happened to finish inside the window.
 *
 * So keep watching. vita_input_settled() is called once a second from
 * the frame loop with how busy the scheduler was; when a page has done
 * real work since its report and has then been quiet for a few
 * seconds, the report is written again with what it cost.
 */
static unsigned long long page_started_us;
static bool settle_watching;
static unsigned int settle_busy_ms;
static unsigned int settle_quiet_ms;
static unsigned int settle_reports;

/** How much work after the report is worth reporting again. */
#define SETTLE_BUSY_MS 500
/** How long the scheduler must be quiet before the page has settled. */
#define SETTLE_QUIET_MS 3000
/** The most follow-up reports one page gets, so a busy page cannot
 * fill the log with them. */
#define SETTLE_REPORTS_MAX 6
/** How much work without a quiet spell is reported anyway (VitaSurf).
 * A Home Assistant dashboard worked for five minutes after it had
 * loaded, never quiet for three seconds, and crashed with none of it in
 * a report. */
#define SETTLE_BUSY_REPORT_MS 60000

void vita_input_settled(unsigned int sched_ms, unsigned int span_ms)
{
	page_seen_us = sceKernelGetProcessTimeWide();
	if (sched_ms > span_ms / 10) {
		page_worked_us = page_seen_us;
	}
	if (settle_watching == false || the_gw == NULL) {
		return;
	}

	/* a tenth of a second of scheduler in a second is work, not idle */
	if (sched_ms > span_ms / 10) {
		settle_busy_ms += sched_ms;
		settle_quiet_ms = 0;
		if (settle_busy_ms < SETTLE_BUSY_REPORT_MS) {
			return;
		}
		vita_log("page: still working, %u ms of it since the last "
			 "report without a quiet spell; the page so far:",
			 settle_busy_ms);
		settle_busy_ms = 0;
		if (++settle_reports >= SETTLE_REPORTS_MAX) {
			settle_watching = false;
		}
		vita_input_report_page(the_gw, page_started_us == 0 ? 0 :
				(unsigned int)((sceKernelGetProcessTimeWide() -
						page_started_us) / 1000));
		return;
	}

	settle_quiet_ms += span_ms;
	if (settle_quiet_ms < SETTLE_QUIET_MS) {
		return;
	}

	settle_quiet_ms = 0;
	if (settle_busy_ms < SETTLE_BUSY_MS) {
		/* nothing happened worth another report; stop watching */
		settle_watching = false;
		return;
	}

	vita_log("page: and then %u ms more work after it had loaded, "
		 "which the figures above do not include; what follows is "
		 "the page as it settled", settle_busy_ms);
	settle_busy_ms = 0;
	if (++settle_reports >= SETTLE_REPORTS_MAX) {
		settle_watching = false;
	}
	/* the counters have run since the page started, so the span they
	 * are measured against is the whole of it */
	vita_input_report_page(the_gw, page_started_us == 0 ? 0 :
			(unsigned int)((sceKernelGetProcessTimeWide() -
					page_started_us) / 1000));
}

void vita_input_load_finished(struct gui_window *gw)
{
	nsurl *url = NULL;
	unsigned int ms;

	/* a page opened it for what turned out to be a download: there is
	   nothing to show in it */
	if (gw->bw != NULL && gw->bw->opener_id != 0 &&
	    gw->bw->current_content == NULL &&
	    gw->bw->loading_content == NULL) {
		vita_window_close(gw);
	}
	if (gw != the_gw || load_started_us == 0) {
		return;
	}
	/*
	 * The page being left stopped, with the next one still loading
	 * (VitaSurf): its fetches end when the window goes elsewhere, and
	 * that clears the window's busy flag while the new load runs on. A
	 * site test took it for the new site's end, and the Guardian
	 * "loaded in 94 ms" while it was still loading. The new page's
	 * own end comes as another stop.
	 */
	if (gw->bw != NULL && gw->bw->loading_content != NULL) {
		return;
	}
	ms = (unsigned int)((sceKernelGetProcessTimeWide() - load_started_us) / 1000);
	page_started_us = load_started_us;
	load_started_us = 0;
	settle_watching = true;
	settle_busy_ms = 0;
	settle_quiet_ms = 0;
	settle_reports = 0;
	/* a LiveArea close never reaches gui_quit, so save as we go */
	vita_menu_autosave(false);
	if (load_url != NULL && gw->bw->current_content == load_from_content) {
		/* stopped before it was shown: the figures are its own */
		vita_log("page: %s was stopped after %u ms, before it was "
			 "shown; the figures are its own", nsurl_access(load_url),
			 ms);
	} else if (browser_window_get_url(gw->bw, false, &url) == NSERROR_OK &&
		   url != NULL) {
		vita_log("page: %s loaded in %u ms", nsurl_access(url), ms);
		if (load_event_ms != 0 && load_event_ms + 100 < ms)
			vita_log("page: its load event came at %u ms, and it "
				 "went on loading after it", load_event_ms);
	}
	if (load_url != NULL) {
		nsurl_unref(load_url);
		load_url = NULL;
	}
	vita_input_report_page(gw, ms);
	/* after the report, so a site test's line follows its figures */
	vita_sitetest_load_finished(url != NULL ? nsurl_access(url) : NULL, ms);
	if (url != NULL) {
		nsurl_unref(url);
	}
}

/* The figures for the page as it stands, written when it loads and
 * again if it keeps working afterwards (VitaSurf). */
void vita_input_report_page(struct gui_window *gw, unsigned int ms)
{
	nsurl *url = NULL;

	if (gw == NULL) {
		return;
	}
	if (browser_window_get_url(gw->bw, false, &url) == NSERROR_OK && url != NULL) {
		dump_layout(gw, false);
		{
			/*
			 * Say what is left over as well as what was
			 * measured. A load of ninety-six seconds once
			 * reported half a second of work, all of it in
			 * the parse and the layout, and there was no way
			 * to tell from the log whether the rest went on
			 * the network, on script run from a timer, or
			 * somewhere nobody had thought to look. An
			 * unaccounted figure cannot hide.
			 *
			 * The figures overlap: a script run by a <script>
			 * element runs during the parse and is counted in
			 * both, so what is left over is a floor, not an
			 * exact number.
			 */
			unsigned int seen = vitasurf_ms_html_parse +
				vitasurf_ms_css + vitasurf_ms_image +
				vitasurf_ms_boxes + vitasurf_ms_layout +
				vitasurf_ms_script + vitasurf_ms_draw +
				vitasurf_ms_teardown + vitasurf_ms_prelude;

			vita_log("page: of that, html parse %u ms, css %u ms, "
				 "images %u ms, boxes and styles %u ms, "
				 "layout %u ms, script %u ms",
				 vitasurf_ms_html_parse, vitasurf_ms_css,
				 vitasurf_ms_image, vitasurf_ms_boxes,
				 vitasurf_ms_layout, vitasurf_ms_script);
			vita_log("page: %u style sheets were parsed, %u KB, "
				 "and %u were taken already parsed from the "
				 "memory cache, %u from an early style read "
				 "and %u from another sheet of the same text",
				 vitasurf_css_parsed, vitasurf_css_parsed_kb,
				 vitasurf_css_reused,
				 vitasurf_css_adopted - vitasurf_css_shared,
				 vitasurf_css_shared);
			vita_log("page: script %u ms is %u ms in script "
				 "elements (%u ms compiling or reading them, "
				 "%u ms running them, %u ms after, of which "
				 "%u ms freeing the result), "
				 "%u ms in %u timers, %u ms in %u "
				 "events, %u ms in %u fetch callbacks",
				 vitasurf_ms_script, vitasurf_ms_js_page,
				 vitasurf_ms_js_compile, vitasurf_ms_js_run,
				 vitasurf_ms_js_after, vitasurf_ms_js_free,
				 vitasurf_ms_js_timer, vitasurf_js_timers,
				 vitasurf_ms_js_event, vitasurf_js_events,
				 vitasurf_ms_js_xhr, vitasurf_js_xhrs);
			vita_log("page: and %u promise jobs after those, "
				 "costing %u ms, the longest %u ms, which "
				 "the script figure does not include; %u of "
				 "them took 5 ms or more and account for "
				 "%u ms",
				 vitasurf_js_jobs, vitasurf_ms_js_jobs,
				 vitasurf_ms_js_job_max,
				 vitasurf_js_jobs_slow,
				 vitasurf_ms_js_jobs_slow);
			vita_log("page: the jobs themselves are %u ms of "
				 "that, so %u ms is the drain loop around "
				 "them",
				 vitasurf_ms_js_jobs_sum,
				 vitasurf_ms_js_jobs >
					vitasurf_ms_js_jobs_sum ?
					vitasurf_ms_js_jobs -
						vitasurf_ms_js_jobs_sum : 0);
			vita_log("page: the longest job asked the tree %u "
				 "times, made %u tree edits, %u attribute "
				 "sets, %u computed style reads and parsed "
				 "%u bytes of HTML",
				 vitasurf_job_max_finds,
				 vitasurf_job_max_edits,
				 vitasurf_job_max_attrs,
				 vitasurf_job_max_styles,
				 vitasurf_job_max_html);
			vita_log("page: over the whole page that is %u tree "
				 "edits, %u attribute sets, %u computed "
				 "style reads and %u innerHTML sets of %u "
				 "bytes",
				 vitasurf_js_dom_edits,
				 vitasurf_js_attr_sets,
				 vitasurf_js_style_reads,
				 vitasurf_js_html_sets,
				 vitasurf_js_html_bytes);
			vita_log("page: those innerHTML sets were %u ms "
				 "parsing, %u ms emptying the target and "
				 "%u ms moving the nodes in; setAttribute "
				 "cost %u ms and the tree edits %u ms",
				 vitasurf_ms_html_js_parse,
				 vitasurf_ms_html_js_empty,
				 vitasurf_ms_html_js_move,
				 vitasurf_ms_js_attr_time,
				 vitasurf_ms_js_edit_time);
			vita_log("page: the longest timer was '%s' at %u ms; "
				 "%u of the %u ran 50 ms or more and account "
				 "for %u ms",
				 vitasurf_js_timer_max_name[0] != '\0' ?
					vitasurf_js_timer_max_name : "?",
				 vitasurf_ms_js_timer_max,
				 vitasurf_js_timers_slow, vitasurf_js_timers,
				 vitasurf_ms_js_timers_slow);
			vita_log("page: JavaScript was handed a node %u "
				 "times, costing %u ms; %u were already "
				 "wrapped, found after %u chain steps in all "
				 "(%u a look-up)",
				 vitasurf_js_node_wraps, vitasurf_ms_js_wrap,
				 vitasurf_js_wrap_hits,
				 vitasurf_js_wrap_steps,
				 vitasurf_js_node_wraps ?
					vitasurf_js_wrap_steps /
						vitasurf_js_node_wraps : 0);
			vita_log("page: it read an attribute %u times for "
				 "%u ms; the longest job did %u of the "
				 "wraps and %u of the reads",
				 vitasurf_js_attr_gets,
				 vitasurf_ms_js_attr_get_time,
				 vitasurf_job_max_wraps,
				 vitasurf_job_max_attr_gets);
			vita_log("page: el.attributes was built %u times, "
				 "%u attributes in all",
				 vitasurf_js_attr_maps,
				 vitasurf_js_attr_map_items);
			vita_log("page: childNodes was rebuilt %u times for "
				 "%u children in all (%u a list), costing "
				 "%u ms; the siblings and parents were "
				 "walked %u times for %u ms",
				 vitasurf_js_childnodes,
				 vitasurf_js_childnodes_items,
				 vitasurf_js_childnodes ?
					vitasurf_js_childnodes_items /
						vitasurf_js_childnodes : 0,
				 vitasurf_ms_js_childnodes,
				 vitasurf_js_tree_reads,
				 vitasurf_ms_js_tree_reads);
			vita_log("page: the longest job did %u of those "
				 "rebuilds and %u of those walks",
				 vitasurf_job_max_childnodes,
				 vitasurf_job_max_tree_reads);
			vita_log("page: the bindings were entered %u times "
				 "in all, %u of them in the longest job; it "
				 "read textContent %u times for %u ms and "
				 "cloned a node %u times for %u ms",
				 vitasurf_js_binding_calls,
				 vitasurf_job_max_bindings,
				 vitasurf_js_text_reads,
				 vitasurf_ms_js_text_reads,
				 vitasurf_js_clones, vitasurf_ms_js_clones);
			vita_log("page: the drain ran %u times, %u ms of it "
				 "was the call that found nothing left, and "
				 "%u jobs threw, costing %u ms",
				 vitasurf_js_drains,
				 vitasurf_ms_js_drain_tail,
				 vitasurf_js_jobs_threw,
				 vitasurf_ms_js_jobs_threw);
			vita_log("page: the budget stopped %u more jobs, "
				 "costing %u ms; the longest drain was %u "
				 "ms over %u jobs",
				 vitasurf_js_jobs_budget,
				 vitasurf_ms_js_jobs_budget,
				 vitasurf_ms_js_drain_max,
				 vitasurf_js_drain_max_jobs);
			vita_log("page: the page asked the tree for elements "
				 "%u times, costing %u ms",
				 vitasurf_js_finds, vitasurf_ms_js_finds);
			vita_log("page: it used a selector %u times, parsing "
				 "it %u of them and taking it from the cache "
				 "the other %u",
				 vitasurf_js_selector_compiles +
					vitasurf_js_selector_hits,
				 vitasurf_js_selector_compiles,
				 vitasurf_js_selector_hits);
			vita_log("page: by call, querySelectorAll %u, "
				 "querySelector %u, matches %u, closest %u "
				 "(%u of them a bare tag walked in C) over "
				 "%u ancestors",
				 vitasurf_js_sel_all, vitasurf_js_sel_one,
				 vitasurf_js_sel_matches,
				 vitasurf_js_sel_closest,
				 vitasurf_js_sel_closest_native,
				 vitasurf_js_sel_closest_steps);
			vita_log("page: %u of those calls were a bare tag "
				 "answered in C, visiting %u elements",
				 vitasurf_js_sel_tag_fast,
				 vitasurf_js_sel_tag_visits);
			{
				vita_log("page: through script, style sheet "
					 "parses and box building, transfers "
					 "were pumped %u times for %u ms, "
					 "holding %u KB for later (%u KB at "
					 "most at once) and pausing %u times "
					 "for room; %u transfers ended there "
					 "and gave their slots to queued "
					 "fetches at once",
					 vitasurf_curl_pumps,
					 vitasurf_curl_pump_ms,
					 vitasurf_curl_held_kb,
					 vitasurf_curl_held_max_kb,
					 vitasurf_curl_held_pauses,
					 vitasurf_curl_pump_ended);
			}
			vita_log("page: %u bare tag queries were answered "
				 "from the tag names under their element, "
				 "gathered %u times over %u elements; %u "
				 "selector strings were found by address",
				 vitasurf_js_sel_tag_absent,
				 vitasurf_js_sel_tag_sets,
				 vitasurf_js_sel_tag_set_visits,
				 vitasurf_js_sel_recent_hits);
			vita_log("page: boxes and styles %u ms covered %u "
				 "elements, %u ms of it selecting their "
				 "styles and %u ms parsing the style "
				 "attribute on %u of them (%u taken "
				 "already parsed)",
				 vitasurf_ms_boxes, vitasurf_box_elements,
				 vitasurf_ms_select,
				 vitasurf_ms_inline_style,
				 vitasurf_inline_styles,
				 vitasurf_inline_styles_kept);
			{
				extern unsigned int css_select_calls;
				extern unsigned int css_select_sheets_seen;
				extern unsigned int
					css_select_selectors_considered;
				extern unsigned int css_select_from_element;
				extern unsigned int css_select_from_class;
				extern unsigned int css_select_from_id;
				extern unsigned int css_select_from_universal;
				extern unsigned int css_hash_in_element;
				extern unsigned int css_hash_in_class;
				extern unsigned int css_hash_in_id;
				extern unsigned int css_hash_in_universal;
				extern unsigned int css_hash_uni_attribute;
				extern unsigned int css_hash_uni_pseudo_class;
				extern unsigned int
					css_hash_uni_pseudo_element;
				extern unsigned int css_hash_uni_plain;
				extern unsigned int css_select_steps_element;
				extern unsigned int css_select_steps_class;
				extern unsigned int css_select_steps_id;
				extern unsigned int css_select_steps_universal;
				extern unsigned int css_select_steps_attr;
				extern unsigned int css_select_sheets_empty;
				extern unsigned int css_select_index_builds;
				extern unsigned int css_select_index_entries;
				extern unsigned int css_select_index_bytes;
				extern unsigned int css_select_index_sheets;
				extern unsigned int css_select_index_failed;
				extern unsigned int css_custom_sets;
				extern unsigned int css_custom_owns;
				extern unsigned int css_custom_max_count;
				extern unsigned int css_custom_gets;
				extern unsigned int css_custom_get_steps;
				extern unsigned int css_deferred_compiles;
				extern unsigned int css_deferred_cache_hits;
				extern unsigned int css_select_from_attr;
				extern unsigned int css_hash_in_attr;
				extern unsigned int css_hash_uni_unnamed;
				extern unsigned int
					css_select_cand_details_failed;
				extern unsigned int
					css_select_cand_comb_failed;
				extern unsigned int css_select_cand_matched;
				extern unsigned int
					css_select_refused_by_attribute;
				extern unsigned int
					css_select_refused_by_pseudo_class;
				extern unsigned int
					css_select_refused_by_pseudo_element;
				extern unsigned int
					css_select_refused_by_other;
				extern unsigned int css_select_pseudo_dynamic;
				extern unsigned int css_select_pseudo_structural;
				extern unsigned int css_select_pseudo_form;
				extern unsigned int css_select_pseudo_has;
				extern unsigned int css_select_pseudo_other;
				extern unsigned int css_select_refused_negated;

				vita_log("page: building those boxes was %u ms in "
				 "the elements and %u ms in %u text nodes, "
				 "with %u ms of the elements in %u special "
				 "ones",
				 vitasurf_ms_box_element, vitasurf_ms_box_text,
				 vitasurf_box_texts, vitasurf_ms_box_special,
				 vitasurf_box_specials);
			vita_log("page: the %u layout passes took %u ms, the "
				 "longest %u ms; %u of them ran 100 ms or "
				 "more and account for %u ms",
				 vitasurf_layout_runs, vitasurf_ms_layout,
				 vitasurf_ms_layout_max, vitasurf_layout_slow,
				 vitasurf_ms_layout_slow);
			vita_log("page: %u objects became ready and %u of "
				 "them laid the page out again",
				 vitasurf_object_ready,
				 vitasurf_object_reformats);
			vita_log("page: %u images converted for %u ms, the "
				 "dearest %u ms, %u kpixels decoded in all",
				 vitasurf_images_converted, vitasurf_ms_image,
				 vitasurf_ms_image_max,
				 vitasurf_image_kpixels);
			vita_log("page: selection ran %u times, "
					 "looked in %u indexes, skipped %u more "
					 "that held nothing, and considered "
					 "%u selectors",
					 css_select_calls,
					 css_select_sheets_seen,
					 css_select_sheets_empty,
					 css_select_selectors_considered);
			vita_log("page: the index was built %u times for "
					 "%u ms in all, %u of them failing; the "
					 "last holds %u rules from %u sheets in "
					 "%u KB",
					 vitasurf_css_index_builds,
					 vitasurf_ms_css_index,
					 css_select_index_failed,
					 css_select_index_entries,
					 css_select_index_sheets,
					 css_select_index_bytes / 1024);
			vita_log("page: %u imports compiled inside the "
					 "loader, %u KB in %u ms, and %u read "
					 "from the cache, %u KB in %u ms; %u "
					 "module scripts were parsed as classic "
					 "scripts first, %u KB, throwing away "
					 "%u ms, and %u compiled as modules "
					 "at once, their element saying so",
					 vitasurf_js_import_compiles,
					 vitasurf_js_import_kb,
					 vitasurf_ms_js_import_compile,
					 vitasurf_js_import_cache_hits,
					 vitasurf_js_import_cached_kb,
					 vitasurf_ms_js_import_cached,
					 vitasurf_js_reparses,
					 vitasurf_js_reparse_kb,
					 vitasurf_ms_js_reparse,
					 vitasurf_js_module_first);
			if (precompile_stats_log != NULL)
				precompile_stats_log();
			{
				extern unsigned int css_select_us_setup;
				extern unsigned int css_select_us_match;
				extern unsigned int css_select_us_deferred;
				extern unsigned int css_select_us_finish;
				extern unsigned int css_select_shared;
				extern unsigned int css_select_share_candidates;
				extern unsigned int css_select_share_tainted;
				extern unsigned int css_select_share_position;
				extern unsigned int css_select_share_class_attr;
				extern unsigned int css_compose_cache_hits;
				extern unsigned int css_compose_cache_misses;

				vita_log("page: selecting, by phase: setting up "
					 "%u ms, matching rules %u ms, held-over "
					 "declarations %u ms, finishing the style "
					 "%u ms; %u elements shared a sibling's "
					 "style; composing with the parent %u ms",
					 css_select_us_setup / 1000,
					 css_select_us_match / 1000,
					 css_select_us_deferred / 1000,
					 css_select_us_finish / 1000,
					 css_select_shared,
					 vitasurf_us_compose / 1000);
				vita_log("page: sharing looked at %u siblings; "
					 "%u were tainted by a rule, %u answered "
					 "a test of itself differently and %u "
					 "had a different class attribute",
					 css_select_share_candidates,
					 css_select_share_tainted,
					 css_select_share_position,
					 css_select_share_class_attr);
				vita_log("page: composing took %u styles from "
					 "the ones kept and composed %u",
					 css_compose_cache_hits,
					 css_compose_cache_misses);
			}
			vita_log("page: %u mutations went to the page's "
					 "observers and %u more were wanted by none "
					 "and never reached JavaScript",
					 vitasurf_js_mutations_told,
					 vitasurf_js_mutations_skipped);
			vita_log("page: %u KB of bytecode was serialised "
					 "for the card in %u ms, to be written "
					 "once script is quiet",
					 vitasurf_js_bc_queued_kb,
					 vitasurf_ms_js_bc_serialise);
			vita_log("page: variables were set %u times on %u "
					 "elements, the most on one being %u; "
					 "var() looked one up %u times over %u "
					 "steps, and %u declarations were "
					 "compiled, %u of them from the cache",
					 css_custom_sets, css_custom_owns,
					 css_custom_max_count, css_custom_gets,
					 css_custom_get_steps,
					 css_deferred_compiles,
					 css_deferred_cache_hits);
				vita_log("page: those came from %u element, "
					 "%u class, %u id and %u universal "
					 "rules",
					 css_select_from_element,
					 css_select_from_class,
					 css_select_from_id,
					 css_select_from_universal);
				vita_log("page: the sheets filed %u rules by "
					 "element, %u by class, %u by id and "
					 "%u as universal",
					 css_hash_in_element, css_hash_in_class,
					 css_hash_in_id, css_hash_in_universal);
				vita_log("page: finding them walked %u "
					 "element, %u class, %u id and %u "
					 "universal chain entries",
					 css_select_steps_element,
					 css_select_steps_class,
					 css_select_steps_id,
					 css_select_steps_universal);
				vita_log("page: and %u entries in the %u "
					 "rules filed by attribute, for %u "
					 "candidates",
					 css_select_steps_attr,
					 css_hash_in_attr,
					 css_select_from_attr);
				vita_log("page: of the universal ones %u lead "
					 "with an attribute, %u with a "
					 "pseudo-class, %u with a "
					 "pseudo-element and %u with nothing",
					 css_hash_uni_attribute,
					 css_hash_uni_pseudo_class,
					 css_hash_uni_pseudo_element,
					 css_hash_uni_plain);
				{
					/* and which pseudo-class they are,
					 * since that decides what can be
					 * done about them (VitaSurf) */
					struct css_hash_uni_name {
						struct lwc_string_s *name;
						unsigned int count;
					};
					extern struct css_hash_uni_name
						css_hash_uni_names[12];
					unsigned int k;

					for (k = 0; k < 12; k++) {
						if (css_hash_uni_names[k].name
								== NULL) {
							break;
						}
						vita_log("page:   :%s filed "
							 "%u times",
							 lwc_string_data(
							 css_hash_uni_names[k]
								.name),
							 css_hash_uni_names[k]
								.count);
					}
					if (css_hash_uni_unnamed != 0) {
						vita_log("page:   and %u "
							 "more with other "
							 "names",
							 css_hash_uni_unnamed);
					}
				}
				vita_log("page: of those candidates %u were "
					 "refused on their own compound, %u "
					 "walking their combinators, and %u "
					 "matched",
					 css_select_cand_details_failed,
					 css_select_cand_comb_failed,
					 css_select_cand_matched);
				vita_log("page: the compound ones were "
					 "refused by %u attribute, %u "
					 "pseudo-class, %u pseudo-element and "
					 "%u other details",
					 css_select_refused_by_attribute,
					 css_select_refused_by_pseudo_class,
					 css_select_refused_by_pseudo_element,
					 css_select_refused_by_other);
				vita_log("page: the pseudo-class ones were "
					 "%u dynamic, %u structural, %u form, "
					 "%u :has and %u other; %u refusals "
					 "of any kind were negated",
					 css_select_pseudo_dynamic,
					 css_select_pseudo_structural,
					 css_select_pseudo_form,
					 css_select_pseudo_has,
					 css_select_pseudo_other,
					 css_select_refused_negated);
				{
					/* name the "other" ones (VitaSurf) */
					struct css_select_pseudo_name {
						struct lwc_string_s *name;
						unsigned int count;
					};
					extern struct css_select_pseudo_name
						css_select_pseudo_names[8];
					extern unsigned int
						css_select_pseudo_unnamed;
					unsigned k;

					for (k = 0; k < 8; k++) {
						const char *nm;

						if (css_select_pseudo_names[k].name == NULL)
							break;
						nm = lwc_string_data(
							css_select_pseudo_names[k].name);
						vita_log("page:   :%s refused "
							 "%u times", nm,
							 css_select_pseudo_names[k].count);
					}
					if (css_select_pseudo_unnamed != 0)
						vita_log("page:   and %u more "
							 "with no room to "
							 "name them",
							 css_select_pseudo_unnamed);
				}
			}
			vita_log("page: attribute selectors asked for a name "
				 "%u times, interning it %u of them",
				 vitasurf_attr_interned_hits +
					vitasurf_attr_interned_misses,
				 vitasurf_attr_interned_misses);
			vita_log("page: the scheduler ran %u callbacks for "
				 "%u ms, the longest %u ms",
				 vitasurf_sched_calls, vitasurf_ms_sched,
				 vitasurf_ms_sched_max);
			vita_log("page: laid out %u times, measuring text "
				 "%u times over %u characters, %u ms of it "
				 "inside the font engine",
				 vitasurf_layout_runs, vitasurf_font_calls,
				 vitasurf_font_chars,
				 vitasurf_us_font / 1000);
			/* a glyph drawn is looked up too, so the lookups can
			   cost more than the measuring they are part of */
			if (vitasurf_us_lookup <= vitasurf_us_font)
				vita_log("page: %u of those characters reached "
					 "FreeType, costing %u ms; the other "
					 "%u ms is our own code around it",
					 vitasurf_font_lookups,
					 vitasurf_us_lookup / 1000,
					 (vitasurf_us_font -
					  vitasurf_us_lookup) / 1000);
			else
				vita_log("page: %u characters reached FreeType "
					 "while measuring and drawing, costing "
					 "%u ms",
					 vitasurf_font_lookups,
					 vitasurf_us_lookup / 1000);
			vita_log("page: and drawing %u ms, tearing the last "
				 "page's script down %u ms, our own "
				 "JavaScript %u ms",
				 vitasurf_ms_draw, vitasurf_ms_teardown,
				 vitasurf_ms_prelude);
			if (seen > ms) {
				vita_log("page: the figures above overlap, so "
					 "nothing is left to account for");
			} else {
				vita_log("page: at least %u ms unaccounted "
					 "(network waits, and work nothing "
					 "measures yet)", ms - seen);
			}
		}
		vita_log("page: images %u asked for, %u decoded, %u failed",
			 vitasurf_images_asked, vitasurf_images_done,
			 vitasurf_images_failed);
		if (vitasurf_net_transfers > 0) {
			vita_log("net: %u transfers, %u KB, %u of them "
				 "over HTTP/2; %u new connections "
				 "(%u ms connecting), %u TLS handshakes (%u ms "
				 "in all, longest %u ms)",
				 vitasurf_net_transfers, vitasurf_net_kb,
				 vitasurf_net_h2,
				 vitasurf_net_connections,
				 vitasurf_ms_net_connect,
				 vitasurf_net_handshakes,
				 vitasurf_ms_net_tls,
				 vitasurf_ms_net_tls_max);
			vita_log("net: waiting for the first byte %u ms in all "
				 "(longest %u ms), receiving %u ms (longest "
				 "%u ms); these overlap, so they are not "
				 "shares of the load",
				 vitasurf_ms_net_first_byte,
				 vitasurf_ms_net_first_byte_max,
				 vitasurf_ms_net_body,
				 vitasurf_ms_net_body_max);
		}
		if (vitasurf_net_tls_chacha + vitasurf_net_tls_aes +
		    vitasurf_net_tls_other > 0) {
			vita_log("net: new TLS connections agreed ChaCha20 "
				 "%u, AES %u, other %u (ChaCha20 is the "
				 "faster on the Vita)",
				 vitasurf_net_tls_chacha, vitasurf_net_tls_aes,
				 vitasurf_net_tls_other);
		}
		if (vitasurf_fetches_shared > 0) {
			vita_log("net: %u uses of an address the page had "
				 "fetched already joined that fetch, the "
				 "cache being off",
				 vitasurf_fetches_shared);
		}
		if (vitasurf_net_polls > 0 && vitasurf_net_threaded) {
			vita_log("net: the fetcher was polled %u times for "
				 "%u ms; curl, on a thread of its own, made %u "
				 "passes over its transfers, %u ms of them "
				 "running (not waiting on its sockets), %u "
				 "running on average at the polls",
				 vitasurf_net_polls,
				 vitasurf_us_net_poll / 1000,
				 vitasurf_net_thread_passes,
				 vitasurf_us_net_perform / 1000,
				 vitasurf_net_poll_running /
				 vitasurf_net_polls);
		} else if (vitasurf_net_polls > 0) {
			vita_log("net: the fetcher was polled %u times for "
				 "%u ms, %u ms of it in curl's pass over its "
				 "transfers, %u running on average",
				 vitasurf_net_polls,
				 vitasurf_us_net_poll / 1000,
				 vitasurf_us_net_perform / 1000,
				 vitasurf_net_poll_running /
				 vitasurf_net_polls);
		}
		if (vitasurf_net_queued > 0) {
			vita_log("net: %u fetches waited for a free slot in "
				 "NetSurf's queue, %u ms in all, longest %u ms",
				 vitasurf_net_queued, vitasurf_ms_net_queue,
				 vitasurf_ms_net_queue_max);
		}
		{
			struct hlcache_size_report r;

			hlcache_size_report(&r);
			vita_log("cache: %u contents, %u KB (css %u in %u, "
				 "html %u in %u, image %u in %u, other %u in %u)",
				 r.count, r.total_bytes / 1024,
				 r.css_bytes / 1024, r.css_count,
				 r.html_bytes / 1024, r.html_count,
				 r.image_bytes / 1024, r.image_count,
				 r.other_bytes / 1024, r.other_count);
			vita_log("cache: %u of those have no users, %u KB",
				 r.unused_count, r.unused_bytes / 1024);
		}
		if (html_dynamic_report != NULL) {
			html_dynamic_report();
		}
		if (html_memory_report != NULL) {
			html_memory_report();
		}
		if (vita_js_report_profile != NULL) {
			vita_js_report_profile();
		}
		nsurl_unref(url);
	} else {
		vita_log("page: loaded in %u ms", ms);
	}

	check_loaded(gw);
	if (page_buttons && gw == the_gw && gw->bw != NULL) {
		vita_js_gamepad(gw->bw, true);
	}
}

/*
 * After a suspend the network connections are gone. A page that was
 * still loading cannot finish on them, so it is fetched again rather
 * than left to time out; a page that had finished is left alone.
 *
 * This runs on every tick, not every half second: the resume event
 * sits in the queue from the moment the application wakes, and a
 * build 414 log shows a page the user loaded right after waking being
 * stopped when the event was read 300 ms later, leaving nothing on
 * screen. Read at once, the event can only ever find the loads that
 * were under way before the suspend.
 */
static void check_resume(void)
{
	if (!vita_platform_poll_resume()) {
		return;
	}
	vita_log("resume: application resumed from suspend");
	vita_net_log_state();
	if (the_gw != NULL && the_gw->bw != NULL) {
		if (browser_window_stop_available(the_gw->bw)) {
			vita_log("resume: the page was still loading, "
				 "fetching it again");
			browser_window_reload(the_gw->bw, false);
		} else {
			vita_log("resume: the page had finished, left as it "
				 "is");
		}
	}
	vita_log_memory("resume");
}

/* ------------------------------------------------------------------------ */
/* Drags the page is told of (VitaSurf)                                     */

/*
 * A press, its moves and its release, handed to the page as Chrome
 * hands them (html_page_drag): a slider the page draws itself follows
 * a finger or the held button, where the finger had only scrolled and
 * Cross had pressed and released at once.
 *
 * A finger's drag is the page's when it cancels touchstart or its first
 * touchmove, or touch-action on the element forbids panning the way the
 * finger went; otherwise the page scrolls and is sent pointercancel and
 * touchcancel. A tap is still a tap.
 *
 * In pointer mode, or with nothing focused, Cross is the pointer's
 * button: held, the right stick drags whatever it pressed; let go where
 * it went down, it is a click as before.
 */
#define PRESS_MOVED_PX 6

static struct {
	bool live;		/**< Cross is down on the page */
	bool moved;		/**< and the pointer has gone from where */
	int x0, y0;		/**< it went down, screen pixels */
	int x, y;		/**< where it last went, on the page */
} press_drag;

/** Screen pixels to the page's own; false if not over the page. */
static bool screen_to_page(int x, int y, int *px, int *py)
{
	int ax, ay, sx, sy, vw, vh;
	float scale;

	if (the_gw == NULL || the_gw->browser == NULL) {
		return false;
	}
	ax = fbtk_get_absx(the_gw->browser);
	ay = fbtk_get_absy(the_gw->browser);
	if (x < ax || y < ay || x >= ax + fbtk_get_width(the_gw->browser) ||
	    y >= ay + fbtk_get_height(the_gw->browser)) {
		return false;
	}
	/* and nothing over it there: the on-screen keyboard, a menu */
	if (fbtk_get_widget_at(the_gw->browser, x, y) != the_gw->browser) {
		return false;
	}
	viewport(&sx, &sy, &vw, &vh);
	scale = page_scale();
	*px = (int)((x - ax + sx) / scale);
	*py = (int)((y - ay + sy) / scale);
	return true;
}

static bool pointer_at(int *x, int *y)
{
	nsfb_bbox_t loc;

	if (the_gw == NULL ||
	    !nsfb_cursor_loc_get(fbtk_get_nsfb(the_gw->browser), &loc)) {
		return false;
	}
	*x = loc.x0;
	*y = loc.y0;
	return true;
}

/*
 * The touch screen (VitaSurf), as a phone's browser has it. A finger
 * going down on the page is sent to it at once (pointerdown, touchstart);
 * then one of:
 *
 *   a tap       pointerup and touchend, then, unless the page cancelled
 *               touchend, the mouse's events and a click from a finger,
 *               which follows links and works controls as before;
 *   a drag      the page's when it cancelled touchstart or the first
 *               touchmove or touch-action forbids panning that way, and
 *               otherwise a scroll: of the box under the finger that can
 *               scroll, innermost first, else of the page, held to that
 *               one for the whole drag, and carried on after the finger
 *               lifts at the speed it was going, slowing as a phone's
 *               does; the page is sent pointercancel and touchcancel;
 *   a long press contextmenu after half a second still, and no click;
 *   a pinch     a second finger: the page's touch is cancelled, and the
 *               page is zoomed by how far the fingers moved apart, about
 *               the point between them, when they lift (laying a page out
 *               again takes too long to follow the fingers).
 *
 * A tap anywhere else (the toolbar, the on-screen keyboard, the menu) is
 * the pointer's click there, as before.
 */
#define HOLD_US            500000
#define FLING_MIN_PX_MS    0.15f
#define FLING_STOP_PX_MS   0.02f
#define FLING_TAU_MS       325.0f
#define PINCH_MIN          0.5f
#define PINCH_MAX          3.0f

/** The page's own factor, which the pinch's limits on the user's zoom
 * are multiplied by: a page laid out at the device's width is drawn at
 * 1.5 before any zoom (VitaSurf). */
static float pinch_factor(void)
{
	float z = browser_window_get_zoom(the_gw->bw);
	float s = browser_window_get_scale(the_gw->bw);

	return (z > 0.0f && s > 0.0f) ? s / z : 1.0f;
}

/* how near the page's top or bottom a finger selecting text scrolls it, and
 * by how much a tick */
#define PICK_EDGE 48
#define PICK_STEP 8

enum touch_phase {
	TOUCH_NONE,	/* no finger, or one already dealt with */
	TOUCH_PRESSED,	/* down on the page, not yet moved or held */
	TOUCH_PAGE,	/* the page has the drag */
	TOUCH_SCROLL,	/* the drag scrolls */
	TOUCH_HOLD,	/* held: contextmenu was sent */
	TOUCH_PICK,	/* held on text: the drag selects */
	TOUCH_PINCH,	/* two fingers */
	TOUCH_OFF	/* not on the page: drags scroll, taps click */
};

static struct {
	unsigned id;		/**< the touch it is for */
	enum touch_phase phase;
	unsigned down;		/**< what the press answered */
	int x, y;		/**< where it last went, on the page */
	int sx0, sy0;		/**< where it went down, screen pixels */
	unsigned tap_seq;	/**< the last tap acted on */
	/* the scroll, held to one box or the page for the gesture */
	bool latched, inner;
	float vx, vy;		/**< content pixels per ms */
	uint64_t last_move_us, last_us;
	/* the pinch */
	float d0, s0, s;
	int cx, cy;		/**< between the fingers, screen pixels */
} touch;

static struct {
	bool on;
	float vx, vy;
	float ax, ay;		/**< sub-pixel carry */
	uint64_t last_us;
} fling;

/* the left stick is pushed, and nothing of the browser's has it */
static bool stick_scrolls;

/* Whether the user is scrolling (VitaSurf), for the page's scrollend and
 * scroll snapping, which wait until it is over: called by qjs.c. */
bool vita_input_scrolling(void);
bool vita_input_scrolling(void)
{
	return fling.on || stick_scrolls ||
		(touch.phase != TOUCH_NONE && touch.phase != TOUCH_HOLD);
}

/** Scroll the gesture's box or the page by dx, dy content pixels; true
 * if anything moved. */
static bool touch_scroll(int dx, int dy)
{
	int sx, sy, vw, vh, nx, ny, ax, ay;
	struct rect want;

	if (dx == 0 && dy == 0) {
		return false;
	}
	ax = fbtk_get_absx(the_gw->browser);
	ay = fbtk_get_absy(the_gw->browser);
	viewport(&sx, &sy, &vw, &vh);
	if (!touch.latched || touch.inner) {
		/* a box under where the finger went down, in the page's
		 * scaled coordinates */
		if (browser_window_scroll_at_point(the_gw->bw,
				touch.sx0 - ax + sx, touch.sy0 - ay + sy,
				dx, dy)) {
			touch.latched = true;
			touch.inner = true;
			return true;
		}
		if (touch.latched) {
			return false;	/* the box is at its end */
		}
		touch.latched = true;
		touch.inner = false;
	}
	want.x0 = sx + dx;
	want.y0 = sy + dy;
	if (want.x0 < 0) want.x0 = 0;
	if (want.y0 < 0) want.y0 = 0;
	want.x1 = want.x0;
	want.y1 = want.y0;
	guit->window->set_scroll(the_gw, &want);
	viewport(&nx, &ny, &vw, &vh);
	return nx != sx || ny != sy;
}

/** A tap: on the page, the page's and then a click; elsewhere, the
 * pointer's click there. pressed: the page was sent its press already. */
static void touch_tap(int x, int y, bool pressed)
{
	int px, py;
	unsigned r;

	if (!vita_menu_is_open() && screen_to_page(x, y, &px, &py)) {
		if (!pressed) {
			r = html_page_drag(the_gw->bw, HTML_PAGE_DRAG_DOWN,
					   true, px, py);
			pressed = (r & HTML_PAGE_DRAG_STARTED) != 0;
		}
		if (pressed) {
			r = html_page_drag(the_gw->bw, HTML_PAGE_DRAG_UP,
					   true, px, py);
			if (r & HTML_PAGE_DRAG_CANCELLED) {
				vita_log("input: the page cancelled a tap's "
					 "touchend, so no click");
				return;
			}
			html_page_drag(the_gw->bw, HTML_PAGE_DRAG_TAPPED,
				       true, px, py);
		}
	}
	fbtk_warp_pointer(fbtk, x, y, false);
	click_at_pointer();
}

/** The pinch's end: zoom about the point between the fingers. */
static void pinch_end(void)
{
	int sx, sy, vw, vh, ax, ay;
	float s0 = touch.s0, s1 = touch.s, px, py;
	struct rect want;

	if (s1 < PINCH_MIN * pinch_factor()) s1 = PINCH_MIN * pinch_factor();
	if (s1 > PINCH_MAX * pinch_factor()) s1 = PINCH_MAX * pinch_factor();
	if (s1 / s0 > 0.95f && s1 / s0 < 1.05f) {
		vita_surface_preview_zoom_end(true);
		return;
	}
	/* the pinch's picture stays until the page is drawn again */
	vita_surface_preview_zoom_end(false);
	ax = fbtk_get_absx(the_gw->browser);
	ay = fbtk_get_absy(the_gw->browser);
	viewport(&sx, &sy, &vw, &vh);
	/* the page's point under the fingers stays under them */
	px = (touch.cx - ax + sx) / s0;
	py = (touch.cy - ay + sy) / s0;
	browser_window_set_scale(the_gw->bw, s1, true);
	want.x0 = (int)(px * s1) - (touch.cx - ax);
	want.y0 = (int)(py * s1) - (touch.cy - ay);
	if (want.x0 < 0) want.x0 = 0;
	if (want.y0 < 0) want.y0 = 0;
	want.x1 = want.x0;
	want.y1 = want.y0;
	guit->window->set_scroll(the_gw, &want);
	vita_log("input: pinched to %d%%", (int)(s1 * 100.0f + 0.5f));
}

/** The page's touch ends without a tap: lifted, or taken from it. */
static void touch_release_page(void)
{
	if (touch.phase == TOUCH_PAGE || touch.phase == TOUCH_HOLD ||
	    touch.phase == TOUCH_PRESSED) {
		html_page_drag(the_gw->bw, HTML_PAGE_DRAG_UP, true,
			       touch.x, touch.y);
	}
}

static float distance(int x0, int y0, int x1, int y1)
{
	float dx = (float)(x1 - x0), dy = (float)(y1 - y0);

	return sqrtf(dx * dx + dy * dy);
}

/** The touch screen, once a tick. Takes the drag out of st. */
static void touch_gestures(struct vita_input_state *st)
{
	uint64_t now = sceKernelGetProcessTimeWide();
	/* when the finger did this: before now, while what it did as the
	 * page was busy is still being given */
	uint64_t then = st->touch_now_us;
	bool tapped = st->tap_seq != touch.tap_seq;
	int x, y, ddx = st->drag_dx, ddy = st->drag_dy;
	unsigned r, m;

	st->drag_dx = st->drag_dy = 0;

	/* a menu opened under a finger that was on the page: the page's
	 * touch ends there, as it hears nothing more of it, and what the
	 * finger does next is not the menu's either */
	if (vita_menu_is_open() && touch.phase != TOUCH_NONE &&
	    touch.phase != TOUCH_OFF) {
		if (touch.phase == TOUCH_PINCH) {
			vita_surface_preview_zoom_end(true);
		} else if (touch.phase != TOUCH_SCROLL) {
			html_page_drag(the_gw->bw, HTML_PAGE_DRAG_CANCEL, true,
				       touch.x, touch.y);
		}
		if (touch.phase == TOUCH_PICK) {
			vita_input_select_none();
		}
		touch.phase = TOUCH_NONE;
		fling.on = false;
		if (tapped && st->tap_touch_id == touch.id) {
			touch.tap_seq = st->tap_seq;
			tapped = false;
		}
	}

	/* the finger lifted, or another came down since the last tick */
	if (touch.phase != TOUCH_NONE &&
	    (!st->touching || st->touch_id != touch.id)) {
		bool tap = tapped && st->tap_touch_id == touch.id;

		switch (touch.phase) {
		case TOUCH_PRESSED:
			if (tap) {
				touch_tap(st->tap_x, st->tap_y, true);
			} else {
				touch_release_page();
			}
			break;
		case TOUCH_OFF:
			if (tap) {
				touch_tap(st->tap_x, st->tap_y, false);
			}
			break;
		case TOUCH_PAGE:
		case TOUCH_HOLD:
			touch_release_page();
			break;
		case TOUCH_PICK:
			vita_menu_text_prompt();
			break;
		case TOUCH_SCROLL:
			touch_scroll(-ddx, -ddy);
			ddx = ddy = 0;
			if (then - touch.last_move_us < 100000 &&
			    (fabsf(touch.vx) > FLING_MIN_PX_MS ||
			     fabsf(touch.vy) > FLING_MIN_PX_MS)) {
				fling.on = true;
				fling.vx = touch.vx;
				fling.vy = touch.vy;
				fling.ax = fling.ay = 0;
				fling.last_us = now;
			}
			break;
		case TOUCH_PINCH:
			pinch_end();
			break;
		default:
			break;
		}
		if (tap) {
			touch.tap_seq = st->tap_seq;
			tapped = false;
		}
		touch.phase = TOUCH_NONE;
	}

	/* a tap whose whole touch fell between two ticks */
	if (tapped) {
		touch.tap_seq = st->tap_seq;
		if (st->tap_touch_id != touch.id) {
			touch_tap(st->tap_x, st->tap_y, false);
		}
	}

	/* a new finger */
	if (st->touching && st->touch_id != touch.id) {
		touch.id = st->touch_id;
		touch.phase = TOUCH_OFF;
		touch.latched = false;
		touch.vx = touch.vy = 0;
		touch.last_us = touch.last_move_us = then;
		touch.sx0 = st->touch_start_x;
		touch.sy0 = st->touch_start_y;
		fling.on = false;
		if (!vita_menu_is_open() &&
		    screen_to_page(st->touch_start_x, st->touch_start_y,
				   &x, &y)) {
			r = html_page_drag(the_gw->bw, HTML_PAGE_DRAG_DOWN,
					   true, x, y);
			if (r & HTML_PAGE_DRAG_STARTED) {
				touch.phase = TOUCH_PRESSED;
				touch.down = r;
				touch.x = x;
				touch.y = y;
			}
		}
	}

	/* a second finger: a pinch, unless the page has the touch */
	if (st->touching && st->touch2 && touch.phase != TOUCH_PAGE &&
	    touch.phase != TOUCH_PICK && touch.phase != TOUCH_PINCH && touch.phase != TOUCH_NONE) {
		if (touch.phase == TOUCH_PRESSED || touch.phase == TOUCH_HOLD) {
			html_page_drag(the_gw->bw, HTML_PAGE_DRAG_CANCEL, true,
				       touch.x, touch.y);
		}
		touch.phase = TOUCH_PINCH;
		touch.d0 = distance(st->touch_x, st->touch_y,
				    st->touch2_x, st->touch2_y);
		if (touch.d0 < 1.0f) touch.d0 = 1.0f;
		touch.s0 = touch.s = page_scale();
		fling.on = false;
	}

	switch (touch.phase) {
	case TOUCH_PINCH:
		if (st->touch2) {
			float s;
			int ax = fbtk_get_absx(the_gw->browser);
			int ay = fbtk_get_absy(the_gw->browser);

			touch.s = touch.s0 * distance(st->touch_x, st->touch_y,
					st->touch2_x, st->touch2_y) / touch.d0;
			touch.cx = (st->touch_x + st->touch2_x) / 2;
			touch.cy = (st->touch_y + st->touch2_y) / 2;
			/* the picture follows the fingers at once; the page
			 * is laid out at the new scale when they lift */
			s = touch.s;
			if (s < PINCH_MIN * pinch_factor())
				s = PINCH_MIN * pinch_factor();
			if (s > PINCH_MAX * pinch_factor())
				s = PINCH_MAX * pinch_factor();
			vita_surface_preview_zoom(s / touch.s0, touch.cx,
					touch.cy, ax, ay,
					ax + fbtk_get_width(the_gw->browser),
					ay + fbtk_get_height(the_gw->browser));
		}
		return;
	case TOUCH_PRESSED:
		if (st->dragging &&
		    screen_to_page(st->touch_x, st->touch_y, &x, &y)) {
			bool across = abs(st->touch_x - st->touch_start_x) >
				      abs(st->touch_y - st->touch_start_y);

			m = html_page_drag(the_gw->bw, HTML_PAGE_DRAG_MOVE,
					   true, x, y);
			touch.x = x;
			touch.y = y;
			if (((touch.down | m) & HTML_PAGE_DRAG_CANCELLED) ||
			    (touch.down & (across ? HTML_PAGE_DRAG_NO_PAN_X :
					   HTML_PAGE_DRAG_NO_PAN_Y))) {
				touch.phase = TOUCH_PAGE;
				vita_log("input: the page took a drag (%s)",
					 (touch.down | m) &
					 HTML_PAGE_DRAG_CANCELLED ?
					 "it cancelled the touch" :
					 "touch-action");
				return;
			}
			html_page_drag(the_gw->bw, HTML_PAGE_DRAG_CANCEL, true,
				       x, y);
			touch.phase = TOUCH_SCROLL;
			break;
		}
		if (!st->dragging && st->touching &&
		    then - st->touch_down_us > HOLD_US) {
			r = html_page_drag(the_gw->bw, HTML_PAGE_DRAG_HOLD,
					   true, touch.x, touch.y);
			touch.phase = TOUCH_HOLD;
			vita_log("input: a long press%s",
				 r & HTML_PAGE_DRAG_CANCELLED ?
				 ", which the page took" : "");
			/* on a link or an image, unless the page has a menu
			 * of its own there: what to do with it; and on
			 * text, the word there is selected and more of it
			 * as the finger moves */
			if (!(r & HTML_PAGE_DRAG_CANCELLED) &&
			    !vita_ime_running()) {
				bool link = choose_link(st->touch_start_x,
							st->touch_start_y);
				bool image = vita_input_choose_image(
							st->touch_start_x,
							st->touch_start_y);

				if (link || image) {
					vita_menu_hold_prompt(link, image);
				} else if (html_page_drag(the_gw->bw,
						HTML_PAGE_DRAG_PICK, true,
						touch.x, touch.y) &
						HTML_PAGE_DRAG_PICKED) {
					touch.phase = TOUCH_PICK;
					touch.latched = false;
				}
			}
		}
		return;
	case TOUCH_PICK: {
		/* near the top or the bottom the page goes on under it */
		int top = fbtk_get_absy(the_gw->browser);
		int bottom = top + fbtk_get_height(the_gw->browser);
		int by = st->touch_y < top + PICK_EDGE ? -PICK_STEP :
			 st->touch_y >= bottom - PICK_EDGE ? PICK_STEP : 0;

		if (by != 0 && st->dragging) {
			touch_scroll(0, by);
		}
		if (screen_to_page(st->touch_x, st->touch_y, &x, &y) &&
		    (x != touch.x || y != touch.y)) {
			touch.x = x;
			touch.y = y;
			html_page_drag(the_gw->bw, HTML_PAGE_DRAG_PICK_TO,
				       true, x, y);
		}
		return;
	}
	case TOUCH_PAGE:
	case TOUCH_HOLD:
		if (screen_to_page(st->touch_x, st->touch_y, &x, &y) &&
		    (x != touch.x || y != touch.y)) {
			touch.x = x;
			touch.y = y;
			html_page_drag(the_gw->bw, HTML_PAGE_DRAG_MOVE, true,
				       x, y);
		}
		return;
	case TOUCH_OFF:
		if (!st->dragging || vita_menu_is_open()) {
			return;
		}
		touch.phase = TOUCH_SCROLL;
		break;
	case TOUCH_SCROLL:
		break;
	default:
		/* no finger: the fling, if one is going */
		if (fling.on && vita_menu_is_open()) {
			fling.on = false;
		}
		if (fling.on) {
			float dt = (float)(now - fling.last_us) / 1000.0f;
			float k = expf(-dt / FLING_TAU_MS);
			int mx, my;

			fling.last_us = now;
			fling.ax += fling.vx * dt;
			fling.ay += fling.vy * dt;
			mx = (int)fling.ax;
			my = (int)fling.ay;
			fling.ax -= mx;
			fling.ay -= my;
			fling.vx *= k;
			fling.vy *= k;
			if ((mx != 0 || my != 0) && !touch_scroll(mx, my)) {
				fling.on = false;
			}
			if (fabsf(fling.vx) < FLING_STOP_PX_MS &&
			    fabsf(fling.vy) < FLING_STOP_PX_MS) {
				fling.on = false;
			}
		}
		return;
	}

	/* the finger scrolls: follow it, and keep how fast it goes */
	if (ddx != 0 || ddy != 0) {
		float dt = (float)(then - touch.last_us) / 1000.0f;

		touch_scroll(-ddx, -ddy);
		if (dt > 0.5f) {
			touch.vx = 0.6f * (-ddx / dt) + 0.4f * touch.vx;
			touch.vy = 0.6f * (-ddy / dt) + 0.4f * touch.vy;
		}
		touch.last_move_us = then;
	}
	touch.last_us = then;
}

/** The held button's drag, as the pointer moves. */
static void press_drags(void)
{
	int sx, sy, x, y;

	if (!press_drag.live || !pointer_at(&sx, &sy)) {
		return;
	}
	if (abs(sx - press_drag.x0) > PRESS_MOVED_PX ||
	    abs(sy - press_drag.y0) > PRESS_MOVED_PX) {
		press_drag.moved = true;
	}
	if (screen_to_page(sx, sy, &x, &y) &&
	    (x != press_drag.x || y != press_drag.y)) {
		press_drag.x = x;
		press_drag.y = y;
		html_page_drag(the_gw->bw, HTML_PAGE_DRAG_MOVE, false, x, y);
	}
}

/** Cross going down or up as the pointer's button. */
static void pointer_button(bool down)
{
	int sx, sy, x, y;

	if (down) {
		press_drag.live = false;
		if (pointer_at(&sx, &sy) && screen_to_page(sx, sy, &x, &y) &&
		    (html_page_drag(the_gw->bw, HTML_PAGE_DRAG_DOWN, false,
				    x, y) & HTML_PAGE_DRAG_STARTED)) {
			press_drag.live = true;
			press_drag.moved = false;
			press_drag.x0 = sx;
			press_drag.y0 = sy;
			press_drag.x = x;
			press_drag.y = y;
			return;
		}
		/* the toolbar, or nothing to press: a click, as before */
		click_at_pointer();
		return;
	}
	if (!press_drag.live) {
		return;
	}
	press_drag.live = false;
	press_drags();
	if (press_drag.moved) {
		html_page_drag(the_gw->bw, HTML_PAGE_DRAG_UP, false,
			       press_drag.x, press_drag.y);
		return;
	}
	html_page_drag(the_gw->bw, HTML_PAGE_DRAG_CLICKED, false, 0, 0);
	click_at_pointer();
}

/* ------------------------------------------------------------------------ */
/* Timer                                                                    */

bool vita_input_page_buttons(void)
{
	return page_buttons;
}

void vita_input_give_buttons(bool given)
{
	page_buttons = given;
	vita_log("input: the buttons are the %s's", given ? "page" : "browser");
	if (the_gw != NULL && the_gw->bw != NULL) {
		drop_focus();
		vita_js_gamepad(the_gw->bw, given);
	}
}

/* what the page's Gamepad API reads (qjs.c) */
bool vita_gamepad_read(unsigned int *buttons, int axes[4]);
bool vita_gamepad_read(unsigned int *buttons, int axes[4])
{
	if (!page_buttons) {
		return false;
	}
	/* a menu or the keyboard over the page has them meanwhile */
	if (vita_menu_is_open() || vita_ime_running()) {
		*buttons = 0;
		memset(axes, 0, 4 * sizeof(axes[0]));
	} else {
		vita_surface_gamepad(buttons, axes);
	}
	return true;
}

static void tick(void *p)
{
	struct vita_input_state st;
	int dx = 0, dy = 0;
	char text[2048];

	(void)p;
	if (the_gw == NULL) {
		tick_running = false;
		return;
	}

	vita_surface_give_buttons(page_buttons && !vita_menu_is_open() &&
				  !vita_ime_running());
	vita_surface_read_input(&st);
	check_resume();
	/* the touch screen: taps reach the menu too (VitaSurf) */
	if (the_gw->bw != NULL) {
		touch_gestures(&st);
	}

	/*
	 * While the menu is open the page must not move under it: scrolling
	 * pans the page with a screen copy that would carry the menu away,
	 * and fbtk never repaints a window over a sibling that redrew.
	 */
	if (vita_menu_is_open()) {
		static uint64_t last_menu_redraw_us;
		uint64_t now = sceKernelGetProcessTimeWide();

		/* Cross held on the page as the menu opened: let go there */
		if (press_drag.live && the_gw->bw != NULL) {
			press_drag.live = false;
			html_page_drag(the_gw->bw, HTML_PAGE_DRAG_UP, false,
				       press_drag.x, press_drag.y);
		}
		if (now - last_menu_redraw_us > 250000) {
			last_menu_redraw_us = now;
			vita_menu_refresh();
		}
		st.lx = st.ly = 0;
		st.drag_dx = st.drag_dy = 0;
	} else if (the_gw->bw != NULL) {
		/* the held button (VitaSurf) */
		press_drags();
	}

	/*
	 * The stick held mostly one way scrolls only that way (VitaSurf),
	 * as a phone locks a drag that is nearly straight. A thumb pushing
	 * up is rarely dead straight, and on a page wider than the screen,
	 * GitHub's, each step went sideways too: two strips uncovered, and
	 * the redraw round both was the whole screen, three times a second.
	 * Held well off the axis, it still scrolls both ways.
	 */
	if (abs(st.lx) * 2 < abs(st.ly)) {
		st.lx = 0;
	} else if (abs(st.ly) * 2 < abs(st.lx)) {
		st.ly = 0;
	}

	stick_scrolls = st.lx != 0 || st.ly != 0;

	/* stick: quadratic response so small deflections crawl */
	{
		int kx = 0, ky = 0;

		if (st.lx != 0) {
			kx = st.lx * abs(st.lx) * SCROLL_MAX / (127 * 127);
			if (kx == 0) kx = st.lx > 0 ? 1 : -1;
		}
		if (st.ly != 0) {
			ky = st.ly * abs(st.ly) * SCROLL_MAX / (127 * 127);
			if (ky == 0) ky = st.ly > 0 ? 1 : -1;
		}
		/*
		 * As a wheel does in Chrome (VitaSurf): the innermost box
		 * that can scroll that way under the pointer, or under the
		 * middle of the screen without one, and only then the page.
		 * An app whose content scrolls in a box of its own, with a
		 * window that does not scroll (Audiobookshelf's shelves),
		 * could not be scrolled with the stick at all.
		 */
		if ((kx != 0 || ky != 0) && the_gw->bw != NULL) {
			nsfb_bbox_t loc;
			int sx, sy, vw, vh, px = 0, py = 0;

			viewport(&sx, &sy, &vw, &vh);
			if (!pointer_mode && focus.valid &&
			    scroll_focus_boxes(kx, ky)) {
				kx = ky = 0;
				refresh_overlay();
			} else if (pointer_mode && nsfb_cursor_loc_get(
					fbtk_get_nsfb(the_gw->browser), &loc)) {
				px = loc.x0 - fbtk_get_absx(the_gw->browser);
				py = loc.y0 - fbtk_get_absy(the_gw->browser);
			} else {
				px = vw / 2;
				py = vh / 2;
			}
			if ((kx != 0 || ky != 0) &&
			    browser_window_scroll_at_point(the_gw->bw,
					px + sx, py + sy, kx, ky)) {
				kx = ky = 0;
			}
		}
		dx += kx;
		dy += ky;
	}
	/* touch drag: the page follows the finger */
	dx -= st.drag_dx;
	dy -= st.drag_dy;

	if (dx != 0 || dy != 0) {
		struct rect want;
		int sx, sy, vw, vh;

		viewport(&sx, &sy, &vw, &vh);
		want.x0 = sx + dx;
		want.y0 = sy + dy;
		if (want.x0 < 0) want.x0 = 0;
		if (want.y0 < 0) want.y0 = 0;
		want.x1 = want.x0;
		want.y1 = want.y0;
		guit->window->set_scroll(the_gw, &want);
	}

	/*
	 * Tell the page's script it scrolled (VitaSurf): a scroll event at
	 * most every 100 ms while the page moves, and one more when it has
	 * settled, so a lazy loader sees where it stopped. Any way the page
	 * moved counts -- stick, touch, focus, a script -- since this reads
	 * the position rather than watching the inputs.
	 */
	if (vita_js_scrolled != NULL) {
		static struct browser_window *last_bw;
		static int last_sx = -1, last_sy = -1;
		static uint64_t last_fire_us;
		static bool unsent;
		uint64_t now = sceKernelGetProcessTimeWide();
		int sx, sy, vw, vh;

		viewport(&sx, &sy, &vw, &vh);
		if (the_gw->bw != last_bw) {
			last_bw = the_gw->bw;
			last_sx = sx;
			last_sy = sy;
			unsent = false;
		} else if (sx != last_sx || sy != last_sy) {
			last_sx = sx;
			last_sy = sy;
			unsent = true;
			if (now - last_fire_us >= 100000) {
				last_fire_us = now;
				unsent = false;
				vita_js_scrolled(the_gw->bw);
			}
		} else if (unsent && now - last_fire_us >= 100000) {
			last_fire_us = now;
			unsent = false;
			vita_js_scrolled(the_gw->bw);
		}
	}

	switch (vita_ime_poll(text, sizeof(text))) {
	case VITA_IME_DONE:
		if (ime_for == IME_FIELD) {
			/* the keyboard's Enter is the field's Enter */
			type_into_field(text, ime_field_submits);
		} else if (ime_for == IME_EDIT) {
			if (!vita_js_edit_text(text)) {
				vita_log("input: the editable text was not taken");
			}
		} else if (ime_for == IME_FIND) {
			snprintf(find.text, sizeof(find.text), "%s", text);
			find_go(0);
		} else if (ime_for == IME_GADGET) {
			if (ime_gadget_node != NULL &&
			    !html_gadget_give_text(
				    browser_window_get_content(the_gw->bw),
				    ime_gadget_node, text)) {
				vita_log("input: the colour was not taken");
			}
		} else {
			navigate_text(text);
		}
		ime_for = IME_NONE;
		break;
	case VITA_IME_CANCELLED:
		ime_for = IME_NONE;
		break;
	default:
		break;
	}
	if (ime_for != IME_GADGET && ime_gadget_node != NULL) {
		dom_node_unref(ime_gadget_node);
		ime_gadget_node = NULL;
	}

	/* and a new page has nothing found in it */
	if (find.on &&
	    browser_window_get_content(the_gw->bw) != find.content) {
		find.on = false;
	}
	/* a new page invalidates the focus */
	if (focus.valid &&
	    browser_window_get_content(the_gw->bw) != focus.content) {
		drop_focus();
	}
	vita_autofill_tick(the_gw->bw, vita_menu_is_open() ||
			   vita_ime_running() ||
			   browser_window_stop_available(the_gw->bw),
			   sceKernelGetProcessTimeWide());
	refresh_overlay();

	framebuffer_schedule(TICK_MS, tick, NULL);
}

/* ------------------------------------------------------------------------ */
/* Entry points                                                             */

struct gui_window *vita_input_window(void)
{
	return the_gw;
}

/* the most windows there are at once, and the heap another wants, in KB:
   as win_vita_win_open has them, for those script opens */
#define WINDOWS_MAX 4
#define WINDOWS_HEAP_KB (48 * 1024)

void vita_window_front(struct gui_window *gw)
{
	if (gw == NULL) {
		return;
	}
	if (gw != the_gw) {
		/* nothing of the one before it goes on over this one */
		if (the_gw != NULL) {
			drop_focus();
			fling.on = false;
			press_drag.live = false;
			caret_active = false;
			framebuffer_schedule(-1, check_stuck, the_gw);
			framebuffer_schedule(-1, check_ask, the_gw);
		}
		load_started_us = 0;
		if (load_url != NULL) {
			nsurl_unref(load_url);
			load_url = NULL;
		}
		load_from_content = NULL;
		the_gw = gw;
	}
	fb_window_show(gw);
}

struct browser_window *vita_window_nth(int i)
{
	struct browser_window *bw;
	int n;

	for (n = 0; (bw = browser_window_top(n)) != NULL; n++) {
		if (bw->private_window == urldb_is_private() && i-- == 0) {
			return bw;
		}
	}
	return NULL;
}

/* the window shown when private browsing began */
static unsigned int private_from;

static void private_leave(void *p)
{
	struct browser_window *bw;

	(void)p;
	if (!urldb_is_private()) {
		return;
	}
	drop_focus();
	browser_windows_set_private(false);
	vita_log_private(false);
	vita_log("private browsing ended");
	bw = browser_window_by_id(private_from);
	if (bw == NULL) {
		bw = vita_window_nth(0);
	}
	if (bw != NULL) {
		vita_window_front(bw->window);
	}
}

bool vita_private_set(bool on)
{
	if (on == urldb_is_private() || the_gw == NULL || the_gw->bw == NULL) {
		return on == urldb_is_private();
	}
	if (!on) {
		/* not under the menu's click, which one of them is under */
		framebuffer_schedule(0, private_leave, NULL);
		return true;
	}
	if (vita_heap_free_kb() < WINDOWS_HEAP_KB) {
		return false;
	}
	private_from = the_gw->bw->window_id;
	vita_menu_autosave(true);
	vita_log("private browsing: nothing more is logged until it ends");
	browser_windows_set_private(true);
	vita_log_private(true);
	if (!vita_window_new(GUIDE_URL)) {
		private_leave(NULL);
		return false;
	}
	return true;
}

static void close_window(void *p)
{
	struct browser_window *bw = browser_window_by_id(
			(unsigned int)(uintptr_t)p);

	if (bw != NULL && bw->private_window && vita_window_nth(1) == NULL) {
		private_leave(NULL);	/* its last one ends it */
	} else if (bw != NULL && vita_window_nth(1) != NULL) {
		vita_log("window %u closed", bw->window_id);
		browser_window_destroy(bw);
	}
}

void vita_window_close(struct gui_window *gw)
{
	if (gw != NULL && gw->bw != NULL) {
		framebuffer_schedule(0, close_window,
				     (void *)(uintptr_t)gw->bw->window_id);
	}
}

bool vita_window_new(const char *address)
{
	struct browser_window *bw = NULL;
	nsurl *url = NULL;
	bool made;
	int n = 0;

	while (vita_window_nth(n) != NULL) {
		n++;
	}
	if (n >= WINDOWS_MAX || vita_heap_free_kb() < WINDOWS_HEAP_KB ||
	    nsurl_create(address, &url) != NSERROR_OK) {
		return false;
	}
	made = browser_window_create(BW_CREATE_HISTORY | BW_CREATE_FOREGROUND,
				     url, NULL, NULL, &bw) == NSERROR_OK;
	nsurl_unref(url);
	return made;
}

void vita_input_detach(struct gui_window *gw)
{
	struct browser_window *from;

	framebuffer_schedule(-1, check_stuck, gw);
	framebuffer_schedule(-1, check_ask, gw);
	framebuffer_schedule(-1, solver_poll, gw);
	if (gw != the_gw) {
		return;
	}
	/* back to the one that opened it, or whichever was last shown */
	from = gw->bw != NULL ? browser_window_by_id(gw->bw->opener_id) : NULL;
	if (from == NULL || from == gw->bw) {
		from = vita_window_nth(0);
		if (from == gw->bw) {
			from = vita_window_nth(1);
		}
	}
	drop_focus();
	the_gw = NULL;
	vita_window_front(from != NULL ? from->window : fb_window_first());
	if (from == NULL && urldb_is_private()) {
		framebuffer_schedule(0, private_leave, NULL);
	}
}

void vita_input_attach(struct gui_window *gw)
{
	vita_window_front(gw);
	vita_log("input: attached to window, pointer mode %s",
		 pointer_mode ? "on" : "off");
	if (!tick_running) {
		tick_running = true;
		framebuffer_schedule(TICK_MS, tick, NULL);
	}
}

bool vita_input_key(struct gui_window *gw, const nsfb_event_t *event)
{
	enum nsfb_key_code_e key;

	if (gw == NULL || the_gw != gw) {
		return false;
	}
	if (event->type != NSFB_EVENT_KEY_DOWN &&
	    event->type != NSFB_EVENT_KEY_UP) {
		return false;
	}
	key = event->value.keycode;

	switch (key) {
	case VITA_KEY_UP:
	case VITA_KEY_DOWN:
	case VITA_KEY_LEFT:
	case VITA_KEY_RIGHT:
		if (event->type != NSFB_EVENT_KEY_DOWN) {
			return true;
		}
		if (pointer_mode) {
			int dx = (key == VITA_KEY_LEFT) ? -POINTER_STEP :
				 (key == VITA_KEY_RIGHT) ? POINTER_STEP : 0;
			int dy = (key == VITA_KEY_UP) ? -POINTER_STEP :
				 (key == VITA_KEY_DOWN) ? POINTER_STEP : 0;

			fbtk_warp_pointer(fbtk, dx, dy, true);
			return true;
		}
		/* a focused slider takes left and right, as arrow keys
		   step it in a browser */
		if (key == VITA_KEY_LEFT || key == VITA_KEY_RIGHT) {
			struct form_control *g = focused_gadget();

			if (g != NULL && g->type == GADGET_RANGE &&
			    html_gadget_step(focus.content,
					     form_control_vita_node(g),
					     key == VITA_KEY_LEFT ? -1 : 1)) {
				return true;
			}
		}
		/* a text field with the caret takes left and right first */
		if ((key == VITA_KEY_LEFT || key == VITA_KEY_RIGHT) &&
		    browser_window_key_press(gw->bw, key == VITA_KEY_LEFT ?
					     NS_KEY_LEFT : NS_KEY_RIGHT)) {
			return true;
		}
		move_focus(key == VITA_KEY_UP ? DIR_UP :
			   key == VITA_KEY_DOWN ? DIR_DOWN :
			   key == VITA_KEY_LEFT ? DIR_LEFT : DIR_RIGHT);
		return true;

	case VITA_KEY_CONFIRM:
		if (event->type != NSFB_EVENT_KEY_DOWN) {
			pointer_button(false);
			return true;
		}
		if (focus.valid && !pointer_mode) {
			activate_focus();
		} else {
			pointer_button(true);
		}
		return true;

	default:
		return false;
	}
}

bool vita_input_global_key(const nsfb_event_t *event)
{
	enum nsfb_key_code_e key;
	bool down;

	if (the_gw == NULL) {
		return false;
	}
	if (event->type != NSFB_EVENT_KEY_DOWN &&
	    event->type != NSFB_EVENT_KEY_UP) {
		return false;
	}
	key = event->value.keycode;
	down = event->type == NSFB_EVENT_KEY_DOWN;

	/* the menu takes every button while it is open */
	if (vita_menu_is_open()) {
		return vita_menu_key(key, down);
	}
	/* out of the toolbar's history view without picking a page */
	if (fb_local_history_is_open() &&
	    (key == VITA_KEY_CANCEL || key == VITA_KEY_START)) {
		if (down) {
			fb_local_history_hide();
		}
		return true;
	}

	if (find.on && (key == VITA_KEY_L || key == VITA_KEY_R ||
			key == VITA_KEY_CANCEL)) {
		if (down && key == VITA_KEY_CANCEL) {
			find.on = false;
			find_say("");
			refresh_overlay();
		} else if (down) {
			find_go(key == VITA_KEY_L ? -1 : 1);
		}
		return true;
	}

	switch (key) {
	case VITA_KEY_L:
		if (down && browser_window_history_back_available(the_gw->bw)) {
			drop_focus();
			browser_window_history_back(the_gw->bw, false);
		} else if (down && the_gw->bw->opener_id != 0) {
			/* back from a window a page opened is out of it */
			vita_window_close(the_gw);
		}
		return true;

	case VITA_KEY_R:
		if (down && browser_window_history_forward_available(the_gw->bw)) {
			drop_focus();
			browser_window_history_forward(the_gw->bw, false);
		}
		return true;

	case VITA_KEY_SQUARE:
		if (down) {
			drop_focus();
			browser_window_reload(the_gw->bw, false);
		}
		return true;

	case VITA_KEY_TRIANGLE:
		if (down) {
			start_url_entry();
		}
		return true;

	case VITA_KEY_SELECT:
		if (down) {
			pointer_mode = !pointer_mode;
			drop_focus();
			vita_log("input: pointer mode %s", pointer_mode ? "on" : "off");
		}
		return true;

	case VITA_KEY_START:
		if (down && !vita_ime_running()) {
			/* what "Save image" means: under the pointer in
			 * pointer mode, else the page if it is an image */
			nsfb_bbox_t at;

			if (pointer_mode && nsfb_cursor_loc_get(
					fbtk_get_nsfb(the_gw->browser), &at)) {
				vita_input_choose_image(at.x0, at.y0);
			} else {
				vita_input_choose_image(-1, -1);
			}
			drop_focus();
			vita_menu_toggle();
		}
		return true;

	case VITA_KEY_CANCEL:
		if (down && js_leave_fullscreen()) {
			return true;
		}
		if (down) {
			if (browser_window_stop_available(the_gw->bw)) {
				browser_window_stop(the_gw->bw);
			}
			drop_focus();
			unmap_osk();
			fbtk_set_focus(the_gw->browser);
		}
		return true;

	default:
		return false;
	}
}
