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
 * MPEG audio, ADTS and WAV: frames one after another. MPEG audio's
 * length and seeking come from a Xing, Info or VBRI header where the
 * first frame has one, else from its bit rate; ADTS's from the frames
 * read so far.
 */

#include <stdlib.h>
#include <string.h>

#include "audio_demux.h"

#define RESYNC_WINDOW 4096
#define WAV_PACKET_FRAMES 4096

struct audio_demux {
	enum audio_format fmt;
	struct media_track_info info;
	bool have_header;
	int64_t wanted;
	int64_t start;		/* the first frame, after any tag */
	int64_t pos;		/* the next frame */
	int64_t end;		/* the end of the audio, or -1 */
	int64_t samples;	/* samples before pos */
	int samples_per_frame;

	/* MPEG audio */
	uint32_t xing_frames;
	uint32_t xing_bytes;
	uint8_t toc[100];
	bool have_toc;
	int bitrate;		/* of the first frame, in bits a second */

	/* ADTS: what the frames read so far average */
	uint64_t bytes_seen;
	uint32_t frames_seen;

	/* WAV */
	int block_align;
};

/* --- MPEG audio frame headers ------------------------------------------ */

struct mpa {
	int version;		/* 1, 2, or 25 for 2.5 */
	int layer;
	int bitrate;		/* kbit/s */
	int rate;
	int channels;
	int len;		/* the frame's bytes */
	int samples;
};

static const short mpa_br[2][3][16] = {
	{ /* MPEG 1 */
		{ 0, 32, 64, 96, 128, 160, 192, 224, 256, 288, 320, 352, 384, 416, 448, 0 },
		{ 0, 32, 48, 56, 64, 80, 96, 112, 128, 160, 192, 224, 256, 320, 384, 0 },
		{ 0, 32, 40, 48, 56, 64, 80, 96, 112, 128, 160, 192, 224, 256, 320, 0 }
	},
	{ /* MPEG 2 and 2.5 */
		{ 0, 32, 48, 56, 64, 80, 96, 112, 128, 144, 160, 176, 192, 224, 256, 0 },
		{ 0, 8, 16, 24, 32, 40, 48, 56, 64, 80, 96, 112, 128, 144, 160, 0 },
		{ 0, 8, 16, 24, 32, 40, 48, 56, 64, 80, 96, 112, 128, 144, 160, 0 }
	}
};

static const int mpa_rates[3] = { 44100, 48000, 32000 };

static bool mpa_header(const uint8_t *p, struct mpa *h)
{
	int v, layer, bri, sri, pad;

	if (p[0] != 0xff || (p[1] & 0xe0) != 0xe0) {
		return false;
	}
	v = (p[1] >> 3) & 3;
	layer = (p[1] >> 1) & 3;
	bri = (p[2] >> 4) & 15;
	sri = (p[2] >> 2) & 3;
	pad = (p[2] >> 1) & 1;
	if (v == 1 || layer == 0 || bri == 0 || bri == 15 || sri == 3) {
		return false;
	}
	h->version = v == 3 ? 1 : (v == 2 ? 2 : 25);
	h->layer = 4 - layer;
	h->bitrate = mpa_br[h->version == 1 ? 0 : 1][h->layer - 1][bri];
	h->rate = mpa_rates[sri] / (h->version == 1 ? 1 : (h->version == 2 ? 2 : 4));
	h->channels = ((p[3] >> 6) & 3) == 3 ? 1 : 2;
	if (h->layer == 1) {
		h->len = (12 * h->bitrate * 1000 / h->rate + pad) * 4;
		h->samples = 384;
	} else if (h->layer == 2 || h->version == 1) {
		h->len = 144 * h->bitrate * 1000 / h->rate + pad;
		h->samples = 1152;
	} else {
		h->len = 72 * h->bitrate * 1000 / h->rate + pad;
		h->samples = 576;
	}
	return h->len >= 4;
}

