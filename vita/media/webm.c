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
 * The WebM demuxer. Each track is read through a cursor of its own that
 * steps from element to element, into the Segment, its Clusters and their
 * groups and over everything else, so a Cluster whose length is not known,
 * as a live recording's, needs nothing special. The Cues, where the file
 * has them, are read when a place is first gone to.
 */

#include <stdlib.h>
#include <string.h>

#include "webm.h"
#include "mp4.h"
#include "ogg.h"

#define ID_EBML 0x1a45dfa3u
#define ID_SEGMENT 0x18538067u
#define ID_SEEKHEAD 0x114d9b74u
#define ID_SEEK 0x4dbbu
#define ID_SEEKID 0x53abu
#define ID_SEEKPOS 0x53acu
#define ID_INFO 0x1549a966u
#define ID_SCALE 0x2ad7b1u
#define ID_DURATION 0x4489u
#define ID_TRACKS 0x1654ae6bu
#define ID_ENTRY 0xaeu
#define ID_NUMBER 0xd7u
#define ID_TYPE 0x83u
#define ID_CODEC 0x86u
#define ID_PRIVATE 0x63a2u
#define ID_DEFDUR 0x23e383u
#define ID_DELAY 0x56aau
#define ID_ENCODINGS 0x6d80u
#define ID_VIDEO 0xe0u
#define ID_PIXW 0xb0u
#define ID_PIXH 0xbau
#define ID_DISPW 0x54b0u
#define ID_DISPH 0x54bau
#define ID_DISPUNIT 0x54b2u
#define ID_AUDIO 0xe1u
#define ID_RATE 0xb5u
#define ID_CHANNELS 0x9fu
#define ID_BITS 0x6264u
#define ID_CUES 0x1c53bb6bu
#define ID_POINT 0xbbu
#define ID_CUETIME 0xb3u
#define ID_POSITIONS 0xb7u
#define ID_CUETRACK 0xf7u
#define ID_CUECLUSTER 0xf1u
#define ID_CLUSTER 0x1f43b675u
#define ID_TIME 0xe7u
#define ID_SIMPLE 0xa3u
#define ID_GROUP 0xa0u
#define ID_BLOCK 0xa1u
#define ID_BLOCKDUR 0x9bu
#define ID_REFERENCE 0xfbu
#define ID_DISCARD 0x75a2u

#define MAX_TRACKS 8
/* a track's private data: Vorbis codebooks are the largest there are */
#define MAX_PRIVATE (1024 * 1024)
/* a Tracks or Info element, read whole */
#define MAX_HEAD (2 * 1024 * 1024)
/* cues kept: every other one goes when there are more */
#define MAX_CUES 4096
#define UNKNOWN_SIZE INT64_MAX

struct cue {
	int64_t t_us;
	int64_t at;		/* the cluster */
};

struct cursor {
	int64_t pos;
	int64_t cluster_t;	/* its time, in the file's units */
	/* the frames of one block, laced */
	int n, i;
	int64_t frame_at;
	uint32_t size[256];
	int64_t t_us, dur_us;
	bool key;
	uint32_t trim;
	/* going to a place */
	bool finding;
	bool from_cues;		/* the walk to it is begun */
	int64_t find_us;
	int64_t best_pos, best_t;
};

struct wtrack {
	struct media_track_info info;
	uint64_t number;
	uint8_t *config;
	int64_t def_dur_ns, delay_ns;
	struct vorbis_modes modes;
	int last_block;
	struct cursor c;
};

struct webm_demux {
	struct wtrack t[MAX_TRACKS];
	int n;
	int64_t scale;		/* nanoseconds a unit */
	int64_t duration_us;
	double dur_units;
	int64_t seg;		/* where the Segment's data is */
	int64_t first;		/* the first Cluster */
	int64_t pos;		/* of the header's reading */
	int64_t wanted;
	bool have_tracks;

	int64_t cues_at;	/* the element, or -1 */
	int64_t cues_pos, cues_end;
	bool cues_done;
	struct cue *cues;
	int n_cues, cue_step, cue_seen;
};

struct elem {
	uint32_t id;
	int64_t size;		/* or UNKNOWN_SIZE */
	uint32_t head;		/* the bytes of its ID and size */
};

/* --- EBML ---------------------------------------------------------------- */

