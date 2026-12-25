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
 * The test harness's decoders, on libavcodec. Nothing of this goes into
 * the Vita build, whose decoders are the system's (codec_vita.c); it
 * lets the player, its timing and the page's media element be tested
 * natively with real pictures and sound.
 */

#ifndef __vita__

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include <libavcodec/avcodec.h>
#include <libavutil/channel_layout.h>
#include <libavutil/frame.h>

#include "codec.h"

struct backend_vdec {
	AVCodecContext *ctx;
	AVPacket *pkt;
	AVFrame *frame;
	uint8_t *rgba;
	size_t rgba_size;
};

struct backend_adec {
	AVCodecContext *ctx;
	AVPacket *pkt;
	AVFrame *frame;
};

static enum AVCodecID av_id(enum media_codec c)
{
	switch (c) {
	case MC_H264: return AV_CODEC_ID_H264;
	case MC_AAC: return AV_CODEC_ID_AAC;
	case MC_MP3: return AV_CODEC_ID_MP3;
	default: return AV_CODEC_ID_NONE;
	}
}

bool backend_video_supported(enum media_codec c, int profile, int level,
			     int width, int height)
{
	(void)profile;
	(void)level;
	if (c != MC_H264) {
		return false;
	}
	/* as the Vita's decoder: up to 1920x1088, either way up */
	return (width <= 1920 && height <= 1088) ||
		(width <= 1088 && height <= 1920);
}

bool backend_audio_supported(enum media_codec c)
{
	return c == MC_AAC || c == MC_MP3;
}

static AVCodecContext *open_ctx(const struct media_track_info *info,
				bool with_config, char *why, size_t why_len)
{
	const AVCodec *codec = avcodec_find_decoder(av_id(info->codec));
	AVCodecContext *ctx;

	if (codec == NULL) {
		snprintf(why, why_len, "libavcodec has no such decoder");
		return NULL;
	}
	ctx = avcodec_alloc_context3(codec);
	if (ctx == NULL) {
		snprintf(why, why_len, "out of memory");
		return NULL;
	}
	if (with_config && info->config != NULL && info->config_len > 0) {
		ctx->extradata = av_mallocz(info->config_len +
					    AV_INPUT_BUFFER_PADDING_SIZE);
		if (ctx->extradata != NULL) {
			memcpy(ctx->extradata, info->config, info->config_len);
			ctx->extradata_size = (int)info->config_len;
		}
	}
	if (info->kind == MK_AUDIO) {
		ctx->sample_rate = info->sample_rate;
		av_channel_layout_default(&ctx->ch_layout,
					  info->channels > 0 ? info->channels : 2);
	}
	ctx->thread_count = 1;
	if (avcodec_open2(ctx, codec, NULL) < 0) {
		snprintf(why, why_len, "libavcodec would not open it");
		avcodec_free_context(&ctx);
		return NULL;
	}
	return ctx;
}

struct backend_vdec *backend_vdec_open(const struct media_track_info *info,
				       char *why, size_t why_len)
{
	struct backend_vdec *v = calloc(1, sizeof(*v));

	if (v == NULL) {
		return NULL;
	}
	v->ctx = open_ctx(info, true, why, why_len);
	v->pkt = av_packet_alloc();
	v->frame = av_frame_alloc();
	if (v->ctx == NULL || v->pkt == NULL || v->frame == NULL) {
		backend_vdec_close(v);
		return NULL;
	}
	return v;
}

static uint8_t clip8(int v)
{
	return (uint8_t)(v < 0 ? 0 : (v > 255 ? 255 : v));
}

/* YUV 4:2:0 to RGBA, BT.601 or BT.709 in limited range, as a picture's
 * height suggests when its stream says nothing */
static void yuv_to_rgba(const AVFrame *f, uint8_t *out, int stride)
{
	int x, y;
	bool hd = f->colorspace == AVCOL_SPC_BT709 ||
		(f->colorspace == AVCOL_SPC_UNSPECIFIED && f->height > 576);
	int crv = hd ? 459 : 409, cbu = hd ? 541 : 516;
	int cgu = hd ? 55 : 100, cgv = hd ? 136 : 208;

	for (y = 0; y < f->height; y++) {
		const uint8_t *py = f->data[0] + (size_t)y * f->linesize[0];
		const uint8_t *pu = f->data[1] + (size_t)(y / 2) * f->linesize[1];
		const uint8_t *pv = f->data[2] + (size_t)(y / 2) * f->linesize[2];
		uint8_t *o = out + (size_t)y * stride;

		for (x = 0; x < f->width; x++) {
			int c = 298 * (py[x] - 16);
			int d = pu[x / 2] - 128, e = pv[x / 2] - 128;

			o[4 * x] = clip8((c + crv * e + 128) >> 8);
			o[4 * x + 1] = clip8((c - cgu * d - cgv * e + 128) >> 8);
			o[4 * x + 2] = clip8((c + cbu * d + 128) >> 8);
			o[4 * x + 3] = 255;
		}
	}
}