/* --- ADTS frame headers -------------------------------------------------- */

static const int adts_rates[16] = {
	96000, 88200, 64000, 48000, 44100, 32000, 24000, 22050,
	16000, 12000, 11025, 8000, 7350, 0, 0, 0
};

struct adts {
	int object;
	int rate;
	int channels;
	int len;
	int blocks;
	int hlen;
};

static bool adts_header(const uint8_t *p, struct adts *h)
{
	if (p[0] != 0xff || (p[1] & 0xf6) != 0xf0) {
		return false;
	}
	h->object = ((p[2] >> 6) & 3) + 1;
	h->rate = adts_rates[(p[2] >> 2) & 15];
	h->channels = ((p[2] & 1) << 2) | ((p[3] >> 6) & 3);
	h->len = ((p[3] & 3) << 11) | (p[4] << 3) | (p[5] >> 5);
	h->blocks = (p[6] & 3) + 1;
	h->hlen = (p[1] & 1) ? 7 : 9;
	return h->rate != 0 && h->len >= h->hlen;
}

void audio_adts_header(uint8_t out[7], int aac_object, int sample_rate,
		       int channels, uint32_t len)
{
	int i, sri = 4;
	uint32_t total = len + 7;
	int profile = aac_object >= 1 && aac_object <= 4 ? aac_object - 1 : 1;

	for (i = 0; i < 13; i++) {
		if (adts_rates[i] == sample_rate) {
			sri = i;
			break;
		}
	}
	if (channels < 0 || channels > 7) {
		channels = 2;
	}
	out[0] = 0xff;
	out[1] = 0xf1;
	out[2] = (uint8_t)((profile << 6) | (sri << 2) | ((channels >> 2) & 1));
	out[3] = (uint8_t)(((channels & 3) << 6) | ((total >> 11) & 3));
	out[4] = (uint8_t)((total >> 3) & 0xff);
	out[5] = (uint8_t)(((total & 7) << 5) | 0x1f);
	out[6] = 0xfc;
}

enum audio_format audio_demux_sniff(const uint8_t *p, uint32_t len)
{
	struct mpa m;
	struct adts a;

	if (len >= 3 && memcmp(p, "ID3", 3) == 0) {
		return AF_MP3;
	}
	if (len >= 12 && memcmp(p, "RIFF", 4) == 0 &&
	    memcmp(p + 8, "WAVE", 4) == 0) {
		return AF_WAV;
	}
	if (len >= 7 && adts_header(p, &a)) {
		return AF_ADTS;
	}
	if (len >= 4 && mpa_header(p, &m)) {
		/* the HTML standard's sniffing asks for a second frame
		 * where the first says it ends */
		if ((uint32_t)m.len + 4 > len ||
		    mpa_header(p + m.len, &m)) {
			return AF_MP3;
		}
	}
	return AF_NONE;
}

struct audio_demux *audio_demux_open(enum audio_format fmt)
{
	struct audio_demux *a = calloc(1, sizeof(*a));

	if (a != NULL) {
		a->fmt = fmt;
		a->end = -1;
		a->wanted = -1;
		a->info.kind = MK_AUDIO;
		a->info.duration_us = -1;
	}
	return a;
}

void audio_demux_close(struct audio_demux *a)
{
	free(a);
}

const struct media_track_info *audio_demux_track(const struct audio_demux *a)
{
	return &a->info;
}

int64_t audio_demux_wanted_offset(const struct audio_demux *a)
{
	return a->wanted;
}

/* read up to len bytes at off: as many as there are before the end */
static int read_upto(const struct media_reader *r, int64_t off, uint8_t *buf,
		     uint32_t *len)
{
	if (r->size >= 0) {
		if (off >= r->size) {
			return MR_END;
		}
		if (off + *len > r->size) {
			*len = (uint32_t)(r->size - off);
		}
	}
	return r->read(r->ctx, off, buf, *len);
}

/* find the next MPEG audio frame from a->pos with another after it, or
 * the end of the resource after it */