/* an element's ID and size from n bytes: 0 where they are no element's */
static uint32_t parse_elem(const uint8_t *p, uint32_t n, struct elem *e)
{
	uint32_t il = 1, sl = 1, i;
	uint64_t v;

	if (n < 2 || p[0] < 0x10) {
		return 0;
	}
	while (!(p[0] & (0x80 >> (il - 1)))) {
		il++;
	}
	if (il + 1 > n || p[il] == 0) {
		return 0;
	}
	e->id = 0;
	for (i = 0; i < il; i++) {
		e->id = (e->id << 8) | p[i];
	}
	p += il;
	while (!(p[0] & (0x80 >> (sl - 1)))) {
		sl++;
	}
	if (il + sl > n) {
		return 0;
	}
	v = p[0] & (0x7fu >> (sl - 1));
	for (i = 1; i < sl; i++) {
		v = (v << 8) | p[i];
	}
	e->size = v == ((uint64_t)1 << (7 * sl)) - 1 ? UNKNOWN_SIZE :
		(int64_t)v;
	e->head = il + sl;
	return e->head;
}

static uint64_t uint_of(const uint8_t *p, int64_t n)
{
	uint64_t v = 0;

	if (n > 8) {
		return 0;
	}
	while (n-- > 0) {
		v = (v << 8) | *p++;
	}
	return v;
}

/* one that is a time or a place, below 2^48 so that sums of them fit */
static int64_t time_of(const uint8_t *p, int64_t n)
{
	uint64_t v = uint_of(p, n);

	return v < ((uint64_t)1 << 48) ? (int64_t)v : ((int64_t)1 << 48);
}

static double float_of(const uint8_t *p, int64_t n)
{
	if (n == 4) {
		float f;
		uint32_t u = media_be32(p);

		memcpy(&f, &u, 4);
		return f;
	}
	if (n == 8) {
		double f;
		uint64_t u = media_be64(p);

		memcpy(&f, &u, 8);
		return f;
	}
	return 0;
}

/* the next child of an element held in memory, its data at *data */
static bool child(const uint8_t *p, uint32_t n, uint32_t *at, struct elem *e,
		  const uint8_t **data)
{
	if (*at >= n || parse_elem(p + *at, n - *at, e) == 0) {
		return false;
	}
	*at += e->head;
	if (e->size > (int64_t)(n - *at)) {
		return false;
	}
	*data = p + *at;
	*at += (uint32_t)e->size;
	return true;
}

static int read_at(struct webm_demux *d, const struct media_reader *r,
		   int64_t off, void *buf, uint32_t len)
{
	int ret = r->read(r->ctx, off, buf, len);

	if (ret == MR_WAIT) {
		d->wanted = off;
	}
	return ret;
}

/* the element at pos */
static int elem_at(struct webm_demux *d, const struct media_reader *r,
		   int64_t pos, struct elem *e)
{
	uint8_t b[12];
	uint32_t n = sizeof(b);
	int ret;

	if (r->size >= 0 && r->size - pos < (int64_t)n) {
		if (r->size - pos < 2) {
			return MR_END;
		}
		n = (uint32_t)(r->size - pos);
	}
	ret = read_at(d, r, pos, b, n);
	while (ret == MR_END && n > 2) {
		/* the end of a resource whose length is not known */
		n--;
		ret = read_at(d, r, pos, b, n);
	}
	if (ret != MR_OK) {
		return ret;
	}
	return parse_elem(b, n, e) ? MR_OK : MR_END;
}

/* an element read whole; the caller frees it */
static int whole(struct webm_demux *d, const struct media_reader *r,
		 int64_t pos, const struct elem *e, uint8_t **out)
{
	int ret;

	*out = NULL;
	if (e->size > MAX_HEAD || e->size <= 0) {
		return MR_ERROR;
	}
	*out = malloc((size_t)e->size);
	if (*out == NULL) {
		return MR_ERROR;
	}
	ret = read_at(d, r, pos + e->head, *out, (uint32_t)e->size);
	if (ret != MR_OK) {
		free(*out);
		*out = NULL;
	}
	return ret;
}

/* --- the header ------------------------------------------------------------- */

struct webm_demux *webm_open(void)
{
	struct webm_demux *d = calloc(1, sizeof(*d));

	if (d != NULL) {
		d->scale = 1000000;
		d->duration_us = -1;
		d->cues_at = -1;
		d->cue_step = 1;
	}
	return d;
}