static void give_frames(struct backend_vdec *v, vdec_out_fn out, void *cbctx)
{
	while (avcodec_receive_frame(v->ctx, v->frame) == 0) {
		struct media_frame mf;
		size_t need;

		memset(&mf, 0, sizeof(mf));
		if (v->frame->format != AV_PIX_FMT_YUV420P &&
		    v->frame->format != AV_PIX_FMT_YUVJ420P) {
			av_frame_unref(v->frame);
			continue;
		}
		need = (size_t)v->frame->width * v->frame->height * 4;
		if (need > v->rgba_size) {
			free(v->rgba);
			v->rgba = malloc(need);
			v->rgba_size = v->rgba ? need : 0;
		}
		if (v->rgba != NULL) {
			yuv_to_rgba(v->frame, v->rgba, v->frame->width * 4);
			mf.rgba = v->rgba;
			mf.stride = v->frame->width * 4;
			mf.width = v->frame->width;
			mf.height = v->frame->height;
			mf.pts_us = v->frame->best_effort_timestamp !=
				AV_NOPTS_VALUE ? v->frame->best_effort_timestamp :
				v->frame->pts;
			/* a decoder that hands back times of its own, as the
			 * Vita's may (VitaSurf): VITASURF_VDEC_OWN_TIMES makes
			 * every picture's time far past the stream's, to check
			 * that codec.c takes the times it gave instead */
			if (getenv("VITASURF_VDEC_OWN_TIMES") != NULL) {
				mf.pts_us = mf.pts_us * 1000 + 4000000000LL;
			}
			out(cbctx, &mf);
		}
		av_frame_unref(v->frame);
	}
}

int backend_vdec_decode(struct backend_vdec *v, const uint8_t *data,
			uint32_t len, int64_t pts_us, bool key,
			vdec_out_fn out, void *ctx)
{
	int ret;
	/* a decoder slower than real time, to check that the player
	 * catches up (VitaSurf): VITASURF_VDEC_DELAY_US a unit */
	const char *slow = getenv("VITASURF_VDEC_DELAY_US");

	if (slow != NULL && atoi(slow) > 0) {
		usleep((useconds_t)atoi(slow));
	}
	if (av_new_packet(v->pkt, (int)len) < 0) {
		return -1;
	}
	memcpy(v->pkt->data, data, len);
	v->pkt->pts = pts_us;
	v->pkt->dts = AV_NOPTS_VALUE;
	if (key) {
		v->pkt->flags |= AV_PKT_FLAG_KEY;
	}
	ret = avcodec_send_packet(v->ctx, v->pkt);
	av_packet_unref(v->pkt);
	give_frames(v, out, ctx);
	return ret < 0 && ret != AVERROR(EAGAIN) ? -1 : 0;
}

void backend_vdec_drain(struct backend_vdec *v, vdec_out_fn out, void *ctx)
{
	avcodec_send_packet(v->ctx, NULL);
	give_frames(v, out, ctx);
	avcodec_flush_buffers(v->ctx);
}

void backend_vdec_flush(struct backend_vdec *v)
{
	avcodec_flush_buffers(v->ctx);
}

void backend_vdec_close(struct backend_vdec *v)
{
	if (v == NULL) {
		return;
	}
	avcodec_free_context(&v->ctx);
	av_packet_free(&v->pkt);
	av_frame_free(&v->frame);
	free(v->rgba);
	free(v);
}

struct backend_adec *backend_adec_open(const struct media_track_info *info,
				       bool adts, char *why, size_t why_len)
{
	struct backend_adec *a = calloc(1, sizeof(*a));

	if (a == NULL) {
		return NULL;
	}
	a->ctx = open_ctx(info, !adts, why, why_len);
	a->pkt = av_packet_alloc();
	a->frame = av_frame_alloc();
	if (a->ctx == NULL || a->pkt == NULL || a->frame == NULL) {
		backend_adec_close(a);
		return NULL;
	}
	return a;
}

static float rdf(const uint8_t *p, size_t i)
{
	float x;

	memcpy(&x, p + i * 4, 4);
	return x;
}

static int16_t rds(const uint8_t *p, size_t i)
{
	int16_t x;

	memcpy(&x, p + i * 2, 2);
	return x;
}

static int16_t f2s(float x)
{
	int v = (int)(x * 32767.0f);

	return (int16_t)(v > 32767 ? 32767 : (v < -32768 ? -32768 : v));
}

int backend_adec_decode(struct backend_adec *a, const uint8_t *data,
			uint32_t len, int16_t *out, int max_frames,
			int *rate, int *channels)
{
	int total = 0;

	if (av_new_packet(a->pkt, (int)len) < 0) {
		return -1;
	}
	memcpy(a->pkt->data, data, len);
	if (avcodec_send_packet(a->ctx, a->pkt) < 0) {
		av_packet_unref(a->pkt);
		return -1;
	}
	av_packet_unref(a->pkt);
	while (avcodec_receive_frame(a->ctx, a->frame) == 0) {
		int ch = a->frame->ch_layout.nb_channels;
		int n = a->frame->nb_samples, i, c;

		if (ch > 8) ch = 8;
		if (total + n > max_frames) n = max_frames - total;
		*rate = a->frame->sample_rate;
		*channels = ch;
		for (i = 0; i < n; i++) {
			for (c = 0; c < ch; c++) {
				int16_t s;

				switch (a->frame->format) {
				case AV_SAMPLE_FMT_FLTP:
					s = f2s(rdf(a->frame->extended_data[c],
						    (size_t)i));
					break;
				case AV_SAMPLE_FMT_FLT:
					s = f2s(rdf(a->frame->data[0],
						    (size_t)i * ch + c));
					break;
				case AV_SAMPLE_FMT_S16P:
					s = rds(a->frame->extended_data[c],
						(size_t)i);
					break;
				case AV_SAMPLE_FMT_S16:
					s = rds(a->frame->data[0],
						(size_t)i * ch + c);
					break;
				default:
					s = 0;
					break;
				}
				out[(size_t)(total + i) * ch + c] = s;
			}
		}
		total += n;
		av_frame_unref(a->frame);
	}
	return total;
}

void backend_adec_flush(struct backend_adec *a)
{
	avcodec_flush_buffers(a->ctx);
}

void backend_adec_close(struct backend_adec *a)
{
	if (a == NULL) {
		return;
	}
	avcodec_free_context(&a->ctx);
	av_packet_free(&a->pkt);
	av_frame_free(&a->frame);
	free(a);
}

#endif
