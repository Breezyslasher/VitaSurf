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
 * Media Source Extensions' source buffers. The section numbers are the
 * W3C Media Source Extensions specification's: 3.5.1 the segment parser
 * loop, 3.5.7 the initialization segment received algorithm, 3.5.8 the
 * coded frame processing algorithm, 3.5.9 coded frame removal, 3.5.10
 * coded frame eviction.
 */

#include <math.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <stdio.h>

#include "mse.h"
#include "mp4.h"
#include "cenc.h"
#include "media_sys.h"

#define FOURCC(a, b, c, d) (((uint32_t)(a) << 24) | ((uint32_t)(b) << 16) | \
			    ((uint32_t)(c) << 8) | (uint32_t)(d))

#define MSE_BUFFERS_MAX 4
#define MSE_TRACKS_MAX 4	/* a buffer's track buffers */
/* an input buffer larger than this is let go once it is empty */
#define MSE_INPUT_KEEP (1024u * 1024)
#define MSE_RANGES_MAX 64
#define MSE_KEYS_MAX 64		/* content keys a source holds */
#define MSE_INITS_MAX 4		/* init data not yet taken by the page */
/* gaps between frames up to this are no gap in buffered, as Chrome
 * allows for timestamps that do not quite meet */
#define MSE_FUDGE_US 100000
/* what eviction keeps behind the current time */
#define MSE_KEEP_BEHIND_US 10000000

/* a frame still encrypted, for want of its key: its IV and subsamples,
 * the rest from its configuration's tenc */
struct mse_locked {
	uint8_t iv[16];
	uint8_t iv_size;
	uint16_t n_subs;
	uint8_t subs[];
};

struct mse_frame {
	int64_t pts, dts;
	int32_t dur;
	uint32_t size;
	uint8_t *data;
	const struct media_track_info *cfg;	/* a reference: struct mse_cfg */
	bool key;
	struct mse_locked *locked;	/* NULL once in the clear */
};

/*
 * An initialization segment's configuration for one track. It is never
 * changed once made, and lives while a frame, its track or the player
 * holds a reference: the player opens its decoder from it on the media
 * thread with no lock held, and the page may meanwhile take the buffer
 * out (removeSourceBuffer) or append more initialization segments. They
 * had been slots in the track, freed or moved under it.
 */
struct mse_cfg {
	struct media_track_info info;	/* first: what a reference points at */
	unsigned int refs;
	uint8_t config[];
};

struct mse_track {
	enum media_kind kind;
	uint32_t id;			/* the init segment's track_ID */
	const struct media_track_info *cfg;	/* the last one's */
	struct mse_frame *f;		/* in decode order */
	uint32_t n, cap;
	uint32_t bytes;
	/* 3.5.8's per-track state */
	int64_t last_dts;
	bool last_dts_set;
	int64_t last_dur;
	int64_t highest_end;
	bool highest_set;
	bool need_rap;
};

struct mse_buffer {
	struct mse_source *src;
	bool used;
	struct mp4_demux *init;		/* the last initialization segment */
	bool first_init;
	struct mse_track tracks[MSE_TRACKS_MAX];
	int n_tracks;
	uint8_t *in;			/* the input buffer */
	uint32_t in_len, in_cap;
	int64_t offset;			/* timestampOffset */
	bool sequence;
	int64_t group_start;		/* sequence mode's */
	bool group_start_set;
	int64_t group_end;
	int64_t win_start, win_end;
	uint32_t quota;
	int64_t now_us;			/* for eviction, as appended */
	bool error;
	char why[96];
};

struct mse_source {
	media_mutex lock;
	int refs;
	struct mse_buffer *bufs[MSE_BUFFERS_MAX];
	int64_t duration;		/* -1 NaN */
	bool ended;
	struct mse_track *video;	/* the tracks played */
	struct mse_track *audio;
	/* Encrypted Media Extensions: the content keys its MediaKeys have
	 * given it, the init data its pssh boxes give the page, and
	 * whether the player waits at a frame whose key is not here */
	struct { uint8_t kid[16], key[16]; } keys[MSE_KEYS_MAX];
	int n_keys;
	struct { uint8_t *data; uint32_t len; } inits[MSE_INITS_MAX];
	int n_inits;
	bool key_wait;
	unsigned int decrypted, decrypt_us;	/* for the log */
	mse_decrypt_fn decrypt;	/* Widevine, or NULL for Clear Key */
	void *decrypt_ctx;
	int cdm_mk;		/* video decoded inside this Widevine instance */
	mse_key_check_fn key_ok;
	void *key_ok_ctx;
};

/* --- the source --------------------------------------------------------- */

struct mse_source *mse_source_new(void)
{
	struct mse_source *s = calloc(1, sizeof(*s));

	if (s != NULL) {
		media_mutex_init(&s->lock, "vitasurf_mse");
		s->refs = 1;
		s->duration = -1;
	}
	return s;
}

void mse_source_ref(struct mse_source *s)
{
	media_lock(&s->lock);
	s->refs++;
	media_unlock(&s->lock);
}

const struct media_track_info *mse_cfg_ref(const struct media_track_info *cfg)
{
	if (cfg != NULL) {
		__atomic_add_fetch(&((struct mse_cfg *)(uintptr_t)cfg)->refs, 1,
				   __ATOMIC_RELAXED);
	}
	return cfg;
}

void mse_cfg_unref(const struct media_track_info *cfg)
{
	if (cfg != NULL &&
	    __atomic_sub_fetch(&((struct mse_cfg *)(uintptr_t)cfg)->refs, 1,
			       __ATOMIC_ACQ_REL) == 0) {
		free((void *)(uintptr_t)cfg);
	}
}

static void frame_free(struct mse_frame *f)
{
	free(f->data);
	free(f->locked);
	mse_cfg_unref(f->cfg);
}

static void track_free(struct mse_track *t)
{
	uint32_t i;

	for (i = 0; i < t->n; i++) {
		frame_free(&t->f[i]);
	}
	free(t->f);
	mse_cfg_unref(t->cfg);
	memset(t, 0, sizeof(*t));
}

static void buffer_destroy(struct mse_buffer *b)
{
	int i;

	for (i = 0; i < b->n_tracks; i++) {
		track_free(&b->tracks[i]);
	}
	mp4_close(b->init);
	free(b->in);
	free(b);
}

