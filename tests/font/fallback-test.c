/*
 * A character a style's face has no glyph for is measured, and drawn, from
 * the next face that has one (VitaSurf): the web faces the family list
 * names, then the bundled face, then the bundled sans. The faces are the
 * bundled ones, given to the font code as web fonts: DejaVu Sans Mono has
 * no Asomtavruli, the old Georgian capitals, and neither it nor DejaVu
 * Serif has Hebrew. DejaVu Sans has both.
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
#include "netsurf/layout.h"
#include "frontends/framebuffer/font.h"
#include "frontends/framebuffer/font_freetype.h"

extern struct gui_layout_table *framebuffer_layout_table;
void fontstubs_init(const char *dir);

static int bad;

static void is(const char *what, int got, int want)
{
	if (got != want)
		bad++;
	printf("%s: %s: %d%s", got == want ? "PASS" : "FAIL", what, got,
			got == want ? "\n" : "");
	if (got != want)
		printf(", expected %d\n", want);
}

static bool add(const char *dir, const char *file, const char *family)
{
	char path[1024];
	FILE *f;
	long n;
	uint8_t *data;

	snprintf(path, sizeof(path), "%s/%s", dir, file);
	f = fopen(path, "rb");
	if (f == NULL)
		return false;
	fseek(f, 0, SEEK_END);
	n = ftell(f);
	rewind(f);
	data = malloc(n);
	if (data == NULL || fread(data, 1, n, f) != (size_t) n)
		return false;
	fclose(f);
	/* the font code has the data now, taken or not */
	return framebuffer_layout_table->add_face(family, 400, false, data,
			n) == NSERROR_OK;
}

static int width(const plot_font_style_t *s, const char *t)
{
	int w = -1;

	framebuffer_layout_table->width(s, t, strlen(t), &w);
	return w;
}

/** The width of the glyphs drawn for a string. */
static int drawn(const plot_font_style_t *s, const char *t)
{
	size_t off = 0, len = strlen(t);
	int w = 0;

	while (off < len) {
		FT_Glyph g = fb_getglyph_run(s, t, len, &off);
		if (g != NULL)
			w += g->advance.x >> 16;
	}
	return w;
}

int main(int argc, char **argv)
{
	/* U+10A0 to U+10A2, and U+05D0 to U+05D1 */
	static const char geo[] =
			"\xe1\x82\xa0\xe1\x82\xa1\xe1\x82\xa2";
	static const char heb[] = "\xd7\x90\xd7\x91";
	plot_font_style_t sans = { .family = PLOT_FONT_FAMILY_SANS_SERIF,
		.size = 16 * PLOT_STYLE_SCALE, .weight = 400 };
	plot_font_style_t serif = sans, mono, both, none;
	lwc_string *one[2] = { NULL, NULL }, *two[3] = { NULL, NULL, NULL };
	lwc_string *gone[2] = { NULL, NULL };
	char text[64];
	size_t at;
	int x, i;
	uint8_t *junk;

	if (argc < 2)
		return 2;
	fontstubs_init(argv[1]);
	if (!fb_font_init() ||
			!add(argv[1], "DejaVuSansMono.ttf", "Web Mono") ||
			!add(argv[1], "DejaVuSerif.ttf", "Web Serif")) {
		printf("FAIL: the faces were not taken\n");
		return 1;
	}
	lwc_intern_string("Web Mono", 8, &one[0]);
	lwc_intern_string("Web Serif", 9, &two[1]);
	lwc_intern_string("Not Here", 8, &gone[0]);
	two[0] = one[0];
	serif.family = PLOT_FONT_FAMILY_SERIF;
	mono = both = none = sans;
	mono.families = one;
	both.families = two;
	none.families = gone;

	is("Latin is the web face's", width(&mono, "iiii"), width(&mono, "MMMM"));
	is("Georgian falls back to the bundled sans", width(&mono, geo),
			width(&sans, geo));
	is("or to the next web face", width(&both, geo), width(&serif, geo));
	is("Hebrew, past two web faces, to the sans", width(&both, heb),
			width(&sans, heb));
	is("and from the bundled serif to the sans", width(&serif, heb),
			width(&sans, heb));
	is("a family with no face is the bundled sans", width(&none, geo),
			width(&sans, geo));
	is("what is drawn is what is measured", drawn(&both, geo),
			width(&both, geo));
	is("a glyph found is not a missing one",
			width(&both, geo) != 3 * width(&mono, "i"), 1);

	/* mixed in one run, measured the same by position and split */
	snprintf(text, sizeof(text), "ab %s cd %s", geo, heb);
	for (i = 0; i < 2; i++) {
		framebuffer_layout_table->position(&both, text, strlen(text),
				100000, &at, &x);
		is("a mixed run by position", x, width(&both, text));
	}
	is("its end", (int) at, (int) strlen(text));
	framebuffer_layout_table->split(&both, text, strlen(text), 100000,
			&at, &x);
	is("a mixed run by split", x, width(&both, text));
	is("mixed, drawn", drawn(&both, text), width(&both, text));

	/* a face FreeType cannot read is refused, and freed once */
	junk = calloc(1, 4096);
	is("a font of zeros is refused", framebuffer_layout_table->add_face(
			"Junk", 400, false, junk, 4096) != NSERROR_OK, 1);

	fb_font_finalise();
	lwc_string_unref(one[0]);
	lwc_string_unref(two[1]);
	lwc_string_unref(gone[0]);
	printf("%d failed\n", bad);
	return bad != 0;
}
