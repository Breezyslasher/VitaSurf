/*
 * Copyright 2026 VitaSurf contributors
 *
 * This file is part of VitaSurf, a port of NetSurf, http://www.netsurf-browser.org/
 *
 * VitaSurf is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation; version 2 of the License.
 */

/**
 * \file
 * AVIF pictures (ISO/IEC 23008-12 and AV1 Image File Format).
 *
 * The file's meta box names items, says where the bytes of each are and
 * which properties it has. The primary item is an AV1 picture or a grid of
 * them; another may be its alpha. Of a moving picture its primary item is
 * shown, which is a still. Colour profiles are not applied, as no other
 * picture's are; the matrix that makes red, green and blue of the planes is.
 */

#include <errno.h>
#include <stdlib.h>
#include <string.h>

#include <dav1d/dav1d.h>

#include "avif.h"
#include "yuv.h"

/* a picture's pixels at most: its planes take up to twice as many bytes in
 * eight bits a sample and four in more */
#define MAX_PIXELS (24 * 1000 * 1000)
#define MAX_ITEMS 512
#define MAX_PROPS 512
#define MAX_TILES 256
#define ITEM_PROPS 16

struct bytes {
	const uint8_t *p;
	size_t n;
	bool bad;	/* read past its end */
};

static uint32_t take(struct bytes *b, unsigned int n)
{
	uint32_t v = 0;

	if (b->n < n) {
		b->bad = true;
		b->n = 0;
		return 0;
	}
	b->n -= n;
	while (n-- > 0) v = v << 8 | *b->p++;
	return v;
}

/* a number of 0, 4 or 8 bytes, which must fit in 32 bits */
static uint32_t take_sized(struct bytes *b, unsigned int n)
{
	if (n == 8 && take(b, 4) != 0) b->bad = true;
	return take(b, n > 4 ? 4 : n);
}

static struct bytes part(struct bytes *b, size_t n)
{
	struct bytes r = { b->p, n, false };

	if (n > b->n) {
		b->bad = true;
		r.n = b->n;
	}
	b->p += r.n;
	b->n -= r.n;
	return r;
}

#define TAG(a, b, c, d) ((uint32_t)(a) << 24 | (uint32_t)(b) << 16 | \
			 (uint32_t)(c) << 8 | (uint32_t)(d))

/* the next box of a run of them, false at the end or at nonsense */
static bool next_box(struct bytes *b, uint32_t *type, struct bytes *in)
{
	uint32_t size, head = 8;

	if (b->n < 8 || b->bad) return false;
	size = take(b, 4);
	*type = take(b, 4);
	if (size == 1) {
		if (take(b, 4) != 0) return false;
		size = take(b, 4);
		head = 16;
	} else if (size == 0) {
		size = head + (uint32_t)b->n;
	}
	if (b->bad || size < head) return false;
	size -= head;
	/* the last box may be cut short, as the file may be */
	*in = part(b, size < b->n ? size : b->n);
	return true;
}

struct item {
	uint32_t id, type;
	uint32_t alpha_of;	/* the item whose alpha this may be */
	uint32_t tiles, first;	/* a grid's: the run of them in tile_ids */
	uint16_t prop[ITEM_PROPS];
	uint8_t props;
	uint8_t construction;	/* 0: in the file, 1: in idat */
	uint16_t extents;
	const uint8_t *where;	/* its extents' place in iloc */
	uint32_t base;
};

struct prop {
	uint32_t type;
	struct bytes in;
};

struct file {
	const uint8_t *data;
	size_t size;
	struct bytes idat;
	uint32_t primary;
	struct item *items;
	unsigned int nitems;
	struct prop *props;
	unsigned int nprops;
	uint32_t *tile_ids;
	unsigned int ntiles;
	/* the sizes of iloc's numbers */
	unsigned int offset_size, length_size, index_size;
	uint32_t premultiplied;	/* the item whose colours are */
};

static struct item *find_item(struct file *f, uint32_t id)
{
	unsigned int i;

	for (i = 0; i < f->nitems; i++) {
		if (f->items[i].id == id) return &f->items[i];
	}
	return NULL;
}

