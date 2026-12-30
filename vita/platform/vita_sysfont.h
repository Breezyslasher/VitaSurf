/*
 * The console's own fonts, for the characters the bundled ones lack
 * (VitaSurf): see vita_sysfont.c.
 *
 * This file is part of VitaSurf, a PS Vita port of NetSurf.
 * Licensed under the GNU General Public License version 2.
 */

#ifndef VITASURF_SYSFONT_H
#define VITASURF_SYSFONT_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/** A character of a system font: 8 bit coverage, a row \a width long. */
struct vita_sysfont_glyph {
	int width;
	int rows;
	int left;	/* from the pen to the image */
	int top;	/* from the baseline up to its first row */
	int advance;	/* in pixels */
	uint8_t *pixels;	/* NULL for a blank one */
};

/**
 * The text about to be measured or drawn, in UTF-8: its ideographs all come
 * from one font. Chinese, Japanese and Korean share most of them, and a font
 * each: taken a character at a time, a line of simplified Chinese was in the
 * Japanese font but for those it lacks, in the heavier Chinese one. Text with
 * kana is Japanese's, and any other the first font's that has all of it.
 */
void vita_sysfont_text(const char *text, size_t len);

/** How far a character advances at \a px pixels, or -1 if no font has it. */
int vita_sysfont_advance(uint32_t ucs4, int px, bool bold);

/** Draw a character; the glyph is good until the next call. NULL if no
 * font has it. */
const struct vita_sysfont_glyph *vita_sysfont_glyph(uint32_t ucs4, int px,
		bool bold);

#endif
