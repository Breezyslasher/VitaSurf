/*
 * Copyright 2026 VitaSurf contributors
 *
 * This file is part of VitaSurf, a PS Vita port of NetSurf.
 * Licensed under the GNU General Public License version 2.
 */

/**
 * \file
 * Drawing for the 2D canvas context (VitaSurf).
 *
 * A page draws its charts into a <canvas>, and NetSurf already paints
 * whatever bitmap the canvas element carries: this fills that bitmap in.
 * The engine hands over paths a script has built, already flattened to
 * line segments and in canvas pixels, and the rasteriser here fills or
 * strokes them.
 */

#ifndef VITASURF_CANVAS_H
#define VITASURF_CANVAS_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

struct bitmap;
struct dom_node;
struct vita_canvas;

/** What a fill or a stroke lays down. */
enum vita_canvas_paint_kind {
	CANVAS_PAINT_SOLID = 0,
	CANVAS_PAINT_LINEAR = 1,
	CANVAS_PAINT_RADIAL = 2,
	CANVAS_PAINT_CONIC = 3,
	CANVAS_PAINT_IMAGE = 4
};

/** One colour stop of a gradient. */
struct vita_canvas_stop {
	double offset;		/**< 0 to 1 along the gradient */
	uint32_t rgba;		/**< 0xRRGGBBAA */
};

/**
 * Pixels to draw from: another canvas, or an image the page has loaded.
 *
 * The channel offsets say where red, green, blue and alpha sit in each
 * four byte pixel, because a bitmap's layout is a build-time choice.
 */
struct vita_canvas_image {
	const unsigned char *pixels;
	int width;
	int height;
	int stride;			/**< bytes between rows */
	int ro, go, bo, ao;		/**< channel offsets */
	bool premultiplied;		/**< colours already scaled by alpha */
};

/**
 * A colour, a gradient of them, or a picture.
 *
 * A gradient's own coordinates are those of the space it was made in, and
 * inv takes a canvas pixel there; for a picture it takes one to the
 * picture's pixels.
 */
struct vita_canvas_paint {
	enum vita_canvas_paint_kind kind;
	uint32_t rgba;			/**< the colour, when solid */
	double x0, y0, r0;		/**< start point, and its radius */
	double x1, y1, r1;		/**< end point, and its radius */
	double angle;			/**< where a conic gradient starts */
	const struct vita_canvas_stop *stops;
	int n_stops;
	double inv[6];			/**< from the canvas to the paint */
	struct vita_canvas_image img;
	double sx0, sy0, sx1, sy1;	/**< the part of the picture shown */
	bool smooth;			/**< mix its pixels */
	bool repeat_x, repeat_y;	/**< and show it over and over */
	bool edge;			/**< past its edge is its edge's
					 *   colour, not nothing */
};

/** A font as fillText is asked for one. */
struct vita_canvas_font {
	double size;			/**< in pixels */
	int family;			/**< a plot_font_generic_family_t */
	const char *names;		/**< the families asked for by name,
					 *   separated by newlines */
	int weight;			/**< 1 to 1000 */
	bool italic;
	double letter, word;		/**< room added after each letter, and
					 *   each space */
};

/** Where drawing shows: a rectangle, and in it a mask of how much. */
struct vita_canvas_clip {
	int x0, y0, x1, y1;
	const unsigned char *mask;	/**< x1 - x0 a row, or NULL: all */
};

/** How what is drawn is put on what is there; CANVAS_OP_NAMES' order. */
enum vita_canvas_op {
	CANVAS_OP_OVER, CANVAS_OP_IN, CANVAS_OP_OUT, CANVAS_OP_ATOP,
	CANVAS_OP_DST_OVER, CANVAS_OP_DST_IN, CANVAS_OP_DST_OUT,
	CANVAS_OP_DST_ATOP, CANVAS_OP_XOR, CANVAS_OP_COPY, CANVAS_OP_LIGHTER,
	CANVAS_OP_MULTIPLY, CANVAS_OP_SCREEN, CANVAS_OP_OVERLAY,
	CANVAS_OP_DARKEN, CANVAS_OP_LIGHTEN, CANVAS_OP_DODGE, CANVAS_OP_BURN,
	CANVAS_OP_HARD, CANVAS_OP_SOFT, CANVAS_OP_DIFFERENCE,
	CANVAS_OP_EXCLUSION, CANVAS_OP_HUE, CANVAS_OP_SATURATION,
	CANVAS_OP_COLOR, CANVAS_OP_LUMINOSITY,
	CANVAS_OP_CLEAR,		/**< clearRect's */
	CANVAS_OP_COUNT
};

