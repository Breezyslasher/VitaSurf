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
 * Every chart on a dashboard is a canvas, and with nothing behind the
 * context the page drew nothing at all: openmediavault's processor and
 * memory gauges were empty cards. The context in the engine keeps the
 * state and flattens curves, and hands the paths here in canvas pixels;
 * this file owns the bitmap and turns paths into pixels.
 *
 * A shape is cut into rows, a row into sub-scanlines, and how much of
 * each pixel they cover is added up exactly along the row, so an edge is
 * as smooth as sixteen steps a row make it; a shape with very many edges
 * gets four. Everything drawn is such a coverage -- a path, a stroke, a
 * large glyph, a picture's quadrilateral -- with a paint, and goes on the
 * canvas through one place, canvas_lay, which has the clip and the
 * compositing in it.
 */
#include <math.h>
#include <stdlib.h>

#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif

#include <setjmp.h>
#include <stdio.h>
#include <string.h>

#include <ft2build.h>
#include FT_FREETYPE_H
#include FT_GLYPH_H
#include FT_OUTLINE_H

#include <jpeglib.h>
#include <png.h>

#include <dom/dom.h>

#include "utils/corestrings.h"
#include "utils/errors.h"
#include "utils/utils.h"
#include "netsurf/bitmap.h"
#include "netsurf/browser.h"
#include "netsurf/plot_style.h"
#include "netsurf/layout.h"
#include "desktop/gui_internal.h"
#include "desktop/bitmap.h"

#include "canvas.h"

/*
 * The frontend's font engine, so a chart's labels look like the rest of
 * the page. A build with no such engine -- the test harness is one --
 * leaves these undefined and draws no text.
 */
extern FT_Glyph fb_getglyph_run(const plot_font_style_t *fstyle,
		const char *text, size_t len, size_t *off)
		__attribute__((weak));
extern FT_Glyph fb_getglyph_outline(const plot_font_style_t *fstyle,
		const char *text, size_t len, size_t *off)
		__attribute__((weak));

/** Total canvas bitmap memory allowed, to keep a page off the heap. */
#define CANVAS_BYTES_MAX (24 * 1024 * 1024)

/** The largest canvas taken, in pixels each way. */
#define CANVAS_SIDE_MAX 4096

struct vita_canvas {
	struct bitmap *bitmap;
	int width;
	int height;
	int stride;		/**< bytes between rows */
	unsigned char *pixels;
};

static unsigned int canvas_bytes;

static void canvas_recip_init(void);

/* exported function documented in canvas.h */
unsigned int vita_canvas_bytes(void)
{
	return canvas_bytes;
}


/**
 * Let go of a canvas bitmap the document no longer has a node for.
 */
static void canvas_user_data_handler(dom_node_operation op, dom_string *key,
				     void *data, struct dom_node *src,
				     struct dom_node *dst)
{
	struct bitmap *bitmap = data;

	(void) src;
	(void) dst;

	if (dom_string_isequal(key,
			corestring_dom___ns_key_canvas_node_data) == false ||
			bitmap == NULL) {
		return;
	}

	switch (op) {
	case DOM_NODE_DELETED:
		canvas_bytes -= (unsigned int)
				(guit->bitmap->get_rowstride(bitmap) *
				 guit->bitmap->get_height(bitmap));
		guit->bitmap->destroy(bitmap);
		break;

	case DOM_NODE_CLONED:
	case DOM_NODE_IMPORTED:
	case DOM_NODE_RENAMED:
	case DOM_NODE_ADOPTED:
	default:
		break;
	}
}


/* exported function documented in canvas.h */
struct vita_canvas *vita_canvas_get(struct dom_node *node,
				    int width, int height)
{
	return vita_canvas_get_limit(node, width, height, CANVAS_BYTES_MAX);
}


/* exported function documented in canvas.h */
unsigned char *vita_canvas_pixels(struct vita_canvas *c, int *stride)
{
	*stride = c->stride;
	return c->pixels;
}


/* exported function documented in canvas.h */
bool vita_canvas_bgra(void)
{
	return bitmap_fmt.layout == BITMAP_LAYOUT_B8G8R8A8;
}


/* exported function documented in canvas.h */
struct vita_canvas *vita_canvas_get_limit(struct dom_node *node,
					  int width, int height,
					  unsigned int limit)
{
	static struct vita_canvas canvas;
	struct bitmap *bitmap = NULL;
	struct bitmap *old = NULL;
	unsigned int bytes;

	canvas_recip_init();
	if (node == NULL || width <= 0 || height <= 0 ||
	    width > CANVAS_SIDE_MAX || height > CANVAS_SIDE_MAX) {
		return NULL;
	}

	if (dom_node_get_user_data(node,
			corestring_dom___ns_key_canvas_node_data,
			&bitmap) != DOM_NO_ERR) {
		bitmap = NULL;
	}

	if (bitmap != NULL &&
	    (guit->bitmap->get_width(bitmap) != width ||
	     guit->bitmap->get_height(bitmap) != height)) {
		/* the page resized its canvas: it starts again, blank,
		 * as it does in a browser */
		bitmap = NULL;
	}

	if (bitmap == NULL) {
		bytes = (unsigned int) (width * height * 4);
		if (canvas_bytes + bytes > limit) {
			vita_log("canvas %dx%d refused, %u KB already taken",
				 width, height, canvas_bytes / 1024);
			return NULL;
		}

		bitmap = guit->bitmap->create(width, height, BITMAP_NONE);
		if (bitmap == NULL) {
			return NULL;
		}
		memset(guit->bitmap->get_buffer(bitmap), 0,
		       (size_t) (guit->bitmap->get_rowstride(bitmap) *
				 height));
		guit->bitmap->modified(bitmap);

		if (dom_node_set_user_data(node,
				corestring_dom___ns_key_canvas_node_data,
				bitmap, canvas_user_data_handler,
				&old) != DOM_NO_ERR) {
			guit->bitmap->destroy(bitmap);
			return NULL;
		}
		if (old != NULL) {
			canvas_bytes -= (unsigned int)
					(guit->bitmap->get_rowstride(old) *
					 guit->bitmap->get_height(old));
			guit->bitmap->destroy(old);
		}
		canvas_bytes += (unsigned int)
				(guit->bitmap->get_rowstride(bitmap) * height);
	}

	canvas.bitmap = bitmap;
	canvas.width = width;
	canvas.height = height;
	canvas.stride = guit->bitmap->get_rowstride(bitmap);
	canvas.pixels = guit->bitmap->get_buffer(bitmap);

	return canvas.pixels != NULL ? &canvas : NULL;
}


/* exported function documented in canvas.h */
void vita_canvas_finish(struct vita_canvas *c)
{
	if (c != NULL && c->bitmap != NULL) {
		guit->bitmap->modified(c->bitmap);
	}
}


/**
 * Where each channel sits in a pixel, for the layout this build uses.
 */
static void canvas_channel_shifts(int *r, int *g, int *b, int *a)
{
	switch (bitmap_fmt.layout) {
	case BITMAP_LAYOUT_B8G8R8A8:
		*b = 0; *g = 1; *r = 2; *a = 3;
		break;
	case BITMAP_LAYOUT_A8R8G8B8:
		*a = 0; *r = 1; *g = 2; *b = 3;
		break;
	case BITMAP_LAYOUT_A8B8G8R8:
		*a = 0; *b = 1; *g = 2; *r = 3;
		break;
	case BITMAP_LAYOUT_R8G8B8A8:
	default:
		*r = 0; *g = 1; *b = 2; *a = 3;
		break;
	}
}


/**
 * Lay a colour over one pixel, by how much of it the shape covers.
 *
 * \param px        the pixel, four bytes
 * \param rgba      the colour, 0xRRGGBBAA
 * \param coverage  0 to 255
 */
/**
 * floor(2^25 / d) + 1 for d of 1 to 255: n * it >> 25 is n / d exactly
 * for every n up to 2 * 255 * 255, which a channel's sum is below.
 */
static uint32_t canvas_recip[256];

static void canvas_recip_init(void)
{
	unsigned int d;

	if (canvas_recip[1] != 0) {
		return;
	}
	for (d = 1; d < 256; d++) {
		canvas_recip[d] = (uint32_t) ((1u << 25) / d + 1);
	}
}

static inline void canvas_blend(unsigned char *px, uint32_t rgba,
				unsigned int coverage,
				int ro, int go, int bo, int ao)
{
	unsigned int sa = ((rgba & 0xff) * coverage) / 255;
	unsigned int da, out_a;
	uint32_t recip;
	unsigned int sr, sg, sb;

	if (sa == 0) {
		return;
	}

	sr = (rgba >> 24) & 0xff;
	sg = (rgba >> 16) & 0xff;
	sb = (rgba >> 8) & 0xff;

	if (sa == 255) {
		px[ro] = (unsigned char) sr;
		px[go] = (unsigned char) sg;
		px[bo] = (unsigned char) sb;
		px[ao] = 255;
		return;
	}

	da = px[ao];
	if (da == 0) {
		/* over nothing the colour is the source's own */
		px[ro] = (unsigned char) sr;
		px[go] = (unsigned char) sg;
		px[bo] = (unsigned char) sb;
		px[ao] = (unsigned char) sa;
		return;
	}
	if (da == 255) {
		/* on what is opaque, as most of a canvas is */
		unsigned int ia = 255 - sa, v;

		v = sr * sa + px[ro] * ia + 128;
		px[ro] = (unsigned char) ((v + (v >> 8)) >> 8);
		v = sg * sa + px[go] * ia + 128;
		px[go] = (unsigned char) ((v + (v >> 8)) >> 8);
		v = sb * sa + px[bo] * ia + 128;
		px[bo] = (unsigned char) ((v + (v >> 8)) >> 8);
		return;
	}
	out_a = sa + (da * (255 - sa)) / 255;
	if (out_a == 0) {
		px[ro] = px[go] = px[bo] = px[ao] = 0;
		return;
	}

	/* each channel over out_a, by its reciprocal: the Cortex-A9 has no
	   divide instruction, and three divisions a pixel in software were
	   most of a translucent stroke's time */
	recip = canvas_recip[out_a];
	px[ro] = (unsigned char) (((uint64_t) (sr * sa +
			px[ro] * da * (255 - sa) / 255) * recip) >> 25);
	px[go] = (unsigned char) (((uint64_t) (sg * sa +
			px[go] * da * (255 - sa) / 255) * recip) >> 25);
	px[bo] = (unsigned char) (((uint64_t) (sb * sa +
			px[bo] * da * (255 - sa) / 255) * recip) >> 25);
	px[ao] = (unsigned char) out_a;
}


/**
 * The colour a gradient shows at a position along it.
 *
 * Before the first stop and after the last one a gradient holds that
 * stop's colour, and between two stops it mixes them evenly, which is
 * what the specification asks for and what a gauge's arc needs.
 */
static uint32_t canvas_stop_colour(const struct vita_canvas_paint *paint,
				   double t)
{
	const struct vita_canvas_stop *a, *b;
	unsigned int ca[4], cb[4], out[4];
	double span, f;
	int i;

	if (paint->n_stops == 0) {
		return 0;
	}
	if (t <= paint->stops[0].offset || paint->n_stops == 1) {
		return paint->stops[0].rgba;
	}
	if (t >= paint->stops[paint->n_stops - 1].offset) {
		return paint->stops[paint->n_stops - 1].rgba;
	}

	for (i = 1; i < paint->n_stops; i++) {
		if (t <= paint->stops[i].offset) {
			break;
		}
	}
	if (i >= paint->n_stops) {
		i = paint->n_stops - 1;
	}
	a = &paint->stops[i - 1];
	b = &paint->stops[i];

	span = b->offset - a->offset;
	f = span <= 0 ? 1.0 : (t - a->offset) / span;

	for (i = 0; i < 4; i++) {
		int shift = 24 - i * 8;

		ca[i] = (a->rgba >> shift) & 0xff;
		cb[i] = (b->rgba >> shift) & 0xff;
		out[i] = (unsigned int) (ca[i] + (cb[i] - (double) ca[i]) * f);
		if (out[i] > 255) {
			out[i] = 255;
		}
	}

	return ((uint32_t) out[0] << 24) | ((uint32_t) out[1] << 16) |
	       ((uint32_t) out[2] << 8) | (uint32_t) out[3];
}


/**
 * How far along a radial gradient a point is.
 *
 * A radial gradient is a cone of circles between the two the page gave,
 * so the position is the largest t whose circle still has a radius and
 * passes through the point. Outside the cone there is no colour at all,
 * which is the transparent the caller gets back as false.
 */
static bool canvas_radial_at(const struct vita_canvas_paint *paint,
			     double px, double py, double *t_out)
{
	double cdx = paint->x1 - paint->x0;
	double cdy = paint->y1 - paint->y0;
	double dr = paint->r1 - paint->r0;
	double pdx = px - paint->x0;
	double pdy = py - paint->y0;
	double a = cdx * cdx + cdy * cdy - dr * dr;
	double b = 2 * (pdx * cdx + pdy * cdy + paint->r0 * dr);
	double c = pdx * pdx + pdy * pdy - paint->r0 * paint->r0;
	double t;

	if (fabs(a) < 1e-9) {
		if (fabs(b) < 1e-9) {
			return false;
		}
		t = c / b;
		if (paint->r0 + t * dr < 0) {
			return false;
		}
	} else {
		double disc = b * b - 4 * a * c;
		double root, t1, t2;

		if (disc < 0) {
			return false;
		}
		root = sqrt(disc);
		t1 = (b + root) / (2 * a);
		t2 = (b - root) / (2 * a);
		t = t1 > t2 ? t1 : t2;
		if (paint->r0 + t * dr < 0) {
			t = t1 > t2 ? t2 : t1;
			if (paint->r0 + t * dr < 0) {
				return false;
			}
		}
	}

	*t_out = t;

	return true;
}


