/*
 * The console's own fonts, for the characters the bundled ones lack
 * (VitaSurf).
 *
 * The bundled DejaVu has no Japanese, Chinese or Korean, and a font that
 * did would be several megabytes. Every Vita carries them already, as PVF
 * files that FreeType cannot read, so they are drawn by the system's
 * ScePvf. A font is opened when a character first needs one, and read from
 * flash as characters are asked for, not held in memory.
 *
 * This file is part of VitaSurf, a PS Vita port of NetSurf.
 * Licensed under the GNU General Public License version 2.
 */

#include <malloc.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#include <psp2/apputil.h>
#include <psp2/pvf.h>
#include <psp2/sysmodule.h>
#include <psp2/system_param.h>

#include "vita_platform.h"
#include "vita_sysfont.h"

#define FONTS 4
#define CACHE_SLOTS 2048		/* a power of two */
#define CACHE_BYTES (1536 * 1024)	/* of glyph images */
#define MARGIN 1

static struct {
	ScePvfFontId id;
	float per_unit;		/* pixels of em for a unit of character size */
	int px;			/* the size it is set to */
} fonts[FONTS];
static int nfonts;
static ScePvfLibId lib;
static int state;		/* 0 not tried, 1 open, -1 unavailable */

struct slot {
	uint32_t key;		/* 0 empty */
	bool found;
	bool drawn;
	int8_t font;
	struct vita_sysfont_glyph g;
};
static struct slot cache[CACHE_SLOTS];
static size_t cache_bytes;

static void *font_alloc(void *unused, unsigned int size)
{
	(void) unused;
	return memalign(sizeof(int), (size + sizeof(int) - 1) & ~3u);
}

static void *font_realloc(void *unused, void *old, unsigned int size)
{
	(void) unused;
	return realloc(old, (size + sizeof(int) - 1) & ~3u);
}

static void font_free(void *unused, void *p)
{
	(void) unused;
	free(p);
}

/** Open the font for a language, and find out how large its sizes are. */
static void open_font(int language, ScePvfCharCode sample)
{
	ScePvfFontStyleInfo style;
	ScePvfCharInfo info;
	ScePvfFontIndex index;
	ScePvfError error = 0;
	ScePvfFontId id;

	memset(&style, 0, sizeof style);
	style.languageCode = language;
	index = scePvfFindOptimumFont(lib, &style, &error);
	if (error != 0)
		return;
	id = scePvfOpen(lib, index, SCE_PVF_FILEBASEDSTREAM, &error);
	if (error != 0) {
		vita_log("sysfont: language %d: error 0x%08x", language,
				(unsigned int) error);
		return;
	}

	/* a full width character advances an em, which says what a unit of
	 * character size comes to whatever the library's resolution does */
	fonts[nfonts].id = id;
	fonts[nfonts].px = 0;
	fonts[nfonts].per_unit = 128.0f / 72.0f;
	scePvfSetCharSize(id, 10.125f, 10.125f);
	if (scePvfIsElement(id, sample) &&
			scePvfGetCharInfo(id, sample, &info) == 0 &&
			info.glyphMetrics.horizontalAdvance64 > 0) {
		fonts[nfonts].per_unit =
				info.glyphMetrics.horizontalAdvance64 /
				64.0f / 10.125f;
	}
	nfonts++;
}

static bool sysfont_open(void)
{
	ScePvfInitRec init = {
		NULL, FONTS, NULL, NULL, font_alloc, font_realloc, font_free
	};
	ScePvfError error = 0;
	int language = 0;

	if (state != 0)
		return state > 0;
	state = -1;

	sceSysmoduleLoadModule(SCE_SYSMODULE_PGF);
	lib = scePvfNewLib(&init, &error);
	if (error != 0) {
		vita_log("sysfont: scePvfNewLib: 0x%08x", (unsigned int) error);
		return false;
	}
	scePvfSetEM(lib, 72.0f / (10.125f * 128.0f));
	scePvfSetResolution(lib, 128.0f, 128.0f);

	/* Chinese, Japanese and Korean share code points and draw them
	 * differently: the console's language has the first word */
	sceAppUtilSystemParamGetInt(SCE_SYSTEM_PARAM_ID_LANG, &language);
	if (language == SCE_SYSTEM_PARAM_LANG_CHINESE_S ||
			language == SCE_SYSTEM_PARAM_LANG_CHINESE_T)
		open_font(SCE_PVF_LANGUAGE_C, 0x6c49);
	if (language == SCE_SYSTEM_PARAM_LANG_KOREAN)
		open_font(SCE_PVF_LANGUAGE_K, 0xac00);
	open_font(SCE_PVF_LANGUAGE_J, 0x6f22);
	if (language != SCE_SYSTEM_PARAM_LANG_CHINESE_S &&
			language != SCE_SYSTEM_PARAM_LANG_CHINESE_T)
		open_font(SCE_PVF_LANGUAGE_C, 0x6c49);
	if (language != SCE_SYSTEM_PARAM_LANG_KOREAN)
		open_font(SCE_PVF_LANGUAGE_K, 0xac00);

	vita_log("sysfont: %d system fonts open", nfonts);
	if (nfonts > 0)
		state = 1;
	return state > 0;
}