/* what one item has of one kind */
static const struct prop *find_prop(const struct file *f,
				    const struct item *it, uint32_t type)
{
	unsigned int i;

	for (i = 0; i < it->props; i++) {
		unsigned int p = it->prop[i];

		if (p > 0 && p <= f->nprops && f->props[p - 1].type == type) {
			return &f->props[p - 1];
		}
	}
	return NULL;
}

static bool read_iinf(struct file *f, struct bytes b)
{
	unsigned int version = take(&b, 4) >> 24;
	uint32_t type;
	struct bytes in;

	take(&b, version == 0 ? 2 : 4);
	while (f->nitems < MAX_ITEMS && next_box(&b, &type, &in)) {
		struct item *it = &f->items[f->nitems];
		unsigned int v = take(&in, 4) >> 24;

		if (type != TAG('i', 'n', 'f', 'e') || v < 2) continue;
		it->id = take(&in, v == 2 ? 2 : 4);
		take(&in, 2);
		it->type = take(&in, 4);
		if (!in.bad) f->nitems++;
	}
	return f->nitems > 0;
}

static void read_iloc(struct file *f, struct bytes b)
{
	unsigned int version = take(&b, 4) >> 24;
	unsigned int sizes = take(&b, 2), base_size = (sizes >> 4) & 15;
	uint32_t count, i;

	f->offset_size = sizes >> 12;
	f->length_size = (sizes >> 8) & 15;
	f->index_size = version > 0 ? sizes & 15 : 0;
	if ((f->offset_size | f->length_size | f->index_size | base_size) & 3 ||
	    f->offset_size > 8 || f->length_size > 8 || f->index_size > 8 ||
	    base_size > 8) return;
	count = take(&b, version < 2 ? 2 : 4);
	for (i = 0; i < count && !b.bad && b.n > 0; i++) {
		struct item *it = find_item(f, take(&b, version < 2 ? 2 : 4));
		unsigned int how = version > 0 ? take(&b, 2) & 15 : 0;
		unsigned int in_file = take(&b, 2) == 0;
		uint32_t base = take_sized(&b, base_size);
		unsigned int extents = take(&b, 2);
		const uint8_t *where = b.p;

		part(&b, (size_t)extents *
		     (f->offset_size + f->length_size + f->index_size));
		if (it == NULL || b.bad || !in_file || how > 1) continue;
		it->construction = (uint8_t)how;
		it->base = base;
		it->extents = (uint16_t)extents;
		it->where = where;
	}
}

static void read_iprp(struct file *f, struct bytes b)
{
	uint32_t type;
	struct bytes in;

	while (next_box(&b, &type, &in)) {
		if (type == TAG('i', 'p', 'c', 'o')) {
			struct bytes p;

			while (f->nprops < MAX_PROPS &&
			       next_box(&in, &type, &p)) {
				f->props[f->nprops].type = type;
				f->props[f->nprops++].in = p;
			}
		} else if (type == TAG('i', 'p', 'm', 'a')) {
			uint32_t head = take(&in, 4), n = take(&in, 4), i;

			for (i = 0; i < n && !in.bad && in.n > 0; i++) {
				struct item *it = find_item(f, take(&in,
						(head >> 24) == 0 ? 2 : 4));
				unsigned int k = take(&in, 1);

				while (k-- > 0) {
					unsigned int v = (head & 1) ?
						take(&in, 2) & 0x7fff :
						take(&in, 1) & 0x7f;

					if (it != NULL && !in.bad &&
					    it->props < ITEM_PROPS) {
						it->prop[it->props++] =
							(uint16_t)v;
					}
				}
			}
		}
	}
}

static void read_iref(struct file *f, struct bytes b)
{
	unsigned int size = (take(&b, 4) >> 24) == 0 ? 2 : 4;
	uint32_t type;
	struct bytes in;

	while (next_box(&b, &type, &in)) {
		uint32_t from = take(&in, size);
		unsigned int n = take(&in, 2), i;
		struct item *it = find_item(f, from);

		if (it == NULL || in.bad) continue;
		if (type == TAG('a', 'u', 'x', 'l') && n > 0) {
			it->alpha_of = take(&in, size);
		} else if (type == TAG('p', 'r', 'e', 'm')) {
			f->premultiplied = from;
		} else if (type == TAG('d', 'i', 'm', 'g') && it->tiles == 0) {
			it->first = f->ntiles;
			for (i = 0; i < n && f->ntiles < 2 * MAX_TILES &&
				    in.n >= size; i++) {
				f->tile_ids[f->ntiles++] = take(&in, size);
				it->tiles++;
			}
		}
	}
}

