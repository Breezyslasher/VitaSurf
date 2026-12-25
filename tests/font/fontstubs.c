/* The few things font_freetype.c reaches for outside itself. The font
 * paths and the cache size come from options; give it the values the
 * Vita build uses so the measurement is the one that matters. */
#include <stddef.h>
#include <string.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include "utils/nsoption.h"

char **respaths;
struct netsurf_table;
struct netsurf_table *guit;
int browser_get_dpi(void) { return 90; }

struct nsoption_s *nsoptions;
static struct nsoption_s opts[NSOPTION_LISTEND];

static char *font(const char *dir, const char *name)
{
	static char paths[10][1024];
	static int n;

	snprintf(paths[n], sizeof(paths[n]), "%s/%s", dir, name);
	return paths[n++];
}

static const char *fonts;

void fontstubs_init(const char *dir)
{
	fonts = dir;
	nsoptions = opts;
	opts[NSOPTION_fb_font_cachesize].value.i = 2048;
	opts[NSOPTION_fb_face_sans_serif].value.s = font(dir, "DejaVuSans.ttf");
	opts[NSOPTION_fb_face_sans_serif_bold].value.s = font(dir, "DejaVuSans-Bold.ttf");
	opts[NSOPTION_fb_face_sans_serif_italic].value.s = font(dir, "DejaVuSans-Oblique.ttf");
	opts[NSOPTION_fb_face_sans_serif_italic_bold].value.s = font(dir, "DejaVuSans-BoldOblique.ttf");
	opts[NSOPTION_fb_face_serif].value.s = font(dir, "DejaVuSerif.ttf");
	opts[NSOPTION_fb_face_serif_bold].value.s = font(dir, "DejaVuSerif-Bold.ttf");
	opts[NSOPTION_fb_face_monospace].value.s = font(dir, "DejaVuSansMono.ttf");
	opts[NSOPTION_fb_face_monospace_bold].value.s = font(dir, "DejaVuSansMono-Bold.ttf");
	opts[NSOPTION_fb_face_cursive].value.s = font(dir, "DejaVuSans.ttf");
	opts[NSOPTION_fb_face_fantasy].value.s = font(dir, "DejaVuSans.ttf");
	opts[NSOPTION_font_min_size].value.i = 85;
}

char *filepath_sfind(char **respath, char *filepath, const char *filename)
{
	(void)respath;
	if (filename == NULL) return NULL;
	sprintf(filepath, "%s/%s", fonts, filename);
	return filepath;
}

/* what is beside the fonts, resources/emoji.pak */
char *filepath_find(char **respath, const char *filename)
{
	char *path = malloc(strlen(fonts) + strlen(filename) + 5);

	(void)respath;
	if (path != NULL) sprintf(path, "%s/../%s", fonts, filename);
	return path;
}

/* nslog, reduced to nothing: this test is about widths, not logging */
struct nslog_category_s { int x; };
struct nslog_category_s __nslog_category_netsurf;
void nslog_log(const char *f, const char *fn, int l, void *c, const char *fmt, ...)
{ (void)f;(void)fn;(void)l;(void)c;(void)fmt; }

/* the counters the browser's log reports */
unsigned int vitasurf_us_lookup, vitasurf_us_font, vitasurf_font_lookups,
		vitasurf_font_calls, vitasurf_font_chars;