void mse_source_unref(struct mse_source *s)
{
	int i, left;

	if (s == NULL) {
		return;
	}
	media_lock(&s->lock);
	left = --s->refs;
	media_unlock(&s->lock);
	if (left > 0) {
		return;
	}
	for (i = 0; i < MSE_BUFFERS_MAX; i++) {
		if (s->bufs[i] != NULL) {
			buffer_destroy(s->bufs[i]);
		}
	}
	for (i = 0; i < s->n_inits; i++) {
		free(s->inits[i].data);
	}
	/* the keys go with it */
	memset(s->keys, 0, sizeof(s->keys));
	media_mutex_destroy(&s->lock);
	free(s);
}

/* the tracks played: the first video and the first audio track of
 * any buffer, in the order the buffers were added */
static void choose_tracks_locked(struct mse_source *s)
{
	int i, k;

	s->video = s->audio = NULL;
	for (i = 0; i < MSE_BUFFERS_MAX; i++) {
		struct mse_buffer *b = s->bufs[i];

		if (b == NULL) {
			continue;
		}
		for (k = 0; k < b->n_tracks; k++) {
			struct mse_track *t = &b->tracks[k];

			if (t->kind == MK_VIDEO && s->video == NULL) {
				s->video = t;
			} else if (t->kind == MK_AUDIO && s->audio == NULL) {
				s->audio = t;
			}
		}
	}
}

struct mse_buffer *mse_buffer_new(struct mse_source *s, const char *type,
				  uint32_t quota)
{
	struct mse_buffer *b;
	int i;

	if (strncasecmp(type, "video/mp4", 9) != 0 &&
	    strncasecmp(type, "audio/mp4", 9) != 0) {
		return NULL;
	}
	b = calloc(1, sizeof(*b));
	if (b == NULL) {
		return NULL;
	}
	b->src = s;
	b->quota = quota;
	b->win_start = 0;
	b->win_end = INT64_MAX;
	media_lock(&s->lock);
	for (i = 0; i < MSE_BUFFERS_MAX; i++) {
		if (s->bufs[i] == NULL) {
			s->bufs[i] = b;
			b->used = true;
			break;
		}
	}
	media_unlock(&s->lock);
	if (!b->used) {
		free(b);
		return NULL;
	}
	return b;
}

void mse_buffer_free(struct mse_buffer *b)
{
	struct mse_source *s;
	int i;

	if (b == NULL) {
		return;
	}
	s = b->src;
	media_lock(&s->lock);
	for (i = 0; i < MSE_BUFFERS_MAX; i++) {
		if (s->bufs[i] == b) {
			s->bufs[i] = NULL;
		}
	}
	choose_tracks_locked(s);
	media_unlock(&s->lock);
	buffer_destroy(b);
}

/* --- 3.5.7 the initialization segment received algorithm ---------------- */

static bool add_cfg(struct mse_track *t, const struct media_track_info *in)
{
	const struct media_track_info *last = t->cfg;
	uint32_t len = in->config != NULL ? in->config_len : 0;
	struct mse_cfg *c;

	if (last != NULL && last->codec == in->codec &&
	    last->config_len == len &&
	    (len == 0 || memcmp(last->config, in->config, len) == 0) &&
	    last->width == in->width && last->height == in->height &&
	    last->sample_rate == in->sample_rate &&
	    last->channels == in->channels &&
	    memcmp(&last->crypt, &in->crypt, sizeof(in->crypt)) == 0) {
		return true;
	}
	c = malloc(sizeof(*c) + len);
	if (c == NULL) {
		return false;
	}
	c->info = *in;
	c->refs = 1;
	c->info.duration_us = -1;
	c->info.config_len = len;
	c->info.config = len > 0 ? c->config : NULL;
	if (len > 0) {
		memcpy(c->config, in->config, len);
	}
	mse_cfg_unref(t->cfg);
	t->cfg = &c->info;
	return true;
}

static bool init_received(struct mse_buffer *b, const uint8_t *box,
			  uint32_t len)
{
	struct mse_source *s = b->src;
	struct mp4_demux *d = mp4_open();
	int i, n;

	if (d == NULL || mp4_parse_init(d, box, len) != MR_OK) {
		mp4_close(d);
		snprintf(b->why, sizeof(b->why),
			 "the initialization segment could not be read");
		return false;
	}
	mp4_drop_edits(d);
	n = mp4_track_count(d);
	media_lock(&s->lock);
	if (b->first_init) {
		/* every later one must have the tracks the first had */
		int v = 0, a = 0, have_v = 0, have_a = 0;

		for (i = 0; i < n; i++) {
			const struct media_track_info *t = mp4_track(d, i);

			v += t->kind == MK_VIDEO;
			a += t->kind == MK_AUDIO;
		}
		for (i = 0; i < b->n_tracks; i++) {
			have_v += b->tracks[i].kind == MK_VIDEO;
			have_a += b->tracks[i].kind == MK_AUDIO;
		}
		if (v != have_v || a != have_a) {
			media_unlock(&s->lock);
			mp4_close(d);
			snprintf(b->why, sizeof(b->why), "an initialization "
				 "segment with other tracks than the first");
			return false;
		}
	}
	for (i = 0; i < n; i++) {
		const struct media_track_info *ti = mp4_track(d, i);
		struct mse_track *t = NULL;
		int k;

		if (ti->kind != MK_VIDEO && ti->kind != MK_AUDIO) {
			continue;
		}
		/* the track buffer of that kind, the nth of its kind */
		{
			int nth = 0, j, seen = 0;

			for (j = 0; j < i; j++) {
				nth += mp4_track(d, j)->kind == ti->kind;
			}
			for (k = 0; k < b->n_tracks; k++) {
				if (b->tracks[k].kind == ti->kind &&
				    seen++ == nth) {
					t = &b->tracks[k];
					break;
				}
			}
		}
		if (t == NULL) {
			if (b->n_tracks >= MSE_TRACKS_MAX) {
				continue;
			}
			t = &b->tracks[b->n_tracks++];
			memset(t, 0, sizeof(*t));
			t->kind = ti->kind;
			t->need_rap = true;
		}
		t->id = ti->id;
		if (!add_cfg(t, ti)) {
			choose_tracks_locked(s);
			media_unlock(&s->lock);
			mp4_close(d);
			snprintf(b->why, sizeof(b->why),
				 "no memory for an initialization segment");
			return false;
		}
	}
	b->first_init = true;
	choose_tracks_locked(s);
	/* its pssh boxes are init data for the page's encrypted event,
	 * as the ISO BMFF byte stream format has it */
	{
		uint32_t plen;
		const uint8_t *pssh = mp4_pssh(d, &plen);

		if (pssh != NULL && s->n_inits < MSE_INITS_MAX) {
			uint8_t *copy = malloc(plen);

			if (copy != NULL) {
				memcpy(copy, pssh, plen);
				s->inits[s->n_inits].data = copy;
				s->inits[s->n_inits].len = plen;
				s->n_inits++;
			}
		}
	}
	media_unlock(&s->lock);
	mp4_close(b->init);
	b->init = d;
	return true;
}