static void file_free(struct file *f)
{
	free(f->items);
	free(f->props);
	free(f->tile_ids);
}

bool vita_avif_is(const uint8_t *data, size_t size)
{
	size_t n, i;

	if (size < 12 || memcmp(data + 4, "ftyp", 4) != 0) return false;
	n = (size_t)data[0] << 24 | (size_t)data[1] << 16 |
		(size_t)data[2] << 8 | data[3];
	if (n > size) n = size;
	for (i = 8; i + 4 <= n && i < 128; i += i == 8 ? 8 : 4) {
		if (memcmp(data + i, "avif", 4) == 0 ||
		    memcmp(data + i, "avis", 4) == 0) return true;
	}
	return false;
}

static bool file_read(struct file *f, const uint8_t *data, size_t size)
{
	struct bytes b = { data, size, false }, meta = { NULL, 0, false }, in;
	struct bytes iinf = meta, iloc = meta, iprp = meta, iref = meta;
	uint32_t type;

	memset(f, 0, sizeof(*f));
	f->data = data;
	f->size = size;
	if (!vita_avif_is(data, size)) return false;
	while (meta.n == 0 && next_box(&b, &type, &in)) {
		if (type == TAG('m', 'e', 't', 'a')) meta = in;
	}
	take(&meta, 4);
	while (next_box(&meta, &type, &in)) {
		switch (type) {
		case TAG('p', 'i', 't', 'm'):
			f->primary = take(&in, 4) >> 24 == 0 ?
				take(&in, 2) : take(&in, 4);
			break;
		case TAG('i', 'i', 'n', 'f'): iinf = in; break;
		case TAG('i', 'l', 'o', 'c'): iloc = in; break;
		case TAG('i', 'p', 'r', 'p'): iprp = in; break;
		case TAG('i', 'r', 'e', 'f'): iref = in; break;
		case TAG('i', 'd', 'a', 't'): f->idat = in; break;
		default: break;
		}
	}
	if (iinf.n == 0 || iloc.n == 0 || iprp.n == 0) return false;
	f->items = calloc(MAX_ITEMS, sizeof(*f->items));
	f->props = calloc(MAX_PROPS, sizeof(*f->props));
	f->tile_ids = calloc(2 * MAX_TILES, sizeof(*f->tile_ids));
	if (f->items == NULL || f->props == NULL || f->tile_ids == NULL ||
	    !read_iinf(f, iinf)) {
		file_free(f);
		return false;
	}
	read_iloc(f, iloc);
	read_iprp(f, iprp);
	if (iref.n > 0) read_iref(f, iref);
	return true;
}

/*
 * An item's bytes: in the file where they are, or put together from their
 * parts, when *made is what to free. A file cut short gives what it has.
 */
static bool item_bytes(const struct file *f, const struct item *it,
		       struct bytes *out, uint8_t **made)
{
	const uint8_t *from = it->construction ? f->idat.p : f->data;
	size_t have = it->construction ? f->idat.n : f->size, total = 0;
	struct bytes b = { it->where, (size_t)it->extents *
		(f->offset_size + f->length_size + f->index_size), false };
	struct bytes again = b;
	unsigned int i;