static int mpa_sync(struct audio_demux *a, const struct media_reader *r,
		    struct mpa *out)
{
	uint8_t buf[RESYNC_WINDOW + 4];
	int tries;

	for (tries = 0; tries < 256; tries++) {
		uint32_t n = sizeof(buf), i;
		bool moved = false;
		int ret;

		a->wanted = a->pos;
		ret = read_upto(r, a->pos, buf, &n);
		if (ret != MR_OK) {
			return ret;
		}
		if (n < 4) {
			return MR_END;
		}
		for (i = 0; i + 4 <= n; i++) {
			struct mpa h, h2;

			if (!mpa_header(buf + i, &h) ||
			    (a->info.sample_rate != 0 &&
			     h.rate != a->info.sample_rate)) {
				continue;
			}
			if (i + (uint32_t)h.len + 4 <= n) {
				if (!mpa_header(buf + i + h.len, &h2) ||
				    h2.rate != h.rate || h2.layer != h.layer) {
					continue;
				}
			} else if (i > 0) {
				/* read again from it, to see the next */
				a->pos += i;
				moved = true;
				break;
			}
			/* a second frame after it, or the resource ends
			 * before there could be one */
			a->pos += i;
			*out = h;
			return MR_OK;
		}
		if (moved) {
			continue;
		}
		if (r->size >= 0 && a->pos + n >= r->size) {
			return MR_END;
		}
		a->pos += n - 3;
	}
	return MR_ERROR;
}

static void mpa_xing(struct audio_demux *a, const uint8_t *f, uint32_t n,
		     const struct mpa *h)
{
	uint32_t side = h->version == 1 ? (h->channels == 1 ? 17 : 32) :
		(h->channels == 1 ? 9 : 17);
	uint32_t o = 4 + side;

	if (o + 8 <= n && (memcmp(f + o, "Xing", 4) == 0 ||
			   memcmp(f + o, "Info", 4) == 0)) {
		uint32_t flags = media_be32(f + o + 4);

		o += 8;
		if ((flags & 1) && o + 4 <= n) {
			a->xing_frames = media_be32(f + o);
			o += 4;
		}
		if ((flags & 2) && o + 4 <= n) {
			a->xing_bytes = media_be32(f + o);
			o += 4;
		}
		if ((flags & 4) && o + 100 <= n) {
			memcpy(a->toc, f + o, 100);
			a->have_toc = true;
		}
		/* the frame holding the header is no audio */
		a->start += h->len;
		a->pos = a->start;
		return;
	}
	o = 4 + 32;
	if (o + 18 <= n && memcmp(f + o, "VBRI", 4) == 0) {
		a->xing_bytes = media_be32(f + o + 10);
		a->xing_frames = media_be32(f + o + 14);
		a->start += h->len;
		a->pos = a->start;
	}
}

static int parse_mp3(struct audio_demux *a, const struct media_reader *r)
{
	uint8_t head[10];
	uint8_t frame[2048];
	uint32_t n;
	struct mpa h;
	int ret;

	if (a->start == 0 && a->pos == 0) {
		a->wanted = 0;
		n = sizeof(head);
		ret = read_upto(r, 0, head, &n);
		if (ret != MR_OK) {
			return ret == MR_END ? MR_ERROR : ret;
		}
		if (n == 10 && memcmp(head, "ID3", 3) == 0) {
			uint32_t size = ((uint32_t)(head[6] & 0x7f) << 21) |
				((uint32_t)(head[7] & 0x7f) << 14) |
				((uint32_t)(head[8] & 0x7f) << 7) |
				(uint32_t)(head[9] & 0x7f);

			a->pos = 10 + size + ((head[5] & 0x10) ? 10 : 0);
		}
		a->start = -1;
	}
	ret = mpa_sync(a, r, &h);
	if (ret != MR_OK) {
		return ret == MR_END ? MR_ERROR : ret;
	}
	a->start = a->pos;
	n = (uint32_t)h.len < sizeof(frame) ? (uint32_t)h.len : sizeof(frame);
	ret = read_upto(r, a->pos, frame, &n);
	if (ret != MR_OK) {
		return ret == MR_END ? MR_ERROR : ret;
	}
	a->info.codec = h.layer == 3 ? MC_MP3 : MC_OTHER;
	a->info.sample_rate = h.rate;
	a->info.channels = h.channels;
	a->samples_per_frame = h.samples;
	a->bitrate = h.bitrate * 1000;
	mpa_xing(a, frame, n, &h);
	if (a->xing_frames != 0) {
		a->info.duration_us = media_rescale((int64_t)a->xing_frames *
						    h.samples, 1000000, h.rate);
	} else if (r->size > 0 && a->bitrate > 0) {
		a->info.duration_us = media_rescale((r->size - a->start) * 8,
						    1000000, a->bitrate);
	}
	return MR_OK;
}

