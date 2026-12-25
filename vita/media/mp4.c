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
 * The ISO base media file format, as ISO/IEC 14496-12 has it, for
 * progressive files and for the fragments Media Source Extensions are
 * given. Every length and count in a file is checked against what holds
 * it before it is used.
 */

#include <stdlib.h>
#include <string.h>

#include "mp4.h"

#define FOURCC(a, b, c, d) (((uint32_t)(a) << 24) | ((uint32_t)(b) << 16) | \
			    ((uint32_t)(c) << 8) | (uint32_t)(d))

/* the largest moov or moof read whole; a two-hour film's moov is some
 * 3 MB */
#define MP4_BOX_MAX (48u * 1024 * 1024)
#define MP4_TRACKS_MAX 16
/* fragments read ahead of what a track has taken, at most */
/* the most samples one trun is read for */
#define MP4_TRUN_MAX 65536
#define MP4_FRAG_SAMPLES_MAX 20000
#define MP4_FRAG_INDEX_MAX 8192

/* a reader over bytes held whole */
struct bs {
	const uint8_t *p;
	uint32_t len;
	uint32_t pos;
	bool err;
};

static uint32_t bs_left(const struct bs *b)
{
	return b->err || b->pos > b->len ? 0 : b->len - b->pos;
}

static bool bs_need(struct bs *b, uint32_t n)
{
	if (b->err || bs_left(b) < n) {
		b->err = true;
		return false;
	}
	return true;
}

static uint8_t bs_u8(struct bs *b)
{
	if (!bs_need(b, 1)) return 0;
	return b->p[b->pos++];
}

static uint16_t bs_u16(struct bs *b)
{
	uint16_t v;
	if (!bs_need(b, 2)) return 0;
	v = media_be16(b->p + b->pos);
	b->pos += 2;
	return v;
}

static uint32_t bs_u24(struct bs *b)
{
	uint32_t v;
	if (!bs_need(b, 3)) return 0;
	v = media_be24(b->p + b->pos);
	b->pos += 3;
	return v;
}

static uint32_t bs_u32(struct bs *b)
{
	uint32_t v;
	if (!bs_need(b, 4)) return 0;
	v = media_be32(b->p + b->pos);
	b->pos += 4;
	return v;
}

static uint64_t bs_u64(struct bs *b)
{
	uint64_t v;
	if (!bs_need(b, 8)) return 0;
	v = media_be64(b->p + b->pos);
	b->pos += 8;
	return v;
}

static void bs_skip(struct bs *b, uint32_t n)
{
	if (bs_need(b, n)) b->pos += n;
}

/* a box's header in a buffer: its type, and its payload as a reader */
static bool bs_box(struct bs *b, uint32_t *type, struct bs *payload)
{
	uint32_t start = b->pos;
	uint64_t size;

	if (bs_left(b) < 8) {
		return false;
	}
	size = bs_u32(b);
	*type = bs_u32(b);
	if (size == 1) {
		size = bs_u64(b);
	} else if (size == 0) {
		size = b->len - start;
	}
	if (b->err || size < (uint64_t)(b->pos - start) ||
	    size > (uint64_t)(b->len - start)) {
		b->err = true;
		return false;
	}
	payload->p = b->p + b->pos;
	payload->len = (uint32_t)(size - (b->pos - start));
	payload->pos = 0;
	payload->err = false;
	b->pos = start + (uint32_t)size;
	return true;
}

struct stts_e { uint32_t count, delta; };
struct ctts_e { uint32_t count; int32_t offset; };
struct stsc_e { uint32_t first_chunk, spc; };

struct frag_s {
	int64_t off;
	int64_t dts;
	uint32_t size;
	uint32_t dur;
	int32_t cto;
	bool key;
};

struct cursor {
	uint32_t sample;
	uint32_t stts_i, stts_left;
	uint64_t dts;
	uint32_t ctts_i, ctts_left;
	uint32_t stsc_i;
	uint32_t chunk;
	uint32_t in_chunk;
	uint64_t off;
	uint32_t stss_i;
};

struct trk {
	struct media_track_info info;
	uint8_t *config;
	uint32_t timescale;
	uint64_t duration;
	int64_t edit_shift;	/* in the track's timescale, off each time */
	bool usable;

	uint32_t n_samples;
	uint32_t const_size;
	uint32_t *sizes;
	struct stts_e *stts; uint32_t n_stts;
	struct ctts_e *ctts; uint32_t n_ctts;
	struct stsc_e *stsc; uint32_t n_stsc;
	uint64_t *chunks; uint32_t n_chunks;
	uint32_t *stss; uint32_t n_stss;
	struct cursor cur;

	/* fragments */
	uint32_t trex_desc, trex_dur, trex_size, trex_flags;
	/* of a protected track, by the bit of its number less one: the
	 * sample entries, and the moov's seig groups, that are clear */
	uint32_t clear_entries, clear_groups;
	struct frag_s *fs;
	uint32_t n_fs, cap_fs, fs_pos;
	uint64_t frag_dts;
	bool frag_dts_known;
};

struct frag_index {
	int64_t off;
	int64_t t_us;
};

struct mp4_demux {
	int64_t scan;		/* the next top-level box */
	int64_t wanted;
	bool have_moov;
	bool fragmented;
	uint32_t movie_timescale;
	uint64_t movie_duration;
	uint64_t mehd_duration;
	struct trk trk[MP4_TRACKS_MAX];
	int n_trk;
	int64_t frag_pos;	/* the next box to look at for fragments */
	struct frag_index *fidx;
	uint32_t n_fidx;
	uint32_t bytes;
	/* the moov's pssh boxes, whole, one after another */
	uint8_t *pssh;
	uint32_t pssh_len;
};

struct mp4_demux *mp4_open(void)
{
	struct mp4_demux *d = calloc(1, sizeof(*d));

	if (d != NULL) {
		d->wanted = -1;
	}
	return d;
}

static void trk_free(struct trk *t)
{
	free(t->config);
	free(t->sizes);
	free(t->stts);
	free(t->ctts);
	free(t->stsc);
	free(t->chunks);
	free(t->stss);
	free(t->fs);
	memset(t, 0, sizeof(*t));
}

void mp4_close(struct mp4_demux *d)
{
	int i;

	if (d == NULL) {
		return;
	}
	for (i = 0; i < d->n_trk; i++) {
		trk_free(&d->trk[i]);
	}
	free(d->fidx);
	free(d->pssh);
	free(d);
}

const uint8_t *mp4_pssh(const struct mp4_demux *d, uint32_t *len)
{
	*len = d != NULL ? d->pssh_len : 0;
	return d != NULL && d->pssh_len > 0 ? d->pssh : NULL;
}

/* a pssh box from its payload, kept whole as the page is given it */
static void keep_pssh(struct mp4_demux *d, const struct bs *c)
{
	uint32_t whole = c->len + 8;
	uint8_t *n;

	if (c->len > 64 * 1024 || d->pssh_len + whole > 256 * 1024) {
		return;
	}
	n = realloc(d->pssh, d->pssh_len + whole);
	if (n == NULL) {
		return;
	}
	d->pssh = n;
	n += d->pssh_len;
	n[0] = (uint8_t)(whole >> 24);
	n[1] = (uint8_t)(whole >> 16);
	n[2] = (uint8_t)(whole >> 8);
	n[3] = (uint8_t)whole;
	memcpy(n + 4, "pssh", 4);
	memcpy(n + 8, c->p, c->len);
	d->pssh_len += whole;
}

/*
 * A protected sample entry's sinf (ISO/IEC 23001-7, 8.12 and 8.2): the
 * format it stands for, the scheme and the tenc's defaults. Returns the
 * original format, or 0 when there is no sinf.
 */
