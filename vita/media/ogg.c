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
 * The Ogg demuxer. A page at a time is held, with what of a packet the
 * pages before it began. A page says when its last whole packet ends;
 * the packets' own lengths, which Opus and Vorbis say in their first
 * bytes, say when each of them starts.
 */

#include <stdlib.h>
#include <string.h>

#include "ogg.h"

#define PAGE_HEAD 27
#define PAGE_MAX (PAGE_HEAD + 255 + 255 * 255)
/* the most one packet may hold, a Vorbis setup header among them */
#define PACKET_MAX_BYTES (1024u * 1024)
/* a search for a page looks this far on */
#define SCAN_BYTES 4096

enum find_state { FIND_NONE, FIND_AIM, FIND_SCAN };

struct ogg_demux {
	struct media_track_info info;
	uint8_t *config;
	struct vorbis_modes modes;
	int pre_skip;
	int gran_rate;		/* what granule positions count, a second */

	int64_t wanted;
	bool have_header;
	bool tail_done, exact;
	bool changed;

	uint32_t serial;
	bool have_serial;
	int headers;		/* header packets had of the stream */
	uint8_t *head[3];
	uint32_t head_len[3];

	int64_t data_start;	/* the first page with sound */
	int64_t pos;		/* the next page */

	/* the page in hand */
	uint8_t *page;
	uint32_t page_len;
	int64_t page_at;
	int n_seg, seg;
	uint32_t body;		/* where in the page the next segment is */
	bool page_eos;
	int64_t next_gran;	/* when the next packet starts, or -1 */
	int64_t end_gran;	/* where the page says the sound ends, or -1 */

	/* a packet as it is put together */
	uint8_t *pkt;
	uint32_t pkt_len, pkt_cap;
	bool pkt_bad;		/* its beginning was lost */
	int64_t pkt_at;
	int last_block;		/* Vorbis: the block before */

	int64_t offset_us;	/* the chained streams before this one */
	int64_t last_end_us;	/* where the last packet given ended */

	/* going to a place */
	enum find_state find;
	int64_t find_gran;
	int64_t lo, hi, at;
	int tries;
};

/* --- the codecs' packets ------------------------------------------------- */

int opus_packet_samples(const uint8_t *p, uint32_t len)
{
	int cfg, per, n;

	if (len < 1) {
		return 0;
	}
	cfg = p[0] >> 3;
	if (cfg < 12) {
		static const short silk[4] = { 480, 960, 1920, 2880 };

		per = silk[cfg & 3];
	} else if (cfg < 16) {
		per = (cfg & 1) ? 960 : 480;
	} else {
		per = 120 << (cfg & 3);
	}
	switch (p[0] & 3) {
	case 0:
		n = 1;
		break;
	case 1:
	case 2:
		n = 2;
		break;
	default:
		if (len < 2) {
			return 0;
		}
		n = p[1] & 63;
		break;
	}
	n *= per;
	return n > 5760 ? 0 : n;
}

/* bits, least first, back from the end of the setup header */
static int bits_back(const uint8_t *p, uint32_t len, uint32_t back, int n)
{
	int v = 0;

	/* the n bits that end `back' bits before the end */
	while (n-- > 0) {
		uint32_t bit = len * 8 - 1 - back++;

		v = (v << 1) | ((p[bit / 8] >> (bit % 8)) & 1);
	}
	return v;
}

/*
 * The modes are the last thing in the setup header, before its framing
 * bit: each is 41 bits, a flag for the block size, two numbers of 16 that
 * must be 0 and one of 8, with how many there are, less one, in 6 bits
 * before them. All that comes before is codebooks, which take a decoder to
 * step over, so they are read from the end, as FFmpeg's parser does.
 */