/* --- 3.5.9 coded frame removal ------------------------------------------ */

/* remove frames i..j-1 of a track */
static void drop_frames(struct mse_track *t, uint32_t i, uint32_t j)
{
	uint32_t k;

	if (j <= i) {
		return;
	}
	for (k = i; k < j; k++) {
		t->bytes -= t->f[k].size;
		frame_free(&t->f[k]);
	}
	memmove(t->f + i, t->f + j, (t->n - j) * sizeof(*t->f));
	t->n -= j - i;
}

/*
 * Remove the frames whose presentation starts in [start, end), and those
 * after each that depend on it, up to the next random access point.
 */
static void remove_range(struct mse_track *t, int64_t start, int64_t end)
{
	uint32_t i = 0;

	while (i < t->n) {
		if (t->f[i].pts >= start && t->f[i].pts < end) {
			uint32_t j = i + 1;

			while (j < t->n && !t->f[j].key) {
				j++;
			}
			drop_frames(t, i, j);
			continue;
		}
		i++;
	}
}

/* --- 3.5.8 the coded frame processing algorithm ------------------------- */

/* the key for a key ID, under the source's lock */
static const uint8_t *find_key(struct mse_source *s, const uint8_t kid[16])
{
	int i;

	for (i = 0; i < s->n_keys; i++) {
		if (memcmp(s->keys[i].kid, kid, 16) == 0) {
			return s->keys[i].key;
		}
	}
	return NULL;
}

/* decrypt a frame in place with its configuration's scheme */
static bool unlock_frame(struct mse_source *s, const struct media_crypt *c,
			 const uint8_t *key, uint8_t *data, uint32_t size,
			 const uint8_t *iv, unsigned int iv_size,
			 const uint8_t *subs, unsigned int n_subs)
{
	uint64_t t0 = media_now_us();
	bool ok;

	if (iv_size == 0) {
		iv = c->const_iv;
		iv_size = c->const_iv_size;
	}
	ok = cenc_decrypt(c->scheme, key, iv, iv_size, c->crypt, c->skip,
			  data, size, subs, n_subs);
	s->decrypted++;
	s->decrypt_us += (unsigned int)(media_now_us() - t0);
	return ok;
}

static bool add_frame(struct mse_buffer *b, struct mse_track *t,
		      int64_t pts, int64_t dts, int64_t dur, bool key,
		      const uint8_t *data, uint32_t size,
		      const struct mp4_frag_sample *cs)
{
	struct mse_source *s = b->src;
	int64_t end;
	uint32_t at;
	struct mse_frame *f;

	if (dur <= 0) {
		dur = t->last_dur > 0 ? t->last_dur : 1;
	}
	{
		int64_t pts0 = pts, dts0 = dts;
		int round;

		for (round = 0; round < 2; round++) {
			/* 1. sequence mode: a group's first frame sets the
			 * offset that puts it at the group's start */
			if (b->sequence && b->group_start_set) {
				int k;

				b->offset = b->group_start - pts0;
				b->group_end = b->group_start;
				for (k = 0; k < b->n_tracks; k++) {
					b->tracks[k].need_rap = true;
				}
				b->group_start_set = false;
			}
			/* 2. the offset */
			pts = pts0 + b->offset;
			dts = dts0 + b->offset;
			/* 3. a discontinuity: back in time, or a gap of
			 * more than two frames */
			if (t->last_dts_set &&
			    (dts < t->last_dts ||
			     dts - t->last_dts > 2 * t->last_dur)) {
				int k;

				if (b->sequence) {
					b->group_start = b->group_end;
					b->group_start_set = true;
				} else {
					b->group_end = pts;
				}
				for (k = 0; k < b->n_tracks; k++) {
					b->tracks[k].last_dts_set = false;
					b->tracks[k].highest_set = false;
					b->tracks[k].need_rap = true;
				}
				/* and the frame is taken again from 1 */
				continue;
			}
			break;
		}
	}
	end = pts + dur;
	/* the append window */
	if (pts < b->win_start || end > b->win_end) {
		t->need_rap = true;
		return true;
	}
	if (t->need_rap) {
		if (!key) {
			return true;
		}
		t->need_rap = false;
	}
	media_lock(&s->lock);
	/* what the new frame overlaps goes */
	if (!t->last_dts_set) {
		uint32_t i;

		for (i = 0; i < t->n; i++) {
			if (t->f[i].pts < pts &&
			    t->f[i].pts + t->f[i].dur > pts) {
				/* the frame it starts inside of */
				remove_range(t, t->f[i].pts, t->f[i].pts + 1);
				break;
			}
		}
		remove_range(t, pts, end);
	} else if (t->highest_set && t->highest_end <= pts) {
		remove_range(t, t->highest_end, end);
	}
	/* in decode order */
	if (t->n >= t->cap) {
		uint32_t cap = t->cap ? t->cap * 2 : 1024;
		struct mse_frame *g = realloc(t->f, cap * sizeof(*g));

		if (g == NULL) {
			media_unlock(&s->lock);
			return false;
		}
		t->f = g;
		t->cap = cap;
	}
	at = t->n;
	while (at > 0 && t->f[at - 1].dts > dts) {
		at--;
	}
	f = &t->f[at];
	if (at < t->n) {
		memmove(f + 1, f, (t->n - at) * sizeof(*f));
	}
	f->data = malloc(size > 0 ? size : 1);
	if (f->data == NULL) {
		memmove(f, f + 1, (t->n - at) * sizeof(*f));
		media_unlock(&s->lock);
		return false;
	}
	memcpy(f->data, data, size);
	f->locked = NULL;
	if (cs != NULL && cs->encrypted) {
		/* 3.5.8's frame, encrypted: decrypted now if its key is
		 * here, else kept with what decrypts it until it comes */
		const struct media_crypt *c = &t->cfg->crypt;
		const uint8_t *k = s->decrypt != NULL ? NULL :
			find_key(s, c->kid);
		const char *bad = NULL;

		if (!cenc_scheme_supported(c->scheme)) {
			bad = "a sample encrypted with a scheme this browser "
				"does not decrypt";
		} else if (cs->iv_size == 0xff) {
			bad = "an encrypted sample with no IV for it";
		} else if (k != NULL) {
			if (!unlock_frame(s, c, k, f->data, size, cs->iv,
					  cs->iv_size, cs->subs, cs->n_subs)) {
				bad = "an encrypted sample whose subsamples "
					"do not fit it";
			}
		} else {
			f->locked = malloc(sizeof(*f->locked) +
					   (size_t)cs->n_subs * 6);
			if (f->locked == NULL) {
				bad = "no memory for an encrypted sample";
			} else {
				memcpy(f->locked->iv, cs->iv, 16);
				f->locked->iv_size = cs->iv_size;
				f->locked->n_subs = cs->n_subs;
				if (cs->n_subs > 0) {
					memcpy(f->locked->subs, cs->subs,
					       (size_t)cs->n_subs * 6);
				}
			}
		}
		if (bad != NULL) {
			free(f->data);
			memmove(f, f + 1, (t->n - at) * sizeof(*f));
			media_unlock(&s->lock);
			snprintf(b->why, sizeof(b->why), "%s", bad);
			return false;
		}
	}
	f->size = size;
	f->pts = pts;
	f->dts = dts;
	f->dur = (int32_t)(dur > INT32_MAX ? INT32_MAX : dur);
	f->key = key;
	f->cfg = mse_cfg_ref(t->cfg);
	t->n++;
	t->bytes += size;
	t->last_dts = dts;
	t->last_dts_set = true;
	t->last_dur = dur;
	if (!t->highest_set || end > t->highest_end) {
		t->highest_end = end;
		t->highest_set = true;
	}
	if (end > b->group_end) {
		b->group_end = end;
	}
	/* the duration grows to cover what was appended */
	if (s->duration < 0 || end > s->duration) {
		if (s->duration != INT64_MAX) {
			s->duration = end;
		}
	}
	media_unlock(&s->lock);
	return true;
}