void webm_close(struct webm_demux *d)
{
	int i;

	if (d == NULL) {
		return;
	}
	for (i = 0; i < d->n; i++) {
		free(d->t[i].config);
	}
	free(d->cues);
	free(d);
}

int64_t webm_wanted_offset(const struct webm_demux *d)
{
	return d->wanted;
}

int webm_track_count(const struct webm_demux *d)
{
	return d->n;
}

const struct media_track_info *webm_track(const struct webm_demux *d, int i)
{
	return i >= 0 && i < d->n ? &d->t[i].info : NULL;
}

int64_t webm_duration_us(const struct webm_demux *d)
{
	return d->duration_us;
}

uint32_t webm_bytes(const struct webm_demux *d)
{
	uint32_t n = sizeof(*d) + (uint32_t)(d->n_cues * sizeof(struct cue));
	int i;

	for (i = 0; i < d->n; i++) {
		n += d->t[i].info.config_len;
	}
	return n;
}

static void parse_seekhead(struct webm_demux *d, const uint8_t *p, uint32_t n)
{
	uint32_t at = 0;
	struct elem e;
	const uint8_t *q;

	while (child(p, n, &at, &e, &q)) {
		uint32_t sat = 0, id = 0;
		uint64_t pos = 0;
		struct elem s;
		const uint8_t *v;

		if (e.id != ID_SEEK) {
			continue;
		}
		while (child(q, (uint32_t)e.size, &sat, &s, &v)) {
			if (s.id == ID_SEEKID && s.size <= 4) {
				id = (uint32_t)uint_of(v, s.size);
			} else if (s.id == ID_SEEKPOS) {
				pos = uint_of(v, s.size);
			}
		}
		if (id == ID_CUES && pos > 0 && pos < ((uint64_t)1 << 48)) {
			d->cues_at = d->seg + (int64_t)pos;
		}
	}
}

static void parse_info(struct webm_demux *d, const uint8_t *p, uint32_t n)
{
	uint32_t at = 0;
	struct elem e;
	const uint8_t *q;

	while (child(p, n, &at, &e, &q)) {
		if (e.id == ID_SCALE) {
			uint64_t v = uint_of(q, e.size);

			if (v > 0 && v <= 1000000000u) {
				d->scale = (int64_t)v;
			}
		} else if (e.id == ID_DURATION) {
			d->dur_units = float_of(q, e.size);
		}
	}
	if (d->dur_units > 0 && d->dur_units * d->scale < 1e18) {
		d->duration_us = (int64_t)(d->dur_units * d->scale / 1000.0);
	}
}

static enum media_codec codec_of(const char *id)
{
	static const struct {
		const char *id;
		enum media_codec c;
	} names[] = {
		{ "V_VP8", MC_VP8 }, { "V_VP9", MC_VP9 }, { "V_AV1", MC_AV1 },
		{ "V_MPEG4/ISO/AVC", MC_H264 },
		{ "V_MPEGH/ISO/HEVC", MC_HEVC },
		{ "A_OPUS", MC_OPUS }, { "A_VORBIS", MC_VORBIS },
		{ "A_AAC", MC_AAC }, { "A_MPEG/L3", MC_MP3 },
		{ "A_FLAC", MC_FLAC },
	};
	uint32_t i;

	for (i = 0; i < sizeof(names) / sizeof(names[0]); i++) {
		if (strcmp(id, names[i].id) == 0) {
			return names[i].c;
		}
	}
	return MC_OTHER;
}