/**
 * One pixel of a source image, as straight red, green, blue and alpha.
 *
 * Pixels off the edge come back transparent, so sampling between two
 * pixels at the border does not wrap round to the other side.
 */
static void canvas_sample(const struct vita_canvas_image *img, int x, int y,
			  unsigned int *out)
{
	const unsigned char *px;

	if (x < 0 || y < 0 || x >= img->width || y >= img->height) {
		out[0] = out[1] = out[2] = out[3] = 0;
		return;
	}

	px = img->pixels + y * img->stride + x * 4;
	out[0] = px[img->ro];
	out[1] = px[img->go];
	out[2] = px[img->bo];
	out[3] = px[img->ao];

	if (img->premultiplied && out[3] != 0 && out[3] != 255) {
		out[0] = out[0] * 255 / out[3];
		out[1] = out[1] * 255 / out[3];
		out[2] = out[2] * 255 / out[3];
		if (out[0] > 255) out[0] = 255;
		if (out[1] > 255) out[1] = 255;
		if (out[2] > 255) out[2] = 255;
	}
}


/* ---- the colour of a paint, a pixel at a time ---- */

/** Apply a matrix. */
static inline void canvas_map(const double *m, double x, double y,
			      double *ox, double *oy)
{
	*ox = m[0] * x + m[2] * y + m[4];
	*oy = m[1] * x + m[3] * y + m[5];
}

/** The matrix that undoes one, or false where nothing does. */
static bool canvas_invert(const double *m, double *out)
{
	double det = m[0] * m[3] - m[1] * m[2];

	if (!(fabs(det) > 1e-12)) {
		return false;
	}
	out[0] = m[3] / det;
	out[1] = -m[1] / det;
	out[2] = -m[2] / det;
	out[3] = m[0] / det;
	out[4] = (m[2] * m[5] - m[3] * m[4]) / det;
	out[5] = (m[1] * m[4] - m[0] * m[5]) / det;
	return true;
}

static inline uint32_t canvas_rgba(unsigned int r, unsigned int g,
				   unsigned int b, unsigned int a)
{
	return (uint32_t) r << 24 | (uint32_t) g << 16 | (uint32_t) b << 8 | a;
}

/** Keep a picture's coordinate in the part shown, or bring it round. */
static inline int canvas_wrap(int v, int lo, int hi, bool repeat)
{
	if (v >= lo && v < hi) {
		return v;
	}
	if (!repeat) {
		return v < lo ? lo : hi - 1;
	}
	v = (v - lo) % (hi - lo);
	return v < 0 ? v + hi : v + lo;
}

/**
 * The colour of a picture at a point of it.
 *
 * step is how far apart in the picture two canvas pixels are: past one and
 * a half, a pixel is the mean of those it covers, or a photograph drawn
 * small would be specks of itself.
 */
static uint32_t canvas_picture_at(const struct vita_canvas_paint *p,
				  double u, double v, double step)
{
	int x0 = (int) floor(p->sx0), y0 = (int) floor(p->sy0);
	int x1 = (int) ceil(p->sx1), y1 = (int) ceil(p->sy1);
	unsigned int c[4], sum[4] = { 0, 0, 0, 0 };
	int x, y, i, j;

	/* the same place of the first of its copies, near enough to count in
	   whole numbers */
	if (p->repeat_x) {
		u -= floor((u - x0) / (x1 - x0)) * (x1 - x0);
	}
	if (p->repeat_y) {
		v -= floor((v - y0) / (y1 - y0)) * (y1 - y0);
	}
	if (!(fabs(u) < 1e6 && fabs(v) < 1e6)) {
		return 0;
	}
	if (!p->edge && ((!p->repeat_x && (u < p->sx0 - 1e-6 || u > p->sx1 + 1e-6)) ||
	    (!p->repeat_y && (v < p->sy0 - 1e-6 || v > p->sy1 + 1e-6)))) {
		return 0;
	}
	if (!p->smooth) {
		canvas_sample(&p->img, canvas_wrap((int) floor(u), x0, x1,
			p->repeat_x), canvas_wrap((int) floor(v), y0, y1,
			p->repeat_y), c);
		return canvas_rgba(c[0], c[1], c[2], c[3]);
	}
	if (step > 1.5) {
		int n = step > 8 ? 8 : (int) ceil(step);

		if (!(step < 1e6)) {
			step = 1e6;
		}

		for (j = 0; j < n; j++) {
			for (i = 0; i < n; i++) {
				x = (int) floor(u + ((i + 0.5) / n - 0.5) *
						step);
				y = (int) floor(v + ((j + 0.5) / n - 0.5) *
						step);
				canvas_sample(&p->img, canvas_wrap(x, x0, x1,
					p->repeat_x), canvas_wrap(y, y0, y1,
					p->repeat_y), c);
				sum[0] += c[0] * c[3];
				sum[1] += c[1] * c[3];
				sum[2] += c[2] * c[3];
				sum[3] += c[3];
			}
		}
		if (sum[3] == 0) {
			return 0;
		}
		return canvas_rgba(sum[0] / sum[3], sum[1] / sum[3],
				   sum[2] / sum[3], sum[3] / (n * n));
	}
	{
		int fx, fy;
		unsigned int w[4];

		u -= 0.5;
		v -= 0.5;
		x = (int) floor(u);
		y = (int) floor(v);
		fx = (int) ((u - x) * 256);
		fy = (int) ((v - y) * 256);
		w[0] = (unsigned int) ((256 - fx) * (256 - fy));
		w[1] = (unsigned int) (fx * (256 - fy));
		w[2] = (unsigned int) ((256 - fx) * fy);
		w[3] = (unsigned int) (fx * fy);
		for (i = 0; i < 4; i++) {
			unsigned int a;

			if (w[i] == 0) {
				continue;
			}
			canvas_sample(&p->img, canvas_wrap(x + (i & 1), x0, x1,
				p->repeat_x), canvas_wrap(y + (i >> 1), y0, y1,
				p->repeat_y), c);
			/* by the alpha: a clear pixel's colour is no colour */
			a = (w[i] >> 4) * c[3];
			sum[0] += c[0] * (a >> 8);
			sum[1] += c[1] * (a >> 8);
			sum[2] += c[2] * (a >> 8);
			sum[3] += a >> 8;
		}
		if (sum[3] == 0) {
			return 0;
		}
		return canvas_rgba(sum[0] / sum[3], sum[1] / sum[3],
				   sum[2] / sum[3], (sum[3] + 8) >> 4);
	}
}

/**
 * The colour a paint puts at one pixel, taken at its centre.
 */
static uint32_t canvas_paint_at(const struct vita_canvas_paint *paint,
				int x, int y, double step)
{
	double px, py, t = 0;

	if (paint->kind == CANVAS_PAINT_SOLID) {
		return paint->rgba;
	}
	canvas_map(paint->inv, x + 0.5, y + 0.5, &px, &py);
	switch (paint->kind) {
	case CANVAS_PAINT_IMAGE:
		return canvas_picture_at(paint, px, py, step);

	case CANVAS_PAINT_LINEAR: {
		double dx = paint->x1 - paint->x0;
		double dy = paint->y1 - paint->y0;
		double len2 = dx * dx + dy * dy;

		if (len2 < 1e-12) {
			return 0;	/* no length: nothing is painted */
		}
		t = ((px - paint->x0) * dx + (py - paint->y0) * dy) / len2;
		break;
	}

	case CANVAS_PAINT_RADIAL:
		if (canvas_radial_at(paint, px, py, &t) == false) {
			return 0;
		}
		break;

	case CANVAS_PAINT_CONIC: {
		double ang = atan2(py - paint->y0, px - paint->x0) -
				paint->angle;

		t = ang / (2 * M_PI);
		t = t - floor(t);
		break;
	}

	default:
		break;
	}

	return canvas_stop_colour(paint, t < 0 ? 0 : t > 1 ? 1 : t);
}

/** How far apart in a picture two of the canvas's pixels are. */
static double canvas_step(const struct vita_canvas_paint *paint)
{
	double a, b;

	if (paint->kind != CANVAS_PAINT_IMAGE) {
		return 1;
	}
	a = hypot(paint->inv[0], paint->inv[1]);
	b = hypot(paint->inv[2], paint->inv[3]);
	return a > b ? a : b;
}


/* ---- putting a colour on what is there ---- */

static float canvas_lum(const float *c)
{
	return 0.3f * c[0] + 0.59f * c[1] + 0.11f * c[2];
}

static float canvas_max3(const float *c)
{
	float m = c[0] > c[1] ? c[0] : c[1];

	return m > c[2] ? m : c[2];
}

static float canvas_min3(const float *c)
{
	float m = c[0] < c[1] ? c[0] : c[1];

	return m < c[2] ? m : c[2];
}

/** Give a colour another's lightness, kept within what can be shown. */
static void canvas_set_lum(const float *c, float l, float *out)
{
	float d = l - canvas_lum(c), n, x;
	int i;

	for (i = 0; i < 3; i++) {
		out[i] = c[i] + d;
	}
	l = canvas_lum(out);
	n = canvas_min3(out);
	x = canvas_max3(out);
	for (i = 0; i < 3; i++) {
		if (n < 0) {
			out[i] = l + (out[i] - l) * l / (l - n);
		}
		if (x > 1) {
			out[i] = l + (out[i] - l) * (1 - l) / (x - l);
		}
	}
}

/** Give a colour another's saturation. */
static void canvas_set_sat(const float *c, float s, float *out)
{
	float lo = canvas_min3(c), hi = canvas_max3(c);
	int i;

	for (i = 0; i < 3; i++) {
		out[i] = hi > lo ? (c[i] - lo) * s / (hi - lo) : 0;
	}
}

/** The blend functions of Compositing and Blending, a channel each. */
static float canvas_blend_channel(enum vita_canvas_op op, float b, float s)
{
	switch (op) {
	case CANVAS_OP_MULTIPLY: return b * s;
	case CANVAS_OP_SCREEN: return b + s - b * s;
	case CANVAS_OP_OVERLAY:
		return canvas_blend_channel(CANVAS_OP_HARD, s, b);
	case CANVAS_OP_DARKEN: return b < s ? b : s;
	case CANVAS_OP_LIGHTEN: return b > s ? b : s;
	case CANVAS_OP_DODGE:
		return b <= 0 ? 0 : s >= 1 ? 1 : b / (1 - s) > 1 ? 1 :
			b / (1 - s);
	case CANVAS_OP_BURN:
		return b >= 1 ? 1 : s <= 0 ? 0 : (1 - b) / s > 1 ? 0 :
			1 - (1 - b) / s;
	case CANVAS_OP_HARD:
		return s <= 0.5f ? b * 2 * s :
			b + (2 * s - 1) - b * (2 * s - 1);
	case CANVAS_OP_SOFT: {
		float d = b <= 0.25f ? ((16 * b - 12) * b + 4) * b : sqrtf(b);

		return s <= 0.5f ? b - (1 - 2 * s) * b * (1 - b) :
			b + (2 * s - 1) * (d - b);
	}
	case CANVAS_OP_DIFFERENCE: return b > s ? b - s : s - b;
	case CANVAS_OP_EXCLUSION: return b + s - 2 * b * s;
	default: return s;
	}
}

/**
 * Put a colour on a pixel the way an operation says.
 *
 * \param px    the pixel
 * \param rgba  the colour
 * \param cov   how much of the pixel the shape covers, 0 to 1, with the
 *              global alpha in it
 * \param show  how much of the pixel the clip shows, 0 to 1
 */
static void canvas_compose(unsigned char *px, uint32_t rgba, float cov,
			   float show, enum vita_canvas_op op, int ro, int go,
			   int bo, int ao)
{
	float s[3], d[3], r[3], b[3], t[3];
	float as = (rgba & 0xff) / 255.0f * cov, ab = px[ao] / 255.0f;
	float fa = 1, fb = 1 - as, a;
	int i;

	s[0] = (rgba >> 24) / 255.0f;
	s[1] = ((rgba >> 16) & 0xff) / 255.0f;
	s[2] = ((rgba >> 8) & 0xff) / 255.0f;
	d[0] = px[ro] / 255.0f;
	d[1] = px[go] / 255.0f;
	d[2] = px[bo] / 255.0f;
	switch (op) {
	case CANVAS_OP_IN: fa = ab; fb = 0; break;
	case CANVAS_OP_OUT: fa = 1 - ab; fb = 0; break;
	case CANVAS_OP_ATOP: fa = ab; break;
	case CANVAS_OP_DST_OVER: fa = 1 - ab; fb = 1; break;
	case CANVAS_OP_DST_IN: fa = 0; fb = as; break;
	case CANVAS_OP_DST_OUT: fa = 0; break;
	case CANVAS_OP_DST_ATOP: fa = 1 - ab; fb = as; break;
	case CANVAS_OP_XOR: fa = 1 - ab; break;
	case CANVAS_OP_COPY: fb = 0; break;
	case CANVAS_OP_LIGHTER: fb = 1; break;
	case CANVAS_OP_CLEAR: fa = 0; fb = 1 - cov; break;
	case CANVAS_OP_HUE:
		canvas_set_sat(s, canvas_max3(d) - canvas_min3(d), t);
		canvas_set_lum(t, canvas_lum(d), b);
		break;
	case CANVAS_OP_SATURATION:
		canvas_set_sat(d, canvas_max3(s) - canvas_min3(s), t);
		canvas_set_lum(t, canvas_lum(d), b);
		break;
	case CANVAS_OP_COLOR:
		canvas_set_lum(s, canvas_lum(d), b);
		break;
	case CANVAS_OP_LUMINOSITY:
		canvas_set_lum(d, canvas_lum(s), b);
		break;
	default:
		break;
	}
	if (op >= CANVAS_OP_MULTIPLY && op <= CANVAS_OP_LUMINOSITY) {
		for (i = 0; i < 3; i++) {
			if (op < CANVAS_OP_HUE) {
				b[i] = canvas_blend_channel(op, d[i], s[i]);
			}
			s[i] = (1 - ab) * s[i] + ab * b[i];
		}
	}
	a = as * fa + ab * fb;
	for (i = 0; i < 3; i++) {
		r[i] = s[i] * as * fa + d[i] * ab * fb;
		if (r[i] > 1) {
			r[i] = 1;	/* lighter's sum */
		}
	}
	if (a > 1) {
		a = 1;
	}
	if (show < 1) {
		a = ab + (a - ab) * show;
		for (i = 0; i < 3; i++) {
			r[i] = d[i] * ab + (r[i] - d[i] * ab) * show;
		}
	}
	if (a <= 0.5f / 255) {
		px[ro] = px[go] = px[bo] = px[ao] = 0;
		return;
	}
	for (i = 0; i < 3; i++) {
		r[i] = r[i] / a * 255 + 0.5f;
		if (r[i] < 0) r[i] = 0;
		if (r[i] > 255) r[i] = 255;
	}
	a = a * 255 + 0.5f;
	px[ro] = (unsigned char) r[0];
	px[go] = (unsigned char) r[1];
	px[bo] = (unsigned char) r[2];
	px[ao] = (unsigned char) (a > 255 ? 255 : a);
}

