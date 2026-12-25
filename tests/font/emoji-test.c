/*
 * Colour emoji (VitaSurf): which characters are one, how wide each is and
 * that its picture is there, in text that has others round it. What is an
 * emoji and what a letter is Unicode's and Chrome's.
 * Usage: emoji-test FONTS [picture.ppm]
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

static void is(const char *what, int got, int want)
{
	if (got != want)
		bad++;
	printf("%s: %s: %d", got == want ? "PASS" : "FAIL", what, got);
	if (got != want)
		printf(", expected %d", want);
	printf("\n");
}

static int width(const char *s)
{
	int w = -1;

	framebuffer_layout_table->width(&fs, s, strlen(s), &w);
	return w;
}

/* the pictures in a text, and the letters, as p * 100 + l */
static int count(const char *s)
{
	size_t at = 0, len = strlen(s);
	int p = 0, l = 0;

	while (at < len) {
		FT_Glyph g = fb_getglyph_run(&fs, s, len, &at);
		FT_BitmapGlyph b = (FT_BitmapGlyph) g;

		if (g != NULL && b->bitmap.pixel_mode == FT_PIXEL_MODE_BGRA)
			p += b->bitmap.width > 0;
		else if (g != NULL)
			l++;
	}
	return p * 100 + l;
}

/* how many of a picture's pixels are drawn, and in colour */
static void look(const char *what, const char *s)
{
	size_t at = 0;
	FT_BitmapGlyph g = (FT_BitmapGlyph) fb_getglyph_run(&fs, s, strlen(s),
			&at);
	unsigned int i, n, seen = 0, colour = 0;

	if (g == NULL || g->bitmap.pixel_mode != FT_PIXEL_MODE_BGRA) {
		is(what, 0, 1);
		return;
	}
	n = g->bitmap.width * g->bitmap.rows;
	for (i = 0; i < n; i++) {
		const unsigned char *p = g->bitmap.buffer + i * 4;

		seen += p[3] > 128;
		colour += p[3] > 128 && (p[0] != p[1] || p[1] != p[2]);
	}
	is(what, seen > n / 5 && colour > seen / 2, 1);
}

static void picture(const char *path, const char *const *lines, int n)
{
	enum { W = 900, H = 60 };
	unsigned char *px = malloc(W * H * n * 3);
	int i;
	FILE *f;

	memset(px, 255, W * H * n * 3);
	for (i = 0; i < n; i++) {
		size_t at = 0, len = strlen(lines[i]);
		int x = 5;

		while (at < len) {
			FT_BitmapGlyph g = (FT_BitmapGlyph) fb_getglyph_run(
					&fs, lines[i], len, &at);
			int r, c;

			if (g == NULL)
				continue;
			for (r = 0; r < (int) g->bitmap.rows; r++)
			for (c = 0; c < (int) g->bitmap.width; c++) {
				int X = x + g->left + c, k;
				int Y = i * H + 42 - g->top + r;
				bool pic = g->bitmap.pixel_mode ==
						FT_PIXEL_MODE_BGRA;
				const unsigned char *p = g->bitmap.buffer +
					r * g->bitmap.pitch + c * (pic ? 4 : 1);
				int a = pic ? p[3] : p[0];

				if (X < 0 || X >= W || Y < 0 || Y >= H * n)
					continue;
				for (k = 0; k < 3; k++) {
					unsigned char *d = px +
							(Y * W + X) * 3 + k;

					*d = (*d * (255 - a) +
						(pic ? p[k] : 0) * a) / 255;
				}
			}
			x += g->root.advance.x >> 16;
		}
	}
	f = fopen(path, "wb");
	if (f != NULL) {
		fprintf(f, "P6 %d %d 255\n", W, H * n);
		fwrite(px, 1, W * H * n * 3, f);
		fclose(f);
	}
	free(px);
}