bool vorbis_read_modes(struct vorbis_modes *m, const uint8_t *id,
		       uint32_t id_len, const uint8_t *setup,
		       uint32_t setup_len)
{
	uint32_t total, back = 0;
	int n = 0, found = 0, i;

	memset(m, 0, sizeof(*m));
	if (id_len < 30 || memcmp(id, "\1vorbis", 7) != 0 || setup_len < 16 ||
	    setup_len > PACKET_MAX_BYTES || memcmp(setup, "\5vorbis", 7) != 0) {
		return false;
	}
	m->size[0] = 1 << (id[28] & 15);
	m->size[1] = 1 << (id[28] >> 4);
	if (m->size[0] < 64 || m->size[1] > 8192 || m->size[0] > m->size[1]) {
		return false;
	}
	total = (setup_len - 7) * 8;
	/* the framing bit is the last one set */
	while (back < total && bits_back(setup, setup_len, back, 1) == 0) {
		back++;
	}
	back++;
	while (n < 64 && back + 41 + 6 <= total) {
		if (bits_back(setup, setup_len, back, 8) > 63 ||
		    bits_back(setup, setup_len, back + 8, 16) != 0 ||
		    bits_back(setup, setup_len, back + 24, 16) != 0) {
			break;
		}
		back += 41;
		n++;
		if (bits_back(setup, setup_len, back, 6) + 1 == n) {
			found = n;
		}
	}
	if (found == 0) {
		return false;
	}
	m->n = found;
	/* the last of them is nearest the end */
	back = 0;
	while (bits_back(setup, setup_len, back, 1) == 0) {
		back++;
	}
	back++;
	for (i = found - 1; i >= 0; i--) {
		m->big[i] = (uint8_t)bits_back(setup, setup_len, back + 40, 1);
		back += 41;
	}
	while ((1 << m->bits) < found) {
		m->bits++;
	}
	return true;
}

int vorbis_packet_block(const struct vorbis_modes *m, const uint8_t *p,
			uint32_t len)
{
	int mode;

	if (len < 1 || (p[0] & 1) != 0 || m->n == 0) {
		return 0;
	}
	mode = (p[0] >> 1) & ((1 << m->bits) - 1);
	return mode < m->n ? m->size[m->big[mode]] : 0;
}

bool vorbis_split_config(const uint8_t *c, uint32_t len,
			 const uint8_t *h[3], uint32_t n[3])
{
	uint32_t at = 1;
	int i;

	if (len < 3 || c[0] != 2) {
		return false;
	}
	for (i = 0; i < 2; i++) {
		n[i] = 0;
		while (at < len && c[at] == 255) {
			n[i] += 255;
			at++;
		}
		if (at >= len) {
			return false;
		}
		n[i] += c[at++];
	}
	if (n[0] > len - at || n[1] > len - at - n[0]) {
		return false;
	}
	h[0] = c + at;
	h[1] = h[0] + n[0];
	h[2] = h[1] + n[1];
	n[2] = len - at - n[0] - n[1];
	return n[2] > 0;
}

/* --- pages ----------------------------------------------------------------- */

struct ogg_demux *ogg_open(void)
{
	struct ogg_demux *o = calloc(1, sizeof(*o));

	if (o != NULL) {
		o->page = malloc(PAGE_MAX);
		if (o->page == NULL) {
			free(o);
			return NULL;
		}
		o->info.kind = MK_AUDIO;
		o->info.duration_us = -1;
		o->next_gran = o->end_gran = -1;
	}
	return o;
}

static void heads_free(struct ogg_demux *o)
{
	int i;

	for (i = 0; i < 3; i++) {
		free(o->head[i]);
		o->head[i] = NULL;
		o->head_len[i] = 0;
	}
	o->headers = 0;
}

void ogg_close(struct ogg_demux *o)
{
	if (o == NULL) {
		return;
	}
	heads_free(o);
	free(o->config);
	free(o->page);
	free(o->pkt);
	free(o);
}

const struct media_track_info *ogg_track(const struct ogg_demux *o)
{
	return &o->info;
}

int64_t ogg_wanted_offset(const struct ogg_demux *o)
{
	return o->wanted;
}

bool ogg_duration_exact(const struct ogg_demux *o)
{
	return o->exact;
}

bool ogg_changed(struct ogg_demux *o)
{
	bool was = o->changed;

	o->changed = false;
	return was;
}

uint32_t ogg_bytes(const struct ogg_demux *o)
{
	return PAGE_MAX + o->pkt_cap + o->info.config_len;
}

/* a time no file reaches, which sums of a few of still hold */
#define FAR_US 9e15

