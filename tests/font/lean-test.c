/*
 * Italics where there is no italic face (VitaSurf): the upright one of
 * serif, monospace and a page's own font leant over, at the same width,
 * where it had been drawn upright; what a string's letters cover, which
 * MathML is laid out by; small caps, which had been drawn as small letters;
 * and letters in outline.
 */
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <libwapcaplet/libwapcaplet.h>
#include <ft2build.h>
#include FT_FREETYPE_H
#include FT_GLYPH_H
#include "utils/errors.h"
#include "netsurf/plot_style.h"
#include "netsurf/types.h"
#include "netsurf/layout.h"
#include "frontends/framebuffer/font.h"
#include "frontends/framebuffer/font_freetype.h"

extern struct gui_layout_table *framebuffer_layout_table;
void fontstubs_init(const char *dir);

static int bad;

static void t(const char *what, bool ok)
{
	bad += !ok;
	printf("%s: %s\n", ok ? "PASS" : "FAIL", what);
}

/* how much further across a bar's top is than its foot */
static int lean(const plot_font_style_t *s)
{
	FT_Glyph glyph = fb_getglyph(s, '|');
	FT_Bitmap *b;
	int top = -1, foot = -1, x;

	if (glyph == NULL || glyph->format != FT_GLYPH_FORMAT_BITMAP)
		return -1000;
	b = &((FT_BitmapGlyph) glyph)->bitmap;
	for (x = 0; x < (int) b->width; x++) {
		if (top < 0 && b->buffer[b->pitch * 2 + x] > 64)
			top = x;
		if (foot < 0 && b->buffer[b->pitch * ((int) b->rows - 3) +
				x] > 64)
			foot = x;
	}
	return top - foot;
}

static int width(const plot_font_style_t *s, const char *str)
{
	int w = -1;

	framebuffer_layout_table->width(s, str, strlen(str), &w);
	return w;
}

int main(int argc, char **argv)
{
	static const struct {
		const char *name;
		plot_font_generic_family_t family;
	} f[] = {
		/* the sans has an italic of its own */
		{ "serif", PLOT_FONT_FAMILY_SERIF },
		{ "monospace", PLOT_FONT_FAMILY_MONOSPACE },
		{ "a page's font", PLOT_FONT_FAMILY_SANS_SERIF },
	};
	plot_font_style_t s;
	lwc_string *families[2] = { NULL, NULL };
	struct rect r;
	unsigned i;
	char what[80], path[1024];

	(void) argc;
	fontstubs_init(argv[1]);
	if (!fb_font_init())
		return 1;
	{
		uint8_t *data;
		long n;
		FILE *fp;

		snprintf(path, sizeof(path), "%s/DejaVuSerif.ttf", argv[1]);
		fp = fopen(path, "rb");
		fseek(fp, 0, SEEK_END);
		n = ftell(fp);
		rewind(fp);
		data = malloc((size_t) n);
		if (fread(data, 1, (size_t) n, fp) != (size_t) n)
			return 1;
		fclose(fp);
		framebuffer_layout_table->add_face("Page", 400, false, data,
				(size_t) n);
		lwc_intern_string("Page", 4, &families[0]);
	}
	for (i = 0; i < sizeof(f) / sizeof(f[0]); i++) {
		int up, over, w;

		memset(&s, 0, sizeof(s));
		s.family = f[i].family;
		s.size = 36 * PLOT_STYLE_SCALE;
		s.weight = 400;
		s.families = i == 2 ? families : NULL;
		up = lean(&s);
		w = width(&s, "leaning");
		s.flags = FONTF_ITALIC;
		over = lean(&s);
		snprintf(what, sizeof(what), "%s stands, and leans for italics"
			 " (%d, %d)", f[i].name, up, over);
		t(what, up == 0 && over > 4 && over < 20);
		snprintf(what, sizeof(what), "%s is as wide so", f[i].name);
		t(what, width(&s, "leaning") == w);
	}
	framebuffer_layout_table->remove_face("Page", 400, false);
	lwc_string_unref(families[0]);

	memset(&s, 0, sizeof(s));
	s.size = 36 * PLOT_STYLE_SCALE;
	s.weight = 400;
	framebuffer_layout_table->ink(&s, "x", 1, &r);
	t("an x stands on its baseline", r.y1 >= 0 && r.y1 <= 1 && r.y0 < -20 &&
			r.y0 > -34);
	i = (unsigned) r.x1;
	framebuffer_layout_table->ink(&s, "xg", 2, &r);
	t("a g goes under it, and further", r.y1 > 6 && r.x1 > (int) i + 15);
	framebuffer_layout_table->ink(&s, "  ", 2, &r);
	t("spaces cover nothing", r.x0 == r.x1 && r.y0 == r.y1);
	{
		int caps, small;

		s.flags = FONTF_SMALLCAPS;
		caps = width(&s, "ABC");
		small = width(&s, "abc");
		t("small capitals are seven tenths as wide",
				small > caps * 66 / 100 && small < caps * 74 / 100);
		t("others are as they are", width(&s, "123.") + caps ==
				width(&s, "ABC123."));
		s.flags = FONTF_NONE;
		t("and only in small caps", width(&s, "ABC") == caps &&
				width(&s, "abc") > small);
	}
	{
		FT_Glyph glyph;
		FT_Bitmap *b;
		size_t off = 0;
		int w, h, inside, edge = 0, y, x, fill, advance;

		glyph = fb_getglyph_run(&s, "I", 1, &off);
		b = &((FT_BitmapGlyph) glyph)->bitmap;
		w = b->width;
		h = b->rows;
		advance = glyph->advance.x >> 16;
		fill = b->buffer[b->pitch * (h / 2) + w / 2];
		s.stroke = 2 * PLOT_STYLE_SCALE;
		off = 0;
		glyph = fb_getglyph_run(&s, "I", 1, &off);
		b = &((FT_BitmapGlyph) glyph)->bitmap;
		y = b->rows / 2;
		inside = b->buffer[b->pitch * y + b->width / 2];
		for (x = 0; x < (int) b->width; x++)
			if (b->buffer[b->pitch * y + x] > edge)
				edge = b->buffer[b->pitch * y + x];
		t("a letter's outline is hollow", fill > 200 && inside < 128 &&
				edge > 200);
		t("half out of it", (int) b->width >= w + 1 &&
				(int) b->width <= w + 4 &&
				(int) b->rows >= h + 1 && (int) b->rows <= h + 4);
		t("and as wide as it", glyph->advance.x >> 16 == advance &&
				off == 1);
	}
	fb_font_finalise();
	return bad != 0;
}