/* --- 3.5.10 coded frame eviction ---------------------------------------- */

static uint32_t buffer_bytes(struct mse_buffer *b)
{
	uint32_t n = 0;
	int i;

	for (i = 0; i < b->n_tracks; i++) {
		n += b->tracks[i].bytes;
	}
	return n;
}

/* room for more: what is well behind the current time goes, a group of
 * pictures at a time, then what is far ahead of it */
static void evict(struct mse_buffer *b, uint32_t want)
{
	struct mse_source *s = b->src;
	int64_t behind = b->now_us - MSE_KEEP_BEHIND_US;
	int i;

	if (buffer_bytes(b) + want <= b->quota) {
		return;
	}
	media_lock(&s->lock);
	for (i = 0; i < b->n_tracks; i++) {
		struct mse_track *t = &b->tracks[i];
		uint32_t j = 0, cut = 0;

		/* up to the last random access point before the line */
		for (j = 0; j < t->n; j++) {
			if (t->f[j].key && t->f[j].pts <= behind) {
				cut = j;
			}
		}
		if (cut > 0) {
			drop_frames(t, 0, cut);
		}
	}
	/* then from the far end, back to 30 s ahead of now */
	for (i = 0; i < b->n_tracks && buffer_bytes(b) + want > b->quota; i++) {
		struct mse_track *t = &b->tracks[i];

		while (t->n > 0 && buffer_bytes(b) + want > b->quota &&
		       t->f[t->n - 1].pts > b->now_us + 30000000) {
			uint32_t j = t->n - 1;

			while (j > 0 && !t->f[j].key) {
				j--;
			}
			drop_frames(t, j, t->n);
			t->last_dts_set = false;
			t->need_rap = true;
		}
	}
	media_unlock(&s->lock);
}

/* --- 3.5.1 the segment parser loop ---------------------------------------- */

struct moof_ctx {
	struct mse_buffer *b;
	const uint8_t *buf;
	bool ok;
};

static void on_sample(void *ctx, const struct mp4_frag_sample *smp)
{
	struct moof_ctx *m = ctx;
	struct mse_buffer *b = m->b;
	const struct media_track_info *ti = mp4_track(b->init, smp->track);
	int k;

	if (!m->ok || ti == NULL) {
		return;
	}
	for (k = 0; k < b->n_tracks; k++) {
		if (b->tracks[k].id == ti->id &&
		    b->tracks[k].kind == ti->kind) {
			if (!add_frame(b, &b->tracks[k], smp->pkt.pts_us,
				       smp->pkt.dts_us, smp->pkt.dur_us,
				       smp->pkt.key, m->buf + smp->pkt.offset,
				       smp->pkt.size, smp)) {
				m->ok = false;
			}
			return;
		}
	}
}

/* a box's header at at: its type, its whole size (0 when its header is
 * not all here) */
static uint64_t box_at(const uint8_t *p, uint32_t len, uint32_t at,
		       uint32_t *type)
{
	uint64_t size;

	if (len - at < 8) {
		return 0;
	}
	size = media_be32(p + at);
	*type = media_be32(p + at + 4);
	if (size == 1) {
		if (len - at < 16) {
			return 0;
		}
		size = media_be64(p + at + 8);
	} else if (size == 0) {
		/* to the end of the stream, which an append does not end */
		return UINT64_MAX;
	}
	return size < 8 ? UINT64_MAX - 1 : size;
}

static enum mse_result parse_loop(struct mse_buffer *b)
{
	uint32_t at = 0;