static int64_t gran_to_us(const struct ogg_demux *o, int64_t g)
{
	double t;

	if (o->gran_rate <= 0) {
		return 0;
	}
	t = (double)g * 1000000.0 / o->gran_rate;
	t = t > FAR_US ? FAR_US : (t < -FAR_US ? -FAR_US : t);
	return (int64_t)(t + (t < 0 ? -0.5 : 0.5));
}

static int read_at(struct ogg_demux *o, const struct media_reader *r,
		   int64_t off, void *buf, uint32_t len)
{
	int ret = r->read(r->ctx, off, buf, len);

	if (ret == MR_WAIT) {
		o->wanted = off;
	}
	return ret;
}

/* a page's granule position, or -1 for none: where no packet ends in it,
 * or for one no stream reaches */
static int64_t page_gran(const uint8_t *page)
{
	uint32_t hi = media_le32(page + 10);

	return hi >= 1u << 20 ? -1 :
		(int64_t)(((uint64_t)hi << 32) | media_le32(page + 6));
}

/* a page's header at off, into the page buffer: its length in *len, 0
 * where there is no page */
static int page_head(struct ogg_demux *o, const struct media_reader *r,
		     int64_t off, uint32_t *len)
{
	uint8_t *p = o->page;
	int ret = read_at(o, r, off, p, PAGE_HEAD);
	uint32_t n, i;

	*len = 0;
	if (ret != MR_OK) {
		return ret;
	}
	if (memcmp(p, "OggS", 4) != 0 || p[4] != 0) {
		return MR_OK;
	}
	ret = read_at(o, r, off, p, PAGE_HEAD + (uint32_t)p[26]);
	if (ret != MR_OK) {
		return ret;
	}
	n = PAGE_HEAD + (uint32_t)p[26];
	for (i = 0; i < p[26]; i++) {
		n += p[PAGE_HEAD + i];
	}
	*len = n;
	return MR_OK;
}

/* the first page at or after *off, looking no further than end */
static int find_page(struct ogg_demux *o, const struct media_reader *r,
		     int64_t *off, int64_t end)
{
	uint8_t buf[SCAN_BYTES];

	for (;;) {
		uint32_t n = SCAN_BYTES, i;
		int ret;

		if (end >= 0 && end - *off < n) {
			if (end - *off < PAGE_HEAD) {
				return MR_END;
			}
			n = (uint32_t)(end - *off);
		}
		ret = read_at(o, r, *off, buf, n);
		if (ret == MR_END && end < 0 && n > PAGE_HEAD) {
			/* the end of one whose length is not known */
			n = PAGE_HEAD;
			ret = read_at(o, r, *off, buf, n);
		}
		if (ret != MR_OK) {
			return ret;
		}
		for (i = 0; i + 4 <= n; i++) {
			if (buf[i] == 'O' && memcmp(buf + i, "OggS", 4) == 0) {
				*off += i;
				return MR_OK;
			}
		}
		*off += n - 3;
	}
}

static bool add_bytes(struct ogg_demux *o, const uint8_t *p, uint32_t n)
{
	if (n == 0) {
		return true;
	}
	if (o->pkt_len + n > PACKET_MAX_BYTES) {
		return false;
	}
	if (o->pkt_len + n > o->pkt_cap) {
		uint32_t cap = o->pkt_cap ? o->pkt_cap : 4096;
		uint8_t *b;

		while (cap < o->pkt_len + n) {
			cap *= 2;
		}
		b = realloc(o->pkt, cap);
		if (b == NULL) {
			return false;
		}
		o->pkt = b;
		o->pkt_cap = cap;
	}
	memcpy(o->pkt + o->pkt_len, p, n);
	o->pkt_len += n;
	return true;
}

/* how many samples a packet gives, the block before it known or not */
static int packet_samples(const struct ogg_demux *o, const uint8_t *p,
			  uint32_t len, int *last)
{
	int b, n;

	if (o->info.codec == MC_OPUS) {
		return opus_packet_samples(p, len);
	}
	b = vorbis_packet_block(&o->modes, p, len);
	if (b == 0) {
		return 0;
	}
	n = *last > 0 ? (*last + b) / 4 : 0;
	*last = b;
	return n;
}