static void set_size(int font, int px)
{
	if (fonts[font].px != px) {
		float size = px / fonts[font].per_unit;

		scePvfSetCharSize(fonts[font].id, size, size);
		fonts[font].px = px;
	}
}

static void forget_images(void)
{
	int i;

	for (i = 0; i < CACHE_SLOTS; i++) {
		free(cache[i].g.pixels);
		cache[i].g.pixels = NULL;
		cache[i].drawn = false;
	}
	cache_bytes = 0;
}

/** The cache's slot for a character, its metrics filled in. */
static struct slot *lookup(uint32_t ucs4, int px, bool bold)
{
	ScePvfCharInfo info;
	struct slot *s;
	uint32_t key;
	int f;

	/* PVF has 16 bit codes; the private use area is the system's button
	 * pictures here, not what a page's icon font meant */
	if (ucs4 > 0xffff || (ucs4 >= 0xe000 && ucs4 <= 0xf8ff) ||
			!sysfont_open())
		return NULL;
	if (px < 4)
		px = 4;
	if (px > 128)
		px = 128;

	key = ucs4 | ((uint32_t) px << 16) | ((uint32_t) bold << 24);
	s = &cache[(ucs4 + (uint32_t) px * 131 + (bold ? 1031 : 0)) &
			(CACHE_SLOTS - 1)];
	if (s->key == key)
		return s->found ? s : NULL;

	if (s->g.pixels != NULL) {
		cache_bytes -= s->g.width * s->g.rows;
		free(s->g.pixels);
	}
	memset(s, 0, sizeof *s);
	s->key = key;

	for (f = 0; f < nfonts; f++) {
		if (!scePvfIsElement(fonts[f].id, ucs4))
			continue;
		set_size(f, px);
		if (scePvfGetCharInfo(fonts[f].id, ucs4, &info) != 0)
			continue;
		s->found = true;
		s->font = f;
		s->g.advance = (info.glyphMetrics.horizontalAdvance64 + 32) >> 6;
		return s;
	}
	return NULL;
}

int vita_sysfont_advance(uint32_t ucs4, int px, bool bold)
{
	struct slot *s = lookup(ucs4, px, bold);

	return s != NULL ? s->g.advance : -1;
}

const struct vita_sysfont_glyph *vita_sysfont_glyph(uint32_t ucs4, int px,
		bool bold)
{
	struct slot *s = lookup(ucs4, px, bold);
	ScePvfUserImageBufferRec image;
	ScePvfCharInfo info;
	ScePvfIrect rect;
	ScePvfFontId id;
	uint8_t *pixels;
	int width, rows, x, y;

	if (s == NULL)
		return NULL;
	if (s->drawn)
		return &s->g;

	px = (s->key >> 16) & 0xff;
	set_size(s->font, px);
	id = fonts[s->font].id;
	if (scePvfGetCharInfo(id, ucs4, &info) != 0 ||
			scePvfGetCharImageRect(id, ucs4, &rect) != 0)
		return NULL;

	if (cache_bytes > CACHE_BYTES)
		forget_images();
	s->drawn = true;
	if (rect.width == 0 || rect.height == 0) {
		s->g.width = s->g.rows = 0;
		return &s->g;
	}

	/* room for the fraction of a pixel the bearings have, and for the
	 * column bold adds */
	width = rect.width + 2 * MARGIN + (bold ? 1 : 0);
	rows = rect.height + 2 * MARGIN;
	pixels = calloc(width, rows);
	if (pixels == NULL) {
		s->drawn = false;
		return NULL;
	}

	memset(&image, 0, sizeof image);
	image.pixelFormat = SCE_PVF_USERIMAGE_DIRECT8;
	image.xPos64 = (MARGIN << 6) - info.glyphMetrics.horizontalBearingX64;
	image.yPos64 = (MARGIN << 6) + info.glyphMetrics.horizontalBearingY64;
	image.rect.width = width;
	image.rect.height = rows;
	image.bytesPerLine = width;
	image.buffer = pixels;
	if (scePvfGetCharGlyphImage(id, ucs4, &image) != 0) {
		free(pixels);
		s->drawn = false;
		return NULL;
	}

	if (bold) {
		for (y = 0; y < rows; y++) {
			uint8_t *row = pixels + y * width;

			for (x = width - 1; x > 0; x--) {
				int sum = row[x] + row[x - 1];

				row[x] = sum > 255 ? 255 : sum;
			}
		}
	}

	s->g.width = width;
	s->g.rows = rows;
	s->g.left = (info.glyphMetrics.horizontalBearingX64 >> 6) - MARGIN;
	s->g.top = (info.glyphMetrics.horizontalBearingY64 >> 6) + MARGIN;
	s->g.pixels = pixels;
	cache_bytes += width * rows;
	return &s->g;
}