/** Whether an operation changes what its shape does not cover. */
static bool canvas_op_unbounded(enum vita_canvas_op op)
{
	return op == CANVAS_OP_IN || op == CANVAS_OP_OUT ||
		op == CANVAS_OP_DST_IN || op == CANVAS_OP_DST_ATOP ||
		op == CANVAS_OP_COPY;
}

/** The state of a context nothing was said to. */
static const struct vita_canvas_state canvas_plain = { .alpha = 1 };

/**
 * Lay a paint down along a row, as much as a coverage says.
 *
 * \param cov   how much, for x0 on
 * \param step  canvas_step of the paint
 */
static void canvas_lay(struct vita_canvas *c, int y, int x0, int x1,
		       const unsigned char *cov,
		       const struct vita_canvas_paint *paint, double step,
		       const struct vita_canvas_state *st)
{
	const struct vita_canvas_clip *clip = st->clipped ? &st->clip : NULL;
	const unsigned char *mask = NULL;
	unsigned int alpha = (unsigned int) (st->alpha * 256 + 0.5);
	bool solid = paint->kind == CANVAS_PAINT_SOLID;
	bool unbounded = canvas_op_unbounded(st->op);
	uint32_t rgba = paint->rgba, word = 0;
	unsigned char *px;
	int ro = 0, go = 1, bo = 2, ao = 3, x, from = x0;

	if (y < 0 || y >= c->height) {
		return;
	}
	if (clip != NULL) {
		if (y < clip->y0 || y >= clip->y1) {
			return;
		}
		if (x0 < clip->x0) x0 = clip->x0;
		if (x1 > clip->x1) x1 = clip->x1;
		if (clip->mask != NULL) {
			mask = clip->mask + (size_t) (y - clip->y0) *
				(size_t) (clip->x1 - clip->x0);
		}
	}
	if (x0 < 0) x0 = 0;
	if (x1 > c->width) x1 = c->width;
	canvas_channel_shifts(&ro, &go, &bo, &ao);
	px = c->pixels + (size_t) y * (size_t) c->stride + (size_t) x0 * 4;
	if (solid && (rgba & 0xff) == 255) {
		unsigned char *w = (unsigned char *) &word;

		w[ro] = (unsigned char) (rgba >> 24);
		w[go] = (unsigned char) (rgba >> 16);
		w[bo] = (unsigned char) (rgba >> 8);
		w[ao] = 255;
	}
	for (x = x0; x < x1; x++, px += 4) {
		unsigned int k = cov[x - from];

		if (st->op == CANVAS_OP_CLEAR) {
			/* a pixel is cleared or not, as Chrome has it */
			k = k > 127 ? 255 : 0;
		}
		if (k == 255 && (st->op == CANVAS_OP_CLEAR ||
				 (word != 0 && alpha == 256 &&
				  st->op == CANVAS_OP_OVER)) &&
		    (mask == NULL || mask[x - clip->x0] == 255)) {
			/* most of most drawing: the colour, or nothing */
			*(uint32_t *) (void *) px =
				st->op == CANVAS_OP_CLEAR ? 0 : word;
			continue;
		}
		if (st->op == CANVAS_OP_OVER) {
			if (k == 0) {
				continue;
			}
			k = (k * alpha) >> 8;
			if (mask != NULL) {
				k = k * mask[x - clip->x0] / 255;
			}
			if (k == 0) {
				continue;
			}
			if (!solid) {
				rgba = canvas_paint_at(paint, x, y, step);
			}
			canvas_blend(px, rgba, k, ro, go, bo, ao);
			continue;
		}
		if ((mask != NULL && mask[x - clip->x0] == 0) ||
		    (k == 0 && !unbounded)) {
			continue;
		}
		if (!solid && k != 0) {
			rgba = canvas_paint_at(paint, x, y, step);
		}
		canvas_compose(px, k != 0 ? rgba : 0,
			       k / 255.0f * (float) st->alpha,
			       mask != NULL ? mask[x - clip->x0] / 255.0f : 1,
			       st->op, ro, go, bo, ao);
	}
}


/* ---- shapes to coverage ---- */

/** An edge of the path being filled, in sub-scanline space. */
struct canvas_edge {
	double x;		/**< x where the edge meets sub-scanline y0 */
	double dxdy;		/**< how x moves per sub-scanline */
	int y0;			/**< first sub-scanline the edge covers */
	int y1;			/**< one past the last */
	int dir;		/**< 1 downwards, -1 upwards, for nonzero */
};

/** A crossing of one sub-scanline, sorted by x before the spans are cut. */
struct canvas_cross {
	double x;
	const struct canvas_edge *e;
};

/**
 * A shape as its edges, over a rectangle of pixels.
 *
 * It is first gathered as lines, as how finely each row is cut into
 * sub-scanlines depends on how many there are.
 */
struct canvas_shape {
	int x0, y0, x1, y1;	/**< the pixels that matter */
	double *lines;		/**< x0 y0 x1 y1 of each, less the origin */
	unsigned int count, allocated;
	double top, bottom;	/**< how far down it reaches */
	bool failed;
};

static void shape_line(struct canvas_shape *s, double x0, double y0,
		       double x1, double y1)
{
	double *l;

	if (y0 == y1 || s->failed) {
		return;		/* a level line crosses nothing */
	}
	x0 -= s->x0;
	x1 -= s->x0;
	y0 -= s->y0;
	y1 -= s->y0;
	/* neither above nor below does a line change a pixel, nor right of
	 * them; nor does one that is no number */
	if (!(fabs(x0) < 1e7 && fabs(x1) < 1e7 && fabs(y0) < 1e7 &&
	      fabs(y1) < 1e7) || (y0 <= 0 && y1 <= 0) ||
	    (y0 >= s->y1 - s->y0 && y1 >= s->y1 - s->y0) ||
	    (x0 >= s->x1 - s->x0 && x1 >= s->x1 - s->x0)) {
		return;
	}
	if (s->count == s->allocated) {
		unsigned int want = s->allocated == 0 ? 64 : s->allocated * 2;

		l = realloc(s->lines, want * 4 * sizeof(*l));
		if (l == NULL) {
			s->failed = true;
			return;
		}
		s->lines = l;
		s->allocated = want;
	}
	l = s->lines + s->count++ * 4;
	l[0] = x0;
	l[1] = y0;
	l[2] = x1;
	l[3] = y1;
	if (y0 > y1) {
		x0 = y0;
		y0 = y1;
		y1 = x0;
	}
	if (s->count == 1 || y0 < s->top) s->top = y0;
	if (s->count == 1 || y1 > s->bottom) s->bottom = y1;
}

static int canvas_cross_cmp(const void *a, const void *b)
{
	double xa = ((const struct canvas_cross *) a)->x;
	double xb = ((const struct canvas_cross *) b)->x;

	return (xa > xb) - (xa < xb);
}

static int canvas_edge_cmp(const void *a, const void *b)
{
	const struct canvas_edge *ea = a;
	const struct canvas_edge *eb = b;

	return (ea->y0 > eb->y0) - (ea->y0 < eb->y0);
}

/** Called with each row a shape covers any of; cov is for from on. */
typedef void (*canvas_row)(void *pw, int y, int from, int to,
			   const unsigned char *cov);

/**
 * Work out how much of each pixel a shape covers, and let its lines go.
 *
 * The edges are sorted by their first sub-scanline once, and each
 * sub-scanline looks only at the edges that cross it, kept in the order
 * of their crossings, which the next sub-scanline changes little. A span
 * between two crossings is noted where it starts and ends alone, and added
 * up along the row at its end, so a wide shape costs no more than a narrow
 * one but for its pixels.
 */
static void shape_rows(struct canvas_shape *s, bool evenodd, canvas_row row_cb,
		       void *pw)
{
	int width = s->x1 - s->x0, height = s->y1 - s->y0;
	struct canvas_edge *edges = NULL;
	struct canvas_cross *cross = NULL;
	int *acc = NULL;
	unsigned char *cov = NULL;
	unsigned int i, n_edges = 0, next = 0, n_active = 0;
	int subs, full, y, sub, row, last;

	if (s->count == 0 || s->failed || width <= 0 || height <= 0) {
		goto out;
	}
	if (s->top < 0) s->top = 0;
	if (s->bottom > height) s->bottom = height;
	/* finely where it is quick, as a small shape's edges show most */
	subs = (s->bottom - s->top) * s->count < 40000 ? 16 : 4;
	full = subs * 256;
	edges = malloc(s->count * sizeof(*edges));
	cross = malloc(s->count * sizeof(*cross));
	acc = calloc((size_t) width + 2, sizeof(*acc));
	cov = malloc((size_t) width);
	if (edges == NULL || cross == NULL || acc == NULL || cov == NULL) {
		goto out;
	}
	last = 0;
	for (i = 0; i < s->count; i++) {
		const double *l = s->lines + i * 4;
		double x0 = l[0], y0 = l[1], x1 = l[2], y1 = l[3];
		struct canvas_edge *e = &edges[n_edges];

		e->dir = 1;
		if (y0 > y1) {
			x0 = l[2]; y0 = l[3]; x1 = l[0]; y1 = l[1];
			e->dir = -1;
		}
		/* the sub-scanlines whose centres it spans */
		e->y0 = y0 <= 0 ? 0 : (int) ceil(y0 * subs - 0.5);
		e->y1 = y1 >= height ? height * subs :
			(int) ceil(y1 * subs - 0.5);
		if (e->y0 >= e->y1) {
			continue;
		}
		e->dxdy = (x1 - x0) / ((y1 - y0) * subs);
		e->x = x0 + ((e->y0 + 0.5) / subs - y0) * (x1 - x0) /
			(y1 - y0);
		if (e->y1 > last) last = e->y1;
		n_edges++;
	}
	if (n_edges == 0) {
		goto out;
	}
	qsort(edges, n_edges, sizeof(*edges), canvas_edge_cmp);

	for (row = edges[0].y0 / subs; row * subs < last; row++) {
		int lo = width, hi = 0, sum = 0;

		for (sub = 0; sub < subs; sub++) {
			unsigned int n, k, kept, moved = 0;
			int winding = 0;

			y = row * subs + sub;
			for (k = 0, kept = 0; k < n_active; k++) {
				if (y < cross[k].e->y1) {
					cross[kept++].e = cross[k].e;
				}
			}
			n_active = kept;
			while (next < n_edges && edges[next].y0 <= y) {
				if (y < edges[next].y1) {
					cross[n_active++].e = &edges[next];
				}
				next++;
			}
			n = n_active;
			for (k = 0; k < n; k++) {
				const struct canvas_edge *e = cross[k].e;

				cross[k].x = e->x + e->dxdy * (y - e->y0);
			}
			if (n - kept > 16) {
				qsort(cross, n, sizeof(*cross),
				      canvas_cross_cmp);
			} else for (k = 1; k < n; k++) {
				/* by insertion, the order being mostly last
				 * sub-scanline's */
				struct canvas_cross at = cross[k];
				unsigned int to = k;

				while (to > 0 && cross[to - 1].x > at.x) {
					cross[to] = cross[to - 1];
					to--;
				}
				cross[to] = at;
				moved += k - to;
				if (moved > 256 && moved > 16 * n) {
					/* lines all over each other */
					qsort(cross, n, sizeof(*cross),
					      canvas_cross_cmp);
					break;
				}
			}
			for (k = 0; k < n; k++) {
				double xa, xb;
				int from, to, a, b;

				winding += evenodd ? 1 : cross[k].e->dir;
				if (evenodd ? (winding & 1) == 0 :
				    winding == 0) {
					continue;
				}
				xa = cross[k].x;
				xb = k + 1 < n ? cross[k + 1].x : width;
				if (xa < 0) xa = 0;
				if (xb > width) xb = width;
				if (xb <= xa) {
					continue;
				}
				/* in 256ths of a pixel */
				a = (int) (xa * 256 + 0.5);
				b = (int) (xb * 256 + 0.5);
				from = a >> 8;
				to = b >> 8;
				if (from < lo) lo = from;
				if (to >= hi) hi = to + 1;
				if (from == to) {
					acc[from] += b - a;
					acc[from + 1] -= b - a;
					continue;
				}
				a &= 255;
				b &= 255;
				/* the first in part, the last in part, and
				 * all of those between */
				acc[from] += 256 - a;
				acc[from + 1] += a;
				acc[to] += b - 256;
				acc[to + 1] -= b;
			}
		}
		if (lo >= hi) {
			continue;
		}
		if (hi > width) hi = width;
		for (i = (unsigned int) lo; i < (unsigned int) hi; i++) {
			int v;

			sum += acc[i];
			acc[i] = 0;
			v = (sum * 255 + full / 2) / full;
			cov[i - (unsigned int) lo] = (unsigned char)
				(v < 0 ? 0 : v > 255 ? 255 : v);
		}
		acc[hi] = 0;
		acc[hi + 1 <= width + 1 ? hi + 1 : hi] = 0;
		if (lo < hi) {
			row_cb(pw, row + s->y0, lo + s->x0, hi + s->x0, cov);
		}
	}
out:
	free(edges);
	free(cross);
	free(acc);
	free(cov);
	free(s->lines);
	s->lines = NULL;
	s->count = s->allocated = 0;
}

