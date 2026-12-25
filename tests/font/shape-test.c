/*
 * Text that has to be shaped (VitaSurf): Hindi, Bengali, Thai and the rest.
 * How wide it is is Chrome's with the same fonts; measuring, pointing and
 * drawing have to agree.
 * Usage: shape-test FONTS [picture.ppm]
 */
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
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
static plot_font_style_t fs = { .size = PLOT_STYLE_SCALE * 24,
	.weight = 400, .family = PLOT_FONT_FAMILY_SANS_SERIF };

static const struct {
	const char *name, *text;
	int width;	/* at 24pt and 90 dpi: 30 pixels to the em */
} samples[] = {
#include "shape-samples.h"
};

static void ok(bool good, const char *name, const char *what, int got, int want)
{
	bad += !good;
	printf("%s: %s: %s %d", good ? "PASS" : "FAIL", name, what, got);
	if (!good)
		printf(", expected %d", want);
	printf("\n");
}

static unsigned char page[900][1100];

static void paint(const char *s, int x, int y)
{
	size_t at = 0, len = strlen(s);

	while (at < len) {
		FT_BitmapGlyph b = (FT_BitmapGlyph) fb_getglyph_run(&fs, s,
				len, &at);
		unsigned int i, j;

		if (b == NULL)
			continue;
		for (j = 0; j < b->bitmap.rows; j++)
			for (i = 0; i < b->bitmap.width; i++) {
				int px = x + b->left + (int) i;
				int py = y - b->top + (int) j;
				unsigned char v = b->bitmap.buffer[
						j * b->bitmap.pitch + i];

				if (b->bitmap.pixel_mode == FT_PIXEL_MODE_GRAY
						&& px >= 0 && py >= 0 &&
						px < 1100 && py < 900 &&
						page[py][px] < v)
					page[py][px] = v;
			}
		x += b->root.advance.x >> 16;
	}
}

int main(int argc, char **argv)
{
	unsigned int k, round;

	fontstubs_init(argv[1]);
	if (!fb_font_init())
		return 1;
	for (k = 0; k < sizeof(samples) / sizeof(samples[0]); k++) {
		const char *s = samples[k].text;
		size_t len = strlen(s), at, off;
		int w = 0, sum = 0, n = 0, empty = 0, x = 0;

		framebuffer_layout_table->width(&fs, s, len, &w);
		for (at = 0; at < len; n++) {
			FT_Glyph g = fb_getglyph_run(&fs, s, len, &at);

			if (g == NULL)
				empty++;
			else
				sum += g->advance.x >> 16;
		}
		ok(n > 4 && n < (int) len / 3 + 14, samples[k].name, "clusters", n,
				(int) len / 3);
		/* its spaces are the sans face's, which are wider */
		ok(abs(w - samples[k].width) <= 1 + samples[k].width / 28,
				samples[k].name, "wide", w, samples[k].width);
		ok(sum == w && empty == 0, samples[k].name, "drawn as wide",
				sum, w);
		framebuffer_layout_table->position(&fs, s, len, w + 5, &off, &x);
		ok(off == len && x == w, samples[k].name,
				"a point past the end", x, w);
		framebuffer_layout_table->position(&fs, s, len, w / 2, &off, &x);
		ok(abs(x - w / 2) <= 40 && off < len &&
				((unsigned char) s[off] & 0xc0) != 0x80,
				samples[k].name, "a point half way", x, w / 2);
		paint(s, 20, 45 + (int) k * 50);
	}
	/* bold is bolder, and no cache gives one for the other */
	for (round = 0; round < 2; round++) {
		size_t a = 0, b = 0;
		FT_BitmapGlyph g;
		long thin = 0, thick = 0;
		unsigned int i;

		g = (FT_BitmapGlyph) fb_getglyph_run(&fs, samples[0].text,
				strlen(samples[0].text), &a);
		for (i = 0; i < g->bitmap.rows * g->bitmap.pitch; i++)
			thin += g->bitmap.buffer[i];
		fs.weight = 700;
		g = (FT_BitmapGlyph) fb_getglyph_run(&fs, samples[0].text,
				strlen(samples[0].text), &b);
		for (i = 0; i < g->bitmap.rows * g->bitmap.pitch; i++)
			thick += g->bitmap.buffer[i];
		fs.weight = 400;
		ok(thick > thin * 11 / 10 && a == b, "bold", "ink", (int) thick,
				(int) thin);
	}
	/* many sizes: the caches throw out and go on */
	for (round = 0; round < 40; round++) {
		fs.size = PLOT_STYLE_SCALE * (8 + round);
		for (k = 0; k < sizeof(samples) / sizeof(samples[0]); k++) {
			size_t at = 0, len = strlen(samples[k].text);

			while (at < len) {
				size_t from = at;

				fb_getglyph_run(&fs, samples[k].text, len, &at);
				from = from < at ? from : at;
				fb_getglyph_outline(&fs, samples[k].text, len,
						&from);
			}
		}
	}
	fs.size = PLOT_STYLE_SCALE * 24;
	{
		/* cut off in the middle of a letter, and marks alone */
		static const char odd[] = "\xe0\xa4\x95\xe0\xa5\x8d\xe0\xa4";
		static const char mark[] = "\xe0\xa5\x8d\xe0\xa4\xbf";
		size_t at = 0;
		int w = 0;

		while (at < sizeof(odd) - 1)
			fb_getglyph_run(&fs, odd, sizeof(odd) - 1, &at);
		framebuffer_layout_table->width(&fs, mark, sizeof(mark) - 1, &w);
		ok(w > 0, "marks alone", "wide", w, 1);
	}
	if (argc > 2) {
		FILE *f = fopen(argv[2], "wb");
		int x, y;

		fprintf(f, "P5 1100 900 255\n");
		for (y = 0; y < 900; y++)
			for (x = 0; x < 1100; x++)
				fputc(255 - page[y][x], f);
		fclose(f);
	}
	fb_font_finalise();
	return bad != 0;
}