static uint32_t parse_sinf_in(struct trk *t, const struct bs *entry)
{
	struct bs e = *entry, sinf, c, d;
	uint32_t type, ctype, dtype, fmt = 0;

	while (!e.err && bs_box(&e, &type, &sinf)) {
		if (type != FOURCC('s', 'i', 'n', 'f')) {
			continue;
		}
		while (!sinf.err && bs_box(&sinf, &ctype, &c)) {
			if (ctype == FOURCC('f', 'r', 'm', 'a')) {
				fmt = bs_u32(&c);
			} else if (ctype == FOURCC('s', 'c', 'h', 'm')) {
				bs_skip(&c, 4);
				t->info.crypt.scheme = bs_u32(&c);
			} else if (ctype == FOURCC('s', 'c', 'h', 'i')) {
				while (!c.err && bs_box(&c, &dtype, &d)) {
					uint8_t v, pat;
					struct media_crypt *k = &t->info.crypt;

					if (dtype != FOURCC('t', 'e', 'n', 'c')) {
						continue;
					}
					v = bs_u8(&d);
					bs_skip(&d, 3 + 1);
					pat = bs_u8(&d);
					if (v >= 1) {
						k->crypt = pat >> 4;
						k->skip = pat & 15;
					}
					k->is_protected = bs_u8(&d) != 0;
					k->iv_size = bs_u8(&d);
					if (bs_need(&d, 16)) {
						memcpy(k->kid, d.p + d.pos, 16);
						d.pos += 16;
					}
					if (k->is_protected && k->iv_size == 0) {
						uint8_t n = bs_u8(&d);

						if (n <= 16 && bs_need(&d, n)) {
							memcpy(k->const_iv,
							       d.p + d.pos, n);
							k->const_iv_size = n;
						}
					}
					if (d.err || (k->iv_size != 0 &&
						      k->iv_size != 8 &&
						      k->iv_size != 16)) {
						k->is_protected = false;
					}
				}
			}
		}
		break;
	}
	if (fmt == 0) {
		memset(&t->info.crypt, 0, sizeof(t->info.crypt));
	}
	return fmt;
}

uint32_t mp4_bytes(const struct mp4_demux *d)
{
	return d != NULL ? d->bytes : 0;
}

int64_t mp4_wanted_offset(const struct mp4_demux *d)
{
	return d->wanted;
}

int mp4_track_count(const struct mp4_demux *d)
{
	return d->n_trk;
}

const struct media_track_info *mp4_track(const struct mp4_demux *d, int i)
{
	if (i < 0 || i >= d->n_trk) {
		return NULL;
	}
	return &d->trk[i].info;
}

int64_t mp4_duration_us(const struct mp4_demux *d)
{
	int64_t best = -1;
	int i;

	if (d->movie_timescale != 0 && d->movie_duration != 0 &&
	    d->movie_duration != 0xffffffffu &&
	    d->movie_duration != UINT64_MAX) {
		best = media_rescale((int64_t)d->movie_duration, 1000000,
				     d->movie_timescale);
	} else if (d->movie_timescale != 0 && d->mehd_duration != 0) {
		best = media_rescale((int64_t)d->mehd_duration, 1000000,
				     d->movie_timescale);
	}
	if (best > 0) {
		return best;
	}
	for (i = 0; i < d->n_trk; i++) {
		if (d->trk[i].info.duration_us > best) {
			best = d->trk[i].info.duration_us;
		}
	}
	return best;
}

/* --- AudioSpecificConfig, ISO/IEC 14496-3 1.6.2.1 -------------------- */

struct bits {
	const uint8_t *p;
	uint32_t len;
	uint32_t bit;
};

static uint32_t bits_get(struct bits *b, int n)
{
	uint32_t v = 0;

	while (n-- > 0) {
		uint32_t byte = b->bit >> 3;
		uint32_t x = byte < b->len ?
			(uint32_t)((b->p[byte] >> (7 - (b->bit & 7))) & 1) : 0;
		v = (v << 1) | x;
		b->bit++;
	}
	return v;
}

static const int aac_rates[16] = {
	96000, 88200, 64000, 48000, 44100, 32000, 24000, 22050,
	16000, 12000, 11025, 8000, 7350, 0, 0, 0
};

static uint32_t asc_object(struct bits *b)
{
	uint32_t ot = bits_get(b, 5);

	if (ot == 31) {
		ot = 32 + bits_get(b, 6);
	}
	return ot;
}

static int asc_rate(struct bits *b)
{
	uint32_t i = bits_get(b, 4);

	if (i == 15) {
		return (int)bits_get(b, 24);
	}
	return aac_rates[i];
}

bool mp4_parse_asc(const uint8_t *p, uint32_t len,
		   struct media_track_info *info)
{
	struct bits b = { p, len, 0 };
	uint32_t ot;
	int rate, ch;

	if (len < 2) {
		return false;
	}
	ot = asc_object(&b);
	rate = asc_rate(&b);
	ch = (int)bits_get(&b, 4);
	info->sbr = false;
	if (ot == 5 || ot == 29) {
		/* explicit HE-AAC: the output rate, and the core after */
		int ext = asc_rate(&b);

		info->sbr = true;
		ot = asc_object(&b);
		if (ext > 0) {
			info->sample_rate = ext;
		}
		(void)rate;
	} else {
		info->sample_rate = rate;
		/* backward-compatible signalling after the GASpecificConfig
		 * (frameLengthFlag, dependsOnCoreCoder, extensionFlag) */
		if (ot == 2 && len * 8 >= b.bit + 3 + 16) {
			uint32_t sync;

			bits_get(&b, 1);
			if (bits_get(&b, 1)) {
				bits_get(&b, 14);
			}
			bits_get(&b, 1);
			if (len * 8 >= b.bit + 16) {
				sync = bits_get(&b, 11);
				if (sync == 0x2b7 && asc_object(&b) == 5 &&
				    bits_get(&b, 1)) {
					int ext = asc_rate(&b);

					info->sbr = true;
					if (ext > 0) {
						info->sample_rate = ext;
					}
				}
			}
		}
	}
	info->aac_object = (int)ot;
	if (ch == 7) {
		ch = 8;
	} else if (ch > 7) {
		ch = 2;
	}
	info->channels = ch > 0 ? ch : 2;
	return info->sample_rate > 0;
}

/* --- the sample entries ------------------------------------------------ */

static bool keep_config(struct trk *t, const uint8_t *p, uint32_t len)
{
	if (len == 0 || len > 65536) {
		return false;
	}
	free(t->config);
	t->info.config = NULL;
	t->info.config_len = 0;
	t->config = malloc(len);
	if (t->config == NULL) {
		return false;
	}
	memcpy(t->config, p, len);
	t->info.config = t->config;
	t->info.config_len = len;
	return true;
}

/* a descriptor's length, 7 bits a byte, up to four bytes */
static uint32_t desc_len(struct bs *b)
{
	uint32_t v = 0;
	int i;

	for (i = 0; i < 4; i++) {
		uint8_t c = bs_u8(b);
		v = (v << 7) | (c & 0x7f);
		if (!(c & 0x80)) {
			break;
		}
	}
	return v;
}

static void parse_esds(struct trk *t, struct bs *b)
{
	uint8_t tag;
	uint32_t len, end;

	bs_skip(b, 4);		/* version and flags */
	tag = bs_u8(b);
	len = desc_len(b);
	if (tag == 0x03) {
		uint8_t flags;

		bs_skip(b, 2);	/* ES_ID */
		flags = bs_u8(b);
		if (flags & 0x80) bs_skip(b, 2);
		if (flags & 0x40) bs_skip(b, bs_u8(b));
		if (flags & 0x20) bs_skip(b, 2);
		tag = bs_u8(b);
		len = desc_len(b);
	}
	if (tag != 0x04 || b->err) {
		return;
	}
	end = b->pos + len;
	{
		uint8_t oti = bs_u8(b);

		bs_skip(b, 12);	/* streamType, bufferSize, bitrates */
		if (oti == 0x40 || oti == 0x66 || oti == 0x67 || oti == 0x68) {
			t->info.codec = MC_AAC;
		} else if (oti == 0x69 || oti == 0x6b) {
			t->info.codec = MC_MP3;
		} else if (oti == 0xdd) {
			t->info.codec = MC_VORBIS;
		} else {
			t->info.codec = MC_OTHER;
		}
	}
	if (b->pos < end && bs_left(b) > 0 && bs_u8(b) == 0x05) {
		len = desc_len(b);
		if (bs_need(b, len)) {
			keep_config(t, b->p + b->pos, len);
			if (t->info.codec == MC_AAC) {
				mp4_parse_asc(b->p + b->pos, len, &t->info);
			}
		}
	}
}