static int parse_adts(struct audio_demux *a, const struct media_reader *r)
{
	uint8_t buf[RESYNC_WINDOW];
	uint32_t n = sizeof(buf), i;
	int ret;

	a->wanted = 0;
	ret = read_upto(r, 0, buf, &n);
	if (ret != MR_OK) {
		return ret == MR_END ? MR_ERROR : ret;
	}
	if (n >= 10 && memcmp(buf, "ID3", 3) == 0) {
		a->pos = 10 + (((uint32_t)(buf[6] & 0x7f) << 21) |
			       ((uint32_t)(buf[7] & 0x7f) << 14) |
			       ((uint32_t)(buf[8] & 0x7f) << 7) |
			       (uint32_t)(buf[9] & 0x7f));
		n = sizeof(buf);
		a->wanted = a->pos;
		ret = read_upto(r, a->pos, buf, &n);
		if (ret != MR_OK) {
			return ret == MR_END ? MR_ERROR : ret;
		}
	}
	for (i = 0; i + 7 <= n; i++) {
		struct adts h;

		if (adts_header(buf + i, &h)) {
			a->pos += i;
			a->start = a->pos;
			a->info.codec = MC_AAC;
			a->info.aac_object = h.object;
			a->info.sample_rate = h.rate;
			a->info.channels = h.channels > 0 ? h.channels : 2;
			a->samples_per_frame = 1024 * h.blocks;
			if (r->size > 0) {
				a->info.duration_us = media_rescale(
					(r->size - a->start) * 1024 / h.len,
					1000000, h.rate);
			}
			return MR_OK;
		}
	}
	return MR_ERROR;
}

static int parse_wav(struct audio_demux *a, const struct media_reader *r)
{
	uint8_t h[64];
	int64_t off = 12;
	int fmt = 0, guard;

	a->wanted = 0;
	if (r->read(r->ctx, 0, h, 12) != MR_OK) {
		return MR_WAIT;
	}
	if (memcmp(h, "RIFF", 4) != 0 || memcmp(h + 8, "WAVE", 4) != 0) {
		return MR_ERROR;
	}
	for (guard = 0; guard < 64; guard++) {
		uint32_t size;
		int ret;

		a->wanted = off;
		ret = r->read(r->ctx, off, h, 8);
		if (ret != MR_OK) {
			return ret == MR_END ? MR_ERROR : ret;
		}
		size = media_le32(h + 4);
		if (memcmp(h, "fmt ", 4) == 0) {
			uint32_t n = size < 40 ? size : 40;

			if (n < 16) {
				return MR_ERROR;
			}
			ret = r->read(r->ctx, off + 8, h, n);
			if (ret != MR_OK) {
				return ret == MR_END ? MR_ERROR : ret;
			}
			fmt = media_le16(h);
			a->info.channels = media_le16(h + 2);
			a->info.sample_rate = (int)media_le32(h + 4);
			a->block_align = media_le16(h + 12);
			a->info.bits = media_le16(h + 14);
			if (fmt == 0xfffe && n >= 26) {
				fmt = media_le16(h + 24);
			}
		} else if (memcmp(h, "data", 4) == 0) {
			if (fmt == 0 || a->block_align == 0 ||
			    a->info.channels == 0 || a->info.sample_rate == 0) {
				return MR_ERROR;
			}
			if (fmt == 1 && a->info.bits == 16) {
				a->info.codec = MC_PCM_S16LE;
			} else if (fmt == 1 && a->info.bits == 8) {
				a->info.codec = MC_PCM_U8;
			} else if (fmt == 1 && a->info.bits == 24) {
				a->info.codec = MC_PCM_S24LE;
			} else if (fmt == 3 && a->info.bits == 32) {
				a->info.codec = MC_PCM_F32LE;
			} else {
				a->info.codec = MC_OTHER;
			}
			a->start = off + 8;
			a->pos = a->start;
			a->end = a->start + size;
			if (r->size >= 0 && (a->end > r->size || size == 0 ||
					     size == 0xffffffffu)) {
				a->end = r->size;
			}
			if (a->end > a->start) {
				a->info.duration_us = media_rescale(
					(a->end - a->start) / a->block_align,
					1000000, a->info.sample_rate);
			}
			return MR_OK;
		}
		off += 8 + size + (size & 1);
	}
	return MR_ERROR;
}

