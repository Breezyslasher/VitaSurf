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

/* texts drawn, and those with room between their letters or an outline */
static int drawn, spaced;

static nserror no_text(const struct redraw_context *c,
		const struct plot_font_style *f, int x, int y, const char *s,
		size_t n)
{
	(void)c; (void)x; (void)y; (void)s; (void)n;
	drawn++;
	spaced += f->letter_space != 0 || f->word_space != 0 ||
			f->justify_space != 0 || f->stroke != 0 ||
			f->families != NULL;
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

/* A menu over a page that redraws itself, as an animated image does: the
 * menu is drawn again over what the page drew. */
static int page_drawn, menu_drawn, order;

static int draw_page(fbtk_widget_t *w, fbtk_callback_info *i)
{
	(void)w; (void)i; page_drawn = ++order; return 0;
}

static int draw_menu(fbtk_widget_t *w, fbtk_callback_info *i)
{
	(void)w; (void)i; menu_drawn = ++order; return 0;
}

static void overlay(fbtk_widget_t *root)
{
	fbtk_widget_t *win = fbtk_create_window(root, 0, 0, 200, 200, 0xffffff);
	fbtk_widget_t *page = fbtk_create_user(win, 0, 0, 200, 200, NULL);
	fbtk_widget_t *menu = fbtk_create_window(root, 50, 50, 100, 100, 0);
	fbtk_widget_t *item = fbtk_create_user(menu, 0, 0, 100, 40, NULL);
	nsfb_bbox_t cover;

	fbtk_set_handler(page, FBTK_CBT_REDRAW, draw_page, NULL);
	fbtk_set_handler(item, FBTK_CBT_REDRAW, draw_menu, NULL);
	fbtk_set_mapping(win, true);
	fbtk_set_mapping(page, true);
	fbtk_set_mapping(menu, true);
	fbtk_set_mapping(item, true);
	fbtk_redraw(root);

	order = page_drawn = menu_drawn = 0;
	fbtk_request_redraw(page);
	fbtk_redraw(root);
	t("a menu is drawn again over a page that redraws",
	  page_drawn > 0 && menu_drawn > page_drawn);
	t("and the page is known to be covered there",
	  fbtk_get_cover(page, &cover) && cover.x0 == 50 && cover.y0 == 50 &&
	  cover.x1 == 150 && cover.y1 == 150);

	fbtk_set_mapping(menu, false);
	fbtk_redraw(root);
	order = page_drawn = menu_drawn = 0;
	fbtk_request_redraw(page);
	fbtk_redraw(root);
	t("a hidden menu is not drawn and covers nothing",
	  page_drawn > 0 && menu_drawn == 0 && !fbtk_get_cover(page, &cover));
	fbtk_destroy_widget(menu);
	fbtk_destroy_widget(win);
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

/* a label, a button and a text box are drawn with their letters where the
 * font puts them: what the style had for them was what the stack held, and
 * on the console menus showed the first letter of each text. The script has the
 * compiler fill what is not set, so that it is never nothing by luck */
static void labels(fbtk_widget_t *root)
{
	fbtk_widget_t *w[3];
	int i;

	w[0] = fbtk_create_text(root, 0, 0, 100, 20, 0xff000000, 0xffffffff,
			false);
	w[1] = fbtk_create_text_button(root, 0, 20, 100, 20, 0xff000000,
			0xffffffff, on_enter, NULL);
	w[2] = fbtk_create_writable_text(root, 0, 40, 100, 20, 0xff000000,
			0xffffffff, false, NULL, NULL);
	drawn = spaced = 0;
	for (i = 0; i < 3; i++) {
		fbtk_set_text(w[i], "Settings");
		fbtk_post_callback(w[i], FBTK_CBT_REDRAW);
	}
	t("labels are drawn", drawn >= 3);
	t("with no room between their letters", spaced == 0);
	for (i = 0; i < 3; i++)
		fbtk_destroy_widget(w[i]);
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
	nsfb_cursor_init(fb);	/* a click is where the pointer is */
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
	overlay(root);
	labels(root);
	fbtk_destroy_widget(root);
	nsfb_free(fb);
	printf(bad ? "%d FAILED\n" : "all passed\n", bad);
	return bad != 0;
}