/* the page's own time: when the first packet that ends in it starts */
static void page_times(struct ogg_demux *o)
{
	const uint8_t *p = o->page;
	int64_t gran = page_gran(p), sum = 0;
	uint32_t at = PAGE_HEAD + (uint32_t)p[26];
	uint32_t len = o->pkt_len, from = at;
	int i, last = o->last_block, ends = 0;
	bool cont = o->pkt_len > 0;

	o->end_gran = -1;
	if (gran < 0) {
		return;
	}
	for (i = 0; i < p[26]; i++) {
		len += p[PAGE_HEAD + i];
		at += p[PAGE_HEAD + i];
		if (p[PAGE_HEAD + i] < 255) {
			if (!(ends == 0 && o->pkt_bad)) {
				sum += packet_samples(o, cont ? o->pkt :
						      p + from, len, &last);
			}
			ends++;
			from = at;
			len = 0;
			cont = false;
		}
	}
	if (ends == 0) {
		return;
	}
	o->end_gran = gran;
	if (o->next_gran < 0 && o->page_eos && gran < sum) {
		/* the only page: cut at its end, not its beginning */
		o->next_gran = 0;
	} else if (o->next_gran < 0 || !o->page_eos) {
		/* the last page's may end short of its packets, and says by
		 * how much to cut them; any other's is where they do end */
		o->next_gran = gran - sum;
	}
}

/* the next page of the stream into hand */
static int next_page(struct ogg_demux *o, const struct media_reader *r)
{
	int skipped = 0;

	for (;;) {
		uint32_t len;
		uint8_t *p = o->page;
		int ret;

		o->n_seg = 0;
		ret = page_head(o, r, o->pos, &len);
		if (ret != MR_OK) {
			return ret;
		}
		if (len == 0) {
			int64_t at = o->pos + 1;

			/* lost: at the next page, unless there is a long
			 * way of something else */
			if (++skipped > 16) {
				return MR_END;
			}
			ret = find_page(o, r, &at, r->size);
			if (ret == MR_OK) {
				o->pos = at;
				o->pkt_len = 0;
				o->pkt_bad = true;
				continue;
			}
			return ret;
		}
		ret = read_at(o, r, o->pos, p, len);
		if (ret != MR_OK) {
			return ret;
		}
		if ((p[5] & 2) != 0 && o->have_header && o->headers >= 0 &&
		    o->page_eos) {
			/* another stream after the end of this one */
			o->have_serial = false;
			heads_free(o);
		} else if ((p[5] & 2) != 0 && o->have_header &&
			   media_le32(p + 14) != o->serial) {
			o->have_serial = false;
			heads_free(o);
		}
		if (o->have_serial && media_le32(p + 14) != o->serial) {
			o->pos += len;
			continue;
		}
		o->page_at = o->pos;
		o->page_len = len;
		o->pos += len;
		o->n_seg = p[26];
		o->seg = 0;
		o->body = PAGE_HEAD + (uint32_t)p[26];
		o->page_eos = (p[5] & 4) != 0;
		if ((p[5] & 1) == 0) {
			/* a packet begun before is not finished */
			o->pkt_len = 0;
			o->pkt_bad = false;
		} else if (o->pkt_len == 0) {
			o->pkt_bad = true;
		}
		return MR_OK;
	}
}

/* what is left of the page up to a packet's end: MR_OK with it in pkt,
 * MR_WAIT if the page ends first */
static int page_packet(struct ogg_demux *o)
{
	const uint8_t *p = o->page;

	while (o->seg < o->n_seg) {
		uint32_t n = p[PAGE_HEAD + o->seg++];

		if (o->pkt_len == 0) {
			o->pkt_at = o->page_at + o->body;
		}
		if (!o->pkt_bad && !add_bytes(o, p + o->body, n)) {
			o->pkt_bad = true;
			o->pkt_len = 0;
		}
		o->body += n;
		if (n < 255) {
			if (o->pkt_bad) {
				o->pkt_bad = false;
				o->pkt_len = 0;
				continue;
			}
			return MR_OK;
		}
	}
	return MR_WAIT;
}

/* --- headers --------------------------------------------------------------- */