	for (;;) {
		uint32_t type, type2;
		uint64_t size;

		size = box_at(b->in, b->in_len, at, &type);
		if (size == 0) {
			break;
		}
		if (size >= UINT64_MAX - 1) {
			snprintf(b->why, sizeof(b->why), "a box with no size");
			return MSE_DECODE_ERROR;
		}
		if (size > b->quota) {
			/* more than the buffer may ever hold */
			snprintf(b->why, sizeof(b->why), "a box of %u MB",
				 (unsigned int)(size >> 20));
			return MSE_DECODE_ERROR;
		}
		if ((uint64_t)(b->in_len - at) < size) {
			break;
		}
		if (type == FOURCC('m', 'o', 'o', 'v')) {
			if (!init_received(b, b->in + at, (uint32_t)size)) {
				return MSE_DECODE_ERROR;
			}
			at += (uint32_t)size;
			continue;
		}
		if (type == FOURCC('m', 'o', 'o', 'f')) {
			/* a media segment: the moof and the mdat after it */
			uint32_t next = at + (uint32_t)size;
			uint64_t size2;
			struct moof_ctx m;

			if (!b->first_init) {
				snprintf(b->why, sizeof(b->why), "a media "
					 "segment before any initialization "
					 "segment");
				return MSE_DECODE_ERROR;
			}
			size2 = box_at(b->in, b->in_len, next, &type2);
			if (size2 == 0 ||
			    (size2 < UINT64_MAX - 1 &&
			     (uint64_t)(b->in_len - next) < size2)) {
				/* the mdat is still coming */
				break;
			}
			if (size2 >= UINT64_MAX - 1) {
				snprintf(b->why, sizeof(b->why),
					 "a media segment with no size");
				return MSE_DECODE_ERROR;
			}
			evict(b, (uint32_t)size2);
			m.b = b;
			m.buf = b->in;
			m.ok = true;
			if (mp4_parse_moof(b->init, b->in, b->in_len, at,
					   on_sample, &m) != MR_OK) {
				snprintf(b->why, sizeof(b->why),
					 "a moof that could not be read");
				return MSE_DECODE_ERROR;
			}
			if (!m.ok) {
				/* a frame that could not be decrypted said
				 * why; any other was a want of room */
				return b->why[0] ? MSE_DECODE_ERROR :
					MSE_QUOTA;
			}
			at = type2 == FOURCC('m', 'd', 'a', 't') ?
				next + (uint32_t)size2 : next;
			continue;
		}
		if (type != FOURCC('f', 't', 'y', 'p') &&
		    type != FOURCC('s', 't', 'y', 'p') &&
		    type != FOURCC('s', 'i', 'd', 'x') &&
		    type != FOURCC('s', 's', 'i', 'x') &&
		    type != FOURCC('f', 'r', 'e', 'e') &&
		    type != FOURCC('s', 'k', 'i', 'p') &&
		    type != FOURCC('e', 'm', 's', 'g') &&
		    type != FOURCC('p', 'r', 'f', 't') &&
		    type != FOURCC('m', 'd', 'a', 't') &&
		    type != FOURCC('u', 'd', 't', 'a') &&
		    type != FOURCC('m', 'f', 'r', 'a') &&
		    type != FOURCC('u', 'u', 'i', 'd')) {
			snprintf(b->why, sizeof(b->why), "an unknown box");
			return MSE_DECODE_ERROR;
		}
		at += (uint32_t)size;
	}
	if (at > 0) {
		memmove(b->in, b->in + at, b->in_len - at);
		b->in_len -= at;
	}
	if (b->in_len == 0 && b->in_cap > MSE_INPUT_KEEP) {
		free(b->in);
		b->in = NULL;
		b->in_cap = 0;
	}
	return MSE_OK;
}

enum mse_result mse_append(struct mse_buffer *b, const uint8_t *data,
			   uint32_t len, int64_t now_us, char *why,
			   size_t why_len)
{
	enum mse_result r;

	b->now_us = now_us;
	/* the prepare append algorithm's eviction, before the bytes go in.
	 * What is held of a segment still coming counts as the frames do: a
	 * page could append part of one after another, to 64 MB a buffer. */
	if ((uint64_t)b->in_len + len > b->quota) {
		snprintf(why, why_len, "too much appended at once");
		return MSE_QUOTA;
	}
	evict(b, b->in_len + len);
	if ((uint64_t)buffer_bytes(b) + b->in_len + len > b->quota) {
		snprintf(why, why_len, "the buffer is full");
		return MSE_QUOTA;
	}
	if (b->in_len + len > b->in_cap) {
		uint32_t cap = b->in_cap ? b->in_cap : 65536;
		uint8_t *n;

		while (cap < b->in_len + len) {
			cap *= 2;
		}
		n = realloc(b->in, cap);
		if (n == NULL) {
			snprintf(why, why_len, "out of memory");
			return MSE_QUOTA;
		}
		b->in = n;
		b->in_cap = cap;
	}
	memcpy(b->in + b->in_len, data, len);
	b->in_len += len;
	b->why[0] = '\0';
	r = parse_loop(b);
	if (r != MSE_OK) {
		snprintf(why, why_len, "%s", b->why[0] ? b->why :
			 "the buffer is full");
		if (r == MSE_DECODE_ERROR) {
			mse_reset_parser(b);
		}
	}
	return r;
}

void mse_reset_parser(struct mse_buffer *b)
{
	int i;

	b->in_len = 0;
	if (b->sequence) {
		b->group_start = b->group_end;
		b->group_start_set = true;
	}
	for (i = 0; i < b->n_tracks; i++) {
		b->tracks[i].last_dts_set = false;
		b->tracks[i].highest_set = false;
		b->tracks[i].need_rap = true;
	}
}

void mse_remove(struct mse_buffer *b, int64_t start, int64_t end)
{
	struct mse_source *s = b->src;
	int i;

	media_lock(&s->lock);
	for (i = 0; i < b->n_tracks; i++) {
		remove_range(&b->tracks[i], start, end);
		b->tracks[i].need_rap = true;
	}
	media_unlock(&s->lock);
}

void mse_set_offset(struct mse_buffer *b, int64_t offset_us)
{
	b->offset = offset_us;
	/* in sequence mode the next frame is put at the new offset */
	if (b->sequence) {
		b->group_start = offset_us;
		b->group_start_set = true;
	}
}

int64_t mse_get_offset(struct mse_buffer *b)
{
	return b->offset;
}

void mse_set_sequence(struct mse_buffer *b, bool sequence)
{
	b->sequence = sequence;
	if (sequence) {
		/* frames follow on from the last group */
		b->group_start = b->group_end;
		b->group_start_set = true;
	}
}

void mse_set_window(struct mse_buffer *b, int64_t start, int64_t end)
{
	b->win_start = start;
	b->win_end = end;
}

bool mse_buffer_initialised(struct mse_buffer *b)
{
	return b->first_init;
}

/* --- ranges ------------------------------------------------------------- */