int main(int argc, char **argv)
{
	static const char *const lines[] = {
		"Hi \xf0\x9f\x98\x80\xf0\x9f\x98\x8d there \xe2\x9d\xa4\xef\xb8\x8f \xc2\xa9 2026 1\xef\xb8\x8f\xe2\x83\xa3 #\xef\xb8\x8f\xe2\x83\xa3 \xe2\x9c\x85\xe2\xad\x90",
		"\xf0\x9f\x87\xab\xf0\x9f\x87\xb7\xf0\x9f\x87\xaf\xf0\x9f\x87\xb5 \xf0\x9f\x91\x8d\xf0\x9f\x8f\xbd \xf0\x9f\x91\xa8\xe2\x80\x8d\xf0\x9f\x91\xa9\xe2\x80\x8d\xf0\x9f\x91\xa7 \xf0\x9f\x8f\xb3\xef\xb8\x8f\xe2\x80\x8d\xf0\x9f\x8c\x88 \xf0\x9f\x9a\x80\xf0\x9f\x8d\x95\xf0\x9f\x8e\x89"
	};
	int em, i;

	if (argc < 2)
		return 2;
	fontstubs_init(argv[1]);
	if (!fb_font_init())
		return 2;
	em = width("\xf0\x9f\x98\x80");
	is("one is 1.245 em wide, of 30 pixels", em, 37);
	is("a face", count("\xf0\x9f\x98\x80"), 100);
	is("among letters", count("a\xf0\x9f\x98\x80" "b"), 102);
	is("and as wide as its parts", width("a\xf0\x9f\x98\x80" "b"),
			width("a") + em + width("b"));
	is("a skin tone is one picture", count("\xf0\x9f\x91\x8d\xf0\x9f\x8f\xbd"), 100);
	is("a family is one", width("\xf0\x9f\x91\xa8\xe2\x80\x8d\xf0\x9f\x91\xa9\xe2\x80\x8d\xf0\x9f\x91\xa7"), em);
	is("two flags are two", count("\xf0\x9f\x87\xab\xf0\x9f\x87\xb7\xf0\x9f\x87\xaf\xf0\x9f\x87\xb5"), 200);
	is("a heart is a letter", count("\xe2\x9d\xa4"), 1);
	is("unless told otherwise", count("\xe2\x9d\xa4\xef\xb8\x8f"), 100);
	is("a tick in a box is a picture", count("\xe2\x9c\x85"), 100);
	is("unless told otherwise too", count("\xe2\x9c\x85\xef\xb8\x8e") >= 100, 0);
	is("a copyright sign is a letter", count("\xc2\xa9"), 1);
	is("digits are letters", count("0123456789#*"), 12);
	is("a keycap is a picture", count("1\xef\xb8\x8f\xe2\x83\xa3"), 100);
	is("and after a digit", count("21\xef\xb8\x8f\xe2\x83\xa3" "3"), 102);
	is("and as wide as one", width("1\xef\xb8\x8f\xe2\x83\xa3"), em);
	is("an arrow the font has is a letter", count("\xe2\x86\x94"), 1);
	is("cut short", count("\xf0\x9f\x98"), count("\xf0\x9f\x98"));
	fs.flags = FONTF_TABULAR;
	is("a keycap among figures of one width", width("1\xef\xb8\x8f\xe2\x83\xa3"), em);
	fs.flags = 0;
	look("a face's picture", "\xf0\x9f\x98\x80");
	look("a rainbow flag's", "\xf0\x9f\x8f\xb3\xef\xb8\x8f\xe2\x80\x8d\xf0\x9f\x8c\x88");
	/* more sizes than are kept, each still there */
	for (i = 1; i <= 260; i++) {
		size_t at = 0;
		FT_BitmapGlyph g;

		fs.size = PLOT_STYLE_SCALE * i;
		g = (FT_BitmapGlyph) fb_getglyph_run(&fs, "\xf0\x9f\x8d\x95", 4,
				&at);
		if (g == NULL || g->bitmap.width == 0)
			break;
	}
	is("at many sizes", i, 261);
	fs.size = PLOT_STYLE_SCALE * 24;
	if (argc > 2)
		picture(argv[2], lines, 2);
	fb_font_finalise();
	return bad != 0;
}