static bool make_config(struct ogg_demux *o)
{
	struct media_track_info *t = &o->info;
	uint8_t *c;
	uint32_t n, i, k;

	if (t->codec == MC_OPUS) {
		n = o->head_len[0];
		c = malloc(n);
		if (c == NULL) {
			return false;
		}
		memcpy(c, o->head[0], n);
	} else {
		n = 1 + o->head_len[0] / 255 + 1 + o->head_len[1] / 255 + 1 +
			o->head_len[0] + o->head_len[1] + o->head_len[2];
		c = malloc(n);
		if (c == NULL) {
			return false;
		}
		c[0] = 2;
		k = 1;
		for (i = 0; i < 2; i++) {
			uint32_t l = o->head_len[i];

			for (; l >= 255; l -= 255) {
				c[k++] = 255;
			}
			c[k++] = (uint8_t)l;
		}
		for (i = 0; i < 3; i++) {
			memcpy(c + k, o->head[i], o->head_len[i]);
			k += o->head_len[i];
		}
	}
	free(o->config);
	o->config = c;
	t->config = c;
	t->config_len = n;
	return true;
}

/* a header packet; 1 once the stream's are all had, 0 for more, -1 for a
 * stream that is not one played */
static int header_packet(struct ogg_demux *o)
{
	const uint8_t *p = o->pkt;
	uint32_t n = o->pkt_len;
	struct media_track_info *t = &o->info;
	int want = t->codec == MC_OPUS ? 2 : 3;

	if (o->headers == 0) {
		if (n >= 19 && memcmp(p, "OpusHead", 8) == 0 &&
		    (p[8] & 0xf0) == 0 && p[9] > 0) {
			t->codec = MC_OPUS;
			t->channels = p[9];
			t->sample_rate = 48000;
			o->pre_skip = media_le16(p + 10);
			o->gran_rate = 48000;
		} else if (n >= 30 && memcmp(p, "\1vorbis", 7) == 0 &&
			   p[11] > 0 && media_le32(p + 12) > 0 &&
			   media_le32(p + 12) <= 768000) {
			t->codec = MC_VORBIS;
			t->channels = p[11];
			t->sample_rate = (int)media_le32(p + 12);
			o->pre_skip = 0;
			o->gran_rate = t->sample_rate;
		} else {
			return -1;
		}
		want = t->codec == MC_OPUS ? 2 : 3;
	} else if (t->codec == MC_OPUS ? n < 8 || memcmp(p, "OpusTags", 8) != 0 :
		   n < 7 || p[0] != 1 + 2 * o->headers ||
		   memcmp(p + 1, "vorbis", 6) != 0) {
		return -1;
	}
	o->head[o->headers] = malloc(n);
	if (o->head[o->headers] == NULL) {
		return -1;
	}
	memcpy(o->head[o->headers], p, n);
	o->head_len[o->headers] = n;
	if (++o->headers < want) {
		return 0;
	}
	if (t->codec == MC_VORBIS &&
	    !vorbis_read_modes(&o->modes, o->head[0], o->head_len[0],
			       o->head[2], o->head_len[2])) {
		return -1;
	}
	/* the comments may hold a picture of the cover, and no decoder
	 * wants them */
	if (t->codec == MC_VORBIS && o->head_len[1] > 0) {
		static const uint8_t none[] = "\3vorbis\0\0\0\0\0\0\0\0\1";

		free(o->head[1]);
		o->head[1] = malloc(16);
		if (o->head[1] == NULL) {
			return -1;
		}
		memcpy(o->head[1], none, 16);
		o->head_len[1] = 16;
	}
	return make_config(o) ? 1 : -1;
}

