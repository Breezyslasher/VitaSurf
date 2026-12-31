/*
 * The Start menu, its lists, the Log screen and Settings (vita/input), drawn
 * with fbtk over libnsfb's RAM surface: every button is large enough for a
 * finger, on the screen, over no other, and holds its text; the buttons and
 * the D-pad go through them as they should. With a folder as its argument it
 * writes a picture of each screen there. Run by tests/input/menu-test.sh, in
 * a folder of its own that has the ux0: it makes.
 */
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <libnsfb.h>
#include <libnsfb_event.h>
#include <libnsfb_plot.h>
#include <ft2build.h>
#include FT_FREETYPE_H

#include "netsurf/types.h"
#include "utils/errors.h"
#include "utils/utils.h"
#include "netsurf/plot_style.h"
#include "netsurf/plotters.h"
typedef nsfb_bbox_t bbox_t;
#include "framebuffer/fbtk.h"
#include "framebuffer/fbtk/widget.h"

#include "vita_menu.h"
#include "vita_settings.h"
#include "vita_surface.h"

#define W 960
#define H 544
/* the least a finger is sure to hit on this screen, about 7 mm */
#define FINGER 48

fbtk_widget_t *fbtk;
static nsfb_t *fb;
static const char *shots;
static int bad;
char went[1024];		/* the last address gone to (menu-stubs.c) */

static void t(const char *what, bool ok)
{
	printf("%s: menu: %s\n", ok ? "PASS" : "FAIL", what);
	bad += !ok;
}

/* ---- text, as the frontend draws it ------------------------------------- */

static FT_Face face;

static int draw(const struct plot_font_style *f, int x, int y, const char *s,
		size_t n, bool put)
{
	uint8_t *mem;
	int stride, x0 = x;
	size_t i;
	nsfb_bbox_t clip;

	nsfb_get_buffer(fb, &mem, &stride);
	nsfb_plot_get_clip(fb, &clip);
	/* the frontend's 90 dots an inch */
	FT_Set_Char_Size(face, 0, f->size * 64 / PLOT_STYLE_SCALE, 90, 90);
	for (i = 0; i < n; i++) {
		FT_Bitmap *b;
		int r, c;

		if (((unsigned char) s[i] & 0xC0) == 0x80 ||
				FT_Load_Char(face, (unsigned char) s[i],
					FT_LOAD_RENDER))
			continue;
		b = &face->glyph->bitmap;
		for (r = 0; put && r < (int) b->rows; r++)
			for (c = 0; c < (int) b->width; c++) {
				int px = x + face->glyph->bitmap_left + c, k;
				int py = y - face->glyph->bitmap_top + r;
				int a = b->buffer[r * b->pitch + c];
				uint8_t *p = mem + py * stride + px * 4;

				if (px < clip.x0 || px >= clip.x1 ||
						py < clip.y0 || py >= clip.y1)
					continue;
				for (k = 0; k < 3; k++) {
					int fg = f->foreground >> (8 * k) & 255;

					p[k] = (p[k] * (255 - a) + fg * a) / 255;
				}
			}
		x += (int) (face->glyph->advance.x >> 6);
	}
	return x - x0;
}

static nserror put_text(const struct redraw_context *c,
		const struct plot_font_style *f, int x, int y, const char *s,
		size_t n)
{
	(void) c;
	draw(f, x, y, s, n, true);
	return NSERROR_OK;
}

const struct plotter_table fb_plotters = { .text = put_text };
struct fbtk_bitmap hand_image = { 1, 1, (uint8_t *) "\0\0\0", 0, 0 };

nserror fb_font_width(const struct plot_font_style *f, const char *s, size_t n,
		int *width)
{
	*width = draw(f, 0, 0, s, n, false);
	return NSERROR_OK;
}

nserror fb_font_position(const struct plot_font_style *f, const char *s,
		size_t n, int x, size_t *off, int *actual)
{
	(void) f; (void) s; (void) n; (void) x;
	*off = 0;
	*actual = 0;
	return NSERROR_OK;
}

void gui_resize(fbtk_widget_t *root, int width, int height)
{
	(void) root; (void) width; (void) height;
}

/* ---- the screen --------------------------------------------------------- */

/** The window that is up. */
static fbtk_widget_t *front(void)
{
	fbtk_widget_t *w;

	for (w = fbtk->first_child; w != NULL; w = w->next)
		if (w->mapped && w->type == FB_WIDGET_TYPE_WINDOW)
			return w;
	return NULL;
}