static void parse_entry(struct webm_demux *d, const uint8_t *p, uint32_t n)
{
	struct wtrack *t = &d->t[d->n];
	struct media_track_info *info = &t->info;
	uint32_t at = 0;
	struct elem e, s;
	const uint8_t *q, *v;
	char id[32] = "";
	uint64_t type = 0, dw = 0, dh = 0, unit = 0;

	memset(t, 0, sizeof(*t));
	info->sample_rate = 8000;
	info->channels = 1;
	while (child(p, n, &at, &e, &q)) {
		uint32_t sat = 0, len = (uint32_t)e.size;

		switch (e.id) {
		case ID_NUMBER:
			t->number = uint_of(q, e.size);
			break;
		case ID_TYPE:
			type = uint_of(q, e.size);
			break;
		case ID_CODEC:
			if (len < sizeof(id)) {
				memcpy(id, q, len);
				id[len] = '\0';
			}
			break;
		case ID_PRIVATE:
			if (len > 0 && len <= MAX_PRIVATE &&
			    t->config == NULL) {
				t->config = malloc(len);
				if (t->config != NULL) {
					memcpy(t->config, q, len);
					info->config = t->config;
					info->config_len = len;
				}
			}
			break;
		case ID_DEFDUR:
			t->def_dur_ns = (int64_t)(uint_of(q, e.size) &
						  0xffffffffffu);
			break;
		case ID_DELAY:
			t->delay_ns = (int64_t)(uint_of(q, e.size) &
						0xffffffffffu);
			break;
		case ID_ENCODINGS:
			/* packed or encrypted, which is not undone */
			strcpy(id, "?");
			break;
		case ID_VIDEO:
			while (child(q, len, &sat, &s, &v)) {
				uint64_t u = uint_of(v, s.size);

				if (u > 65535) {
					u = 0;
				}
				if (s.id == ID_PIXW) {
					info->width = (int)u;
				} else if (s.id == ID_PIXH) {
					info->height = (int)u;
				} else if (s.id == ID_DISPW) {
					dw = u;
				} else if (s.id == ID_DISPH) {
					dh = u;
				} else if (s.id == ID_DISPUNIT) {
					unit = u;
				}
			}
			break;
		case ID_AUDIO:
			while (child(q, len, &sat, &s, &v)) {
				if (s.id == ID_RATE) {
					double f = float_of(v, s.size);

					if (f >= 1 && f <= 768000) {
						info->sample_rate = (int)f;
					}
				} else if (s.id == ID_CHANNELS) {
					uint64_t u = uint_of(v, s.size);

					info->channels = u >= 1 && u <= 255 ?
						(int)u : 1;
				} else if (s.id == ID_BITS) {
					info->bits = (int)(uint_of(v, s.size) &
							   63);
				}
			}
			break;
		default:
			break;
		}
	}
	if ((type != 1 && type != 2) || t->number == 0) {
		free(t->config);
		return;
	}
	info->kind = type == 1 ? MK_VIDEO : MK_AUDIO;
	info->id = (uint32_t)t->number;
	info->duration_us = d->duration_us;
	/* an encoding makes the name one there is no codec of, wherever in
	 * the entry it comes */
	at = 0;
	while (child(p, n, &at, &e, &q)) {
		if (e.id == ID_ENCODINGS) {
			strcpy(id, "?");
		}
	}
	info->codec = codec_of(id);
	if (type == 1) {
		if (dw == 0 || dh == 0 || unit == 4) {
			dw = (uint64_t)info->width;
			dh = (uint64_t)info->height;
		} else if (unit == 3 && info->height > 0) {
			/* an aspect ratio: the height is kept */
			dw = dw * (uint64_t)info->height / dh;
			dh = (uint64_t)info->height;
		}
		info->display_width = (int)(dw > 65535 ? 65535 : dw);
		info->display_height = (int)dh;
		if (info->width == 0 || info->height == 0) {
			info->codec = MC_OTHER;
		}
	}
	if (info->codec == MC_AAC &&
	    (info->config == NULL ||
	     !mp4_parse_asc(info->config, info->config_len, info))) {
		info->codec = MC_OTHER;
	}
	if (info->codec == MC_OPUS) {
		info->sample_rate = 48000;
		if (t->delay_ns == 0 && info->config_len >= 19) {
			/* what an old muxer left out */
			t->delay_ns = (int64_t)media_le16(info->config + 10) *
				1000000 / 48;
		}
	}
	if (info->codec == MC_VORBIS) {
		const uint8_t *h[3];
		uint32_t hn[3];

		if (info->config == NULL ||
		    !vorbis_split_config(info->config, info->config_len, h, hn) ||
		    !vorbis_read_modes(&t->modes, h[0], hn[0], h[2], hn[2])) {
			info->codec = MC_OTHER;
		}
	}
	d->n++;
}

static bool parse_tracks(struct webm_demux *d, const uint8_t *p, uint32_t n)
{
	uint32_t at = 0;
	struct elem e;
	const uint8_t *q;

	while (d->n < MAX_TRACKS && child(p, n, &at, &e, &q)) {
		if (e.id == ID_ENTRY) {
			parse_entry(d, q, (uint32_t)e.size);
		}
	}
	return d->n > 0;
}