static int cmp_i64pair(const void *a, const void *b)
{
	const int64_t *x = a, *y = b;

	return x[0] < y[0] ? -1 : (x[0] > y[0] ? 1 : 0);
}

/* a track's ranges, frames meeting within the fudge merged */
static int track_ranges(const struct mse_track *t, int64_t *out, int max)
{
	int64_t *pairs;
	uint32_t i;
	int n = 0;

	if (t->n == 0) {
		return 0;
	}
	pairs = malloc((size_t)t->n * 2 * sizeof(int64_t));
	if (pairs == NULL) {
		return 0;
	}
	for (i = 0; i < t->n; i++) {
		pairs[2 * i] = t->f[i].pts;
		pairs[2 * i + 1] = t->f[i].pts + t->f[i].dur;
	}
	qsort(pairs, t->n, 2 * sizeof(int64_t), cmp_i64pair);
	for (i = 0; i < t->n; i++) {
		int64_t a = pairs[2 * i], e = pairs[2 * i + 1];

		if (n > 0 && a <= out[2 * n - 1] + MSE_FUDGE_US) {
			if (e > out[2 * n - 1]) {
				out[2 * n - 1] = e;
			}
		} else if (n < max) {
			out[2 * n] = a;
			out[2 * n + 1] = e;
			n++;
		} else {
			if (e > out[2 * n - 1]) {
				out[2 * n - 1] = e;
			}
		}
	}
	free(pairs);
	return n;
}

/* the intersection of two lists of ranges */
static int intersect(const int64_t *a, int na, const int64_t *b, int nb,
		     int64_t *out, int max)
{
	int i = 0, j = 0, n = 0;

	while (i < na && j < nb && n < max) {
		int64_t s = a[2 * i] > b[2 * j] ? a[2 * i] : b[2 * j];
		int64_t e = a[2 * i + 1] < b[2 * j + 1] ? a[2 * i + 1] :
			b[2 * j + 1];

		if (s < e) {
			out[2 * n] = s;
			out[2 * n + 1] = e;
			n++;
		}
		if (a[2 * i + 1] < b[2 * j + 1]) {
			i++;
		} else {
			j++;
		}
	}
	return n;
}

static int buffer_ranges_locked(struct mse_buffer *b, int64_t *out, int max)
{
	int64_t tmp[2 * MSE_RANGES_MAX], acc[2 * MSE_RANGES_MAX];
	int i, n = -1;

	if (max > MSE_RANGES_MAX) {
		max = MSE_RANGES_MAX;
	}
	for (i = 0; i < b->n_tracks; i++) {
		int m = track_ranges(&b->tracks[i], tmp, MSE_RANGES_MAX);

		if (n < 0) {
			memcpy(acc, tmp, sizeof(int64_t) * 2 * m);
			n = m;
		} else {
			int64_t res[2 * MSE_RANGES_MAX];

			n = intersect(acc, n, tmp, m, res, MSE_RANGES_MAX);
			memcpy(acc, res, sizeof(int64_t) * 2 * n);
		}
	}
	if (n < 0) {
		n = 0;
	}
	if (b->src->ended && n > 0) {
		/* ended: each track's last range runs to the highest end,
		 * as the specification has buffered then */
		int64_t hi = 0;

		for (i = 0; i < b->n_tracks; i++) {
			if (b->tracks[i].n > 0) {
				int m = track_ranges(&b->tracks[i], tmp,
						     MSE_RANGES_MAX);

				if (m > 0 && tmp[2 * m - 1] > hi) {
					hi = tmp[2 * m - 1];
				}
			}
		}
		if (hi > acc[2 * n - 1]) {
			acc[2 * n - 1] = hi;
		}
	}
	if (n > max) {
		n = max;
	}
	memcpy(out, acc, sizeof(int64_t) * 2 * n);
	return n;
}

int mse_buffer_ranges(struct mse_buffer *b, int64_t *out, int max)
{
	int n;

	media_lock(&b->src->lock);
	n = buffer_ranges_locked(b, out, max);
	media_unlock(&b->src->lock);
	return n;
}

int mse_source_ranges(struct mse_source *s, int64_t *out, int max)
{
	int64_t acc[2 * MSE_RANGES_MAX], tmp[2 * MSE_RANGES_MAX];
	int i, n = -1;

	if (max > MSE_RANGES_MAX) {
		max = MSE_RANGES_MAX;
	}
	media_lock(&s->lock);
	for (i = 0; i < MSE_BUFFERS_MAX; i++) {
		int m;

		if (s->bufs[i] == NULL) {
			continue;
		}
		m = buffer_ranges_locked(s->bufs[i], tmp, MSE_RANGES_MAX);
		if (n < 0) {
			memcpy(acc, tmp, sizeof(int64_t) * 2 * m);
			n = m;
		} else {
			int64_t res[2 * MSE_RANGES_MAX];

			n = intersect(acc, n, tmp, m, res, MSE_RANGES_MAX);
			memcpy(acc, res, sizeof(int64_t) * 2 * n);
		}
	}
	media_unlock(&s->lock);
	if (n < 0) {
		n = 0;
	}
	if (n > max) {
		n = max;
	}
	memcpy(out, acc, sizeof(int64_t) * 2 * n);
	return n;
}

int64_t mse_highest_end(struct mse_source *s)
{
	int64_t hi = 0;
	int i, k;
	uint32_t j;

	media_lock(&s->lock);
	for (i = 0; i < MSE_BUFFERS_MAX; i++) {
		struct mse_buffer *b = s->bufs[i];

		if (b == NULL) {
			continue;
		}
		for (k = 0; k < b->n_tracks; k++) {
			struct mse_track *t = &b->tracks[k];

			for (j = 0; j < t->n; j++) {
				if (t->f[j].pts + t->f[j].dur > hi) {
					hi = t->f[j].pts + t->f[j].dur;
				}
			}
		}
	}
	media_unlock(&s->lock);
	return hi;
}

void mse_set_duration(struct mse_source *s, int64_t us)
{
	media_lock(&s->lock);
	s->duration = us;
	media_unlock(&s->lock);
}

int64_t mse_duration(struct mse_source *s)
{
	int64_t d;

	media_lock(&s->lock);
	d = s->duration;
	media_unlock(&s->lock);
	return d;
}

void mse_set_ended(struct mse_source *s, bool ended)
{
	media_lock(&s->lock);
	s->ended = ended;
	media_unlock(&s->lock);
}