/** The part of a context's state every drawing call uses. */
struct vita_canvas_state {
	double alpha;			/**< globalAlpha */
	enum vita_canvas_op op;
	struct vita_canvas_clip clip;
	bool clipped;			/**< there is a clip */
	uint32_t shadow;		/**< its colour; none while clear */
	double shadow_x, shadow_y, shadow_blur;
};

/** What a line is drawn with, in the space of m. */
struct vita_canvas_pen {
	double width;
	double miter;			/**< miterLimit */
	int cap;			/**< 0 butt, 1 round, 2 square */
	int join;			/**< 0 miter, 1 round, 2 bevel */
	const double *dash;
	int n_dash;
	double dash_offset;
	double m[6];			/**< the context's transform */
};

/**
 * The drawing surface of a canvas element, made if it has none yet.
 *
 * The bitmap is attached to the node the way NetSurf's own canvas
 * binding attaches it, so the renderer finds it without being told.
 * Asking again with a different size makes a new one.
 *
 * \param node    the CANVAS element
 * \param width   its width attribute in pixels
 * \param height  its height attribute in pixels
 * \return the surface, or NULL if it could not be made
 */
struct vita_canvas *vita_canvas_get(struct dom_node *node,
				    int width, int height);

/**
 * The same, with a limit of its own on what every canvas together may
 * hold (VitaSurf): a video's picture is kept this way, and a page's
 * canvases do not crowd it out.
 */
struct vita_canvas *vita_canvas_get_limit(struct dom_node *node,
					  int width, int height,
					  unsigned int limit);

/** A canvas's pixels, four bytes each, and the bytes between rows. */
unsigned char *vita_canvas_pixels(struct vita_canvas *c, int *stride);

/** Whether the bitmaps keep blue first in memory, rather than red. */
bool vita_canvas_bgra(void);

/** How much memory every canvas on the page is holding, in bytes. */
unsigned int vita_canvas_bytes(void);

/**
 * Fill a path.
 *
 * \param pts      x and y of every point in canvas pixels, subpath after
 *                 subpath
 * \param counts   how many points each subpath has, negative if closed
 * \param nsub     how many subpaths there are
 * \param paint    what to lay down
 * \param evenodd  true for the even-odd rule, false for nonzero
 */
void vita_canvas_fill_path(struct vita_canvas *c, const double *pts,
			   const int *counts, int nsub,
			   const struct vita_canvas_paint *paint,
			   bool evenodd, const struct vita_canvas_state *st);

/** Stroke a path. */
void vita_canvas_stroke_path(struct vita_canvas *c, const double *pts,
			     const int *counts, int nsub,
			     const struct vita_canvas_paint *paint,
			     const struct vita_canvas_pen *pen,
			     const struct vita_canvas_state *st);

/**
 * Cut a clip down to a path. The mask made, if one was needed, is the
 * caller's to free.
 *
 * \param old  the clip there is, or NULL
 * \return false with no memory
 */
bool vita_canvas_clip_path(int width, int height, const double *pts,
			   const int *counts, int nsub, bool evenodd,
			   const struct vita_canvas_clip *old,
			   struct vita_canvas_clip *out);

/** Whether a point is in a path, or with a pen in its stroke. */
bool vita_canvas_hit(const double *pts, const int *counts, int nsub,
		     bool evenodd, const struct vita_canvas_pen *pen,
		     double x, double y);