int webm_parse_header(struct webm_demux *d, const struct media_reader *r)
{
	int i;

	for (;;) {
		struct elem e;
		uint8_t *b = NULL;
		int ret = elem_at(d, r, d->pos, &e);

		if (ret != MR_OK) {
			return ret == MR_END ? MR_ERROR : ret;
		}
		if (d->pos == 0 && e.id != ID_EBML) {
			return MR_ERROR;
		}
		if (e.id == ID_SEGMENT) {
			if (d->seg != 0) {
				return MR_ERROR;
			}
			d->pos += e.head;
			d->seg = d->pos;
			continue;
		}
		if (e.id == ID_CLUSTER && d->have_tracks) {
			break;
		}
		if (e.id == ID_SEEKHEAD || e.id == ID_INFO ||
		    e.id == ID_TRACKS) {
			if (d->seg == 0) {
				return MR_ERROR;
			}
			ret = whole(d, r, d->pos, &e, &b);
			if (ret != MR_OK) {
				return ret == MR_END ? MR_ERROR : ret;
			}
			if (e.id == ID_SEEKHEAD) {
				parse_seekhead(d, b, (uint32_t)e.size);
			} else if (e.id == ID_INFO) {
				parse_info(d, b, (uint32_t)e.size);
			} else if (!d->have_tracks) {
				d->have_tracks = parse_tracks(d, b,
							      (uint32_t)e.size);
			}
			free(b);
		} else if (e.id == ID_CUES) {
			d->cues_at = d->pos;
		}
		if (e.size == UNKNOWN_SIZE ||
		    e.size > INT64_MAX / 2 - d->pos) {
			return MR_ERROR;
		}
		d->pos += e.head + e.size;
	}
	d->first = d->pos;
	for (i = 0; i < d->n; i++) {
		d->t[i].c.pos = d->first;
		d->t[i].info.duration_us = d->duration_us;
	}
	d->wanted = d->first;
	return MR_OK;
}

/* --- the cues ---------------------------------------------------------------- */

static int64_t units_us(const struct webm_demux *d, int64_t t)
{
	return media_rescale(t, d->scale, 1000);
}

static void cue_add(struct webm_demux *d, int64_t t_us, int64_t at)
{
	int i, n;

	if (d->cue_seen++ % d->cue_step != 0) {
		return;
	}
	if (d->n_cues > 0 && t_us < d->cues[d->n_cues - 1].t_us) {
		return;
	}
	if (d->n_cues == MAX_CUES) {
		for (i = 0, n = 0; i < MAX_CUES; i += 2) {
			d->cues[n++] = d->cues[i];
		}
		d->n_cues = n;
		d->cue_step *= 2;
	}
	d->cues[d->n_cues].t_us = t_us;
	d->cues[d->n_cues++].at = at;
}

/* read the cues, a point at a time; MR_WAIT for more of them */
static int read_cues(struct webm_demux *d, const struct media_reader *r)
{
	struct elem e;
	int ret;

	if (d->cues_done || d->cues_at < 0) {
		return MR_OK;
	}
	if (d->cues == NULL) {
		d->cues = malloc(MAX_CUES * sizeof(*d->cues));
		if (d->cues == NULL) {
			d->cues_done = true;
			return MR_OK;
		}
	}
	if (d->cues_pos == 0) {
		ret = elem_at(d, r, d->cues_at, &e);
		if (ret == MR_WAIT) {
			return ret;
		}
		if (ret != MR_OK || e.id != ID_CUES || e.size > MAX_HEAD * 8) {
			d->cues_done = true;
			return MR_OK;
		}
		d->cues_pos = d->cues_at + e.head;
		d->cues_end = d->cues_pos + e.size;
	}
	while (d->cues_pos < d->cues_end) {
		uint8_t b[256];
		uint32_t at = 0;
		struct elem c;
		const uint8_t *q;
		int64_t t = -1, where = -1;

		ret = elem_at(d, r, d->cues_pos, &e);
		if (ret == MR_WAIT) {
			return ret;
		}
		if (ret != MR_OK || e.size > d->cues_end - d->cues_pos) {
			break;
		}
		if (e.id == ID_POINT && e.size <= (int64_t)sizeof(b) &&
		    e.size > 0) {
			uint32_t n = (uint32_t)e.size;

			ret = read_at(d, r, d->cues_pos + e.head, b, n);
			if (ret == MR_WAIT) {
				return ret;
			}
			if (ret != MR_OK) {
				break;
			}
			while (child(b, n, &at, &c, &q)) {
				uint32_t sat = 0;
				struct elem s;
				const uint8_t *v;

				if (c.id == ID_CUETIME) {
					t = time_of(q, c.size);
				}
				if (c.id != ID_POSITIONS) {
					continue;
				}
				while (child(q, (uint32_t)c.size, &sat, &s, &v)) {
					if (s.id == ID_CUECLUSTER) {
						where = d->seg +
							time_of(v, s.size);
					}
				}
			}
			if (t >= 0 && where >= d->first) {
				cue_add(d, units_us(d, t), where);
			}
		}
		d->cues_pos += e.head + e.size;
	}
	d->cues_done = true;
	return MR_OK;
}