static bool is_button(const fbtk_widget_t *w)
{
	return w->mapped && w->type == FB_WIDGET_TYPE_TEXT &&
			w->callback[FBTK_CBT_CLICK] != NULL;
}

static const char *text_of(const fbtk_widget_t *w)
{
	return w->u.text.text != NULL ? w->u.text.text : "";
}

/** The button whose text starts so. */
static fbtk_widget_t *button(const char *start)
{
	fbtk_widget_t *w = front();

	for (w = w != NULL ? w->first_child : NULL; w != NULL; w = w->next)
		if (is_button(w) && strncmp(text_of(w), start,
				strlen(start)) == 0)
			return w;
	return NULL;
}

/** The coloured one: what the D-pad has chosen. */
static const char *chosen(void)
{
	fbtk_widget_t *w = front();

	for (w = w != NULL ? w->first_child : NULL; w != NULL; w = w->next)
		if (is_button(w) && (w->bg & 0xffffff) == 0xC86A2A &&
				w->height >= 50 && w->fg != 0 &&
				/* a chosen category is coloured too */
				!(w->y < 50 && w->width < 300))
			return text_of(w);
	return "";
}

static void tap(const char *start)
{
	fbtk_widget_t *w = button(start);
	nsfb_event_t e = { .type = NSFB_EVENT_KEY_UP };

	if (w == NULL) {
		printf("FAIL: menu: no button \"%s\"\n", start);
		bad++;
		return;
	}
	e.value.keycode = NSFB_KEY_MOUSE_1;
	fbtk_post_callback(w, FBTK_CBT_CLICK, &e, 0, 0);
}

static void key(enum nsfb_key_code_e k)
{
	vita_menu_key(k, true);
	vita_menu_key(k, false);
}

static void picture(const char *name)
{
	uint8_t *mem;
	int stride, x, y;
	char path[600];
	FILE *f;

	fbtk_redraw(fbtk);
	if (shots == NULL)
		return;
	snprintf(path, sizeof(path), "%s/%s.ppm", shots, name);
	f = fopen(path, "wb");
	if (f == NULL)
		return;
	nsfb_get_buffer(fb, &mem, &stride);
	fprintf(f, "P6 %d %d 255\n", W, H);
	for (y = 0; y < H; y++)
		for (x = 0; x < W; x++)
			fwrite(mem + y * stride + x * 4, 1, 3, f);
	fclose(f);
}

/** Every button of what is up is one a finger can use. */
static void screen(const char *name, int least)
{
	fbtk_widget_t *win = front(), *w, *v;
	char what[160];
	bool size = true, place = true, apart = true, holds = true;
	int n = 0;

	picture(name);
	if (win == NULL) {
		snprintf(what, sizeof(what), "%s is up", name);
		t(what, false);
		return;
	}
	for (w = win->first_child; w != NULL; w = w->next) {
		int room, wide;

		if (!w->mapped)
			continue;
		if (w->x < 0 || w->y < 0 || w->x + w->width > win->width ||
				w->y + w->height > win->height ||
				win->x < 0 || win->y < 0 ||
				win->x + win->width > W ||
				win->y + win->height > H) {
			place = false;
			printf("  %s: \"%s\" at %d,%d %dx%d of %dx%d\n", name,
			       w->type == FB_WIDGET_TYPE_TEXT ? text_of(w) : "",
			       w->x, w->y, w->width, w->height, win->width,
			       win->height);
		}
		if (w->type == FB_WIDGET_TYPE_TEXT) {
			wide = fbtk_text_width(w, text_of(w),
					strlen(text_of(w)), &room);
			if (wide > room) {
				holds = false;
				printf("  %s: \"%s\" is %d in %d\n", name,
				       text_of(w), wide, room);
			}
		}
		if (!is_button(w))
			continue;
		n++;
		if (w->height < FINGER || w->width < 2 * FINGER) {
			size = false;
			printf("  %s: \"%s\" is %dx%d\n", name, text_of(w),
			       w->width, w->height);
		}
		for (v = w->next; v != NULL; v = v->next)
			if (is_button(v) && v->x < w->x + w->width &&
					w->x < v->x + v->width &&
					v->y < w->y + w->height &&
					w->y < v->y + v->height)
				apart = false;
	}
	snprintf(what, sizeof(what), "%s: %d buttons%s%s%s%s%s", name, n,
		 n < least ? ", too few" : "", size ? "" : ", too small",
		 place ? "" : ", off it", apart ? "" : ", one on another",
		 holds ? "" : ", cut short");
	t(what, n >= least && size && place && apart && holds);
}