/** Add a polygon, closed, its corners in canvas pixels. */
static void shape_polygon(struct canvas_shape *s, const double *pts, int n)
{
	double x0, y0, x1, y1;
	int i;

	if (n < 2) {
		return;
	}
	/* one wholly to a side is nothing here, though a line of it to the
	   left alone would be: a long dashed line had tens of thousands */
	x0 = x1 = pts[0];
	y0 = y1 = pts[1];
	for (i = 1; i < n; i++) {
		if (pts[i * 2] < x0) x0 = pts[i * 2];
		if (pts[i * 2] > x1) x1 = pts[i * 2];
		if (pts[i * 2 + 1] < y0) y0 = pts[i * 2 + 1];
		if (pts[i * 2 + 1] > y1) y1 = pts[i * 2 + 1];
	}
	if (x1 <= s->x0 || x0 >= s->x1 || y1 <= s->y0 || y0 >= s->y1) {
		return;
	}
	for (i = 0; i < n; i++) {
		int j = i + 1 < n ? i + 1 : 0;

		shape_line(s, pts[i * 2], pts[i * 2 + 1], pts[j * 2],
			   pts[j * 2 + 1]);
	}
}

/** Add a path as it is filled: each subpath closed. */
static void shape_path(struct canvas_shape *s, const double *pts,
		       const int *counts, int nsub)
{
	int i;

	for (i = 0; i < nsub; i++) {
		int n = abs(counts[i]);

		shape_polygon(s, pts, n);
		pts += n * 2;
	}
}


/* ---- strokes ---- */

/*
 * A stroke is the union of a box along each segment, a wedge or a disc at
 * each corner and a cap at each end, every one wound the same way, so the
 * nonzero rule fills them as one. They are worked out in the pen's own
 * space, where it is round, and put on the canvas by the transform.
 */
struct canvas_stroker {
	struct canvas_shape *shape;
	const struct vita_canvas_pen *pen;
	double half;
	int round;		/**< corners of a disc */
};

/** Add a polygon of the pen's space, wound the way they all are. */
static void stroke_polygon(struct canvas_stroker *k, const double *p, int n)
{
	double out[2 * 66], area = 0;
	int i;

	for (i = 0; i < n; i++) {
		canvas_map(k->pen->m, p[i * 2], p[i * 2 + 1], &out[i * 2],
			   &out[i * 2 + 1]);
	}
	for (i = 0; i < n; i++) {
		int j = i + 1 < n ? i + 1 : 0;

		area += out[i * 2] * out[j * 2 + 1] -
			out[j * 2] * out[i * 2 + 1];
	}
	if (area >= 0) {
		shape_polygon(k->shape, out, n);
		return;
	}
	for (i = 0; i < n / 2; i++) {
		int j = n - 1 - i;
		double x = out[i * 2], y = out[i * 2 + 1];

		out[i * 2] = out[j * 2];
		out[i * 2 + 1] = out[j * 2 + 1];
		out[j * 2] = x;
		out[j * 2 + 1] = y;
	}
	shape_polygon(k->shape, out, n);
}

static void stroke_disc(struct canvas_stroker *k, double x, double y)
{
	double p[2 * 64];
	int i;

	for (i = 0; i < k->round; i++) {
		double a = 2 * M_PI * i / k->round;

		p[i * 2] = x + cos(a) * k->half;
		p[i * 2 + 1] = y + sin(a) * k->half;
	}
	stroke_polygon(k, p, k->round);
}

/** The way from one point to another, a unit long; false if there is none. */
static bool stroke_way(const double *a, const double *b, double *d)
{
	double len = hypot(b[0] - a[0], b[1] - a[1]);

	if (!(len > 1e-9)) {
		return false;
	}
	d[0] = (b[0] - a[0]) / len;
	d[1] = (b[1] - a[1]) / len;
	return true;
}

/** The corner at p between a segment going d and the next, going e. */
static void stroke_join(struct canvas_stroker *k, const double *p,
			const double *d, const double *e)
{
	double cross = d[0] * e[1] - d[1] * e[0];
	double dot = d[0] * e[0] + d[1] * e[1];
	double side = cross > 0 ? -1 : 1, h = k->half * side;
	double q[8];

	if (fabs(cross) < 1e-9 && dot > 0) {
		return;		/* straight on */
	}
	if (k->pen->join == 1) {
		stroke_disc(k, p[0], p[1]);
		return;
	}
	q[0] = p[0];
	q[1] = p[1];
	q[2] = p[0] - d[1] * h;
	q[3] = p[1] + d[0] * h;
	q[4] = p[0] - e[1] * h;
	q[5] = p[1] + e[0] * h;
	if (k->pen->join == 0 && dot > -1 + 1e-9) {
		/* 1 / sin(half the angle between them), squared */
		double ratio2 = 2 / (1 + dot);

		if (ratio2 <= k->pen->miter * k->pen->miter) {
			double mx = -(d[1] + e[1]), my = d[0] + e[0];
			double f = h / (1 + dot);

			q[6] = q[4];
			q[7] = q[5];
			q[4] = p[0] + mx * f;
			q[5] = p[1] + my * f;
			stroke_polygon(k, q, 4);
			return;
		}
	}
	stroke_polygon(k, q, 3);
}

/** An end at p, the line having come there going d. */
static void stroke_cap(struct canvas_stroker *k, const double *p,
		       const double *d)
{
	double h = k->half, q[8];

	if (k->pen->cap == 1) {
		stroke_disc(k, p[0], p[1]);
	} else if (k->pen->cap == 2) {
		q[0] = p[0] - d[1] * h;
		q[1] = p[1] + d[0] * h;
		q[2] = q[0] + d[0] * h;
		q[3] = q[1] + d[1] * h;
		q[6] = p[0] + d[1] * h;
		q[7] = p[1] - d[0] * h;
		q[4] = q[6] + d[0] * h;
		q[5] = q[7] + d[1] * h;
		stroke_polygon(k, q, 4);
	}
}

/** One line, dashes apart, of points no two of which are the same. */
static void stroke_line(struct canvas_stroker *k, const double *p, int n,
			bool closed)
{
	double d[2], first[2] = { 1, 0 }, before[2], h = k->half;
	int i, segs = closed ? n : n - 1;

	if (n == 1) {
		/* a dot, where the ends stick out */
		if (k->pen->cap == 1) {
			stroke_disc(k, p[0], p[1]);
		} else if (k->pen->cap == 2) {
			double back[2] = { -1, 0 };

			stroke_cap(k, p, first);
			stroke_cap(k, p, back);
		}
		return;
	}
	for (i = 0; i < segs; i++) {
		const double *a = p + i * 2;
		const double *b = p + (i + 1 < n ? i + 1 : 0) * 2;
		double q[8];

		if (!stroke_way(a, b, d)) {
			continue;
		}
		q[0] = a[0] - d[1] * h; q[1] = a[1] + d[0] * h;
		q[2] = b[0] - d[1] * h; q[3] = b[1] + d[0] * h;
		q[4] = b[0] + d[1] * h; q[5] = b[1] - d[0] * h;
		q[6] = a[0] + d[1] * h; q[7] = a[1] - d[0] * h;
		stroke_polygon(k, q, 4);
		if (i == 0) {
			first[0] = d[0];
			first[1] = d[1];
		} else {
			stroke_join(k, a, before, d);
		}
		before[0] = d[0];
		before[1] = d[1];
	}
	if (closed) {
		stroke_join(k, p, before, first);
	} else {
		stroke_cap(k, p + (n - 1) * 2, before);
		first[0] = -first[0];
		first[1] = -first[1];
		stroke_cap(k, p, first);
	}
}

/** The most dashes one line is cut into, and the most lines they may make
 * where they show: a page can ask for millions. */
#define CANVAS_DASHES_MAX 20000
#define CANVAS_DASH_LINES_MAX 20000

/** A line cut into dashes, each stroked as a line of its own. */
static void stroke_dashed(struct canvas_stroker *k, const double *p, int n,
			  bool closed, double *run)
{
	const struct vita_canvas_pen *pen = k->pen;
	double total = 0, at, left;
	int i, on = 0, m = 0, made = 0, segs = closed ? n : n - 1;
	bool draw;

	for (i = 0; i < pen->n_dash; i++) {
		total += pen->dash[i];
	}
	at = fmod(pen->dash_offset, total);
	if (at < 0) {
		at += total;
	}
	/* one of no length where it begins is a dot, if its ends show */
	while (at > 0 && at >= pen->dash[on]) {
		at -= pen->dash[on];
		on = (on + 1) % pen->n_dash;
	}
	left = pen->dash[on] - at;
	draw = (on & 1) == 0;
	if (draw) {
		run[0] = p[0];
		run[1] = p[1];
		m = 1;
	}
	for (i = 0; i < segs && made < CANVAS_DASHES_MAX; i++) {
		const double *a = p + i * 2;
		const double *b = p + (i + 1 < n ? i + 1 : 0) * 2;
		double len = hypot(b[0] - a[0], b[1] - a[1]), pos = 0;

		while (len - pos > left && made < CANVAS_DASHES_MAX &&
		       k->shape->count < CANVAS_DASH_LINES_MAX) {
			double x, y;

			pos += left;
			x = a[0] + (b[0] - a[0]) * pos / len;
			y = a[1] + (b[1] - a[1]) * pos / len;
			if (draw) {
				if (left > 0 || m > 1) {
					run[m * 2] = x;
					run[m * 2 + 1] = y;
					m++;
				}
				stroke_line(k, run, m, false);
				made++;
			}
			on = (on + 1) % pen->n_dash;
			left = pen->dash[on];
			draw = !draw;
			run[0] = x;
			run[1] = y;
			m = draw ? 1 : 0;
		}
		left -= len - pos;
		if (draw) {
			run[m * 2] = b[0];
			run[m * 2 + 1] = b[1];
			m++;
		}
	}
	if (draw && m > 1) {
		stroke_line(k, run, m, false);
	}
}

/** Add a path as a pen strokes it. */
static void shape_stroke(struct canvas_shape *s, const double *pts,
			 const int *counts, int nsub,
			 const struct vita_canvas_pen *pen)
{
	struct canvas_stroker k = { s, pen, pen->width / 2, 8 };
	double inv[6], *p = NULL, *run = NULL, size, dashes = 0;
	int i, j, most = 0;

	if (!(k.half > 0) || !canvas_invert(pen->m, inv)) {
		return;
	}
	for (i = 0; i < nsub; i++) {
		if (abs(counts[i]) > most) {
			most = abs(counts[i]);
		}
	}
	for (i = 0; i < pen->n_dash; i++) {
		dashes += pen->dash[i];
	}
	p = malloc(((size_t) most + 1) * 2 * sizeof(*p));
	run = malloc(((size_t) most + 4) * 2 * sizeof(*run));
	if (p == NULL || run == NULL) {
		goto out;
	}
	size = k.half * sqrt(fabs(pen->m[0] * pen->m[3] -
				  pen->m[1] * pen->m[2]));
	k.round = 8 + (int) (sqrt(size) * 4);
	if (k.round > 64) {
		k.round = 64;
	}
	for (i = 0; i < nsub; i++) {
		int n = abs(counts[i]), m = 0;
		bool closed = counts[i] < 0;

		for (j = 0; j < n; j++) {
			double x, y;

			canvas_map(inv, pts[j * 2], pts[j * 2 + 1], &x, &y);
			if (m > 0 && hypot(x - p[m * 2 - 2],
					   y - p[m * 2 - 1]) < 1e-9) {
				continue;
			}
			p[m * 2] = x;
			p[m * 2 + 1] = y;
			m++;
		}
		pts += n * 2;
		/* back where it began already */
		while (closed && m > 1 && hypot(p[0] - p[m * 2 - 2],
				p[1] - p[m * 2 - 1]) < 1e-9) {
			m--;
		}
		/* a place moved to and left is no line */
		if (m == 0 || (n == 1 && !closed)) {
			continue;
		}
		if (m == 1) {
			continue;	/* nor is one that goes nowhere */
		}
		if (dashes > 0) {
			stroke_dashed(&k, p, m, closed, run);
		} else {
			stroke_line(&k, p, m, closed);
		}
	}
out:
	free(p);
	free(run);
}


/* ---- drawing a shape ---- */