/* an Opus track's dOps, as the header an Ogg stream of it begins with: the
 * same fields, the other way round */
static void parse_dops(struct trk *t, const uint8_t *p, uint32_t len)
{
	uint8_t h[19 + 2 + 255];
	uint32_t more = len > 11 ? len - 11 : 0;

	if (len < 11 || more > sizeof(h) - 19) {
		return;
	}
	memcpy(h, "OpusHead\1", 9);
	h[9] = p[1];
	h[10] = p[3];
	h[11] = p[2];
	h[12] = p[7];
	h[13] = p[6];
	h[14] = p[5];
	h[15] = p[4];
	h[16] = p[9];
	h[17] = p[8];
	h[18] = p[10];
	memcpy(h + 19, p + 11, more);
	keep_config(t, h, 19 + more);
	t->info.channels = p[1];
	t->info.sample_rate = 48000;
}

static void parse_avcc(struct trk *t, struct bs *b)
{
	if (bs_left(b) < 7) {
		return;
	}
	t->info.h264_profile = b->p[b->pos + 1];
	t->info.h264_level = b->p[b->pos + 3];
	keep_config(t, b->p + b->pos, bs_left(b));
}

static void parse_visual(struct trk *t, uint32_t fmt, struct bs *e)
{
	struct bs c;
	uint32_t type;
	uint32_t hs = 0, vs = 0;

	bs_skip(e, 6 + 2 + 16);
	t->info.width = bs_u16(e);
	t->info.height = bs_u16(e);
	bs_skip(e, 50);
	if (fmt == FOURCC('e', 'n', 'c', 'v')) {
		fmt = parse_sinf_in(t, e);
	}
	switch (fmt) {
	case FOURCC('a', 'v', 'c', '1'):
	case FOURCC('a', 'v', 'c', '3'):
		t->info.codec = MC_H264;
		break;
	case FOURCC('h', 'v', 'c', '1'):
	case FOURCC('h', 'e', 'v', '1'):
		t->info.codec = MC_HEVC;
		break;
	case FOURCC('v', 'p', '0', '8'):
		t->info.codec = MC_VP8;
		break;
	case FOURCC('v', 'p', '0', '9'):
		t->info.codec = MC_VP9;
		break;
	case FOURCC('a', 'v', '0', '1'):
		t->info.codec = MC_AV1;
		break;
	default:
		t->info.codec = MC_OTHER;
		break;
	}
	while (!e->err && bs_box(e, &type, &c)) {
		if (type == FOURCC('a', 'v', 'c', 'C') &&
		    t->info.codec == MC_H264) {
			parse_avcc(t, &c);
		} else if (type == FOURCC('p', 'a', 's', 'p')) {
			hs = bs_u32(&c);
			vs = bs_u32(&c);
		}
	}
	t->info.display_width = t->info.width;
	t->info.display_height = t->info.height;
	if (hs != 0 && vs != 0 && hs != vs) {
		t->info.display_width = (int)((int64_t)t->info.width * hs / vs);
	}
}

static void parse_audio(struct trk *t, uint32_t fmt, struct bs *e)
{
	struct bs c;
	uint32_t type;
	uint16_t version;

	bs_skip(e, 6 + 2);
	version = bs_u16(e);
	bs_skip(e, 6);
	t->info.channels = bs_u16(e);
	t->info.bits = bs_u16(e);
	bs_skip(e, 4);
	t->info.sample_rate = (int)(bs_u32(e) >> 16);
	if (version == 1) {
		bs_skip(e, 16);
	} else if (version == 2) {
		bs_skip(e, 36);
	}
	if (fmt == FOURCC('e', 'n', 'c', 'a')) {
		fmt = parse_sinf_in(t, e);
	}
	switch (fmt) {
	case FOURCC('m', 'p', '4', 'a'):
		t->info.codec = MC_AAC;
		break;
	case FOURCC('.', 'm', 'p', '3'):
		t->info.codec = MC_MP3;
		break;
	case FOURCC('O', 'p', 'u', 's'):
		t->info.codec = MC_OPUS;
		break;
	case FOURCC('f', 'L', 'a', 'C'):
		t->info.codec = MC_FLAC;
		break;
	case FOURCC('s', 'o', 'w', 't'):
		t->info.codec = MC_PCM_S16LE;
		break;
	default:
		t->info.codec = MC_OTHER;
		break;
	}
	while (!e->err && bs_box(e, &type, &c)) {
		if (type == FOURCC('e', 's', 'd', 's')) {
			parse_esds(t, &c);
		} else if (type == FOURCC('d', 'O', 'p', 's')) {
			parse_dops(t, c.p, c.len);
		} else if (type == FOURCC('d', 'f', 'L', 'a')) {
			keep_config(t, c.p, c.len);
		} else if (type == FOURCC('w', 'a', 'v', 'e')) {
			/* QuickTime's wrapper around an esds */
			struct bs w = c;
			struct bs x;
			uint32_t wt;

			while (!w.err && bs_box(&w, &wt, &x)) {
				if (wt == FOURCC('e', 's', 'd', 's')) {
					parse_esds(t, &x);
				}
			}
		}
	}
}

static bool entry_protected(uint32_t fmt)
{
	return fmt == FOURCC('e', 'n', 'c', 'v') ||
		fmt == FOURCC('e', 'n', 'c', 'a');
}

static void parse_stsd(struct trk *t, uint32_t handler, struct bs *b)
{
	struct bs e, x;
	uint32_t fmt, xf, n, i;

	bs_skip(b, 4);
	n = bs_u32(b);
	if (n == 0) {
		return;
	}
	if (!bs_box(b, &fmt, &e)) {
		return;
	}
	/* A protected track may begin in the clear, with a sample entry of
	 * its own for that (ISO/IEC 23001-7, 8.12): the protected one is what
	 * the track is read by, and which are not is kept. */
	t->clear_entries = entry_protected(fmt) ? 0 : 1;
	for (i = 1; i < n && i < 32 && bs_box(b, &xf, &x); i++) {
		if (!entry_protected(xf)) {
			t->clear_entries |= 1u << i;
		} else if (!entry_protected(fmt)) {
			fmt = xf;
			e = x;
		}
	}
	if (handler == FOURCC('v', 'i', 'd', 'e')) {
		t->info.kind = MK_VIDEO;
		parse_visual(t, fmt, &e);
	} else if (handler == FOURCC('s', 'o', 'u', 'n')) {
		t->info.kind = MK_AUDIO;
		parse_audio(t, fmt, &e);
	}
}

/* --- the sample tables --------------------------------------------- */

static void *read_table(struct bs *b, uint32_t n, uint32_t esize)
{
	void *p;

	if (n == 0 || n > 50000000 || (uint64_t)n * esize > bs_left(b)) {
		b->err = n != 0;
		return NULL;
	}
	p = malloc((size_t)n * esize);
	if (p == NULL) {
		b->err = true;
	}
	return p;
}

/*
 * The groups of a seig sgpd box (ISO/IEC 23001-7, 6) whose samples are not
 * encrypted, by the bit of their number less one, and the size of the IV
 * each has in a senc all the same. One of another kind has none.
 */