/* --- blocks ------------------------------------------------------------------- */

/* the sizes of a block's frames, from what follows its flags: the bytes
 * they take, or 0 for none that can be made out */
static uint32_t lace_sizes(struct cursor *c, int how, const uint8_t *p,
			   uint32_t n, int64_t left)
{
	uint32_t at = 1, i, k;
	int64_t sum = 0;
	int count;

	if (n < 1) {
		return 0;
	}
	count = p[0] + 1;
	if (how == 2) {
		/* all of one size */
		int64_t each = (left - 1) / count;

		if (each > UINT32_MAX) {
			return 0;
		}
		for (i = 0; i < (uint32_t)count; i++) {
			c->size[i] = (uint32_t)each;
		}
		c->n = count;
		return 1;
	}
	for (i = 0; i + 1 < (uint32_t)count; i++) {
		int64_t v = 0;

		if (how == 1) {
			do {
				if (at >= n) {
					return 0;
				}
				v += p[at];
			} while (p[at++] == 255);
		} else {
			uint32_t sl = 1;

			if (at >= n || p[at] == 0) {
				return 0;
			}
			while (!(p[at] & (0x80 >> (sl - 1)))) {
				sl++;
			}
			if (sl > 4 || at + sl > n) {
				return 0;
			}
			v = p[at] & (0x7f >> (sl - 1));
			for (k = 1; k < sl; k++) {
				v = (v << 8) | p[at + k];
			}
			at += sl;
			if (i > 0) {
				/* what it differs from the one before by */
				v -= ((int64_t)1 << (7 * sl - 1)) - 1;
				v += c->size[i - 1];
			}
		}
		if (v < 0 || v > left) {
			return 0;
		}
		c->size[i] = (uint32_t)v;
		sum += v;
	}
	if (sum > left - at) {
		return 0;
	}
	c->size[i] = (uint32_t)(left - at - sum);
	c->n = count;
	return at;
}

/* a block: its frames into the cursor where it is the track's. MR_END
 * for another's, or one that is broken */
static int take_block(struct webm_demux *d, const struct media_reader *r,
		      struct wtrack *t, int64_t at, int64_t size)
{
	struct cursor *c = &t->c;
	uint8_t b[2048];
	uint32_t n = size < 16 ? (uint32_t)size : 16, sl = 1, i, skip = 0;
	uint64_t number;
	int ret, how;

	if (size < 5 || size > UINT32_MAX) {
		return MR_END;
	}
	ret = read_at(d, r, at, b, n);
	if (ret != MR_OK) {
		return ret;
	}
	if (b[0] == 0) {
		return MR_END;
	}
	while (!(b[0] & (0x80 >> (sl - 1)))) {
		sl++;
	}
	number = b[0] & (0x7f >> (sl - 1));
	for (i = 1; i < sl; i++) {
		number = (number << 8) | b[i];
	}
	if (number != t->number || size < sl + 4) {
		return MR_END;
	}
	how = (b[sl + 2] >> 1) & 3;
	c->n = c->i = 0;
	if (how != 0) {
		n = size < (int64_t)sizeof(b) ? (uint32_t)size : sizeof(b);
		ret = read_at(d, r, at, b, n);
		if (ret != MR_OK) {
			return ret;
		}
		skip = lace_sizes(c, how == 1 ? 1 : (how == 2 ? 2 : 3),
				  b + sl + 3, n - sl - 3, size - sl - 3);
		if (skip == 0) {
			c->n = 0;
			return MR_END;
		}
	} else {
		c->n = 1;
		c->size[0] = (uint32_t)size - sl - 3;
	}
	c->frame_at = at + sl + 3 + skip;
	c->t_us = units_us(d, c->cluster_t + (int16_t)media_be16(b + sl)) -
		t->delay_ns / 1000;
	c->key = t->info.kind == MK_AUDIO || (b[sl + 2] & 0x80) != 0;
	c->dur_us = 0;
	c->trim = 0;
	return MR_OK;
}