/* read headers from the pages at pos: MR_OK once there is a stream */
static int stream_headers(struct ogg_demux *o, const struct media_reader *r)
{
	for (;;) {
		int ret;

		if (o->seg >= o->n_seg) {
			ret = next_page(o, r);
			if (ret != MR_OK) {
				return ret;
			}
			if (!o->have_serial && (o->page[5] & 2) == 0) {
				/* sound of a stream that is not known */
				if (o->pos > 1024 * 1024 && !o->have_header) {
					return MR_ERROR;
				}
				o->seg = o->n_seg;
				continue;
			}
		}
		if (page_packet(o) != MR_OK) {
			continue;
		}
		ret = header_packet(o);
		o->pkt_len = 0;
		if (ret < 0) {
			if (o->have_serial) {
				return MR_ERROR;
			}
			/* a picture, or a skeleton: the next stream's */
			heads_free(o);
			o->seg = o->n_seg;
			continue;
		}
		if (!o->have_serial) {
			o->have_serial = true;
			o->serial = media_le32(o->page + 14);
		}
		if (ret > 0) {
			/* sound starts on a page of its own */
			o->seg = o->n_seg;
			o->last_block = 0;
			o->next_gran = o->end_gran = -1;
			o->page_eos = false;
			return MR_OK;
		}
	}
}

/* the last page says how long it is */
static int read_tail(struct ogg_demux *o, const struct media_reader *r)
{
	int64_t from = r->size - (PAGE_MAX + 1024), at, gran = -1;
	uint8_t *b;
	uint32_t n, i;
	int ret;

	if (from < o->data_start) {
		from = o->data_start;
	}
	at = r->size - from;
	if (at <= PAGE_HEAD) {
		return MR_OK;
	}
	n = (uint32_t)at;
	b = malloc(n);
	if (b == NULL) {
		return MR_OK;
	}
	ret = read_at(o, r, from, b, n);
	if (ret == MR_OK) {
		for (i = 0; i + PAGE_HEAD <= n; i++) {
			if (b[i] == 'O' && memcmp(b + i, "OggS", 4) == 0 &&
			    media_le32(b + i + 14) == o->serial &&
			    page_gran(b + i) >= 0) {
				gran = page_gran(b + i);
			}
		}
		if (gran > o->pre_skip) {
			o->info.duration_us = gran_to_us(o, gran - o->pre_skip);
			o->exact = true;
		}
	}
	free(b);
	return ret == MR_WAIT ? MR_WAIT : MR_OK;
}

int ogg_parse_header(struct ogg_demux *o, const struct media_reader *r)
{
	int ret;

	if (!o->have_header) {
		ret = stream_headers(o, r);
		if (ret != MR_OK) {
			return ret == MR_END ? MR_ERROR : ret;
		}
		o->have_header = true;
		o->data_start = o->pos;
	}
	if (!o->tail_done && r->size > 0) {
		ret = read_tail(o, r);
		if (ret != MR_OK) {
			return ret;
		}
		o->tail_done = true;
	}
	o->wanted = o->pos;
	return MR_OK;
}

/* --- going to a place -------------------------------------------------------- */

int64_t ogg_seek(struct ogg_demux *o, int64_t t_us)
{
	/* a tenth of a second before it, for the decoder to settle in */
	int64_t t = t_us - 100000;

	o->n_seg = o->seg = 0;
	o->pkt_len = 0;
	o->pkt_bad = false;
	o->last_block = 0;
	o->next_gran = o->end_gran = -1;
	o->page_eos = false;
	if (t <= 0 || !o->exact || t_us > o->info.duration_us) {
		if (t <= 0 || !o->exact) {
			o->find = FIND_NONE;
			o->pos = o->data_start;
			return 0;
		}
		t = o->info.duration_us - 100000;
		if (t < 0) {
			t = 0;
		}
	}
	o->find_gran = (int64_t)((double)t * o->gran_rate / 1000000.0) +
		o->pre_skip;
	o->find = FIND_AIM;
	o->lo = o->data_start;
	o->hi = -1;
	o->tries = 0;
	return t;
}