/** What shape_rows gives its rows to when they go on the canvas. */
struct canvas_laying {
	struct vita_canvas *c;
	const struct vita_canvas_paint *paint;
	const struct vita_canvas_state *st;
	double step;
};

static void canvas_lay_row(void *pw, int y, int from, int to,
			   const unsigned char *cov)
{
	struct canvas_laying *l = pw;

	canvas_lay(l->c, y, from, to, cov, l->paint, l->step, l->st);
}

/** A coverage for every pixel of a rectangle. */
struct canvas_mask {
	int x0, y0, w, h;
	unsigned char *data;
	/** and the paint's own alpha in it, for a shadow, or NULL */
	const struct vita_canvas_paint *paint;
	double step;
};

static bool mask_make(struct canvas_mask *m, int x0, int y0, int x1, int y1)
{
	m->x0 = x0;
	m->y0 = y0;
	m->w = x1 - x0;
	m->h = y1 - y0;
	m->paint = NULL;
	m->step = 1;
	m->data = NULL;
	if (m->w <= 0 || m->h <= 0 || m->w > 2 * CANVAS_SIDE_MAX ||
	    m->h > 2 * CANVAS_SIDE_MAX) {
		return false;
	}
	m->data = calloc((size_t) m->w, (size_t) m->h);
	return m->data != NULL;
}

static void mask_row(void *pw, int y, int from, int to,
		     const unsigned char *cov)
{
	struct canvas_mask *m = pw;
	unsigned char *out = m->data + (size_t) (y - m->y0) * (size_t) m->w +
		(from - m->x0);
	int x;

	if (m->paint == NULL) {
		memcpy(out, cov, (size_t) (to - from));
		return;
	}
	for (x = from; x < to; x++) {
		out[x - from] = (unsigned char) (cov[x - from] * (int)
			(canvas_paint_at(m->paint, x, y, m->step) & 0xff) /
			255);
	}
}

/** Blur a line of n bytes, step apart, by a box of 2r + 1, into out. */
static void blur_line(const unsigned char *in, unsigned char *out, int n,
		      int step, int r)
{
	unsigned int sum = 0, d = 2 * (unsigned int) r + 1;
	uint32_t recip = (1u << 24) / d + 1;
	int i;

	for (i = 0; i < r && i < n; i++) {
		sum += in[i * step];
	}
	for (i = 0; i < n; i++) {
		if (i + r < n) sum += in[(i + r) * step];
		if (i - r - 1 >= 0) sum -= in[(i - r - 1) * step];
		out[i * step] = (unsigned char)
			(((uint64_t) sum * recip) >> 24);
	}
}

/** Blur a mask as a Gaussian of this deviation would: three boxes. */
static void mask_blur(struct canvas_mask *m, double sigma)
{
	unsigned char *tmp;
	int r = (int) floor(sigma * 3 * sqrt(2 * M_PI) / 4 / 2 + 0.25);
	int pass, i;

	if (r < 1) {
		return;
	}
	tmp = malloc((size_t) m->w * (size_t) m->h);
	if (tmp == NULL) {
		return;
	}
	for (pass = 0; pass < 3; pass++) {
		for (i = 0; i < m->h; i++) {
			blur_line(m->data + (size_t) i * (size_t) m->w,
				  tmp + (size_t) i * (size_t) m->w, m->w, 1, r);
		}
		for (i = 0; i < m->w; i++) {
			blur_line(tmp + i, m->data + i, m->h, m->w, r);
		}
	}
	free(tmp);
}

/** Lay a whole mask down, every pixel of it. */
static void mask_lay(struct vita_canvas *c, const struct canvas_mask *m,
		     int dx, int dy, const struct vita_canvas_paint *paint,
		     const struct vita_canvas_state *st)
{
	double step = canvas_step(paint);
	int y;

	for (y = 0; y < m->h; y++) {
		canvas_lay(c, m->y0 + y + dy, m->x0 + dx, m->x0 + dx + m->w,
			   m->data + (size_t) y * (size_t) m->w, paint, step,
			   st);
	}
}

/** The pixels drawing can change: the canvas, within its clip. */
static void canvas_area(const struct vita_canvas *c,
			const struct vita_canvas_state *st,
			struct canvas_shape *s)
{
	memset(s, 0, sizeof(*s));
	s->x1 = c->width;
	s->y1 = c->height;
	if (st->clipped) {
		if (st->clip.x0 > s->x0) s->x0 = st->clip.x0;
		if (st->clip.y0 > s->y0) s->y0 = st->clip.y0;
		if (st->clip.x1 < s->x1) s->x1 = st->clip.x1;
		if (st->clip.y1 < s->y1) s->y1 = st->clip.y1;
	}
}

/** Draws a shape's lines into s, whatever kind of shape it is. */
typedef void (*canvas_draws)(struct canvas_shape *s, const void *pw);

/** Draw a shape: its shadow, then itself. */
static void canvas_draw(struct vita_canvas *c, canvas_draws draws,
			const void *pw, bool evenodd,
			const struct vita_canvas_paint *paint,
			const struct vita_canvas_state *st)
{
	struct canvas_shape s;
	struct canvas_mask m;
	struct canvas_laying l = { c, paint, st, canvas_step(paint) };

	if (st == NULL) {
		l.st = st = &canvas_plain;
	}
	if (c == NULL || !(st->alpha >= 0)) {
		return;
	}
	if ((st->shadow & 0xff) != 0 && (st->shadow_blur > 0 ||
	    st->shadow_x != 0 || st->shadow_y != 0) &&
	    st->op != CANVAS_OP_CLEAR && st->op != CANVAS_OP_COPY) {
		struct vita_canvas_paint dark = { .kind = CANVAS_PAINT_SOLID,
						  .rgba = st->shadow };
		double sigma = st->shadow_blur / 2;
		int grow = (int) ceil(sigma * 3) + 1;
		int dx = (int) lround(st->shadow_x);
		int dy = (int) lround(st->shadow_y);

		/* the shape where its shadow could fall into the area */
		canvas_area(c, st, &s);
		s.x0 -= dx + grow;
		s.y0 -= dy + grow;
		s.x1 += grow - dx;
		s.y1 += grow - dy;
		if (sigma > 250) {
			sigma = 250;
		}
		if (mask_make(&m, s.x0, s.y0, s.x1, s.y1)) {
			if (paint->kind != CANVAS_PAINT_SOLID) {
				m.paint = paint;
				m.step = l.step;
			} else {
				dark.rgba = (st->shadow & 0xffffff00u) |
					((st->shadow & 0xff) *
					 (paint->rgba & 0xff) / 255);
			}
			draws(&s, pw);
			shape_rows(&s, evenodd, mask_row, &m);
			mask_blur(&m, sigma);
			mask_lay(c, &m, dx, dy, &dark, st);
			free(m.data);
		}
	}
	canvas_area(c, st, &s);
	if (canvas_op_unbounded(st->op)) {
		if (mask_make(&m, s.x0, s.y0, s.x1, s.y1)) {
			draws(&s, pw);
			shape_rows(&s, evenodd, mask_row, &m);
			mask_lay(c, &m, 0, 0, paint, st);
			free(m.data);
		}
		return;
	}
	draws(&s, pw);
	shape_rows(&s, evenodd, canvas_lay_row, &l);
}

struct canvas_path {
	const double *pts;
	const int *counts;
	int nsub;
	const struct vita_canvas_pen *pen;
};

static void draws_path(struct canvas_shape *s, const void *pw)
{
	const struct canvas_path *p = pw;

	if (p->pen != NULL) {
		shape_stroke(s, p->pts, p->counts, p->nsub, p->pen);
	} else {
		shape_path(s, p->pts, p->counts, p->nsub);
	}
}

/** Whether a path is one upright rectangle of whole pixels, and which. */
static bool path_is_rect(const double *pts, const int *counts, int nsub,
			 double *r)
{
	int n = nsub == 1 ? abs(counts[0]) : 0, i;

	if (n == 5 && pts[8] == pts[0] && pts[9] == pts[1]) {
		n = 4;
	}
	if (n != 4 || !((pts[0] == pts[2] && pts[3] == pts[5] &&
			 pts[4] == pts[6] && pts[7] == pts[1]) ||
			(pts[1] == pts[3] && pts[2] == pts[4] &&
			 pts[5] == pts[7] && pts[6] == pts[0]))) {
		return false;
	}
	r[0] = fmin(pts[0], pts[4]);
	r[1] = fmin(pts[1], pts[5]);
	r[2] = fmax(pts[0], pts[4]);
	r[3] = fmax(pts[1], pts[5]);
	for (i = 0; i < 4; i++) {
		if (!(fabs(r[i]) < 1e6) ||
		    fabs(r[i] - floor(r[i] + 0.5)) > 1.0 / 256) {
			return false;
		}
	}
	return true;
}

/**
 * Fill a rectangle of whole pixels with one opaque colour, or clear it:
 * what a page draws each frame begins with.
 *
 * \return false if it is not one, or anything else is to be done with it
 */
static bool canvas_fill_rect(struct vita_canvas *c,
			     const struct canvas_path *p,
			     const struct vita_canvas_paint *paint,
			     const struct vita_canvas_state *st)
{
	struct canvas_shape s;
	double r[4];
	uint32_t word = 0;
	int x, y;

	if (st->clipped && st->clip.mask != NULL) {
		return false;
	}
	if (st->op != CANVAS_OP_CLEAR) {
		int ro = 0, go = 1, bo = 2, ao = 3;
		unsigned char *w = (unsigned char *) &word;

		if (st->op != CANVAS_OP_OVER || !(st->alpha >= 1) ||
		    (st->shadow & 0xff) != 0 ||
		    paint->kind != CANVAS_PAINT_SOLID ||
		    (paint->rgba & 0xff) != 255) {
			return false;
		}
		canvas_channel_shifts(&ro, &go, &bo, &ao);
		w[ro] = (unsigned char) (paint->rgba >> 24);
		w[go] = (unsigned char) (paint->rgba >> 16);
		w[bo] = (unsigned char) (paint->rgba >> 8);
		w[ao] = 255;
	}
	if (!path_is_rect(p->pts, p->counts, p->nsub, r)) {
		return false;
	}
	canvas_area(c, st, &s);
	s.x0 = r[0] > s.x0 ? (int) lround(r[0]) : s.x0;
	s.y0 = r[1] > s.y0 ? (int) lround(r[1]) : s.y0;
	s.x1 = r[2] < s.x1 ? (int) lround(r[2]) : s.x1;
	s.y1 = r[3] < s.y1 ? (int) lround(r[3]) : s.y1;
	for (y = s.y0; y < s.y1 && s.x0 < s.x1; y++) {
		uint32_t *px = (uint32_t *) (void *) (c->pixels +
			(size_t) y * (size_t) c->stride) + s.x0;

		if (word == 0) {
			memset(px, 0, (size_t) (s.x1 - s.x0) * 4);
			continue;
		}
		for (x = s.x1 - s.x0; x > 0; x--) {
			*px++ = word;
		}
	}
	return true;
}

/* exported function documented in canvas.h */
void vita_canvas_fill_path(struct vita_canvas *c, const double *pts,
			   const int *counts, int nsub,
			   const struct vita_canvas_paint *paint,
			   bool evenodd, const struct vita_canvas_state *st)
{
	struct canvas_path p = { pts, counts, nsub, NULL };

	if (c != NULL && canvas_fill_rect(c, &p, paint,
					  st != NULL ? st : &canvas_plain)) {
		return;
	}
	canvas_draw(c, draws_path, &p, evenodd, paint, st);
}

/* exported function documented in canvas.h */
void vita_canvas_stroke_path(struct vita_canvas *c, const double *pts,
			     const int *counts, int nsub,
			     const struct vita_canvas_paint *paint,
			     const struct vita_canvas_pen *pen,
			     const struct vita_canvas_state *st)
{
	struct canvas_path p = { pts, counts, nsub, pen };

	canvas_draw(c, draws_path, &p, false, paint, st);
}

/* exported function documented in canvas.h */
bool vita_canvas_clip_path(int width, int height, const double *pts,
			   const int *counts, int nsub, bool evenodd,
			   const struct vita_canvas_clip *old,
			   struct vita_canvas_clip *out)
{
	struct canvas_shape s;
	struct canvas_mask m;
	double r[4], b[4] = { 0, 0, 0, 0 };
	bool rect;
	int i, n = 0, x, y;