	*made = NULL;
	if (it->extents == 0) return false;
	for (i = 0; i < it->extents; i++) {
		uint32_t at, len;

		take_sized(&b, f->index_size);
		at = take_sized(&b, f->offset_size);
		len = take_sized(&b, f->length_size);
		if (b.bad || at > have || it->base > have - at) return false;
		at += it->base;
		if (len == 0 || len > have - at) len = (uint32_t)(have - at);
		out->p = from + at;
		out->n = len;
		out->bad = false;
		if (len > have - total) return false;	/* parts lie over */
		total += len;
	}
	if (it->extents == 1) return total > 0;
	*made = malloc(total > 0 ? total : 1);
	if (*made == NULL || total == 0) {
		free(*made);
		*made = NULL;
		return false;
	}
	total = 0;
	for (i = 0; i < it->extents; i++) {
		uint32_t at, len;

		take_sized(&again, f->index_size);
		at = take_sized(&again, f->offset_size) + it->base;
		len = take_sized(&again, f->length_size);
		if (len == 0 || len > have - at) len = (uint32_t)(have - at);
		memcpy(*made + total, from + at, len);
		total += len;
	}
	out->p = *made;
	out->n = total;
	return true;
}

static bool item_size(const struct file *f, const struct item *it,
		      int *width, int *height)
{
	const struct prop *p = find_prop(f, it, TAG('i', 's', 'p', 'e'));
	struct bytes b;
	uint32_t w, h;

	if (p == NULL) return false;
	b = p->in;
	take(&b, 4);
	w = take(&b, 4);
	h = take(&b, 4);
	if (b.bad || w == 0 || h == 0 || w > 65535 || h > 65535 ||
	    w * h > MAX_PIXELS) return false;
	*width = (int)w;
	*height = (int)h;
	return true;
}

/* whether text is in a property (newlib has no memmem) */
static bool says(struct bytes b, const char *text)
{
	size_t n = strlen(text);

	for (; b.n >= n; b.p++, b.n--) {
		if (memcmp(b.p, text, n) == 0) return true;
	}
	return false;
}

/* the item that is another's alpha */
static struct item *find_alpha(struct file *f, uint32_t of)
{
	unsigned int i;

	for (i = 0; i < f->nitems; i++) {
		struct item *it = &f->items[i];
		const struct prop *p;

		if (it->alpha_of != of || it->id == of) continue;
		p = find_prop(f, it, TAG('a', 'u', 'x', 'C'));
		if (p != NULL && (says(p->in, "auxiliary:alpha") ||
				  says(p->in, "auxid:1"))) return it;
	}
	return NULL;
}

/* how a picture is shown: turned, then mirrored; all of it, as Chrome does
 * not crop one to its clean aperture either */
struct view {
	int turn;		/* quarters of a turn to the left */
	int mirror;		/* 0 not, 1 top for bottom, 2 left for right */
};

static struct view item_view(const struct file *f, const struct item *it)
{
	struct view v = { 0, 0 };
	const struct prop *p;

	p = find_prop(f, it, TAG('i', 'r', 'o', 't'));
	if (p != NULL && p->in.n > 0) v.turn = p->in.p[0] & 3;
	p = find_prop(f, it, TAG('i', 'm', 'i', 'r'));
	if (p != NULL && p->in.n > 0) v.mirror = 1 + (p->in.p[0] & 1);
	return v;
}

static bool decodable(const struct item *it)
{
	return it->type == TAG('a', 'v', '0', '1') ||
		(it->type == TAG('g', 'r', 'i', 'd') && it->tiles > 0);
}

bool vita_avif_info(const uint8_t *data, size_t size, struct avif_info *info)
{
	struct file f;
	struct item *it;
	struct view v;
	int w, h;
	bool ok = false;

	if (!file_read(&f, data, size)) return false;
	it = find_item(&f, f.primary);
	if (it != NULL && decodable(it) && item_size(&f, it, &w, &h)) {
		v = item_view(&f, it);
		info->width = (v.turn & 1) ? h : w;
		info->height = (v.turn & 1) ? w : h;
		info->alpha = find_alpha(&f, it->id) != NULL;
		info->premultiplied = info->alpha && f.premultiplied == it->id;
		ok = true;
	}
	file_free(&f);
	return ok;
}

/* --- from planes to pixels ------------------------------------------------ */

/* where a tile's pixels go: all of a picture, shrunk */
struct target {
	uint8_t *out;
	size_t stride;
	int width, height;	/* in pixels of out */
	int shrink;
};

struct matrix {
	bool identity, ycgco;
	bool plain;		/* BT.601's or BT.709's, as yuv.c knows them */
	struct yuv_colour colour;
	int y, rv, gu, gv, bu, cg;	/* 4096 times */
	int black;		/* luma's, in eight bits */
};