/**
 * Draw a run of text, as fillText and strokeText do.
 *
 * The glyphs come from the frontend's own font engine, so a canvas and
 * the page around it are drawn in the same typefaces.
 *
 * \param x, y      where the text goes, before alignment is applied
 * \param m         the context's transform
 * \param utf8, len the text
 * \param align     0 left, 1 centre, 2 right
 * \param baseline  0 alphabetic, 1 top, 2 middle, 3 bottom, 4 hanging,
 *                  5 ideographic
 * \param max_width squeeze it into this, unless 0
 * \param pen       to stroke it with, or NULL to fill it
 */
void vita_canvas_text(struct vita_canvas *c, double x, double y,
		      const double *m, const char *utf8, unsigned int len,
		      const struct vita_canvas_font *font,
		      const struct vita_canvas_paint *paint, int align,
		      int baseline, double max_width,
		      const struct vita_canvas_pen *pen,
		      const struct vita_canvas_state *st);

/** Where a run of text falls about the point it starts at. */
struct vita_canvas_text_box {
	double width;
	double left, right;	/**< of its ink, rightwards */
	double top, bottom;	/**< of its ink, up from the baseline */
	double ascent, descent;	/**< of its font */
};

/** Measure a run of text: roughly, where there is no font engine. */
void vita_canvas_text_box(const char *utf8, unsigned int len,
			  const struct vita_canvas_font *font,
			  struct vita_canvas_text_box *out);

/**
 * Draw part of an image into the canvas.
 *
 * \param img     where the pixels come from
 * \param sx, sy  the top left of the part of the image to take
 * \param sw, sh  how much of the image to take
 * \param m       maps the unit square onto the destination in canvas
 *                pixels: the context's transform with the destination
 *                rectangle folded in, so a rotated drawImage works
 * \param smooth  true to sample between pixels, false to take the
 *                nearest one
 */
void vita_canvas_draw_image(struct vita_canvas *c,
			    const struct vita_canvas_image *img,
			    double sx, double sy, double sw, double sh,
			    const double *m, bool smooth,
			    const struct vita_canvas_state *st);

/**
 * An image as a file.
 *
 * \param kind     0 PNG, 1 JPEG
 * \param quality  a JPEG's, 0 to 1
 * \param out      the file, the caller's to free
 * \return false with no memory
 */
bool vita_canvas_encode(const struct vita_canvas_image *img, int kind,
			double quality, unsigned char **out, size_t *len);

/** The picture a node keeps as a canvas's is, if it has one: a video's. */
bool vita_canvas_kept(struct dom_node *node, struct vita_canvas_image *img);

/** Wipe an element's surface, as setting its width or height does. */
void vita_canvas_wipe(struct dom_node *node);

/** Give back an element's surface: it is blank again if asked for. */
void vita_canvas_free(struct dom_node *node);

/**
 * Copy a rectangle of the canvas out, as getImageData wants it: bytes
 * in red, green, blue, alpha order with the alpha not multiplied in.
 *
 * Pixels outside the canvas come back transparent black, which is what
 * the specification asks for.
 *
 * \param out  w * h * 4 bytes to fill
 */
void vita_canvas_read_pixels(struct vita_canvas *c, int x, int y,
			     int w, int h, unsigned char *out);

/**
 * Put a rectangle of pixels back, replacing what was there.
 *
 * \param in            the source, in_w * in_h pixels, RGBA
 * \param sx, sy        the part of the source to take
 * \param sw, sh        how much of it
 * \param dx, dy        where it goes in the canvas
 */
void vita_canvas_write_pixels(struct vita_canvas *c, const unsigned char *in,
			      int in_w, int in_h, int sx, int sy,
			      int sw, int sh, int dx, int dy);

/** The canvas as an image, so one canvas can be drawn into another. */
bool vita_canvas_as_image(struct vita_canvas *c,
			  struct vita_canvas_image *img);

/** A NetSurf bitmap as an image, for drawing a loaded picture. */
bool vita_canvas_image_of_bitmap(struct bitmap *bitmap,
				 struct vita_canvas_image *img);

/** Tell the renderer the bitmap changed. */
void vita_canvas_finish(struct vita_canvas *c);

#endif