	memset(&s, 0, sizeof(s));
	s.x1 = width;
	s.y1 = height;
	if (old != NULL) {
		if (old->x0 > s.x0) s.x0 = old->x0;
		if (old->y0 > s.y0) s.y0 = old->y0;
		if (old->x1 < s.x1) s.x1 = old->x1;
		if (old->y1 < s.y1) s.y1 = old->y1;
	}
	for (i = 0; i < nsub; i++) {
		n += abs(counts[i]);
	}
	for (i = 0; i < n; i++) {
		if (i == 0 || pts[i * 2] < b[0]) b[0] = pts[i * 2];
		if (i == 0 || pts[i * 2 + 1] < b[1]) b[1] = pts[i * 2 + 1];
		if (i == 0 || pts[i * 2] > b[2]) b[2] = pts[i * 2];
		if (i == 0 || pts[i * 2 + 1] > b[3]) b[3] = pts[i * 2 + 1];
	}
	rect = path_is_rect(pts, counts, nsub, r);
	if (rect) {
		for (i = 0; i < 4; i++) {
			b[i] = floor(r[i] + 0.5);
		}
	}
	/* only what the path reaches */
	if (b[0] > s.x0) s.x0 = b[0] < s.x1 ? (int) floor(b[0]) : s.x1;
	if (b[1] > s.y0) s.y0 = b[1] < s.y1 ? (int) floor(b[1]) : s.y1;
	if (b[2] < s.x1) s.x1 = b[2] > s.x0 ? (int) ceil(b[2]) : s.x0;
	if (b[3] < s.y1) s.y1 = b[3] > s.y0 ? (int) ceil(b[3]) : s.y0;
	out->x0 = s.x0;
	out->y0 = s.y0;
	out->x1 = s.x1;
	out->y1 = s.y1;
	out->mask = NULL;
	if (n == 0 || s.x0 >= s.x1 || s.y0 >= s.y1) {
		out->x1 = out->x0;
		out->y1 = out->y0;
		return true;
	}
	if (rect && (old == NULL || old->mask == NULL)) {
		return true;
	}
	if (!mask_make(&m, s.x0, s.y0, s.x1, s.y1)) {
		return false;
	}
	shape_path(&s, pts, counts, nsub);
	shape_rows(&s, evenodd, mask_row, &m);
	if (old != NULL && old->mask != NULL) {
		for (y = 0; y < m.h; y++) {
			unsigned char *a = m.data + (size_t) y * (size_t) m.w;
			const unsigned char *k = old->mask +
				(size_t) (m.y0 + y - old->y0) *
				(size_t) (old->x1 - old->x0) +
				(m.x0 - old->x0);

			for (x = 0; x < m.w; x++) {
				a[x] = (unsigned char) (a[x] * k[x] / 255);
			}
		}
	}
	out->mask = m.data;
	return true;
}

/* exported function documented in canvas.h */
bool vita_canvas_hit(const double *pts, const int *counts, int nsub,
		     bool evenodd, const struct vita_canvas_pen *pen,
		     double x, double y)
{
	struct canvas_shape s;
	struct canvas_path p = { pts, counts, nsub, pen };
	int winding = 0;
	unsigned int i;

	if (!(fabs(x) < 1e6 && fabs(y) < 1e6)) {
		return false;
	}
	memset(&s, 0, sizeof(s));
	/* every line that could be left of the point */
	s.x0 = -8000000;
	s.x1 = (int) floor(x) + 1;
	s.y0 = (int) floor(y) - 1;
	s.y1 = (int) floor(y) + 2;
	draws_path(&s, &p);
	x -= s.x0;
	y -= s.y0;
	for (i = 0; i < s.count; i++) {
		const double *l = s.lines + i * 4;
		double at;

		if ((l[1] <= y) == (l[3] <= y)) {
			continue;
		}
		at = l[0] + (y - l[1]) * (l[2] - l[0]) / (l[3] - l[1]);
		if (at <= x) {
			winding += l[1] < l[3] ? 1 : -1;
		}
	}
	free(s.lines);
	return evenodd ? (winding & 1) != 0 : winding != 0;
}


/* ---- pictures ---- */

/** Whether a drawing of a picture is to be mixed plainly, pixel by pixel. */
static bool canvas_plain_state(const struct vita_canvas_state *st)
{
	return st->op == CANVAS_OP_OVER && st->alpha >= 1 &&
		(st->shadow & 0xff) == 0 &&
		(!st->clipped || st->clip.mask == NULL);
}

static void draws_quad(struct canvas_shape *s, const void *pw)
{
	shape_polygon(s, pw, 4);
}

/** Where one column or row of a scaled picture comes from. */
struct canvas_from {
	int a, b;		/**< its first pixel and its last */
	int f;			/**< how much of b, of 256, enlarging */
};

/** Work out where each of n pixels comes from. */
static struct canvas_from *canvas_from_of(int first, int n, double at,
					  double scale, int lo, int hi,
					  bool smooth)
{
	struct canvas_from *from = malloc((size_t) n * sizeof(*from));
	int i;

	for (i = 0; from != NULL && i < n; i++) {
		double u = at + (first + i) * scale;

		if (scale > 1.5 && smooth) {
			/* all those it covers most of */
			from[i].a = (int) (u + 0.5);
			from[i].b = (int) (u + scale + 0.5) - 1;
			from[i].f = 0;
		} else if (smooth) {
			double v = u + scale / 2 - 0.5;

			from[i].a = (int) floor(v);
			from[i].b = from[i].a + 1;
			from[i].f = (int) ((v - from[i].a) * 256);
		} else {
			from[i].a = from[i].b = (int) (u + scale / 2);
			from[i].f = 0;
		}
		if (from[i].a < lo) from[i].a = lo;
		if (from[i].a > hi - 1) from[i].a = hi - 1;
		if (from[i].b < from[i].a) from[i].b = from[i].a;
		if (from[i].b > hi - 1) from[i].b = hi - 1;
	}
	return from;
}

/**
 * Draw a picture, or a part of it of whole pixels, upright into a
 * rectangle of whole pixels: whole numbers all the way, a tenth of what
 * drawing it as a shape takes.
 *
 * \return false if there is no memory
 */
static bool canvas_scale_image(struct vita_canvas *c,
			       const struct vita_canvas_image *img, int sx,
			       int sy, int sw, int sh, int dx, int dy, int dw,
			       int dh, bool smooth,
			       const struct vita_canvas_state *st)
{
	struct canvas_shape s;
	struct canvas_from *across, *down;
	int ro = 0, go = 1, bo = 2, ao = 3, x, y;
	bool mean = smooth && ((double) sw / dw > 1.5 ||
			       (double) sh / dh > 1.5);

	canvas_channel_shifts(&ro, &go, &bo, &ao);
	canvas_area(c, st, &s);
	if (dx > s.x0) s.x0 = dx;
	if (dy > s.y0) s.y0 = dy;
	if (dx + dw < s.x1) s.x1 = dx + dw;
	if (dy + dh < s.y1) s.y1 = dy + dh;
	if (s.x0 >= s.x1 || s.y0 >= s.y1) {
		return true;
	}
	across = canvas_from_of(s.x0 - dx, s.x1 - s.x0, sx, (double) sw / dw,
				sx, sx + sw, smooth);
	down = canvas_from_of(s.y0 - dy, s.y1 - s.y0, sy, (double) sh / dh,
			      sy, sy + sh, smooth);
	if (across == NULL || down == NULL) {
		free(across);
		free(down);
		return false;
	}
	for (y = s.y0; y < s.y1; y++) {
		const struct canvas_from *v = &down[y - s.y0];
		unsigned char *px = c->pixels + (size_t) y *
			(size_t) c->stride + (size_t) s.x0 * 4;

		for (x = s.x0; x < s.x1; x++, px += 4) {
			const struct canvas_from *h = &across[x - s.x0];
			unsigned int p[4], sum[4] = { 0, 0, 0, 0 };

			if (mean) {
				int i, j;
				unsigned int n = 0;

				/* no more than eight each way, as for one
				   drawn as a shape */
				int jj = (v->b - v->a) / 8 + 1;
				int ii = (h->b - h->a) / 8 + 1;

				for (j = v->a; j <= v->b; j += jj) {
					for (i = h->a; i <= h->b; i += ii) {
						canvas_sample(img, i, j, p);
						sum[0] += p[0] * p[3];
						sum[1] += p[1] * p[3];
						sum[2] += p[2] * p[3];
						sum[3] += p[3];
						n++;
					}
				}
				if (sum[3] == 0) {
					continue;
				}
				if (sum[3] == 255 * n) {
					uint32_t k = canvas_recip[n];

					for (i = 0; i < 3; i++) {
						sum[i] = (unsigned int)
							(((uint64_t) (sum[i] /
							 255) * k) >> 25);
					}
					sum[3] = 255;
				} else {
					sum[0] /= sum[3];
					sum[1] /= sum[3];
					sum[2] /= sum[3];
					sum[3] /= n;
				}
			} else if ((h->f | v->f) == 0) {
				canvas_sample(img, h->a, v->a, sum);
			} else {
				unsigned int w[4], q[4][4];
				int i;

				w[0] = (unsigned int) ((256 - h->f) *
						       (256 - v->f));
				w[1] = (unsigned int) (h->f * (256 - v->f));
				w[2] = (unsigned int) ((256 - h->f) * v->f);
				w[3] = (unsigned int) (h->f * v->f);
				canvas_sample(img, h->a, v->a, q[0]);
				canvas_sample(img, h->b, v->a, q[1]);
				canvas_sample(img, h->a, v->b, q[2]);
				canvas_sample(img, h->b, v->b, q[3]);
				if ((q[0][3] & q[1][3] & q[2][3] & q[3][3]) !=
						255) {
					for (i = 0; i < 4; i++) {
						/* by the alpha: a clear
						   pixel's colour is none */
						w[i] = (w[i] >> 8) * q[i][3];
						sum[3] += w[i];
					}
					if (sum[3] < 128) {
						continue;
					}
					for (i = 0; i < 3; i++) {
						sum[i] = (q[0][i] * w[0] +
							  q[1][i] * w[1] +
							  q[2][i] * w[2] +
							  q[3][i] * w[3]) /
							sum[3];
					}
					sum[3] = (sum[3] + 128) >> 8;
				} else {
					for (i = 0; i < 3; i++) {
						sum[i] = (q[0][i] * w[0] +
							  q[1][i] * w[1] +
							  q[2][i] * w[2] +
							  q[3][i] * w[3] +
							  32768) >> 16;
					}
					sum[3] = 255;
				}
			}
			if (sum[3] != 0) {
				canvas_blend(px, canvas_rgba(sum[0], sum[1],
					sum[2], sum[3]), 255, ro, go, bo, ao);
			}
		}
	}
	free(across);
	free(down);
	return true;
}

/* exported function documented in canvas.h */
void vita_canvas_draw_image(struct vita_canvas *c,
			    const struct vita_canvas_image *img,
			    double sx, double sy, double sw, double sh,
			    const double *m, bool smooth,
			    const struct vita_canvas_state *st)
{
	struct vita_canvas_paint paint;
	unsigned char *copy = NULL;
	double quad[8], inv[6];
	int i;

	if (c == NULL || img == NULL || img->pixels == NULL || sw <= 0 ||
	    sh <= 0 || !canvas_invert(m, inv)) {
		return;
	}
	if (st == NULL) {
		st = &canvas_plain;
	}
	memset(&paint, 0, sizeof(paint));
	paint.kind = CANVAS_PAINT_IMAGE;
	paint.rgba = 0xff;
	paint.img = *img;
	paint.smooth = smooth;
	paint.edge = true;
	if (img->pixels == c->pixels) {
		/* a canvas on itself: as it was before */
		size_t bytes = (size_t) c->stride * (size_t) c->height;

		copy = malloc(bytes);
		if (copy == NULL) {
			return;
		}
		memcpy(copy, c->pixels, bytes);
		paint.img.pixels = copy;
	}

	/* upright, of whole pixels and into whole ones, as nearly all are */
	if (canvas_plain_state(st) && m[1] == 0 && m[2] == 0 && m[0] >= 1 &&
	    m[3] >= 1 && m[0] < 1e5 && m[3] < 1e5 && fabs(m[4]) < 1e6 &&
	    fabs(m[5]) < 1e6 && m[0] == floor(m[0]) && m[3] == floor(m[3]) &&
	    m[4] == floor(m[4]) && m[5] == floor(m[5]) && sx == floor(sx) &&
	    sy == floor(sy) && sw == floor(sw) && sh == floor(sh) &&
	    sx >= 0 && sy >= 0 && sx + sw <= img->width &&
	    sy + sh <= img->height &&
	    canvas_scale_image(c, &paint.img, (int) sx, (int) sy, (int) sw,
			       (int) sh, (int) m[4], (int) m[5], (int) m[0],
			       (int) m[3], smooth, st)) {
		free(copy);
		return;
	}

	/* from the unit square to the part of the picture */
	for (i = 0; i < 6; i++) {
		paint.inv[i] = inv[i] * ((i & 1) == 0 ? sw : sh);
	}
	paint.inv[4] += sx;
	paint.inv[5] += sy;
	paint.sx0 = sx < 0 ? 0 : sx;
	paint.sy0 = sy < 0 ? 0 : sy;
	paint.sx1 = sx + sw > img->width ? img->width : sx + sw;
	paint.sy1 = sy + sh > img->height ? img->height : sy + sh;
	if (paint.sx1 <= paint.sx0 || paint.sy1 <= paint.sy0) {
		free(copy);
		return;
	}
	/* where that part comes to, less what is off the picture's edge */
	{
		double u0 = (paint.sx0 - sx) / sw, u1 = (paint.sx1 - sx) / sw;
		double v0 = (paint.sy0 - sy) / sh, v1 = (paint.sy1 - sy) / sh;

		canvas_map(m, u0, v0, &quad[0], &quad[1]);
		canvas_map(m, u1, v0, &quad[2], &quad[3]);
		canvas_map(m, u1, v1, &quad[4], &quad[5]);
		canvas_map(m, u0, v1, &quad[6], &quad[7]);
	}
	canvas_draw(c, draws_quad, quad, false, &paint, st);
	free(copy);
}


/* ---- text ---- */

/** The most families one font names that are looked for. */
#define CANVAS_FAMILIES 8

/** A font as the frontend's engine takes it. */
struct canvas_font {
	plot_font_style_t style;
	lwc_string *names[CANVAS_FAMILIES + 1];
	double size;
	double scale;		/**< what its glyphs are drawn larger by */
	double letter, word;	/**< room added after each */
};