static uint32_t parse_seig(struct bs *b, uint8_t iv_size[32])
{
	uint8_t v = bs_u8(b);
	uint32_t def = 0, n, i, clear = 0;

	bs_skip(b, 3);
	if (bs_u32(b) != FOURCC('s', 'e', 'i', 'g')) {
		return 0;
	}
	if (v == 1) {
		def = bs_u32(b);
	} else if (v >= 2) {
		bs_skip(b, 4);	/* the group of a sample in none */
	}
	n = bs_u32(b);
	for (i = 0; i < n && i < 32 && !b->err; i++) {
		uint32_t len = v == 1 ? (def != 0 ? def : bs_u32(b)) : 20;
		uint8_t is_protected, iv;

		if (len < 20 || !bs_need(b, len)) {
			break;
		}
		bs_skip(b, 2);
		is_protected = bs_u8(b);
		iv = bs_u8(b);
		bs_skip(b, len - 4);
		if (is_protected == 0) {
			clear |= 1u << i;
		}
		if (iv_size != NULL) {
			iv_size[i] = iv;
		}
	}
	return clear;
}

/* A table that comes again takes the place of the one before it, whose
 * count goes with it at once: a second that could not be read had left
 * the first's count beside no table. */
static void parse_stbl(struct mp4_demux *d, struct trk *t, uint32_t handler,
		       struct bs *b)
{
	struct bs c;
	uint32_t type, n, i;

	while (!b->err && bs_box(b, &type, &c)) {
		switch (type) {
		case FOURCC('s', 't', 's', 'd'):
			parse_stsd(t, handler, &c);
			break;
		case FOURCC('s', 'g', 'p', 'd'):
			t->clear_groups |= parse_seig(&c, NULL);
			break;
		case FOURCC('s', 't', 't', 's'):
			bs_skip(&c, 4);
			n = bs_u32(&c);
			free(t->stts);
			t->n_stts = 0;
			t->stts = read_table(&c, n, 8);
			if (t->stts == NULL) break;
			for (i = 0; i < n; i++) {
				t->stts[i].count = bs_u32(&c);
				t->stts[i].delta = bs_u32(&c);
			}
			t->n_stts = n;
			d->bytes += n * 8;
			break;
		case FOURCC('c', 't', 't', 's'): {
			uint8_t v = bs_u8(&c);

			bs_skip(&c, 3);
			n = bs_u32(&c);
			free(t->ctts);
			t->n_ctts = 0;
			t->ctts = read_table(&c, n, 8);
			if (t->ctts == NULL) break;
			for (i = 0; i < n; i++) {
				t->ctts[i].count = bs_u32(&c);
				t->ctts[i].offset = (int32_t)bs_u32(&c);
				/* version 0 is unsigned, but writers put
				 * negative offsets there too */
				(void)v;
			}
			t->n_ctts = n;
			d->bytes += n * 8;
			break;
		}
		case FOURCC('s', 't', 's', 'c'):
			bs_skip(&c, 4);
			n = bs_u32(&c);
			free(t->stsc);
			t->n_stsc = 0;
			t->stsc = read_table(&c, n, 12);
			if (t->stsc == NULL) break;
			for (i = 0; i < n; i++) {
				t->stsc[i].first_chunk = bs_u32(&c);
				t->stsc[i].spc = bs_u32(&c);
				bs_skip(&c, 4);
			}
			t->n_stsc = n;
			d->bytes += n * 8;
			break;
		case FOURCC('s', 't', 's', 'z'):
			bs_skip(&c, 4);
			t->n_samples = 0;
			t->const_size = bs_u32(&c);
			n = bs_u32(&c);
			free(t->sizes);
			t->sizes = NULL;
			if (t->const_size == 0) {
				t->sizes = read_table(&c, n, 4);
				if (t->sizes == NULL) break;
				for (i = 0; i < n; i++) {
					t->sizes[i] = bs_u32(&c);
				}
				d->bytes += n * 4;
			}
			t->n_samples = n;
			break;
		case FOURCC('s', 't', 'z', '2'): {
			uint8_t fs;

			bs_skip(&c, 7);
			fs = bs_u8(&c);
			n = bs_u32(&c);
			t->n_samples = 0;
			t->const_size = 0;
			free(t->sizes);
			t->sizes = NULL;
			if (fs != 4 && fs != 8 && fs != 16) {
				c.err = true;
				break;
			}
			if (n == 0 || n > 50000000 ||
			    ((uint64_t)n * fs + 7) / 8 > bs_left(&c)) {
				break;
			}
			t->sizes = malloc((size_t)n * 4);
			if (t->sizes == NULL) break;
			for (i = 0; i < n; i++) {
				if (fs == 16) {
					t->sizes[i] = bs_u16(&c);
				} else if (fs == 8) {
					t->sizes[i] = bs_u8(&c);
				} else {
					uint8_t x = c.p[c.pos + i / 2];
					t->sizes[i] = (i & 1) ? (x & 15) : (x >> 4);
				}
			}
			t->n_samples = n;
			d->bytes += n * 4;
			break;
		}
		case FOURCC('s', 't', 'c', 'o'):
		case FOURCC('c', 'o', '6', '4'):
			bs_skip(&c, 4);
			n = bs_u32(&c);
			free(t->chunks);
			t->n_chunks = 0;
			t->chunks = read_table(&c, n,
					type == FOURCC('c', 'o', '6', '4') ? 8 : 4);
			if (t->chunks == NULL) break;
			{
				uint64_t *wide = realloc(t->chunks,
							 (size_t)n * 8);

				if (wide == NULL) {
					free(t->chunks);
					t->chunks = NULL;
					break;
				}
				t->chunks = wide;
			}
			for (i = 0; i < n; i++) {
				t->chunks[i] = type == FOURCC('c', 'o', '6', '4') ?
					bs_u64(&c) : bs_u32(&c);
			}
			t->n_chunks = n;
			d->bytes += n * 8;
			break;
		case FOURCC('s', 't', 's', 's'):
			bs_skip(&c, 4);
			n = bs_u32(&c);
			free(t->stss);
			t->stss = NULL;
			t->n_stss = 0;
			if (n == 0) {
				/* none at all: no sample is a sync sample;
				 * keep an empty table that says so */
				t->stss = malloc(4);
				break;
			}
			t->stss = read_table(&c, n, 4);
			if (t->stss == NULL) break;
			for (i = 0; i < n; i++) {
				t->stss[i] = bs_u32(&c);
			}
			t->n_stss = n;
			d->bytes += n * 4;
			break;
		default:
			break;
		}
	}
}

static void parse_elst(struct mp4_demux *d, struct trk *t, struct bs *b)
{
	uint8_t v = bs_u8(b);
	uint32_t n, i;
	int64_t empty = 0;

	bs_skip(b, 3);
	n = bs_u32(b);
	for (i = 0; i < n && !b->err; i++) {
		int64_t seg, media;

		if (v == 1) {
			seg = (int64_t)bs_u64(b);
			media = (int64_t)bs_u64(b);
		} else {
			seg = bs_u32(b);
			media = (int32_t)bs_u32(b);
		}
		bs_skip(b, 4);
		if (media == -1) {
			/* an empty edit: the track starts later */
			empty += seg;
			continue;
		}
		/* the first edit with media says where the track's time
		 * starts; later edits are not followed */
		t->edit_shift = media;
		if (empty > 0 && d->movie_timescale != 0) {
			t->edit_shift -= media_rescale(empty, t->timescale,
						       d->movie_timescale);
		}
		return;
	}
}