/* a BlockGroup: a block with what is said of it */
static int take_group(struct webm_demux *d, const struct media_reader *r,
		      struct wtrack *t, int64_t at, int64_t size)
{
	struct cursor *c = &t->c;
	int64_t end = at + size, dur = -1, trim = 0;
	bool have = false, refers = false;

	while (at < end) {
		struct elem e;
		uint8_t b[8];
		int ret = elem_at(d, r, at, &e);

		if (ret == MR_WAIT || ret == MR_ERROR) {
			return ret;
		}
		if (ret != MR_OK || e.size > end - at - e.head) {
			break;
		}
		if (e.id == ID_BLOCK && !have) {
			ret = take_block(d, r, t, at + e.head, e.size);
			if (ret != MR_OK) {
				return ret;
			}
			have = true;
		} else if ((e.id == ID_BLOCKDUR || e.id == ID_DISCARD) &&
			   e.size > 0 && e.size <= 8) {
			ret = read_at(d, r, at + e.head, b, (uint32_t)e.size);
			if (ret == MR_WAIT || ret == MR_ERROR) {
				return ret;
			}
			if (ret == MR_OK && e.id == ID_BLOCKDUR) {
				dur = time_of(b, e.size);
			} else if (ret == MR_OK && (b[0] & 0x80) == 0) {
				/* a negative one is at the start */
				trim = time_of(b, e.size);
			}
		} else if (e.id == ID_REFERENCE) {
			refers = true;
		}
		at += e.head + e.size;
	}
	if (!have) {
		return MR_END;
	}
	c->key = t->info.kind == MK_AUDIO || !refers;
	if (dur > 0) {
		c->dur_us = units_us(d, dur);
	}
	if (trim > 0 && trim < 1000000000) {
		c->trim = (uint32_t)media_rescale(trim, t->info.sample_rate,
						  1000000000);
	}
	return MR_OK;
}

/* the next block of the track, its place in *from */
static int next_block(struct webm_demux *d, const struct media_reader *r,
		      struct wtrack *t, int64_t *from)
{
	struct cursor *c = &t->c;

	for (;;) {
		struct elem e;
		uint8_t b[8];
		int ret = elem_at(d, r, c->pos, &e);

		if (ret != MR_OK) {
			return ret;
		}
		if (e.id == ID_CLUSTER || e.id == ID_SEGMENT) {
			c->pos += e.head;
			c->cluster_t = 0;
			continue;
		}
		if (e.size == UNKNOWN_SIZE || e.size > INT64_MAX / 2 - c->pos) {
			return MR_END;
		}
		*from = c->pos;
		if (e.id == ID_TIME && e.size > 0 && e.size <= 8) {
			ret = read_at(d, r, c->pos + e.head, b,
				      (uint32_t)e.size);
			if (ret != MR_OK) {
				return ret;
			}
			c->cluster_t = time_of(b, e.size);
			ret = MR_END;
		} else if (e.id == ID_SIMPLE) {
			ret = take_block(d, r, t, c->pos + e.head, e.size);
		} else if (e.id == ID_GROUP) {
			ret = take_group(d, r, t, c->pos + e.head, e.size);
		} else {
			ret = MR_END;
		}
		if (ret == MR_WAIT || ret == MR_ERROR) {
			c->n = c->i = 0;
			return ret;
		}
		c->pos += e.head + e.size;
		if (ret == MR_OK && c->n > 0) {
			return MR_OK;
		}
	}
}

/* --- going to a place ------------------------------------------------------------ */

int64_t webm_seek(struct webm_demux *d, int track, int64_t t_us)
{
	struct wtrack *t;
	struct cursor *c;

	if (track < 0 || track >= d->n) {
		return -1;
	}
	t = &d->t[track];
	c = &t->c;
	c->n = c->i = 0;
	t->last_block = 0;
	c->pos = d->first;
	c->cluster_t = 0;
	/* sound from a tenth of a second before, for the decoder to
	 * settle in */
	c->find_us = t->info.kind == MK_AUDIO ? t_us - 100000 : t_us;
	c->finding = c->find_us > 0;
	c->from_cues = false;
	return t_us;
}

/* on to the last block at or before the place that decoding can start at:
 * from the cue before it, or the first cluster */