static void canvas_font_open(struct canvas_font *f,
			     const struct vita_canvas_font *font, double times)
{
	int dpi = browser_get_dpi(), n = 0;
	double size_px = font->size * times;
	const char *names = font->names;

	if (dpi <= 0) {
		dpi = 90;
	}
	memset(f, 0, sizeof(*f));
	f->size = size_px;
	f->scale = 1;
	f->letter = font->letter;
	f->word = font->word;
	if (size_px < 1 || size_px > 400) {
		/* past what the engine is asked for: an outline, scaled */
		f->scale = size_px < 1 ? size_px : size_px / 400;
		size_px = size_px < 1 ? 1 : 400;
	}
	while (names != NULL && *names != '\0' && n < CANVAS_FAMILIES) {
		size_t len = strcspn(names, "\n");

		if (len > 0 && lwc_intern_string(names, len, &f->names[n]) ==
				lwc_error_ok) {
			n++;
		}
		names += len;
		if (*names == '\n') {
			names++;
		}
	}
	f->names[n] = NULL;
	f->style.families = n > 0 ? f->names : NULL;
	f->style.family = (plot_font_generic_family_t) font->family;
	/* the engine takes a size in points at the screen's resolution */
	f->style.size = (plot_style_fixed) (size_px * 72.0 *
			PLOT_STYLE_SCALE / dpi);
	f->style.weight = font->weight < 1 ? 400 :
			font->weight > 1000 ? 1000 : font->weight;
	f->style.flags = font->italic ? FONTF_ITALIC : FONTF_NONE;
	f->style.background = 0xffffff;
}

static void canvas_font_close(struct canvas_font *f)
{
	int i;

	for (i = 0; f->names[i] != NULL; i++) {
		lwc_string_unref(f->names[i]);
	}
}

/** One of a font's own measures over its em; see gui_layout_table. */
static double canvas_font_metric(struct canvas_font *f, int metric,
				 double fallback)
{
	float got = 0;

	if (guit->layout->aspect == NULL ||
	    guit->layout->aspect(&f->style, metric, &got) != NSERROR_OK) {
		return fallback;
	}
	return got;
}

/**
 * How far down from the point given the letters' own baseline is.
 *
 * \param baseline  0 alphabetic, 1 top, 2 middle, 3 bottom, 4 hanging,
 *                  5 ideographic
 */
static double canvas_baseline(struct canvas_font *f, int baseline)
{
	double asc = canvas_font_metric(f, 5, 0.93);
	double desc = canvas_font_metric(f, 6, 0.24);
	/* the em square's own share above and below the letters */
	double top = asc / (asc + desc), bottom = desc / (asc + desc);

	switch (baseline) {
	case 1: return top * f->size;
	case 2: return (top - bottom) / 2 * f->size;
	case 3: return -bottom * f->size;
	case 4: return asc * 0.8 * f->size;
	case 5: return -desc * f->size;
	default: return 0;
	}
}

/** The next glyph of a text, and how far on the one after goes. */
static FT_Glyph canvas_next_glyph(struct canvas_font *f, const char *utf8,
				  unsigned int len, size_t *at, double *on)
{
	size_t was = *at;
	FT_Glyph glyph = fb_getglyph_run(&f->style, utf8, len, at);

	if (*at <= was) {
		*at = was + 1;
	}
	*on = (glyph != NULL ? (glyph->advance.x >> 16) * f->scale : 0) +
		f->letter + (utf8[was] == ' ' ? f->word : 0);
	return glyph;
}

/** What an outline is read into. */
struct canvas_outline {
	struct canvas_shape *shape;
	const struct vita_canvas_pen *pen;
	double m[6];		/**< from its 64ths to the canvas */
	double *pts;
	int n, allocated;
	int *counts;
	int nsub, sub_allocated;
	double x, y;		/**< where it is, in its own units */
	bool failed;
};

static void outline_point(struct canvas_outline *o, double x, double y)
{
	double *p;

	if (o->failed || o->nsub == 0) {
		return;
	}
	if (o->n == o->allocated) {
		int want = o->allocated == 0 ? 256 : o->allocated * 2;

		p = realloc(o->pts, (size_t) want * 2 * sizeof(*p));
		if (p == NULL) {
			o->failed = true;
			return;
		}
		o->pts = p;
		o->allocated = want;
	}
	canvas_map(o->m, x, y, &o->pts[o->n * 2], &o->pts[o->n * 2 + 1]);
	o->n++;
	o->counts[o->nsub - 1]--;	/* closed, as every outline is */
	o->x = x;
	o->y = y;
}

static int outline_move(const FT_Vector *to, void *pw)
{
	struct canvas_outline *o = pw;

	if (o->nsub == o->sub_allocated) {
		int want = o->sub_allocated == 0 ? 32 : o->sub_allocated * 2;
		int *c = realloc(o->counts, (size_t) want * sizeof(*c));

		if (c == NULL) {
			o->failed = true;
			return 1;
		}
		o->counts = c;
		o->sub_allocated = want;
	}
	o->counts[o->nsub++] = 0;
	outline_point(o, to->x, to->y);
	return 0;
}

static int outline_line(const FT_Vector *to, void *pw)
{
	outline_point(pw, to->x, to->y);
	return 0;
}

/** How many lines a curve this long is cut into. */
static int outline_steps(const struct canvas_outline *o, double len)
{
	int n = 2 + (int) sqrt(len * hypot(o->m[0], o->m[1]));

	return n > 16 ? 16 : n;
}

static int outline_conic(const FT_Vector *c, const FT_Vector *to, void *pw)
{
	struct canvas_outline *o = pw;
	double x = o->x, y = o->y;
	int i, n = outline_steps(o, hypot(c->x - x, c->y - y) +
				 hypot(to->x - c->x, to->y - c->y));

	for (i = 1; i <= n; i++) {
		double t = (double) i / n, u = 1 - t;

		outline_point(o, u * u * x + 2 * u * t * c->x + t * t * to->x,
			      u * u * y + 2 * u * t * c->y + t * t * to->y);
	}
	return 0;
}

static int outline_cubic(const FT_Vector *c, const FT_Vector *d,
			 const FT_Vector *to, void *pw)
{
	struct canvas_outline *o = pw;
	double x = o->x, y = o->y;
	int i, n = outline_steps(o, hypot(c->x - x, c->y - y) +
				 hypot(d->x - c->x, d->y - c->y) +
				 hypot(to->x - d->x, to->y - d->y));

	for (i = 1; i <= n; i++) {
		double t = (double) i / n, u = 1 - t;
		double a = u * u * u, b = 3 * u * u * t, e = 3 * u * t * t;

		outline_point(o, a * x + b * c->x + e * d->x +
				t * t * t * to->x,
			      a * y + b * c->y + e * d->y + t * t * t * to->y);
	}
	return 0;
}

/** Draw a glyph that is a picture, an emoji's, k times its size, from a pen
 * place that m takes to the canvas. */
static void canvas_glyph_picture(struct vita_canvas *c, FT_Glyph glyph,
				 double x, double y, double k, const double *m,
				 const struct vita_canvas_state *st)
{
	FT_BitmapGlyph g = (FT_BitmapGlyph) glyph;
	struct vita_canvas_image img;
	double to[6], w = g->bitmap.width * k, h = g->bitmap.rows * k;

	if (g->bitmap.width == 0 || g->bitmap.rows == 0) {
		return;
	}
	memset(&img, 0, sizeof(img));
	img.pixels = g->bitmap.buffer;
	img.width = (int) g->bitmap.width;
	img.height = (int) g->bitmap.rows;
	img.stride = g->bitmap.pitch;
	img.go = 1;
	img.bo = 2;
	img.ao = 3;
	to[0] = m[0] * w;
	to[1] = m[1] * w;
	to[2] = m[2] * h;
	to[3] = m[3] * h;
	canvas_map(m, x + g->left * k, y - g->top * k, &to[4], &to[5]);
	if (k == 1 && m[1] == 0 && m[2] == 0) {
		to[4] = floor(to[4] + 0.5);
		to[5] = floor(to[5] + 0.5);
	}
	vita_canvas_draw_image(c, &img, 0, 0, img.width, img.height, to, true,
			       st);
}

/** Draw a glyph the engine has drawn already, its place rounded. */
static void canvas_glyph_bitmap(struct vita_canvas *c, FT_Glyph glyph,
				double x, double y,
				const struct vita_canvas_paint *paint,
				const struct vita_canvas_state *st)
{
	const FT_Bitmap *b;
	unsigned char row[256];
	int gx, gy, r, i;

	if (glyph->format != FT_GLYPH_FORMAT_BITMAP) {
		return;
	}
	b = &((FT_BitmapGlyph) glyph)->bitmap;
	if (b->pixel_mode == FT_PIXEL_MODE_BGRA) {
		const double unit[6] = { 1, 0, 0, 1, 0, 0 };

		canvas_glyph_picture(c, glyph, x, y, 1, unit, st);
		return;
	}
	gx = (int) lround(x) + ((FT_BitmapGlyph) glyph)->left;
	gy = (int) lround(y) - ((FT_BitmapGlyph) glyph)->top;
	if (b->width > sizeof(row)) {
		return;
	}
	for (r = 0; r < (int) b->rows; r++) {
		const unsigned char *line = b->buffer + r * b->pitch;

		if (b->pixel_mode == FT_PIXEL_MODE_MONO) {
			for (i = 0; i < (int) b->width; i++) {
				row[i] = (line[i / 8] & (0x80 >> (i % 8))) ?
						255 : 0;
			}
			line = row;
		}
		canvas_lay(c, gy + r, gx, gx + (int) b->width, line, paint, 1,
			   st);
	}
}

/** The largest a glyph is drawn from the engine's own bitmap of it. */
#define CANVAS_BITMAP_TEXT 40

/* exported function documented in canvas.h */
void vita_canvas_text(struct vita_canvas *c, double x, double y,
		      const double *m, const char *utf8, unsigned int len,
		      const struct vita_canvas_font *font,
		      const struct vita_canvas_paint *paint, int align,
		      int baseline, double max_width,
		      const struct vita_canvas_pen *pen,
		      const struct vita_canvas_state *st)
{
	struct canvas_font f;
	struct canvas_outline o;
	struct canvas_path path;
	double width, squeeze = 1, on, ox, oy, size_px = font->size;
	size_t at;

	if (c == NULL || utf8 == NULL || len == 0 || paint == NULL ||
	    fb_getglyph_run == NULL || fb_getglyph_outline == NULL ||
	    !(size_px > 0) || max_width < 0) {
		return;
	}
	if (st == NULL) {
		st = &canvas_plain;
	}
	canvas_font_open(&f, font, 1);
	for (width = 0, at = 0; at < len; width += on) {
		canvas_next_glyph(&f, utf8, len, &at, &on);
	}
	if (max_width > 0 && width > max_width) {
		squeeze = max_width / width;
		width = max_width;
	}
	if (align == 1) {
		x -= width / 2;
	} else if (align == 2) {
		x -= width;
	}
	y += canvas_baseline(&f, baseline);

	if (pen == NULL && squeeze == 1 && m[1] == 0 && m[2] == 0 &&
	    m[0] == m[3] && m[0] > 0 && size_px * m[0] >= 1 &&
	    size_px * m[0] <= CANVAS_BITMAP_TEXT && (st->shadow & 0xff) == 0 &&
	    !canvas_op_unbounded(st->op)) {
		/* upright and of a page's sizes: the page's own glyphs */
		struct canvas_font big;

		canvas_font_open(&big, font, m[0]);
		for (at = 0; at < len;) {
			size_t twin = at;
			double unused;
			FT_Glyph glyph;

			canvas_next_glyph(&f, utf8, len, &at, &on);
			glyph = canvas_next_glyph(&big, utf8, len, &twin,
						  &unused);
			canvas_map(m, x, y, &ox, &oy);
			if (glyph != NULL) {
				canvas_glyph_bitmap(c, glyph, ox, oy, paint,
						    st);
			}
			x += on;
		}
		canvas_font_close(&big);
		canvas_font_close(&f);
		return;
	}

	memset(&o, 0, sizeof(o));
	for (at = 0; at < len && !o.failed && o.n < 400000;) {
		static const FT_Outline_Funcs funcs = {
			outline_move, outline_line, outline_conic,
			outline_cubic, 0, 0
		};
		size_t twin = at, at0 = at;
		FT_Glyph glyph;
		double k = f.scale / 64;

		canvas_next_glyph(&f, utf8, len, &at, &on);
		glyph = fb_getglyph_outline(&f.style, utf8, len, &twin);
		if (glyph == NULL && pen == NULL) {
			/* an emoji has no outline: its picture is drawn */
			twin = at0;
			glyph = fb_getglyph_run(&f.style, utf8, len, &twin);
			if (glyph != NULL &&
			    glyph->format == FT_GLYPH_FORMAT_BITMAP &&
			    ((FT_BitmapGlyph) glyph)->bitmap.pixel_mode ==
					FT_PIXEL_MODE_BGRA) {
				canvas_glyph_picture(c, glyph, x, y, f.scale,
						     m, st);
			}
		} else if (glyph != NULL &&
			   glyph->format == FT_GLYPH_FORMAT_OUTLINE) {
			/* its units, up the page, to the canvas's pixels */
			o.m[0] = m[0] * k * squeeze;
			o.m[1] = m[1] * k * squeeze;
			o.m[2] = -m[2] * k;
			o.m[3] = -m[3] * k;
			canvas_map(m, x, y, &o.m[4], &o.m[5]);
			FT_Outline_Decompose(&((FT_OutlineGlyph) glyph)->
					     outline, &funcs, &o);
		}
		x += on * squeeze;
	}
	path.pts = o.pts;
	path.counts = o.counts;
	path.nsub = o.nsub;
	path.pen = pen;
	if (!o.failed) {
		canvas_draw(c, draws_path, &path, false, paint, st);
	}
	free(o.pts);
	free(o.counts);
	canvas_font_close(&f);
}