static void parse_trak(struct mp4_demux *d, struct bs *b)
{
	struct trk *t;
	struct bs c, m, x;
	uint32_t type, mt, xt;
	uint32_t handler = 0;
	struct bs edts = { NULL, 0, 0, true };

	if (d->n_trk >= MP4_TRACKS_MAX) {
		return;
	}
	t = &d->trk[d->n_trk];
	memset(t, 0, sizeof(*t));
	t->info.duration_us = -1;
	while (!b->err && bs_box(b, &type, &c)) {
		if (type == FOURCC('t', 'k', 'h', 'd')) {
			uint8_t v = bs_u8(&c);

			bs_skip(&c, 3);
			bs_skip(&c, v == 1 ? 16 : 8);
			t->info.id = bs_u32(&c);
		} else if (type == FOURCC('e', 'd', 't', 's')) {
			edts = c;
		} else if (type == FOURCC('m', 'd', 'i', 'a')) {
			while (!c.err && bs_box(&c, &mt, &m)) {
				if (mt == FOURCC('m', 'd', 'h', 'd')) {
					uint8_t v = bs_u8(&m);

					bs_skip(&m, 3);
					if (v == 1) {
						bs_skip(&m, 16);
						t->timescale = bs_u32(&m);
						t->duration = bs_u64(&m);
					} else {
						bs_skip(&m, 8);
						t->timescale = bs_u32(&m);
						t->duration = bs_u32(&m);
					}
				} else if (mt == FOURCC('h', 'd', 'l', 'r')) {
					bs_skip(&m, 8);
					handler = bs_u32(&m);
				} else if (mt == FOURCC('m', 'i', 'n', 'f')) {
					while (!m.err && bs_box(&m, &xt, &x)) {
						if (xt == FOURCC('s', 't', 'b', 'l'))
							parse_stbl(d, t, handler, &x);
					}
				}
			}
		}
	}
	if (t->timescale == 0 || t->info.kind == MK_OTHER) {
		trk_free(t);
		return;
	}
	if (!edts.err) {
		struct bs e;
		uint32_t et;

		while (!edts.err && bs_box(&edts, &et, &e)) {
			if (et == FOURCC('e', 'l', 's', 't')) {
				parse_elst(d, t, &e);
			}
		}
	}
	if (t->duration != 0 && t->duration != 0xffffffffu &&
	    t->duration != UINT64_MAX) {
		t->info.duration_us = media_rescale((int64_t)t->duration -
				(t->edit_shift > 0 ? t->edit_shift : 0),
				1000000, t->timescale);
	}
	t->usable = t->n_samples > 0 && t->n_stts > 0 && t->n_stsc > 0 &&
		t->n_chunks > 0 && (t->const_size != 0 || t->sizes != NULL);
	t->cur.off = t->n_chunks > 0 ? t->chunks[0] : 0;
	t->cur.stts_left = t->n_stts > 0 ? t->stts[0].count : 0;
	t->cur.ctts_left = t->n_ctts > 0 ? t->ctts[0].count : 0;
	d->n_trk++;
}

static void parse_mvex(struct mp4_demux *d, struct bs *b)
{
	struct bs c;
	uint32_t type;
	int i;

	d->fragmented = true;
	while (!b->err && bs_box(b, &type, &c)) {
		if (type == FOURCC('t', 'r', 'e', 'x')) {
			uint32_t id;

			bs_skip(&c, 4);
			id = bs_u32(&c);
			for (i = 0; i < d->n_trk; i++) {
				if (d->trk[i].info.id == id) {
					d->trk[i].trex_desc = bs_u32(&c);
					d->trk[i].trex_dur = bs_u32(&c);
					d->trk[i].trex_size = bs_u32(&c);
					d->trk[i].trex_flags = bs_u32(&c);
				}
			}
		} else if (type == FOURCC('m', 'e', 'h', 'd')) {
			uint8_t v = bs_u8(&c);

			bs_skip(&c, 3);
			d->mehd_duration = v == 1 ? bs_u64(&c) : bs_u32(&c);
		}
	}
}

static int parse_moov(struct mp4_demux *d, const uint8_t *p, uint32_t len)
{
	struct bs b = { p, len, 0, false };
	struct bs c;
	struct bs mvex = { NULL, 0, 0, true };
	uint32_t type;
	int i;

	while (!b.err && bs_box(&b, &type, &c)) {
		if (type == FOURCC('m', 'v', 'h', 'd')) {
			uint8_t v = bs_u8(&c);

			bs_skip(&c, 3);
			if (v == 1) {
				bs_skip(&c, 16);
				d->movie_timescale = bs_u32(&c);
				d->movie_duration = bs_u64(&c);
			} else {
				bs_skip(&c, 8);
				d->movie_timescale = bs_u32(&c);
				d->movie_duration = bs_u32(&c);
			}
		} else if (type == FOURCC('t', 'r', 'a', 'k')) {
			parse_trak(d, &c);
		} else if (type == FOURCC('m', 'v', 'e', 'x')) {
			mvex = c;
		} else if (type == FOURCC('p', 's', 's', 'h')) {
			keep_pssh(d, &c);
		}
	}
	if (!mvex.err) {
		parse_mvex(d, &mvex);
	}
	for (i = 0; i < d->n_trk; i++) {
		if (d->fragmented) {
			d->trk[i].usable = true;
		}
	}
	d->have_moov = true;
	return d->n_trk > 0 ? MR_OK : MR_ERROR;
}

int mp4_parse_init(struct mp4_demux *d, const uint8_t *buf, uint32_t len)
{
	struct bs b = { buf, len, 0, false };
	struct bs c;
	uint32_t type;

	while (!b.err && bs_box(&b, &type, &c)) {
		if (type == FOURCC('m', 'o', 'o', 'v')) {
			int i;

			for (i = 0; i < d->n_trk; i++) {
				trk_free(&d->trk[i]);
			}
			d->n_trk = 0;
			free(d->pssh);
			d->pssh = NULL;
			d->pssh_len = 0;
			return parse_moov(d, c.p, c.len);
		}
	}
	return MR_ERROR;
}

/* read a top-level box's header at off: its type, its size and the
 * length of the header */
static int read_box_header(const struct media_reader *r, int64_t off,
			   uint32_t *type, uint64_t *size, uint32_t *hlen)
{
	uint8_t h[16];
	int ret;

	if (r->size >= 0 && off + 8 > r->size) {
		return MR_END;
	}
	ret = r->read(r->ctx, off, h, 8);
	if (ret != MR_OK) {
		return ret;
	}
	*size = media_be32(h);
	*type = media_be32(h + 4);
	*hlen = 8;
	if (*size == 1) {
		ret = r->read(r->ctx, off + 8, h + 8, 8);
		if (ret != MR_OK) {
			return ret;
		}
		*size = media_be64(h + 8);
		*hlen = 16;
	} else if (*size == 0) {
		*size = r->size >= 0 ? (uint64_t)(r->size - off) : 0;
	}
	if (*size < *hlen) {
		return MR_ERROR;
	}
	return MR_OK;
}

int mp4_parse_header(struct mp4_demux *d, const struct media_reader *r)
{
	int guard;

	if (d->have_moov) {
		return MR_OK;
	}
	for (guard = 0; guard < 4096; guard++) {
		uint32_t type, hlen;
		uint64_t size;
		int ret;

		d->wanted = d->scan;
		ret = read_box_header(r, d->scan, &type, &size, &hlen);
		if (ret == MR_END) {
			return MR_ERROR;
		}
		if (ret != MR_OK) {
			return ret;
		}
		if (d->scan == 0 && type != FOURCC('f', 't', 'y', 'p') &&
		    type != FOURCC('m', 'o', 'o', 'v') &&
		    type != FOURCC('f', 'r', 'e', 'e') &&
		    type != FOURCC('s', 'k', 'i', 'p') &&
		    type != FOURCC('w', 'i', 'd', 'e') &&
		    type != FOURCC('m', 'd', 'a', 't') &&
		    type != FOURCC('s', 't', 'y', 'p')) {
			return MR_ERROR;
		}
		if (type == FOURCC('m', 'o', 'o', 'v')) {
			uint8_t *buf;

			if (size > MP4_BOX_MAX) {
				return MR_ERROR;
			}
			buf = malloc((size_t)size);
			if (buf == NULL) {
				return MR_ERROR;
			}
			ret = r->read(r->ctx, d->scan, buf, (uint32_t)size);
			if (ret != MR_OK) {
				free(buf);
				return ret == MR_END ? MR_ERROR : ret;
			}
			ret = parse_moov(d, buf + hlen, (uint32_t)size - hlen);
			free(buf);
			d->frag_pos = d->scan + (int64_t)size;
			d->wanted = -1;
			return ret;
		}
		if (type == FOURCC('m', 'o', 'o', 'f')) {
			/* fragments before any moov */
			return MR_ERROR;
		}
		if (size == 0 || size > (uint64_t)(INT64_MAX - d->scan)) {
			return MR_ERROR;
		}
		d->scan += (int64_t)size;
	}
	return MR_ERROR;
}