int audio_demux_parse_header(struct audio_demux *a,
			     const struct media_reader *r)
{
	int ret;

	if (a->have_header) {
		return MR_OK;
	}
	switch (a->fmt) {
	case AF_MP3:
		ret = parse_mp3(a, r);
		break;
	case AF_ADTS:
		ret = parse_adts(a, r);
		break;
	case AF_WAV:
		ret = parse_wav(a, r);
		break;
	default:
		ret = MR_ERROR;
		break;
	}
	if (ret == MR_OK) {
		a->have_header = true;
		a->wanted = -1;
		a->samples = 0;
	}
	return ret;
}

int audio_demux_next(struct audio_demux *a, const struct media_reader *r,
		     struct media_packet *pkt)
{
	int ret;

	if (!a->have_header) {
		return MR_ERROR;
	}
	if (a->fmt == AF_WAV) {
		int64_t left = (a->end >= 0 ? a->end :
				(r->size >= 0 ? r->size : INT64_MAX)) - a->pos;
		int64_t want = (int64_t)WAV_PACKET_FRAMES * a->block_align;

		if (left < a->block_align) {
			return MR_END;
		}
		if (want > left) {
			want = left - left % a->block_align;
		}
		pkt->offset = a->pos;
		pkt->size = (uint32_t)want;
		pkt->pts_us = pkt->dts_us = media_rescale(a->samples, 1000000,
						      a->info.sample_rate);
		pkt->dur_us = media_rescale(want / a->block_align, 1000000,
					    a->info.sample_rate);
		pkt->key = true;
		a->pos += want;
		a->samples += want / a->block_align;
		return MR_OK;
	}
	if (a->fmt == AF_ADTS) {
		uint8_t h[9];
		struct adts ah;

		if (r->size >= 0 && a->pos + 7 > r->size) {
			return MR_END;
		}
		a->wanted = a->pos;
		ret = r->read(r->ctx, a->pos, h, 7);
		if (ret != MR_OK) {
			return ret;
		}
		if (!adts_header(h, &ah)) {
			/* lost: look for the next frame */
			uint8_t buf[RESYNC_WINDOW];
			uint32_t n = sizeof(buf), i;

			ret = read_upto(r, a->pos + 1, buf, &n);
			if (ret != MR_OK) {
				return ret;
			}
			for (i = 0; i + 7 <= n; i++) {
				if (adts_header(buf + i, &ah)) {
					break;
				}
			}
			a->pos += 1 + i;
			if (i + 7 > n) {
				return MR_WAIT;
			}
		}
		if (r->size >= 0 && a->pos + ah.len > r->size) {
			return MR_END;
		}
		pkt->offset = a->pos;
		pkt->size = (uint32_t)ah.len;
		pkt->pts_us = pkt->dts_us = media_rescale(a->samples, 1000000,
						      ah.rate);
		pkt->dur_us = media_rescale(1024 * ah.blocks, 1000000, ah.rate);
		pkt->key = true;
		a->pos += ah.len;
		a->samples += 1024 * ah.blocks;
		a->bytes_seen += (uint64_t)ah.len;
		a->frames_seen++;
		if (r->size > 0 && (a->frames_seen & 63) == 0) {
			a->info.duration_us = media_rescale(
				(r->size - a->start) * 1024 * a->frames_seen /
				(int64_t)a->bytes_seen, 1000000, ah.rate);
		}
		return MR_OK;
	}
	{
		struct mpa h;
		uint8_t b[4];

		if (r->size >= 0 && a->pos + 4 > r->size) {
			return MR_END;
		}
		a->wanted = a->pos;
		ret = r->read(r->ctx, a->pos, b, 4);
		if (ret != MR_OK) {
			return ret;
		}
		if (!mpa_header(b, &h) || h.rate != a->info.sample_rate) {
			ret = mpa_sync(a, r, &h);
			if (ret != MR_OK) {
				return ret;
			}
		}
		if (r->size >= 0 && a->pos + h.len > r->size) {
			/* a frame cut short at the end */
			return MR_END;
		}
		pkt->offset = a->pos;
		pkt->size = (uint32_t)h.len;
		pkt->pts_us = pkt->dts_us = media_rescale(a->samples, 1000000,
						      h.rate);
		pkt->dur_us = media_rescale(h.samples, 1000000, h.rate);
		pkt->key = true;
		a->pos += h.len;
		a->samples += h.samples;
		return MR_OK;
	}
}