static struct matrix matrix_of(const struct file *f, const struct item *it,
			       const Dav1dPicture *pic)
{
	const struct prop *p = NULL;
	struct matrix m;
	unsigned int mc = pic->seq_hdr->mtrx, i;
	bool full = pic->seq_hdr->color_range;
	double kr = 0.299, kb = 0.114, kg, c, l;

	/* an item may have a profile as well as these */
	for (i = 0; i < it->props && p == NULL; i++) {
		unsigned int k = it->prop[i];

		if (k > 0 && k <= f->nprops &&
		    f->props[k - 1].type == TAG('c', 'o', 'l', 'r') &&
		    f->props[k - 1].in.n >= 11 &&
		    memcmp(f->props[k - 1].in.p, "nclx", 4) == 0) {
			p = &f->props[k - 1];
		}
	}
	if (p != NULL) {
		mc = (unsigned int)p->in.p[8] << 8 | p->in.p[9];
		full = (p->in.p[10] & 0x80) != 0;
	}
	if (mc == DAV1D_MC_BT709) {
		kr = 0.2126;
		kb = 0.0722;
	} else if (mc == DAV1D_MC_BT2020_NCL || mc == DAV1D_MC_BT2020_CL) {
		kr = 0.2627;
		kb = 0.0593;
	} else if (mc == DAV1D_MC_FCC) {
		kr = 0.30;
		kb = 0.11;
	} else if (mc == DAV1D_MC_SMPTE240) {
		kr = 0.212;
		kb = 0.087;
	}
	kg = 1 - kr - kb;
	/* the most a sample can be is a little over 255 of eight bits' */
	l = full ? 255.0 * (1 << (pic->p.bpc - 8)) / ((1 << pic->p.bpc) - 1) :
		255.0 / 219;
	c = full ? l : 255.0 / 224;
	m.identity = mc == DAV1D_MC_IDENTITY;
	m.ycgco = mc == DAV1D_MC_SMPTE_YCGCO;
	m.colour.hd = mc == DAV1D_MC_BT709;
	m.colour.full = full;
	m.plain = !m.identity && !m.ycgco && (m.colour.hd || kr == 0.299);
	m.black = full ? 0 : 16;
	m.y = (int)(l * 4096 + 0.5);
	m.cg = (int)(c * 4096 + 0.5);
	m.rv = (int)(2 * (1 - kr) * c * 4096 + 0.5);
	m.bu = (int)(2 * (1 - kb) * c * 4096 + 0.5);
	m.gu = (int)(2 * (1 - kb) * kb / kg * c * 4096 + 0.5);
	m.gv = (int)(2 * (1 - kr) * kr / kg * c * 4096 + 0.5);
	return m;
}

/*
 * One row of a plane at the size of the output, in 16 bits whatever the
 * samples have: each pixel the average of the samples under it, or the one
 * it lies in where the plane has fewer.
 */
static void plane_row(const Dav1dPicture *pic, int plane, int row, int shrink,
		      int width, uint16_t *out)
{
	bool sub = plane > 0;
	int sx = sub && pic->p.layout != DAV1D_PIXEL_LAYOUT_I444;
	int sy = sub && pic->p.layout == DAV1D_PIXEL_LAYOUT_I420;
	int pw = (pic->p.w + sx) >> sx, ph = (pic->p.h + sy) >> sy;
	int nx = shrink >> sx, ny = shrink >> sy;
	int y0 = ny > 0 ? row * ny : row >> 1;
	int up = 16 - pic->p.bpc;
	ptrdiff_t stride = pic->stride[sub ? 1 : 0];
	int x, i, j;

	if (y0 >= ph) y0 = ph - 1;
	if (ny < 1) ny = 1;
	if (ny > ph - y0) ny = ph - y0;
	for (x = 0; x < width; x++) {
		int x0 = nx > 0 ? x * nx : x >> 1, w = nx > 0 ? nx : 1;
		uint32_t sum = 0;

		if (x0 >= pw) x0 = pw - 1;
		if (w > pw - x0) w = pw - x0;
		for (j = 0; j < ny; j++) {
			const uint8_t *p = (const uint8_t *)pic->data[plane] +
				(y0 + j) * stride;

			if (pic->p.bpc == 8) {
				for (i = 0; i < w; i++) sum += p[x0 + i];
			} else {
				const uint16_t *q = (const uint16_t *)
					(const void *)p;

				for (i = 0; i < w; i++) sum += q[x0 + i];
			}
		}
		if (w * ny > 1) sum = (sum + (uint32_t)(w * ny) / 2) /
			(uint32_t)(w * ny);
		out[x] = (uint16_t)(sum << up);
	}
}