/* --- reading the tables through a cursor ------------------------------ */

static uint32_t sample_size(const struct trk *t, uint32_t s)
{
	if (t->const_size != 0) {
		return t->const_size;
	}
	return t->sizes != NULL && s < t->n_samples ? t->sizes[s] : 0;
}

static bool sample_key(struct trk *t, uint32_t s)
{
	if (t->stss == NULL) {
		return true;
	}
	while (t->cur.stss_i < t->n_stss && t->stss[t->cur.stss_i] < s + 1) {
		t->cur.stss_i++;
	}
	return t->cur.stss_i < t->n_stss && t->stss[t->cur.stss_i] == s + 1;
}

static int64_t ts_to_us(const struct trk *t, int64_t ts)
{
	int64_t v = ts - t->edit_shift;

	if (v >= 0) {
		return media_rescale(v, 1000000, t->timescale);
	}
	return -media_rescale(-v, 1000000, t->timescale);
}

static int next_table(struct trk *t, struct media_packet *pkt)
{
	struct cursor *c = &t->cur;
	uint32_t s = c->sample;
	int32_t cto = 0;
	uint32_t delta;

	if (s >= t->n_samples || c->chunk >= t->n_chunks) {
		return MR_END;
	}
	if (t->n_ctts > 0 && c->ctts_i < t->n_ctts) {
		cto = t->ctts[c->ctts_i].offset;
	}
	delta = c->stts_i < t->n_stts ? t->stts[c->stts_i].delta : 0;
	pkt->size = sample_size(t, s);
	pkt->offset = (int64_t)c->off;
	pkt->dts_us = ts_to_us(t, (int64_t)c->dts);
	pkt->pts_us = ts_to_us(t, (int64_t)c->dts + cto);
	pkt->dur_us = media_rescale(delta, 1000000, t->timescale);
	pkt->key = sample_key(t, s);

	/* on to the next */
	c->sample++;
	c->dts += delta;
	if (c->stts_left > 0 && --c->stts_left == 0 &&
	    c->stts_i + 1 < t->n_stts) {
		c->stts_i++;
		c->stts_left = t->stts[c->stts_i].count;
	}
	if (t->n_ctts > 0 && c->ctts_left > 0 && --c->ctts_left == 0 &&
	    c->ctts_i + 1 < t->n_ctts) {
		c->ctts_i++;
		c->ctts_left = t->ctts[c->ctts_i].count;
	}
	c->off += pkt->size;
	c->in_chunk++;
	if (c->stsc_i < t->n_stsc && c->in_chunk >= t->stsc[c->stsc_i].spc) {
		c->in_chunk = 0;
		c->chunk++;
		if (c->stsc_i + 1 < t->n_stsc &&
		    c->chunk + 1 >= t->stsc[c->stsc_i + 1].first_chunk) {
			c->stsc_i++;
		}
		if (c->chunk < t->n_chunks) {
			c->off = t->chunks[c->chunk];
		}
	}
	return MR_OK;
}

/* put the cursor on sample s, working each table out from its start */
static void cursor_at(struct trk *t, uint32_t s)
{
	struct cursor *c = &t->cur;
	uint32_t left = s, i, k;
	uint64_t dts = 0;

	memset(c, 0, sizeof(*c));
	c->sample = s;
	for (i = 0; i < t->n_stts; i++) {
		if (left < t->stts[i].count) {
			break;
		}
		dts += (uint64_t)t->stts[i].count * t->stts[i].delta;
		left -= t->stts[i].count;
	}
	if (i < t->n_stts) {
		c->stts_i = i;
		c->stts_left = t->stts[i].count - left;
		dts += (uint64_t)left * t->stts[i].delta;
	}
	c->dts = dts;
	left = s;
	for (i = 0; i < t->n_ctts; i++) {
		if (left < t->ctts[i].count) {
			break;
		}
		left -= t->ctts[i].count;
	}
	if (i < t->n_ctts) {
		c->ctts_i = i;
		c->ctts_left = t->ctts[i].count - left;
	}
	/* the chunk: each stsc entry covers its chunks up to the next's */
	left = s;
	for (i = 0; i < t->n_stsc; i++) {
		uint32_t first = t->stsc[i].first_chunk;
		uint32_t next = i + 1 < t->n_stsc ?
			t->stsc[i + 1].first_chunk : t->n_chunks + 1;
		uint64_t in = (uint64_t)(next > first ? next - first : 0) *
			t->stsc[i].spc;

		if (t->stsc[i].spc == 0) {
			continue;
		}
		if ((uint64_t)left < in || i + 1 == t->n_stsc) {
			c->stsc_i = i;
			c->chunk = first - 1 + left / t->stsc[i].spc;
			c->in_chunk = left % t->stsc[i].spc;
			break;
		}
		left -= (uint32_t)in;
	}
	if (c->chunk < t->n_chunks) {
		uint32_t first_s = s - c->in_chunk;

		c->off = t->chunks[c->chunk];
		if (t->const_size != 0) {
			c->off += (uint64_t)(s - first_s) * t->const_size;
			first_s = s;
		}
		for (k = first_s; k < s; k++) {
			c->off += sample_size(t, k);
		}
	}
	c->stss_i = 0;
}

static int64_t seek_table(struct trk *t, int64_t t_us)
{
	int64_t want = media_rescale(t_us > 0 ? t_us : 0, t->timescale,
				     1000000) + t->edit_shift;
	uint32_t s = 0, i;
	uint64_t dts = 0;
	struct media_packet pkt;

	if (t->n_samples == 0) {
		return -1;
	}
	for (i = 0; i < t->n_stts; i++) {
		uint64_t run = (uint64_t)t->stts[i].count * t->stts[i].delta;

		if (want < 0 || (uint64_t)want < dts + run ||
		    t->stts[i].delta == 0) {
			if (want > 0 && (uint64_t)want > dts &&
			    t->stts[i].delta != 0) {
				s += (uint32_t)(((uint64_t)want - dts) /
						t->stts[i].delta);
			}
			break;
		}
		dts += run;
		s += t->stts[i].count;
	}
	if (s >= t->n_samples) {
		s = t->n_samples - 1;
	}
	/* back to the sync sample at or before it */
	if (t->stss != NULL && t->n_stss > 0) {
		uint32_t lo = 0, hi = t->n_stss;

		while (lo + 1 < hi) {
			uint32_t mid = (lo + hi) / 2;

			if (t->stss[mid] <= s + 1) {
				lo = mid;
			} else {
				hi = mid;
			}
		}
		if (t->stss[lo] <= s + 1) {
			s = t->stss[lo] - 1;
		} else {
			s = 0;
		}
	}
	cursor_at(t, s);
	{
		struct cursor save = t->cur;

		if (next_table(t, &pkt) != MR_OK) {
			t->cur = save;
			return -1;
		}
		t->cur = save;
	}
	return pkt.pts_us;
}

/* --- fragments -------------------------------------------------------- */

struct moof_ctx {
	struct mp4_demux *d;
	void (*cb)(void *, const struct mp4_frag_sample *);
	void *cb_ctx;
};

static int trk_by_id(struct mp4_demux *d, uint32_t id)
{
	int i;

	for (i = 0; i < d->n_trk; i++) {
		if (d->trk[i].info.id == id) {
			return i;
		}
	}
	return -1;
}

