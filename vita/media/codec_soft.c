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
 * Opus, Vorbis, VP8 and VP9 on the processor, for WebM and Ogg: the
 * Vita's hardware decodes none of them.
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <vitaav/opus/opus_multistream.h>
#include <vitaav/vorbis/codec.h>
#include <vitaav/vpx/vpx_decoder.h>
#include <vitaav/vpx/vp8dx.h>

#include "codec_soft.h"
#include "ogg.h"

/* --- sound ------------------------------------------------------------------- */

struct soft_adec {
	enum media_codec codec;
	int channels;		/* of the stream */
	int rate;

	OpusMSDecoder *opus;
	int16_t *pcm;		/* Opus, before its channels are in order */

	vorbis_info vi;
	vorbis_comment vc;
	vorbis_dsp_state vd;
	vorbis_block vb;
	bool have_info, have_dsp;
};

/*
 * Where each channel of the order Vorbis and Opus have goes in the order
 * codec.c folds to stereo: left, right, centre, bass, the sides or back
 * left and right, and what is over left out by it.
 */
static const uint8_t order[9][8] = {
	{ 0 }, { 0 }, { 0, 1 },
	{ 0, 2, 1 },
	{ 0, 1, 4, 5 },
	{ 0, 2, 1, 4, 5 },
	{ 0, 2, 1, 4, 5, 3 },
	{ 0, 2, 1, 4, 5, 6, 3 },
	{ 0, 2, 1, 4, 5, 6, 7, 3 }
};
/* how many channels of that order it takes */
static const uint8_t out_channels[9] = { 0, 1, 2, 6, 6, 6, 6, 7, 8 };

bool soft_audio_supported(enum media_codec c)
{
	return c == MC_OPUS || c == MC_VORBIS;
}

static bool opus_open(struct soft_adec *a, const struct media_track_info *info)
{
	const uint8_t *c = info->config;
	unsigned char map[8] = { 0, 1 };
	int streams = 1, coupled, err = 0, i;

	if (info->config_len >= 19 && memcmp(c, "OpusHead", 8) == 0) {
		a->channels = c[9];
		coupled = a->channels == 2;
		if (c[18] == 0) {
			if (a->channels < 1 || a->channels > 2) {
				return false;
			}
		} else {
			if (c[18] != 1 || a->channels < 1 || a->channels > 8 ||
			    info->config_len < 21u + (uint32_t)a->channels) {
				return false;
			}
			streams = c[19];
			coupled = c[20];
			for (i = 0; i < a->channels; i++) {
				map[i] = c[21 + i];
			}
		}
	} else {
		a->channels = info->channels == 1 ? 1 : 2;
		coupled = a->channels == 2;
		c = NULL;
	}
	a->opus = opus_multistream_decoder_create(48000, a->channels, streams,
						  coupled, map, &err);
	if (a->opus == NULL || err != OPUS_OK) {
		return false;
	}
	if (c != NULL) {
		opus_multistream_decoder_ctl(a->opus, OPUS_SET_GAIN(
			(int16_t)media_le16(c + 16)));
	}
	a->rate = 48000;
	if (a->channels > 2) {
		a->pcm = malloc((size_t)5760 * a->channels * sizeof(int16_t));
		return a->pcm != NULL;
	}
	return true;
}

static bool vorbis_open(struct soft_adec *a, const struct media_track_info *info)
{
	const uint8_t *h[3];
	uint32_t n[3];
	int i;

	vorbis_info_init(&a->vi);
	vorbis_comment_init(&a->vc);
	a->have_info = true;
	if (!vorbis_split_config(info->config, info->config_len, h, n)) {
		return false;
	}
	for (i = 0; i < 3; i++) {
		ogg_packet p;

		memset(&p, 0, sizeof(p));
		/* libvorbis only reads it */
		p.packet = (unsigned char *)(uintptr_t)h[i];
		p.bytes = (long)n[i];
		p.b_o_s = i == 0;
		p.packetno = i;
		if (vorbis_synthesis_headerin(&a->vi, &a->vc, &p) != 0) {
			return false;
		}
	}
	if (a->vi.channels < 1 || a->vi.channels > 8 || a->vi.rate < 1) {
		return false;
	}
	if (vorbis_synthesis_init(&a->vd, &a->vi) != 0) {
		return false;
	}
	vorbis_block_init(&a->vd, &a->vb);
	a->have_dsp = true;
	a->channels = a->vi.channels;
	a->rate = (int)a->vi.rate;
	return true;
}

