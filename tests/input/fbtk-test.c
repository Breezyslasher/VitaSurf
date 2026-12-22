/*
 * fbtk's widgets (deps/netsurf/frontends/framebuffer/fbtk) destroyed while
 * the pointer is in one, one has the focus or holds the pointer: what the
 * root remembered of them went with them, so the next pointer move, click or
 * key reads no freed memory. Run by tests/input/fbtk-test.sh under
 * AddressSanitizer, over libnsfb's RAM surface.
 */
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <libnsfb.h>
#include <libnsfb_event.h>
#include <libnsfb_plot.h>
#include <libnsfb_cursor.h>

#include "netsurf/types.h"
#include "utils/errors.h"
#include "netsurf/plot_style.h"
#include "netsurf/plotters.h"
typedef nsfb_bbox_t bbox_t;
#include "framebuffer/fbtk.h"

/* --- what fbtk asks of the rest of the frontend ------------------------ */

static nserror no_text(const struct redraw_context *c,
		const struct plot_font_style *f, int x, int y, const char *s,
		size_t n)
{
	(void)c; (void)f; (void)x; (void)y; (void)s; (void)n;
	return NSERROR_OK;
}

const struct plotter_table fb_plotters = { .text = no_text };
struct fbtk_bitmap hand_image = { 1, 1, (uint8_t *)"\0\0\0", 0, 0 };

nserror fb_font_width(const struct plot_font_style *f, const char *s, size_t n,
		int *width)
{
	(void)f; (void)s;
	*width = (int)n * 8;
	return NSERROR_OK;
}

nserror fb_font_position(const struct plot_font_style *f, const char *s,
		size_t n, int x, size_t *off, int *actual)
{
	(void)f; (void)s; (void)n; (void)x;
	*off = 0;
	*actual = 0;
	return NSERROR_OK;
}

void gui_resize(fbtk_widget_t *root, int width, int height)
{
	(void)root; (void)width; (void)height;
}

void nslog_log(const char *file, const char *func, int ln, const char *format, ...)
{
	(void)file; (void)func; (void)ln; (void)format;
}

static int bad, left, entered, clicked, stripped;

static void t(const char *what, int ok)
{
	printf("%s %s\n", ok ? "PASS" : "FAIL", what);
	bad += !ok;
}

static int on_leave(fbtk_widget_t *w, fbtk_callback_info *i)
{
	(void)w; (void)i; left++; return 0;
}

static int on_enter(fbtk_widget_t *w, fbtk_callback_info *i)
{
	(void)w; (void)i; entered++; return 0;
}

static int on_click(fbtk_widget_t *w, fbtk_callback_info *i)
{
	(void)w; (void)i; clicked++; return 1;
}

static int on_key(fbtk_widget_t *w, fbtk_callback_info *i)
{
	(void)w; (void)i; return 1;
}

static int on_strip(fbtk_widget_t *w, fbtk_callback_info *i)
{
	(void)w; (void)i; stripped++; return 0;
}

static fbtk_widget_t *screen(fbtk_widget_t *root, fbtk_widget_t **row)
{
	fbtk_widget_t *win = fbtk_create_window(root, 0, 0, 200, 200, 0xffffff);

	*row = fbtk_create_text_button(win, 0, 0, 200, 40, 0xffffff, 0, on_click,
				       NULL);
	fbtk_set_text(*row, "a row of some text to be let go of");
	fbtk_set_handler(*row, FBTK_CBT_POINTERLEAVE, on_leave, NULL);
	fbtk_set_handler(*row, FBTK_CBT_POINTERENTER, on_enter, NULL);
	fbtk_set_handler(*row, FBTK_CBT_INPUT, on_key, NULL);
	fbtk_set_handler(*row, FBTK_CBT_STRIP_FOCUS, on_strip, NULL);
	fbtk_set_mapping(win, true);
	return win;
}

int main(void)
{
	nsfb_t *fb = nsfb_new(NSFB_SURFACE_RAM);
	nsfb_event_t ev = { .type = NSFB_EVENT_KEY_UP };
	static fbtk_widget_t *root;	/* never freed, and so no leak */
	fbtk_widget_t *win, *row;
	int i;

	nsfb_set_geometry(fb, 320, 240, NSFB_FMT_XRGB8888);
	nsfb_init(fb);
	root = fbtk_init(fb);
	ev.value.keycode = NSFB_KEY_MOUSE_1;

	for (i = 0; i < 3; i++) {
		win = screen(root, &row);
		fbtk_warp_pointer(root, 10, 10, false);
		fbtk_click(root, &ev);		/* and so has the focus */
		if (i == 1) fbtk_tgrab_pointer(row);
		if (i == 2) fbtk_set_mapping(win, false);
		fbtk_destroy_widget(win);
		fbtk_warp_pointer(root, 100, 230, false);
		fbtk_click(root, &ev);
		win = screen(root, &row);
		fbtk_warp_pointer(root, 10, 10, false);
		fbtk_set_focus(row);
		fbtk_click(root, &ev);
		fbtk_destroy_widget(win);
		fbtk_warp_pointer(root, 11, 11, false);
	}
	t("each row was entered and clicked", entered == 6 && clicked == 6);
	t("none is told of anything once it has gone", left == 0 && stripped == 0);
	fbtk_destroy_widget(root);
	nsfb_free(fb);
	printf(bad ? "%d FAILED\n" : "all passed\n", bad);
	return bad != 0;
}