static void parse_traf(struct moof_ctx *m, struct bs *b, const uint8_t *buf,
		       uint32_t len, int64_t moof_off, int64_t *data_end)
{
	struct mp4_demux *d = m->d;
	struct bs c;
	uint32_t type;
	uint32_t tf_flags = 0, def_dur = 0, def_size = 0, def_flags = 0;
	int64_t base = moof_off;
	int ti = -1;
	struct trk *t = NULL;
	struct bs saved = *b;
	/* Common Encryption's sample encryption box (or PIFF's uuid one):
	 * each sample's IV and subsamples, read in step with the trun */
	struct bs senc = { NULL, 0, 0, true };
	uint32_t senc_flags = 0, senc_left = 0;
	/* which of the samples are clear though the track is protected: all
	 * of them, by the fragment's sample entry, or those of a seig group */
	uint32_t desc = 0, total = 0, clear = 0, run_left = 0, group = 0;
	struct bs groups = { NULL, 0, 0, true };
	uint8_t groups_iv[32] = { 0 };
	bool all_clear, senc_all = false;
	uint8_t senc_iv = 0;
	static const uint8_t piff_senc[16] = {
		0xa2, 0x39, 0x4f, 0x52, 0x5a, 0x9b, 0x4f, 0x14,
		0xa2, 0x44, 0x6c, 0x42, 0x7c, 0x64, 0x8d, 0xf4
	};

	/* tfhd and tfdt first, wherever they are */
	while (!b->err && bs_box(b, &type, &c)) {
		if (type == FOURCC('t', 'f', 'h', 'd')) {
			uint32_t id;

			tf_flags = bs_u32(&c) & 0xffffff;
			id = bs_u32(&c);
			ti = trk_by_id(d, id);
			if (ti < 0) {
				return;
			}
			t = &d->trk[ti];
			desc = t->trex_desc;
			def_dur = t->trex_dur;
			def_size = t->trex_size;
			def_flags = t->trex_flags;
			if (tf_flags & 0x1) {
				base = (int64_t)bs_u64(&c);
			} else if (tf_flags & 0x20000) {
				base = moof_off;
			} else if (*data_end >= 0) {
				base = *data_end;
			}
			if (tf_flags & 0x2) desc = bs_u32(&c);
			if (tf_flags & 0x8) def_dur = bs_u32(&c);
			if (tf_flags & 0x10) def_size = bs_u32(&c);
			if (tf_flags & 0x20) def_flags = bs_u32(&c);
		} else if (type == FOURCC('t', 'f', 'd', 't') && t != NULL) {
			uint8_t v = bs_u8(&c);

			bs_skip(&c, 3);
			t->frag_dts = v == 1 ? bs_u64(&c) : bs_u32(&c);
			t->frag_dts_known = true;
		} else if (type == FOURCC('s', 'e', 'n', 'c')) {
			senc = c;
		} else if (type == FOURCC('u', 'u', 'i', 'd') &&
			   c.len >= 16 && memcmp(c.p, piff_senc, 16) == 0 &&
			   senc.err) {
			senc = c;
			senc.pos = 16;
		} else if (type == FOURCC('t', 'r', 'u', 'n')) {
			bs_skip(&c, 4);
			total += bs_u32(&c);
		} else if (type == FOURCC('s', 'g', 'p', 'd')) {
			clear |= parse_seig(&c, groups_iv);
		} else if (type == FOURCC('s', 'b', 'g', 'p')) {
			uint8_t v = bs_u8(&c);

			bs_skip(&c, 3);
			if (bs_u32(&c) == FOURCC('s', 'e', 'i', 'g')) {
				if (v == 1) bs_skip(&c, 4);
				bs_skip(&c, 4);	/* the runs: to its end */
				groups = c;
			}
		}
	}
	if (t == NULL) {
		return;
	}
	all_clear = desc >= 1 && desc <= 32 &&
		(t->clear_entries >> (desc - 1) & 1) != 0;
	if (!senc.err && t->info.crypt.scheme != 0) {
		senc_flags = bs_u32(&senc) & 0xffffff;
		senc_iv = t->info.crypt.iv_size;
		if (senc_flags & 1) {
			/* PIFF's override: AlgorithmID, IV size, KID */
			bs_skip(&senc, 3);
			senc_iv = bs_u8(&senc);
			bs_skip(&senc, 16);
		}
		senc_left = bs_u32(&senc);
		if (senc.err || (senc_iv != 0 && senc_iv != 8 &&
				 senc_iv != 16)) {
			senc_left = 0;
		}
		/* it is of every sample, or of the encrypted ones alone */
		senc_all = senc_left == total;
	}
	*b = saved;
	while (!b->err && bs_box(b, &type, &c)) {
		uint32_t flags, n, i;
		int64_t off;
		uint32_t first_flags = 0;

		if (type != FOURCC('t', 'r', 'u', 'n')) {
			continue;
		}
		bs_skip(&c, 1);	/* version: a signed offset in 1 is read
				   the same way */
		flags = bs_u24(&c);
		n = bs_u32(&c);
		off = base;
		if (flags & 0x1) {
			off = base + (int32_t)bs_u32(&c);
		} else if (*data_end >= 0 && !(tf_flags & 0x3)) {
			off = *data_end > base ? *data_end : base;
		}
		if (flags & 0x4) first_flags = bs_u32(&c);
		/* one whose samples take no bytes here may claim any number
		 * of them, four thousand million say */
		if (n > MP4_TRUN_MAX) {
			n = MP4_TRUN_MAX;
		}
		for (i = 0; i < n && !c.err; i++) {
			struct mp4_frag_sample s;
			uint32_t dur = def_dur, size = def_size, sflags = def_flags;
			int32_t cto = 0;

			if (flags & 0x100) dur = bs_u32(&c);
			if (flags & 0x200) size = bs_u32(&c);
			if (flags & 0x400) sflags = bs_u32(&c);
			else if (i == 0 && (flags & 0x4)) sflags = first_flags;
			if (flags & 0x800) {
				/* unsigned in version 0, but writers put
				 * negative offsets there too */
				cto = (int32_t)bs_u32(&c);
			}
			if (c.err) {
				break;
			}
			memset(&s, 0, sizeof(s));
			s.track = ti;
			s.pkt.offset = off;
			s.pkt.size = size;
			s.pkt.dts_us = ts_to_us(t, (int64_t)t->frag_dts);
			s.pkt.pts_us = ts_to_us(t, (int64_t)t->frag_dts + cto);
			s.pkt.dur_us = media_rescale(dur, 1000000, t->timescale);
			s.pkt.key = !(sflags & 0x10000) &&
				(t->info.kind != MK_VIDEO ||
				 ((sflags >> 24) & 3) != 1);
			if (t->info.crypt.scheme != 0 &&
			    t->info.crypt.is_protected && !all_clear) {
				uint8_t clear_iv = 0;

				/* encrypted: without its senc entry there
				 * is no IV to decrypt it with, and it is
				 * handed on as such for the error */
				s.encrypted = true;
				while (run_left == 0 && bs_left(&groups) >= 8) {
					run_left = bs_u32(&groups);
					group = bs_u32(&groups);
				}
				if (run_left > 0) {
					run_left--;
					if (group > 0x10000 &&
					    group <= 0x10020) {
						/* one of the fragment's */
						s.encrypted = !(clear >>
							(group - 0x10001) & 1);
						clear_iv = groups_iv[group -
							0x10001];
					} else if (group > 0 && group <= 32) {
						s.encrypted =
							!(t->clear_groups >>
							(group - 1) & 1);
					}
				}
				if (!s.encrypted) {
					if (senc_all && senc_left > 0) {
						senc_left--;
						bs_skip(&senc, clear_iv);
						if (senc_flags & 2) {
							bs_skip(&senc, bs_u16(
								&senc) * 6u);
						}
					}
				} else if (senc_left > 0) {
					senc_left--;
					s.iv_size = senc_iv;
					if (senc_iv > 0 &&
					    bs_need(&senc, senc_iv)) {
						memcpy(s.iv, senc.p + senc.pos,
						       senc_iv);
						senc.pos += senc_iv;
					}
					if (senc_flags & 2) {
						uint16_t ns = bs_u16(&senc);

						if (bs_need(&senc,
							    (uint32_t)ns * 6)) {
							s.subs = senc.p +
								senc.pos;
							s.n_subs = ns;
							senc.pos += (uint32_t)ns *
								6;
						}
					}
					if (senc.err) {
						senc_left = 0;
						s.iv_size = 0xff;
					}
				} else {
					/* a constant IV needs no senc where
					 * the whole sample is encrypted, as
					 * cbcs audio is written */
					s.iv_size = t->info.crypt.iv_size == 0 ?
						0 : 0xff;
				}
			}
			if (buf != NULL && (off < 0 ||
			    (uint64_t)off + size > (uint64_t)len)) {
				/* past what was given */
				break;
			}
			if (m->cb != NULL) {
				m->cb(m->cb_ctx, &s);
			}
			off += size;
			t->frag_dts += dur;
		}
		*data_end = off;
	}
}