struct soft_adec *soft_adec_open(const struct media_track_info *info,
				 char *why, size_t why_len)
{
	struct soft_adec *a = calloc(1, sizeof(*a));

	if (a == NULL) {
		snprintf(why, why_len, "out of memory");
		return NULL;
	}
	a->codec = info->codec;
	if (!(info->codec == MC_OPUS ? opus_open(a, info) :
	      vorbis_open(a, info))) {
		snprintf(why, why_len, "the %s configuration cannot be used",
			 info->codec == MC_OPUS ? "Opus" : "Vorbis");
		soft_adec_close(a);
		return NULL;
	}
	return a;
}

static int16_t to16(float x)
{
	x *= 32768.0f;
	/* a broken stream's may be no number */
	if (!(x < 32767.0f)) {
		return x >= 32767.0f ? 32767 : 0;
	}
	return x < -32768.0f ? -32768 : (int16_t)(x < 0 ? x - 0.5f : x + 0.5f);
}

static int opus_packet(struct soft_adec *a, const uint8_t *data, uint32_t len,
		       int16_t *out, int max_frames)
{
	int n, i, c, och = out_channels[a->channels];
	int16_t *to = a->channels > 2 ? a->pcm : out;

	n = opus_multistream_decode(a->opus, data, (opus_int32)len, to,
				    max_frames < 5760 ? max_frames : 5760, 0);
	if (n < 0) {
		return -1;
	}
	if (to != out) {
		memset(out, 0, (size_t)n * och * sizeof(*out));
		for (i = 0; i < n; i++) {
			for (c = 0; c < a->channels; c++) {
				out[i * och + order[a->channels][c]] =
					to[i * a->channels + c];
			}
		}
	}
	return n;
}

static int vorbis_packet(struct soft_adec *a, const uint8_t *data,
			 uint32_t len, int16_t *out, int max_frames)
{
	int n, total = 0, i, c, och = out_channels[a->channels];
	ogg_packet p;
	float **pcm;

	memset(&p, 0, sizeof(p));
	p.packet = (unsigned char *)(uintptr_t)data;
	p.bytes = (long)len;
	p.granulepos = -1;
	if (vorbis_synthesis(&a->vb, &p) != 0 ||
	    vorbis_synthesis_blockin(&a->vd, &a->vb) != 0) {
		return -1;
	}
	if (a->channels > 2) {
		memset(out, 0, (size_t)max_frames * och * sizeof(*out));
	}
	while ((n = vorbis_synthesis_pcmout(&a->vd, &pcm)) > 0) {
		int take = n < max_frames - total ? n : max_frames - total;

		for (c = 0; c < a->channels; c++) {
			int16_t *o = out + (size_t)total * och +
				order[a->channels][c];
			const float *in = pcm[c];

			for (i = 0; i < take; i++) {
				o[i * och] = to16(in[i]);
			}
		}
		total += take;
		vorbis_synthesis_read(&a->vd, n);
	}
	return total;
}

int soft_adec_decode(struct soft_adec *a, const uint8_t *data, uint32_t len,
		     int16_t *out, int max_frames, int *rate, int *channels)
{
	*rate = a->rate;
	*channels = out_channels[a->channels];
	if (len == 0) {
		return 0;
	}
	return a->codec == MC_OPUS ?
		opus_packet(a, data, len, out, max_frames) :
		vorbis_packet(a, data, len, out, max_frames);
}

void soft_adec_flush(struct soft_adec *a)
{
	if (a->opus != NULL) {
		opus_multistream_decoder_ctl(a->opus, OPUS_RESET_STATE);
	}
	if (a->have_dsp) {
		vorbis_synthesis_restart(&a->vd);
	}
}