static uint8_t byte_of(int v)	/* from 255 * 4096 */
{
	v = (v + 2048) >> 12;
	return (uint8_t)(v < 0 ? 0 : (v > 255 ? 255 : v));
}

static void pixels_of(const uint16_t *y, const uint16_t *u, const uint16_t *v,
		      bool mono, int width, const struct matrix *m,
		      uint8_t *o)
{
	int x;

	for (x = 0; x < width; x++, o += 4) {
		int a = ((int)y[x] >> 2) - m->black * 64;	/* 14 bits */
		int d = mono ? 0 : ((int)u[x] >> 2) - 8192;
		int e = mono ? 0 : ((int)v[x] >> 2) - 8192;
		int r, g, b;

		a = (int)(((int64_t)a * m->y) >> 6);
		if (m->identity && !mono) {
			g = a;
			b = (int)(((int64_t)((u[x] >> 2) - m->black * 64) *
				   m->y) >> 6);
			r = (int)(((int64_t)((v[x] >> 2) - m->black * 64) *
				   m->y) >> 6);
		} else if (m->ycgco) {
			int64_t cg = (int64_t)d * m->cg >> 6;
			int64_t co = (int64_t)e * m->cg >> 6;

			g = a + (int)cg;
			b = a - (int)cg - (int)co;
			r = a - (int)cg + (int)co;
		} else {
			r = a + (int)(((int64_t)e * m->rv) >> 6);
			g = a - (int)(((int64_t)d * m->gu +
				       (int64_t)e * m->gv) >> 6);
			b = a + (int)(((int64_t)d * m->bu) >> 6);
		}
		o[0] = byte_of(r);
		o[1] = byte_of(g);
		o[2] = byte_of(b);
		o[3] = 255;
	}
}

/* put a decoded picture into its place of the whole */
static bool put_picture(const struct file *f, const struct item *it,
			const Dav1dPicture *pic, const struct target *t,
			int ox, int oy, bool alpha)
{
	struct matrix m = matrix_of(f, it, pic);
	int w = (pic->p.w + t->shrink - 1) / t->shrink;
	int h = (pic->p.h + t->shrink - 1) / t->shrink, y;
	bool mono = pic->p.layout == DAV1D_PIXEL_LAYOUT_I400;
	uint16_t *rows;

	if (ox >= t->width || oy >= t->height) return true;
	if (w > t->width - ox) w = t->width - ox;
	if (h > t->height - oy) h = t->height - oy;

	if (!alpha && t->shrink == 1 && pic->p.bpc == 8 && m.plain &&
	    pic->p.layout == DAV1D_PIXEL_LAYOUT_I420) {
		/* as nearly all of them are */
		yuv420_to_rgba(pic->data[0], (int)pic->stride[0],
			       pic->data[1], pic->data[2], (int)pic->stride[1],
			       w, h, m.colour, t->out + (size_t)oy * t->stride +
			       (size_t)ox * 4, (int)t->stride);
		return true;
	}
	rows = malloc((size_t)w * 3 * sizeof(*rows));
	if (rows == NULL) return false;
	for (y = 0; y < h; y++) {
		uint8_t *o = t->out + (size_t)(oy + y) * t->stride +
			(size_t)ox * 4;
		int x;

		plane_row(pic, 0, y, t->shrink, w, rows);
		if (alpha) {
			for (x = 0; x < w; x++) {
				int a = m.black == 0 ? rows[x] >> 8 :
					byte_of(((rows[x] >> 8) - 16) * m.y);

				o[4 * x + 3] = (uint8_t)a;
			}
			continue;
		}
		if (!mono) {
			plane_row(pic, 1, y, t->shrink, w, rows + w);
			plane_row(pic, 2, y, t->shrink, w, rows + 2 * w);
		}
		pixels_of(rows, rows + w, rows + 2 * w, mono, w, &m, o);
	}
	free(rows);
	return true;
}