int main(int argc, char **argv)
{
	FT_Library lib;
	int i;

	shots = argc > 2 ? argv[2] : NULL;
	if (FT_Init_FreeType(&lib) || FT_New_Face(lib, argv[1], 0, &face))
		return 2;
	fb = nsfb_new(NSFB_SURFACE_RAM);
	nsfb_set_geometry(fb, W, H, NSFB_FMT_XBGR8888);
	nsfb_init(fb);
	fbtk = fbtk_init(fb);

	vita_menu_toggle();
	screen("menu", 14);
	tap("Zoom");
	screen("zoom", 4);
	tap("Back");
	tap("Downloads");
	screen("downloads", 2);
	tap("song.mp3");
	t("a download opens", !vita_menu_is_open() && strcmp(went,
		"file ux0:data/VitaSurf/downloads/song.mp3") == 0);

	/* the console's files */
	vita_menu_toggle();
	tap("Files");
	screen("files", 3);
	t("and VitaSurf's own folder is there",
	  button("VitaSurf's own folder") != NULL);
	tap("Pictures");
	screen("files-pictures", 7);
	key(VITA_KEY_R);
	screen("files-pictures-2", 3);
	key(VITA_KEY_L);
	tap("holiday/");
	screen("files-holiday", 2);
	key(VITA_KEY_CANCEL);
	t("Cancel is out of a folder", button("holiday/") != NULL);
	tap("holiday/");
	tap("beach.jpg");
	t("a file opens", !vita_menu_is_open() && strcmp(went,
		"file ux0:/picture/holiday/beach.jpg") == 0);
	vita_menu_toggle();
	tap("Files");
	t("Files opens where it was", button("beach.jpg") != NULL);
	key(VITA_KEY_CANCEL);
	key(VITA_KEY_CANCEL);
	key(VITA_KEY_CANCEL);
	t("and goes back to the menu", button("Bookmarks") != NULL);

	/* the log */
	tap("Tools");
	screen("tools", 10);
	went[0] = '\0';
	tap("Log");
	screen("log-load", 3);
	key(VITA_KEY_R);
	screen("log-load-2", 3);
	tap("Log text");
	screen("log-text", 3);
	key(VITA_KEY_UP);
	screen("log-text-before", 3);
	t("the log is no page of its own", went[0] == '\0');
	tap("Page load");
	key(VITA_KEY_CANCEL);
	t("Cancel is back to the tools", button("Site test") != NULL);
	tap("Log");
	key(VITA_KEY_START);
	t("Start closes the log", !vita_menu_is_open());

	/* the settings, a category at a time */
	vita_menu_toggle();
	tap("Settings");
	for (i = 0; i < 4; i++) {
		static const char *const names[] = {
			"settings-pages", "settings-network", "settings-video",
			"settings-log"
		};

		screen(names[i], 8);
		key(VITA_KEY_R);
	}
	t("and round to the first", button("JavaScript") != NULL);
	key(VITA_KEY_DOWN);
	key(VITA_KEY_DOWN);
	key(VITA_KEY_DOWN);
	key(VITA_KEY_DOWN);
	screen("settings-pages-2", 8);
	t("Down goes on to the next page",
	  strncmp(chosen(), "Animations", 10) == 0);
	key(VITA_KEY_UP);
	t("and Up to the last", strncmp(chosen(), "Dark mode", 9) == 0);
	tap("Next");
	t("Next is the next page", button("Animations") != NULL &&
	  button("Next") == NULL);
	for (i = 0; i < 4; i++)
		key(VITA_KEY_DOWN);
	t("past the last are the buttons", strcmp(chosen(), "Back") == 0);
	key(VITA_KEY_RIGHT);
	t("Right goes along them", strcmp(chosen(), "Previous") == 0);
	key(VITA_KEY_CONFIRM);
	t("the first page again", button("JavaScript: on") != NULL);
	tap("JavaScript: on");
	t("a tap changes one", button("JavaScript: off") != NULL);
	tap("Log");
	t("a tap on a category", button("Detailed log") != NULL);
	key(VITA_KEY_CANCEL);
	t("Cancel goes back to the menu", button("Bookmarks") != NULL &&
	  strcmp(chosen(), "Settings") == 0);
	key(VITA_KEY_START);
	t("and Start closes it", !vita_menu_is_open());
	return bad != 0;
}