int mp4_parse_moof(struct mp4_demux *d, const uint8_t *buf, uint32_t len,
		   uint32_t moof_off,
		   void (*cb)(void *ctx, const struct mp4_frag_sample *s),
		   void *ctx)
{
	struct bs b = { buf, len, moof_off, false };
	struct bs moof, c;
	uint32_t type;
	struct moof_ctx m = { d, cb, ctx };
	int64_t data_end = -1;

	if (!bs_box(&b, &type, &moof) || type != FOURCC('m', 'o', 'o', 'f')) {
		return MR_ERROR;
	}
	while (!moof.err && bs_box(&moof, &type, &c)) {
		if (type == FOURCC('t', 'r', 'a', 'f')) {
			parse_traf(&m, &c, buf, len, moof_off, &data_end);
		}
	}
	return moof.err ? MR_ERROR : MR_OK;
}

/* a progressive file's fragment: add its samples to their tracks */
struct prog_ctx {
	struct mp4_demux *d;
	int64_t first_us;
};

static void prog_sample(void *ctx, const struct mp4_frag_sample *s)
{
	struct prog_ctx *p = ctx;
	struct trk *t = &p->d->trk[s->track];
	struct frag_s *f;

	if (!t->usable) {
		return;
	}
	if (t->n_fs >= t->cap_fs) {
		uint32_t cap = t->cap_fs ? t->cap_fs * 2 : 256;
		struct frag_s *n;

		if (t->n_fs - t->fs_pos >= MP4_FRAG_SAMPLES_MAX) {
			return;
		}
		if (t->fs_pos > 0) {
			memmove(t->fs, t->fs + t->fs_pos,
				(t->n_fs - t->fs_pos) * sizeof(*t->fs));
			t->n_fs -= t->fs_pos;
			t->fs_pos = 0;
		}
		if (t->n_fs < t->cap_fs) {
			goto room;
		}
		n = realloc(t->fs, cap * sizeof(*n));
		if (n == NULL) {
			return;
		}
		t->fs = n;
		t->cap_fs = cap;
	}
room:
	f = &t->fs[t->n_fs++];
	f->off = s->pkt.offset;
	f->size = s->pkt.size;
	f->dts = s->pkt.dts_us;
	f->cto = (int32_t)(s->pkt.pts_us - s->pkt.dts_us);
	f->dur = (uint32_t)s->pkt.dur_us;
	f->key = s->pkt.key;
	if (p->first_us == INT64_MIN || s->pkt.pts_us < p->first_us) {
		p->first_us = s->pkt.pts_us;
	}
}

/* read the next fragment of a progressive fragmented file */
static int read_fragment(struct mp4_demux *d, const struct media_reader *r)
{
	int guard;

	for (guard = 0; guard < 64; guard++) {
		uint32_t type, hlen;
		uint64_t size;
		int ret;

		d->wanted = d->frag_pos;
		ret = read_box_header(r, d->frag_pos, &type, &size, &hlen);
		if (ret != MR_OK) {
			return ret;
		}
		if (type == FOURCC('m', 'o', 'o', 'f')) {
			uint8_t *buf;
			struct prog_ctx p = { d, INT64_MIN };

			if (size > MP4_BOX_MAX) {
				return MR_ERROR;
			}
			buf = malloc((size_t)size);
			if (buf == NULL) {
				return MR_ERROR;
			}
			ret = r->read(r->ctx, d->frag_pos, buf, (uint32_t)size);
			if (ret != MR_OK) {
				free(buf);
				return ret;
			}
			/* offsets in the moof are from its start, which is
			 * d->frag_pos in the file, or file offsets given in
			 * tfhd */
			{
				struct bs bb = { buf, (uint32_t)size, 0, false };
				struct bs moof, c;
				uint32_t t2;
				struct moof_ctx m = { d, prog_sample, &p };
				int64_t data_end = -1;

				if (bs_box(&bb, &t2, &moof)) {
					while (!moof.err &&
					       bs_box(&moof, &t2, &c)) {
						if (t2 == FOURCC('t', 'r', 'a', 'f'))
							parse_traf(&m, &c, NULL,
								   0, d->frag_pos,
								   &data_end);
					}
				}
			}
			free(buf);
			if (p.first_us != INT64_MIN &&
			    (d->n_fidx == 0 ||
			     d->fidx[d->n_fidx - 1].off < d->frag_pos)) {
				if (d->n_fidx < MP4_FRAG_INDEX_MAX) {
					struct frag_index *n = realloc(d->fidx,
						(d->n_fidx + 1) * sizeof(*n));
					if (n != NULL) {
						d->fidx = n;
						n[d->n_fidx].off = d->frag_pos;
						n[d->n_fidx].t_us = p.first_us;
						d->n_fidx++;
					}
				}
			}
			d->frag_pos += (int64_t)size;
			return MR_OK;
		}
		if (size == 0 || size > (uint64_t)(INT64_MAX - d->frag_pos)) {
			return MR_END;
		}
		d->frag_pos += (int64_t)size;
	}
	return MR_OK;
}

static int next_frag(struct mp4_demux *d, struct trk *t,
		     const struct media_reader *r, struct media_packet *pkt)
{
	int guard;

	for (guard = 0; t->fs_pos >= t->n_fs && guard < 64; guard++) {
		int ret = read_fragment(d, r);

		if (ret != MR_OK) {
			return ret;
		}
	}
	if (t->fs_pos >= t->n_fs) {
		return MR_WAIT;
	}
	{
		struct frag_s *f = &t->fs[t->fs_pos++];

		pkt->offset = f->off;
		pkt->size = f->size;
		pkt->dts_us = f->dts;
		pkt->pts_us = f->dts + f->cto;
		pkt->dur_us = f->dur;
		pkt->key = f->key;
	}
	return MR_OK;
}

int mp4_next(struct mp4_demux *d, int track, const struct media_reader *r,
	     struct media_packet *pkt)
{
	struct trk *t;

	if (track < 0 || track >= d->n_trk) {
		return MR_ERROR;
	}
	t = &d->trk[track];
	if (!t->usable) {
		return MR_END;
	}
	if (d->fragmented && t->n_samples == 0) {
		return next_frag(d, t, r, pkt);
	}
	return next_table(t, pkt);
}

int64_t mp4_seek(struct mp4_demux *d, int track, int64_t t_us,
		 const struct media_reader *r)
{
	struct trk *t;
	uint32_t i;

	if (track < 0 || track >= d->n_trk) {
		return -1;
	}
	t = &d->trk[track];
	if (!(d->fragmented && t->n_samples == 0)) {
		return seek_table(t, t_us);
	}
	(void)r;
	/* fragments: start again at the last fragment that begins at or
	 * before t, every track with it */
	for (i = d->n_fidx; i > 0; i--) {
		if (d->fidx[i - 1].t_us <= t_us) {
			break;
		}
	}
	{
		int k;
		int64_t pos = i > 0 ? d->fidx[i - 1].off :
			(d->n_fidx > 0 ? d->fidx[0].off : d->frag_pos);

		for (k = 0; k < d->n_trk; k++) {
			d->trk[k].n_fs = 0;
			d->trk[k].fs_pos = 0;
		}
		if (i > 0 || d->n_fidx > 0) {
			d->frag_pos = pos;
		}
		return i > 0 ? d->fidx[i - 1].t_us : 0;
	}
}

void mp4_drop_edits(struct mp4_demux *d)
{
	int i;

	for (i = 0; i < d->n_trk; i++) {
		d->trk[i].edit_shift = 0;
	}
}