static void let_go(const uint8_t *data, void *pw)
{
	(void)data;
	(void)pw;
}

/* decode one AV1 item into its place */
static bool put_item(const struct file *f, const struct item *it,
		     const struct target *t, int ox, int oy, int width,
		     int height, bool alpha)
{
	Dav1dSettings s;
	Dav1dContext *c = NULL;
	Dav1dData in;
	Dav1dPicture pic;
	struct bytes b;
	uint8_t *made;
	bool ok = false;
	int tries, r = -1, idle = 0;

	if (!item_bytes(f, it, &b, &made)) return false;
	dav1d_default_settings(&s);
	s.n_threads = 1;
	s.max_frame_delay = 1;
	s.all_layers = 0;
	s.frame_size_limit = MAX_PIXELS;
	s.logger.callback = NULL;
	memset(&in, 0, sizeof(in));
	memset(&pic, 0, sizeof(pic));
	if (dav1d_open(&c, &s) < 0) {
		free(made);
		return false;
	}
	if (dav1d_data_wrap(&in, b.p, b.n, let_go, NULL) == 0) {
		/* one frame: what is sent is taken at once or not at all, and
		 * the best of several layers is given once no more comes */
		for (tries = 0; tries < 8; tries++) {
			if (in.sz > 0) {
				r = dav1d_send_data(c, &in);
				if (r < 0 && r != DAV1D_ERR(EAGAIN)) break;
			}
			r = dav1d_get_picture(c, &pic);
			if (r != DAV1D_ERR(EAGAIN) ||
			    (in.sz == 0 && idle++ > 0)) break;
		}
		if (r >= 0) {
			/* a picture other than the file said is refused */
			ok = pic.p.w == width && pic.p.h == height &&
				put_picture(f, it, &pic, t, ox, oy, alpha);
			dav1d_picture_unref(&pic);
		}
		dav1d_data_unref(&in);
	}
	dav1d_close(&c);
	free(made);
	return ok;
}

/* an item of either kind, all of it */
static bool put_whole(struct file *f, struct item *it, const struct target *t,
		      int width, int height, bool alpha)
{
	struct bytes b;
	uint8_t *made;
	unsigned int wide, rows, cols, r, c;
	int tw = 0, th = 0;
	bool ok = true;

	if (it->type == TAG('a', 'v', '0', '1')) {
		return put_item(f, it, t, 0, 0, width, height, alpha);
	}
	if (!decodable(it) || !item_bytes(f, it, &b, &made)) return false;
	take(&b, 1);
	wide = take(&b, 1) & 1 ? 4 : 2;
	rows = take(&b, 1) + 1;
	cols = take(&b, 1) + 1;
	if ((int)take(&b, wide) != width || (int)take(&b, wide) != height ||
	    b.bad || rows * cols != it->tiles || it->tiles > MAX_TILES) {
		ok = false;
	}
	free(made);
	for (r = 0; ok && r < rows; r++) {
		for (c = 0; ok && c < cols; c++) {
			struct item *tile = find_item(f,
				f->tile_ids[it->first + r * cols + c]);
			int w, h;

			ok = tile != NULL && item_size(f, tile, &w, &h) &&
				tile->type == TAG('a', 'v', '0', '1');
			if (!ok) break;
			if (tw == 0) {
				tw = w;
				th = h;
			}
			/* they are all of one size, and cover the whole */
			ok = w == tw && h == th && w % t->shrink == 0 &&
				h % t->shrink == 0 &&
				(int64_t)tw * cols >= width &&
				(int64_t)th * rows >= height &&
				(int64_t)tw * (cols - 1) < width &&
				(int64_t)th * (rows - 1) < height &&
				put_item(f, tile, t, (int)c * tw / t->shrink,
					 (int)r * th / t->shrink, w, h, alpha);
		}
	}
	return ok;
}