void soft_adec_close(struct soft_adec *a)
{
	if (a == NULL) {
		return;
	}
	if (a->opus != NULL) {
		opus_multistream_decoder_destroy(a->opus);
	}
	if (a->have_dsp) {
		vorbis_block_clear(&a->vb);
		vorbis_dsp_clear(&a->vd);
	}
	if (a->have_info) {
		vorbis_comment_clear(&a->vc);
		vorbis_info_clear(&a->vi);
	}
	free(a->pcm);
	free(a);
}

/* --- pictures ------------------------------------------------------------------ */

struct soft_vdec {
	vpx_codec_ctx_t ctx;
	enum media_codec codec;
};

bool soft_video_supported(enum media_codec c, int width, int height)
{
	if (c != MC_VP8 && c != MC_VP9) {
		return false;
	}
	return width <= 1920 && height <= 1920 &&
		width * height <= SOFT_MAX_PIXELS;
}

struct soft_vdec *soft_vdec_open(const struct media_track_info *info,
				 char *why, size_t why_len)
{
	struct soft_vdec *v = calloc(1, sizeof(*v));
	vpx_codec_dec_cfg_t cfg;

	if (v == NULL) {
		snprintf(why, why_len, "out of memory");
		return NULL;
	}
	v->codec = info->codec;
	memset(&cfg, 0, sizeof(cfg));
	cfg.threads = 1;
	cfg.w = (unsigned int)info->width;
	cfg.h = (unsigned int)info->height;
	if (vpx_codec_dec_init(&v->ctx, info->codec == MC_VP8 ?
			       vpx_codec_vp8_dx() : vpx_codec_vp9_dx(),
			       &cfg, 0) != VPX_CODEC_OK) {
		snprintf(why, why_len, "the %s decoder would not open",
			 info->codec == MC_VP8 ? "VP8" : "VP9");
		free(v);
		return NULL;
	}
	return v;
}

int soft_vdec_decode(struct soft_vdec *v, const uint8_t *data, uint32_t len,
		     int64_t pts_us, vdec_out_fn out, void *ctx)
{
	vpx_codec_iter_t it = NULL;
	vpx_codec_stream_info_t si;
	vpx_image_t *img;

	/* a stream may grow past what its container said, and what a
	 * picture takes is asked for before it is decoded */
	memset(&si, 0, sizeof(si));
	si.sz = sizeof(si);
	if (vpx_codec_peek_stream_info(v->codec == MC_VP8 ? vpx_codec_vp8_dx() :
				       vpx_codec_vp9_dx(), data, len, &si) ==
	    VPX_CODEC_OK && si.w > 0 && si.h > 0 &&
	    (si.w > 1920 || si.h > 1920 || si.w * si.h > SOFT_MAX_PIXELS)) {
		return -1;
	}
	if (vpx_codec_decode(&v->ctx, data, len, NULL, 0) != VPX_CODEC_OK) {
		return -1;
	}
	while ((img = vpx_codec_get_frame(&v->ctx, &it)) != NULL) {
		struct media_frame f;

		if (img->fmt != VPX_IMG_FMT_I420 || img->d_w == 0 ||
		    img->d_h == 0) {
			continue;
		}
		memset(&f, 0, sizeof(f));
		f.yuv[0] = img->planes[0];
		f.yuv[1] = img->planes[1];
		f.yuv[2] = img->planes[2];
		f.stride = img->stride[0];
		f.uv_stride = img->stride[1];
		f.colour.full = img->range == VPX_CR_FULL_RANGE;
		/* as Chrome guesses where the stream does not say */
		f.colour.hd = img->cs == VPX_CS_BT_709 ||
			img->cs == VPX_CS_BT_2020 ||
			(img->cs == VPX_CS_UNKNOWN && v->codec == MC_VP9 &&
			 img->d_h >= 720);
		f.width = (int)img->d_w;
		f.height = (int)img->d_h;
		f.pts_us = pts_us;
		out(ctx, &f);
	}
	return 0;
}

void soft_vdec_flush(struct soft_vdec *v)
{
	/* the next picture given is a key one, which starts afresh */
	(void)v;
}

void soft_vdec_close(struct soft_vdec *v)
{
	if (v != NULL) {
		vpx_codec_destroy(&v->ctx);
		free(v);
	}
}