static int find_place(struct webm_demux *d, const struct media_reader *r,
		      struct wtrack *t)
{
	struct cursor *c = &t->c;
	int ret;

	if (!c->from_cues) {
		int lo = 0, hi;

		ret = read_cues(d, r);
		if (ret == MR_WAIT) {
			return ret;
		}
		hi = d->n_cues;
		while (lo < hi) {
			int mid = (lo + hi) / 2;

			if (d->cues[mid].t_us <= c->find_us) {
				lo = mid + 1;
			} else {
				hi = mid;
			}
		}
		c->pos = lo > 0 ? d->cues[lo - 1].at : d->first;
		c->cluster_t = 0;
		c->best_pos = c->pos;
		c->best_t = 0;
		c->from_cues = true;
	}
	for (;;) {
		int64_t from = 0;

		ret = next_block(d, r, t, &from);
		if (ret == MR_WAIT || ret == MR_ERROR) {
			return ret;
		}
		if (ret == MR_OK && c->t_us <= c->find_us) {
			if (c->key) {
				c->best_pos = from;
				c->best_t = c->cluster_t;
			}
			continue;
		}
		break;
	}
	c->pos = c->best_pos;
	c->cluster_t = c->best_t;
	c->n = c->i = 0;
	c->finding = false;
	return MR_OK;
}

/* how long a frame lasts, by the codec's own word where that is cheap:
 * -1 where it is not known */
static int frame_dur(struct webm_demux *d, const struct media_reader *r,
		     struct wtrack *t, uint32_t size, int64_t *dur)
{
	struct cursor *c = &t->c;
	uint8_t b[2] = { 0, 0 };
	int n = 0, ret;

	*dur = c->dur_us > 0 ? c->dur_us / c->n : t->def_dur_ns / 1000;
	switch (t->info.codec) {
	case MC_AAC:
		n = 1024;
		break;
	case MC_MP3:
		n = t->info.sample_rate >= 32000 ? 1152 : 576;
		break;
	case MC_OPUS:
	case MC_VORBIS:
		if (size == 0) {
			*dur = 0;
			return MR_OK;
		}
		ret = read_at(d, r, c->frame_at, b, size < 2 ? size : 2);
		if (ret != MR_OK) {
			return ret;
		}
		if (t->info.codec == MC_OPUS) {
			n = opus_packet_samples(b, size < 2 ? size : 2);
		} else {
			int k = vorbis_packet_block(&t->modes, b, size);

			n = k > 0 && t->last_block > 0 ?
				(k + t->last_block) / 4 : 0;
			if (k > 0) {
				t->last_block = k;
			}
			*dur = media_rescale(n, 1000000, t->info.sample_rate);
			return MR_OK;
		}
		break;
	default:
		return MR_OK;
	}
	if (n > 0) {
		*dur = media_rescale(n, 1000000, t->info.sample_rate);
	}
	return MR_OK;
}

int webm_next(struct webm_demux *d, int track, const struct media_reader *r,
	      struct media_packet *pkt)
{
	struct wtrack *t;
	struct cursor *c;
	int ret;

	if (track < 0 || track >= d->n) {
		return MR_END;
	}
	t = &d->t[track];
	c = &t->c;
	if (c->finding) {
		ret = find_place(d, r, t);
		if (ret != MR_OK) {
			return ret;
		}
	}
	for (;;) {
		int64_t dur = 0, from;
		uint32_t size;

		if (c->i >= c->n) {
			c->n = c->i = 0;
			ret = next_block(d, r, t, &from);
			if (ret != MR_OK) {
				return ret;
			}
		}
		size = c->size[c->i];
		ret = frame_dur(d, r, t, size, &dur);
		if (ret != MR_OK) {
			return ret;
		}
		memset(pkt, 0, sizeof(*pkt));
		pkt->pts_us = pkt->dts_us = c->t_us;
		pkt->offset = c->frame_at;
		pkt->size = size;
		pkt->key = c->key;
		c->i++;
		if (c->i == c->n && c->trim > 0) {
			pkt->end_trim = c->trim;
			dur -= media_rescale(c->trim, 1000000,
					     t->info.sample_rate);
			dur = dur < 0 ? 0 : dur;
		}
		pkt->dur_us = dur;
		c->t_us += dur;
		c->frame_at += size;
		if (size > 0) {
			return MR_OK;
		}
	}
}