/* the tiles of a grid cannot be shrunk where they do not divide */
static bool shrinks(struct file *f, struct item *it, int shrink)
{
	int w, h;

	if (it == NULL || it->type != TAG('g', 'r', 'i', 'd') || shrink == 1) {
		return true;
	}
	it = it->tiles > 0 ? find_item(f, f->tile_ids[it->first]) : NULL;
	return it != NULL && item_size(f, it, &w, &h) &&
		w % shrink == 0 && h % shrink == 0;
}

/* the picture as it is shown, each pixel looked up in the whole */
static void show_view(const uint8_t *all, int width, int height,
		      struct view v, uint8_t *out, size_t stride)
{
	int ow = (v.turn & 1) ? height : width;
	int oh = (v.turn & 1) ? width : height;
	int x, y;

	for (y = 0; y < oh; y++) {
		uint32_t *o = (uint32_t *)(void *)(out + (size_t)y * stride);

		for (x = 0; x < ow; x++) {
			int px = v.mirror == 2 ? ow - 1 - x : x;
			int py = v.mirror == 1 ? oh - 1 - y : y;
			int sx, sy;

			switch (v.turn) {
			case 1: sx = oh - 1 - py; sy = px; break;
			case 2: sx = ow - 1 - px; sy = oh - 1 - py; break;
			case 3: sx = py; sy = ow - 1 - px; break;
			default: sx = px; sy = py; break;
			}
			o[x] = ((const uint32_t *)(const void *)all)
				[(size_t)sy * (size_t)width + (size_t)sx];
		}
	}
}

/* alpha of another size than the picture, laid over it */
static bool put_alpha(struct file *f, struct item *alpha, int width,
		      int height, const struct target *t)
{
	int aw, ah, x, y;
	struct target a;
	bool ok;

	if (!item_size(f, alpha, &aw, &ah)) return false;
	if (aw == width && ah == height && shrinks(f, alpha, t->shrink)) {
		return put_whole(f, alpha, t, width, height, true);
	}
	a.shrink = 1;
	a.width = aw;
	a.height = ah;
	a.stride = (size_t)aw * 4;
	a.out = malloc(a.stride * (size_t)ah);
	if (a.out == NULL) return false;
	ok = put_whole(f, alpha, &a, aw, ah, true);
	for (y = 0; ok && y < t->height; y++) {
		const uint8_t *from = a.out +
			(size_t)((int64_t)y * ah / t->height) * a.stride;

		for (x = 0; x < t->width; x++) {
			t->out[(size_t)y * t->stride + (size_t)x * 4 + 3] =
				from[(int64_t)x * aw / t->width * 4 + 3];
		}
	}
	free(a.out);
	return ok;
}

bool vita_avif_decode(const uint8_t *data, size_t size, int shrink,
		      uint8_t *out, size_t stride)
{
	struct file f;
	struct item *it, *alpha;
	struct target t;
	struct view v;
	uint8_t *all = NULL;
	int w, h;
	bool ok = false;

	if (!file_read(&f, data, size)) return false;
	it = find_item(&f, f.primary);
	if (it == NULL || !decodable(it) || !item_size(&f, it, &w, &h)) {
		file_free(&f);
		return false;
	}
	v = item_view(&f, it);
	t.shrink = shrink;
	if (!shrinks(&f, it, shrink)) goto done;
	t.width = (w + shrink - 1) / shrink;
	t.height = (h + shrink - 1) / shrink;
	t.out = out;
	t.stride = stride;
	if (v.turn != 0 || v.mirror != 0) {
		t.stride = (size_t)t.width * 4;
		t.out = all = malloc(t.stride * (size_t)t.height);
		if (all == NULL) goto done;
	}
	ok = put_whole(&f, it, &t, w, h, false);
	alpha = ok ? find_alpha(&f, it->id) : NULL;
	/* a picture whose alpha is broken is shown without */
	if (alpha != NULL) put_alpha(&f, alpha, w, h, &t);
	if (ok && all != NULL) {
		show_view(all, t.width, t.height, v, out, stride);
	}
done:
	free(all);
	file_free(&f);
	return ok;
}