/* narrow down to the last page that ends before find_gran */
static int find_place(struct ogg_demux *o, const struct media_reader *r)
{
	double whole = (double)o->info.duration_us * o->gran_rate / 1000000.0 +
		o->pre_skip;

	if (o->hi < 0) {
		o->hi = r->size > 0 ? r->size : o->lo;
	}
	for (;;) {
		uint32_t len;
		int64_t at, gran;
		int ret;

		if (o->find == FIND_AIM) {
			if (o->hi - o->lo < 32768 || o->tries >= 24) {
				o->pos = o->lo;
				o->find = FIND_NONE;
				return MR_OK;
			}
			/* first where it would be at an even rate, and from
			 * then on half way */
			o->at = o->tries == 0 && whole > 0 ?
				o->lo + (int64_t)((double)(o->hi - o->lo) *
						  o->find_gran / whole * 0.98) :
				o->lo + (o->hi - o->lo) / 2;
			o->tries++;
			o->find = FIND_SCAN;
		}
		at = o->at;
		ret = find_page(o, r, &at, o->hi);
		if (ret == MR_WAIT || ret == MR_ERROR) {
			return ret;
		}
		if (ret == MR_OK) {
			ret = page_head(o, r, at, &len);
			if (ret == MR_WAIT || ret == MR_ERROR) {
				return ret;
			}
		}
		if (ret != MR_OK || at >= o->hi) {
			/* no page from there on */
			o->hi = o->lo + (o->hi - o->lo) / 2;
			o->find = FIND_AIM;
			continue;
		}
		if (len == 0) {
			o->at = at + 1;
			continue;
		}
		gran = page_gran(o->page);
		if (gran < 0 || media_le32(o->page + 14) != o->serial) {
			o->at = at + len;
			continue;
		}
		if (gran < o->find_gran) {
			o->lo = at;
		} else {
			/* the page may be long after where it was looked
			 * for: there is none between */
			o->hi = o->at > o->lo ? o->at : o->lo;
			if (o->hi > at) {
				o->hi = at;
			}
		}
		o->find = FIND_AIM;
	}
}

int ogg_next(struct ogg_demux *o, const struct media_reader *r,
	     struct media_packet *pkt)
{
	for (;;) {
		int ret, n;
		int64_t end;

		if (!o->tail_done && r->size > 0) {
			/* a length that was not known at first */
			o->tail_done = read_tail(o, r) != MR_WAIT;
		}
		if (o->find != FIND_NONE) {
			ret = find_place(o, r);
			if (ret != MR_OK) {
				return ret;
			}
		}
		if (o->seg >= o->n_seg) {
			ret = next_page(o, r);
			if (ret != MR_OK) {
				return ret;
			}
			if (!o->have_serial) {
				/* the next stream of a chain goes on where
				 * the last one ended */
				int64_t before = o->last_end_us;
				int64_t chain = o->page_at;

				ret = stream_headers(o, r);
				if (ret == MR_WAIT) {
					/* from its first page again */
					o->pos = chain;
					heads_free(o);
					o->have_serial = false;
					o->page_eos = true;
					o->n_seg = o->seg = 0;
					return ret;
				}
				if (ret != MR_OK) {
					return MR_END;
				}
				o->offset_us = before > (int64_t)FAR_US ?
					(int64_t)FAR_US : before;
				o->changed = true;
				o->exact = false;
				continue;
			}
			page_times(o);
		}
		if (page_packet(o) != MR_OK) {
			continue;
		}
		n = packet_samples(o, o->pkt, o->pkt_len, &o->last_block);
		if (o->next_gran < 0) {
			o->next_gran = 0;
		}
		memset(pkt, 0, sizeof(*pkt));
		pkt->pts_us = o->offset_us +
			gran_to_us(o, o->next_gran - o->pre_skip);
		pkt->dts_us = pkt->pts_us;
		end = o->next_gran + n;
		if (o->page_eos && o->end_gran >= 0 && end > o->end_gran) {
			int64_t cut = end - o->end_gran;

			pkt->end_trim = cut > n ? (uint32_t)n : (uint32_t)cut;
			end = o->end_gran;
		}
		pkt->dur_us = media_rescale(n - (int64_t)pkt->end_trim, 1000000,
					    o->gran_rate);
		o->next_gran += n;
		o->last_end_us = o->offset_us +
			gran_to_us(o, (end > o->next_gran ? o->next_gran :
				       end) - o->pre_skip);
		pkt->offset = o->pkt_at;
		pkt->size = o->pkt_len;
		pkt->data = o->pkt;
		pkt->key = true;
		/* its bytes are the caller's until the next is asked for */
		o->pkt_len = 0;
		if (pkt->size == 0) {
			continue;
		}
		return MR_OK;
	}
}