bool audio_demux_duration_exact(const struct audio_demux *a)
{
	return a->fmt == AF_WAV || (a->fmt == AF_MP3 && a->xing_frames != 0);
}

int64_t audio_demux_seek(struct audio_demux *a, int64_t t_us,
			 const struct media_reader *r)
{
	int64_t dur = a->info.duration_us;
	int64_t size;

	(void)r;
	if (t_us <= 0) {
		a->pos = a->start;
		a->samples = 0;
		return 0;
	}
	if (a->fmt == AF_WAV) {
		int64_t frame = media_rescale(t_us, a->info.sample_rate, 1000000);

		a->pos = a->start + frame * a->block_align;
		if (a->end >= 0 && a->pos > a->end) {
			a->pos = a->end;
			frame = (a->end - a->start) / a->block_align;
		}
		a->samples = frame;
		return media_rescale(frame, 1000000, a->info.sample_rate);
	}
	size = a->end >= 0 ? a->end : r->size;
	if (dur <= 0 || size <= a->start) {
		return -1;
	}
	if (t_us > dur) {
		t_us = dur;
	}
	if (a->fmt == AF_MP3 && a->have_toc) {
		/* the Xing table: the byte position, in 256ths, of each
		 * hundredth of the time */
		double pct = (double)t_us * 100.0 / (double)dur;
		int i = (int)pct;
		double fa, fb, fx;
		int64_t bytes = a->xing_bytes ? (int64_t)a->xing_bytes :
			size - a->start;

		if (i > 99) i = 99;
		fa = a->toc[i];
		fb = i < 99 ? a->toc[i + 1] : 256.0;
		fx = fa + (fb - fa) * (pct - i);
		a->pos = a->start + (int64_t)(fx / 256.0 * (double)bytes);
	} else {
		a->pos = a->start + (int64_t)((double)(size - a->start) *
					      (double)t_us / (double)dur);
	}
	/* the frame at that place, counted as the time asked for: the
	 * next read looks for it */
	a->samples = media_rescale(t_us, a->info.sample_rate, 1000000);
	return t_us;
}