/* exported function documented in canvas.h */
void vita_canvas_text_box(const char *utf8, unsigned int len,
			  const struct vita_canvas_font *font,
			  struct vita_canvas_text_box *out)
{
	struct canvas_font f;
	size_t at = 0;
	double x = 0, on, size_px = font->size;
	bool any = false;

	memset(out, 0, sizeof(*out));
	canvas_font_open(&f, font, 1);
	out->ascent = canvas_font_metric(&f, 5, 0.93) * size_px;
	out->descent = canvas_font_metric(&f, 6, 0.24) * size_px;
	if (fb_getglyph_run == NULL || fb_getglyph_outline == NULL) {
		/* no font engine: half an em a character */
		out->width = len * (size_px * 0.5 + font->letter);
		if (len > 0) {
			out->right = out->width;
			out->top = size_px * 0.7;
		}
		canvas_font_close(&f);
		return;
	}
	while (at < len) {
		size_t twin = at;
		FT_Glyph glyph;

		canvas_next_glyph(&f, utf8, len, &at, &on);
		glyph = fb_getglyph_outline(&f.style, utf8, len, &twin);
		if (glyph != NULL && glyph->format == FT_GLYPH_FORMAT_OUTLINE &&
		    ((FT_OutlineGlyph) glyph)->outline.n_points > 0) {
			double k = f.scale / 64;
			FT_BBox b;

			FT_Outline_Get_CBox(&((FT_OutlineGlyph) glyph)->
					    outline, &b);
			if (!any || x + b.xMin * k < out->left)
				out->left = x + b.xMin * k;
			if (!any || x + b.xMax * k > out->right)
				out->right = x + b.xMax * k;
			if (!any || b.yMax * k > out->top)
				out->top = b.yMax * k;
			if (!any || b.yMin * k < out->bottom)
				out->bottom = b.yMin * k;
			any = true;
		}
		x += on;
	}
	out->width = x;
	canvas_font_close(&f);
}


/* ---- a canvas as a file ---- */

/** A file being written to memory. */
struct canvas_file {
	unsigned char *data;
	size_t len, allocated;
	bool failed;
};

static void file_add(struct canvas_file *f, const void *data, size_t len)
{
	if (f->failed) {
		return;
	}
	if (len > f->allocated - f->len) {
		size_t want = f->allocated * 2 + len + 16384;
		unsigned char *more = realloc(f->data, want);

		if (more == NULL) {
			f->failed = true;
			return;
		}
		f->data = more;
		f->allocated = want;
	}
	memcpy(f->data + f->len, data, len);
	f->len += len;
}

static void encode_png_write(png_structp png, png_bytep data, png_size_t len)
{
	struct canvas_file *f = png_get_io_ptr(png);

	file_add(f, data, len);
	if (f->failed) {
		png_error(png, "no memory");
	}
}

static void encode_png_flush(png_structp png)
{
	(void) png;
}

/** A row of a picture, as RGBA, or as RGB on black for a JPEG. */
static void encode_row(const struct vita_canvas_image *img, int y,
		       unsigned char *row, bool opaque)
{
	unsigned int v[4];
	int x;

	for (x = 0; x < img->width; x++) {
		canvas_sample(img, x, y, v);
		if (opaque) {
			*row++ = (unsigned char) (v[0] * v[3] / 255);
			*row++ = (unsigned char) (v[1] * v[3] / 255);
			*row++ = (unsigned char) (v[2] * v[3] / 255);
		} else {
			*row++ = (unsigned char) v[0];
			*row++ = (unsigned char) v[1];
			*row++ = (unsigned char) v[2];
			*row++ = (unsigned char) v[3];
		}
	}
}

static bool encode_png(const struct vita_canvas_image *img,
		       struct canvas_file *f, unsigned char *row)
{
	png_structp png = png_create_write_struct(PNG_LIBPNG_VER_STRING, NULL,
						  NULL, NULL);
	png_infop info = png != NULL ? png_create_info_struct(png) : NULL;
	int y;

	if (info == NULL || setjmp(png_jmpbuf(png))) {
		png_destroy_write_struct(&png, &info);
		return false;
	}
	png_set_write_fn(png, f, encode_png_write, encode_png_flush);
	/* quickly: a page keeps few of these for long */
	png_set_compression_level(png, 3);
	png_set_IHDR(png, info, (png_uint_32) img->width,
		     (png_uint_32) img->height, 8, PNG_COLOR_TYPE_RGB_ALPHA,
		     PNG_INTERLACE_NONE, PNG_COMPRESSION_TYPE_DEFAULT,
		     PNG_FILTER_TYPE_DEFAULT);
	png_write_info(png, info);
	for (y = 0; y < img->height; y++) {
		encode_row(img, y, row, false);
		png_write_row(png, row);
	}
	png_write_end(png, NULL);
	png_destroy_write_struct(&png, &info);
	return true;
}

/** libjpeg's side of writing to a struct canvas_file. */
struct encode_jpeg {
	struct jpeg_compress_struct cinfo;
	struct jpeg_error_mgr err;
	struct jpeg_destination_mgr dest;
	jmp_buf out;
	struct canvas_file *file;
	JOCTET buf[4096];
};

static void encode_jpeg_error(j_common_ptr cinfo)
{
	struct encode_jpeg *e = cinfo->client_data;

	longjmp(e->out, 1);
}

static void encode_jpeg_quiet(j_common_ptr cinfo)
{
	(void) cinfo;
}

static void encode_jpeg_init(j_compress_ptr cinfo)
{
	struct encode_jpeg *e = cinfo->client_data;

	e->dest.next_output_byte = e->buf;
	e->dest.free_in_buffer = sizeof(e->buf);
}

static boolean encode_jpeg_full(j_compress_ptr cinfo)
{
	struct encode_jpeg *e = cinfo->client_data;

	file_add(e->file, e->buf, sizeof(e->buf));
	encode_jpeg_init(cinfo);
	return TRUE;
}

static void encode_jpeg_term(j_compress_ptr cinfo)
{
	struct encode_jpeg *e = cinfo->client_data;

	file_add(e->file, e->buf, sizeof(e->buf) - e->dest.free_in_buffer);
}

static bool encode_jpeg(const struct vita_canvas_image *img, double quality,
			struct canvas_file *f, unsigned char *row)
{
	struct encode_jpeg *e = calloc(1, sizeof(*e));
	int y;

	if (e == NULL) {
		return false;
	}
	e->file = f;
	e->cinfo.err = jpeg_std_error(&e->err);
	e->err.error_exit = encode_jpeg_error;
	e->err.output_message = encode_jpeg_quiet;
	e->cinfo.client_data = e;
	if (setjmp(e->out)) {
		jpeg_destroy_compress(&e->cinfo);
		free(e);
		return false;
	}
	jpeg_create_compress(&e->cinfo);
	e->dest.init_destination = encode_jpeg_init;
	e->dest.empty_output_buffer = encode_jpeg_full;
	e->dest.term_destination = encode_jpeg_term;
	e->cinfo.dest = &e->dest;
	e->cinfo.image_width = (JDIMENSION) img->width;
	e->cinfo.image_height = (JDIMENSION) img->height;
	e->cinfo.input_components = 3;
	e->cinfo.in_color_space = JCS_RGB;
	jpeg_set_defaults(&e->cinfo);
	jpeg_set_quality(&e->cinfo, (int) (quality * 100 + 0.5), TRUE);
	jpeg_start_compress(&e->cinfo, TRUE);
	for (y = 0; y < img->height; y++) {
		JSAMPROW rows[1] = { row };

		encode_row(img, y, row, true);
		jpeg_write_scanlines(&e->cinfo, rows, 1);
	}
	jpeg_finish_compress(&e->cinfo);
	jpeg_destroy_compress(&e->cinfo);
	free(e);
	return true;
}

/* exported function documented in canvas.h */
bool vita_canvas_encode(const struct vita_canvas_image *img, int kind,
			double quality, unsigned char **out, size_t *len)
{
	struct canvas_file f = { NULL, 0, 0, false };
	unsigned char *row;
	bool ok;

	if (img == NULL || img->pixels == NULL || img->width <= 0) {
		return false;
	}
	row = malloc((size_t) img->width * 4);
	if (row == NULL) {
		return false;
	}
	ok = kind == 1 ? encode_jpeg(img, quality, &f, row) :
		encode_png(img, &f, row);
	free(row);
	if (!ok || f.failed) {
		free(f.data);
		return false;
	}
	*out = f.data;
	*len = f.len;
	return true;
}


/* ---- pixels in and out ---- */

/** The bitmap a node keeps, or NULL. */
static struct bitmap *canvas_bitmap_of(struct dom_node *node)
{
	struct bitmap *bitmap = NULL;

	if (node == NULL || dom_node_get_user_data(node,
			corestring_dom___ns_key_canvas_node_data,
			&bitmap) != DOM_NO_ERR) {
		return NULL;
	}
	return bitmap;
}

/* exported function documented in canvas.h */
bool vita_canvas_kept(struct dom_node *node, struct vita_canvas_image *img)
{
	return vita_canvas_image_of_bitmap(canvas_bitmap_of(node), img);
}

/* exported function documented in canvas.h */
void vita_canvas_wipe(struct dom_node *node)
{
	struct bitmap *bitmap = canvas_bitmap_of(node);

	if (bitmap != NULL) {
		memset(guit->bitmap->get_buffer(bitmap), 0,
		       guit->bitmap->get_rowstride(bitmap) *
		       (size_t) guit->bitmap->get_height(bitmap));
		guit->bitmap->modified(bitmap);
	}
}

/* exported function documented in canvas.h */
void vita_canvas_free(struct dom_node *node)
{
	struct bitmap *old = NULL;

	if (dom_node_set_user_data(node,
			corestring_dom___ns_key_canvas_node_data, NULL, NULL,
			&old) != DOM_NO_ERR || old == NULL) {
		return;
	}
	canvas_bytes -= (unsigned int) (guit->bitmap->get_rowstride(old) *
					guit->bitmap->get_height(old));
	guit->bitmap->destroy(old);
}


/* exported function documented in canvas.h */
bool vita_canvas_as_image(struct vita_canvas *c, struct vita_canvas_image *img)
{
	if (c == NULL || img == NULL || c->pixels == NULL) {
		return false;
	}

	img->pixels = c->pixels;
	img->width = c->width;
	img->height = c->height;
	img->stride = c->stride;
	canvas_channel_shifts(&img->ro, &img->go, &img->bo, &img->ao);
	img->premultiplied = bitmap_fmt.pma;

	return true;
}


/* exported function documented in canvas.h */
bool vita_canvas_image_of_bitmap(struct bitmap *bitmap,
				 struct vita_canvas_image *img)
{
	if (bitmap == NULL || img == NULL) {
		return false;
	}

	img->pixels = guit->bitmap->get_buffer(bitmap);
	img->width = guit->bitmap->get_width(bitmap);
	img->height = guit->bitmap->get_height(bitmap);
	img->stride = guit->bitmap->get_rowstride(bitmap);
	img->premultiplied = bitmap_fmt.pma;
	canvas_channel_shifts(&img->ro, &img->go, &img->bo, &img->ao);

	return img->pixels != NULL && img->width > 0 && img->height > 0;
}


/* exported function documented in canvas.h */
void vita_canvas_read_pixels(struct vita_canvas *c, int x, int y,
			     int w, int h, unsigned char *out)
{
	struct vita_canvas_image img;
	int row, col;

	if (out == NULL || w <= 0 || h <= 0) {
		return;
	}

	memset(out, 0, (size_t) (w * h * 4));
	if (vita_canvas_as_image(c, &img) == false) {
		return;
	}

	for (row = 0; row < h; row++) {
		for (col = 0; col < w; col++) {
			unsigned int px[4];
			unsigned char *dst = out + (row * w + col) * 4;

			canvas_sample(&img, x + col, y + row, px);
			dst[0] = (unsigned char) px[0];
			dst[1] = (unsigned char) px[1];
			dst[2] = (unsigned char) px[2];
			dst[3] = (unsigned char) px[3];
		}
	}
}


/* exported function documented in canvas.h */
void vita_canvas_write_pixels(struct vita_canvas *c, const unsigned char *in,
			      int in_w, int in_h, int sx, int sy,
			      int sw, int sh, int dx, int dy)
{
	int ro = 0, go = 1, bo = 2, ao = 3;
	int row, col;

	if (c == NULL || in == NULL || in_w <= 0 || in_h <= 0) {
		return;
	}

	canvas_channel_shifts(&ro, &go, &bo, &ao);

	for (row = 0; row < sh; row++) {
		int src_y = sy + row;
		int dst_y = dy + row;

		if (src_y < 0 || src_y >= in_h ||
		    dst_y < 0 || dst_y >= c->height) {
			continue;
		}
		for (col = 0; col < sw; col++) {
			int src_x = sx + col;
			int dst_x = dx + col;
			const unsigned char *src;
			unsigned char *dst;

			if (src_x < 0 || src_x >= in_w ||
			    dst_x < 0 || dst_x >= c->width) {
				continue;
			}
			src = in + (src_y * in_w + src_x) * 4;
			dst = c->pixels + dst_y * c->stride + dst_x * 4;

			/* putImageData replaces, it does not blend */
			if (bitmap_fmt.pma) {
				unsigned int a = src[3];

				dst[ro] = (unsigned char) (src[0] * a / 255);
				dst[go] = (unsigned char) (src[1] * a / 255);
				dst[bo] = (unsigned char) (src[2] * a / 255);
			} else {
				dst[ro] = src[0];
				dst[go] = src[1];
				dst[bo] = src[2];
			}
			dst[ao] = src[3];
		}
	}
}