bool mse_ended(struct mse_source *s)
{
	bool e;

	media_lock(&s->lock);
	e = s->ended;
	media_unlock(&s->lock);
	return e;
}

uint32_t mse_bytes(struct mse_source *s)
{
	uint32_t n = 0;
	int i;

	media_lock(&s->lock);
	for (i = 0; i < MSE_BUFFERS_MAX; i++) {
		if (s->bufs[i] != NULL) {
			n += buffer_bytes(s->bufs[i]);
		}
	}
	media_unlock(&s->lock);
	return n;
}

/* --- the player's side ---------------------------------------------------- */

bool mse_tracks(struct mse_source *s, const struct media_track_info **video,
		const struct media_track_info **audio)
{
	bool ready = true, any = false;
	int i;

	media_lock(&s->lock);
	for (i = 0; i < MSE_BUFFERS_MAX; i++) {
		if (s->bufs[i] != NULL) {
			any = true;
			ready &= s->bufs[i]->first_init;
		}
	}
	ready &= any;
	*video = *audio = NULL;
	if (ready) {
		/* the configuration the first frame has, if there is one */
		if (s->video != NULL) {
			*video = mse_cfg_ref(s->video->n > 0 ?
					     s->video->f[0].cfg : s->video->cfg);
		}
		if (s->audio != NULL) {
			*audio = mse_cfg_ref(s->audio->n > 0 ?
					     s->audio->f[0].cfg : s->audio->cfg);
		}
	}
	media_unlock(&s->lock);
	return ready;
}

/* the first frame with a decode time after dts */
static uint32_t after_dts(const struct mse_track *t, int64_t dts)
{
	uint32_t lo = 0, hi = t->n;

	while (lo < hi) {
		uint32_t mid = (lo + hi) / 2;

		if (t->f[mid].dts <= dts) {
			lo = mid + 1;
		} else {
			hi = mid;
		}
	}
	return lo;
}

/* the random access point to start a seek to t from: the last one at
 * or before t, or one just after it, as a seek into the very start of
 * what was appended lands */
static int64_t seek_index(const struct mse_track *t, int64_t at, uint32_t *idx)
{
	uint32_t i;
	int64_t best = -1;

	for (i = 0; i < t->n; i++) {
		if (!t->f[i].key) {
			continue;
		}
		if (t->f[i].pts <= at + 1000) {
			best = i;
		} else {
			if (best < 0 && t->f[i].pts - at <= MSE_FUDGE_US * 5) {
				best = i;
			}
			break;
		}
	}
	if (best < 0) {
		return -1;
	}
	/* the frames from it must reach t */
	{
		uint32_t j;
		int64_t reach = 0;

		for (j = (uint32_t)best; j < t->n; j++) {
			if (j > (uint32_t)best && t->f[j].key &&
			    t->f[j].pts > at) {
				break;
			}
			if (t->f[j].pts + t->f[j].dur > reach) {
				reach = t->f[j].pts + t->f[j].dur;
			}
		}
		if (reach < at && !(t->n > 0 && reach >= t->f[t->n - 1].pts)) {
			return -1;
		}
	}
	*idx = (uint32_t)best;
	return t->f[best].pts;
}

int mse_next(struct mse_source *s, enum media_kind kind,
	     struct mse_cursor *cur, struct media_packet *pkt, uint8_t **buf,
	     uint32_t *cap, bool *changed)
{
	struct mse_track *t;
	struct mse_frame *f;
	uint32_t i;
	bool begun = false;

	media_lock(&s->lock);
	t = kind == MK_VIDEO ? s->video : s->audio;
	if (t == NULL) {
		media_unlock(&s->lock);
		return MR_END;
	}
	if (cur->seeking || !cur->started) {
		int64_t at = cur->seeking ? cur->seek_us : 0;

		if (!cur->started && !cur->seeking) {
			/* from the first frame there is */
			if (t->n == 0) {
				media_unlock(&s->lock);
				return s->ended ? MR_END : MR_WAIT;
			}
			at = t->f[0].pts;
		}
		if (seek_index(t, at, &i) < 0) {
			int ret = s->ended && (t->n == 0 ||
					       t->f[t->n - 1].pts < at) ?
				MR_END : MR_WAIT;

			media_unlock(&s->lock);
			return ret;
		}
		begun = true;
	} else {
		i = after_dts(t, cur->last_dts);
	}
	if (i >= t->n) {
		bool ended = s->ended;

		media_unlock(&s->lock);
		return ended ? MR_END : MR_WAIT;
	}
	f = &t->f[i];
	if (f->locked != NULL && s->decrypt != NULL &&
	    !(kind == MK_VIDEO && s->cdm_mk > 0)) {
		/* Widevine decrypts on demand once its licence has the key */
		uint64_t t0 = media_now_us();

		if (s->decrypt(s->decrypt_ctx, &f->cfg->crypt, f->data,
			       f->size, f->locked->iv, f->locked->iv_size,
			       f->locked->subs, f->locked->n_subs,
			       f->pts)) {
			free(f->locked);
			f->locked = NULL;
			s->decrypted++;
			s->decrypt_us += (unsigned int)(media_now_us() - t0);
		} else {
			s->key_wait = true;
			media_unlock(&s->lock);
			return MR_WAIT;
		}
	}
	if (f->locked != NULL && !(kind == MK_VIDEO && s->cdm_mk > 0)) {
		/* its key has not come: the player waits, and the
		 * element says so (waitingforkey) */
		s->key_wait = true;
		media_unlock(&s->lock);
		return MR_WAIT;
	}
	if (kind == MK_VIDEO && s->cdm_mk > 0) {
		if (f->locked != NULL && s->key_ok != NULL &&
		    !s->key_ok(s->key_ok_ctx, f->cfg->crypt.kid)) {
			s->key_wait = true;
			media_unlock(&s->lock);
			return MR_WAIT;
		}
		cur->cdm_encrypted = f->locked != NULL;
		cur->cdm_crypt = f->cfg->crypt;
		cur->cdm_n_subs = 0;
		if (f->locked != NULL) {
			uint32_t need = (uint32_t)f->locked->n_subs * 6;

			cur->cdm_iv_size = f->locked->iv_size;
			memset(cur->cdm_iv, 0, sizeof(cur->cdm_iv));
			memcpy(cur->cdm_iv, f->locked->iv,
			       f->locked->iv_size <= 16 ?
			       f->locked->iv_size : 16);
			cur->cdm_n_subs = f->locked->n_subs;
			if (need > cur->cdm_subs_cap) {
				uint8_t *ns = realloc(cur->cdm_subs,
						      need ? need : 1);

				if (ns == NULL) {
					media_unlock(&s->lock);
					return MR_ERROR;
				}
				cur->cdm_subs = ns;
				cur->cdm_subs_cap = need;
			}
			if (need != 0)
				memcpy(cur->cdm_subs, f->locked->subs, need);
		}
	}
	s->key_wait = false;
	if (begun) {
		/* only now, so a start or seek that met a locked frame is
		 * looked for again rather than read on from where it never
		 * was */
		cur->seeking = false;
		cur->started = true;
	}
	if (f->size + 16 > *cap) {
		uint8_t *n = realloc(*buf, f->size + 16);

		if (n == NULL) {
			media_unlock(&s->lock);
			return MR_ERROR;
		}
		*buf = n;
		*cap = f->size + 16;
	}
	memcpy(*buf, f->data, f->size);
	pkt->pts_us = f->pts;
	pkt->dts_us = f->dts;
	pkt->dur_us = f->dur;
	pkt->size = f->size;
	pkt->offset = 0;
	pkt->end_trim = 0;
	pkt->data = NULL;
	pkt->key = f->key;
	cur->last_dts = f->dts;
	*changed = f->cfg != cur->cfg;
	if (*changed) {
		mse_cfg_unref(cur->cfg);
		cur->cfg = mse_cfg_ref(f->cfg);
	}
	media_unlock(&s->lock);
	return MR_OK;
}

void mse_seek(struct mse_source *s, struct mse_cursor *cur, int64_t t)
{
	media_lock(&s->lock);
	cur->seeking = true;
	cur->seek_us = t;
	media_unlock(&s->lock);
}

double mse_ahead(struct mse_source *s, int64_t now_us)
{
	int64_t r[2 * MSE_RANGES_MAX];
	int n = mse_source_ranges(s, r, MSE_RANGES_MAX), i;
	bool ended = mse_ended(s);

	for (i = 0; i < n; i++) {
		if (r[2 * i] <= now_us + MSE_FUDGE_US && r[2 * i + 1] > now_us) {
			if (ended && i == n - 1) {
				return 1e9;
			}
			return (double)(r[2 * i + 1] - now_us) / 1e6;
		}
	}
	return ended && (n == 0 || now_us >= r[2 * n - 1] - MSE_FUDGE_US) ?
		1e9 : 0;
}

/* --- Encrypted Media Extensions ----------------------------------------- */

void mse_add_key(struct mse_source *s, const uint8_t kid[16],
		 const uint8_t key[16])
{
	int i, k;
	uint32_t j;

	media_lock(&s->lock);
	for (i = 0; i < s->n_keys; i++) {
		if (memcmp(s->keys[i].kid, kid, 16) == 0) {
			break;
		}
	}
	if (i == s->n_keys) {
		if (s->n_keys >= MSE_KEYS_MAX) {
			media_unlock(&s->lock);
			return;
		}
		s->n_keys++;
	}
	memcpy(s->keys[i].kid, kid, 16);
	memcpy(s->keys[i].key, key, 16);
	/* the frames that waited for it */
	for (i = 0; i < MSE_BUFFERS_MAX; i++) {
		struct mse_buffer *b = s->bufs[i];

		if (b == NULL) {
			continue;
		}
		for (k = 0; k < b->n_tracks; k++) {
			struct mse_track *t = &b->tracks[k];

			for (j = 0; j < t->n; j++) {
				struct mse_frame *f = &t->f[j];
				const struct media_crypt *c;

				if (f->locked == NULL) {
					continue;
				}
				c = &f->cfg->crypt;
				if (memcmp(c->kid, kid, 16) != 0) {
					continue;
				}
				/* one that will not decrypt is left
				 * locked, and the player waits at it */
				if (unlock_frame(s, c, key, f->data, f->size,
						 f->locked->iv,
						 f->locked->iv_size,
						 f->locked->subs,
						 f->locked->n_subs)) {
					free(f->locked);
					f->locked = NULL;
				}
			}
		}
	}
	s->key_wait = false;
	media_unlock(&s->lock);
}

bool mse_take_init_data(struct mse_source *s, uint8_t **data, uint32_t *len)
{
	bool got = false;

	media_lock(&s->lock);
	if (s->n_inits > 0) {
		*data = s->inits[0].data;
		*len = s->inits[0].len;
		memmove(s->inits, s->inits + 1,
			(size_t)(s->n_inits - 1) * sizeof(s->inits[0]));
		s->n_inits--;
		got = true;
	}
	media_unlock(&s->lock);
	return got;
}

bool mse_waiting_for_key(struct mse_source *s)
{
	bool w;

	media_lock(&s->lock);
	w = s->key_wait;
	media_unlock(&s->lock);
	return w;
}

void mse_decrypt_stats(struct mse_source *s, unsigned int *frames,
		       unsigned int *us)
{
	media_lock(&s->lock);
	*frames = s->decrypted;
	*us = s->decrypt_us;
	s->decrypted = 0;
	s->decrypt_us = 0;
	media_unlock(&s->lock);
}

void mse_set_decryptor(struct mse_source *s, mse_decrypt_fn fn, void *ctx)
{
	media_lock(&s->lock);
	s->decrypt = fn;
	s->decrypt_ctx = ctx;
	media_unlock(&s->lock);
}

void mse_set_cdm_decoder(struct mse_source *s, int mk)
{
	media_lock(&s->lock);
	s->cdm_mk = mk;
	media_unlock(&s->lock);
}

int mse_cdm_handle(struct mse_source *s)
{
	int mk;

	media_lock(&s->lock);
	mk = s->cdm_mk;
	media_unlock(&s->lock);
	return mk;
}

void mse_set_key_checker(struct mse_source *s, mse_key_check_fn fn,
			 void *ctx)
{
	media_lock(&s->lock);
	s->key_ok = fn;
	s->key_ok_ctx = ctx;
	media_unlock(&s->lock);
}

void mse_cursor_clear(struct mse_cursor *cur)
{
	if (cur == NULL)
		return;
	free(cur->cdm_subs);
	cur->cdm_subs = NULL;
	cur->cdm_subs_cap = 0;
	cur->cdm_n_subs = 0;
}
