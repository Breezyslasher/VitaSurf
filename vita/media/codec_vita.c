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
 * The Vita's decoders: H.264 on SceAvcdec, which reads an Annex B
 * access unit and gives the picture in RGBA, and AAC and MP3 on
 * SceAudiodec, which give 16-bit PCM. The video decoder's working
 * memory and its pictures must be physically contiguous, so they are
 * memory blocks of their own; each failure is logged with the system's
 * code, as this is the part the native harness cannot run.
 */

#ifdef __vita__

#include <malloc.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <psp2/kernel/sysmem.h>
#include <psp2/sysmodule.h>
#include <psp2/videodec.h>
#include <psp2/audiodec.h>

#include "codec.h"
#include "h264.h"
#include "audio_demux.h"
#include "media_sys.h"
#include "vita_platform.h"
#include "../vproc/vproc.h"

#define ALIGN(x, a) (((x) + (a) - 1) & ~((a) - 1))
/* the decoder's limit */
#define AVC_MAX_W 1920
#define AVC_MAX_H 1088
/* an access unit, as Annex B, at most */
#define ES_SIZE (2u * 1024 * 1024)

static bool avc_module;
static int avc_lib_w, avc_lib_h;	/* what the library was set up for */
static int avc_open;			/* decoders open */
static bool adec_lib_aac, adec_lib_mp3;

struct memblock {
	SceUID uid;
	void *base;
	uint32_t size;
	bool cdram;	/* video memory, or main memory if not */
};

static bool block_alloc_in(struct memblock *b, uint32_t size,
			   const char *what, bool main_first)
{
	int k;

	/* CDRAM needs 256 KB granules, main memory, physically
	 * contiguous, 1 MB ones */
	b->uid = -1;
	for (k = 0; k < 2 && b->uid < 0; k++) {
		bool cdram = (k == 0) != main_first;

		b->size = ALIGN(size, cdram ? 256u * 1024 : 1024u * 1024);
		b->uid = sceKernelAllocMemBlock(what, cdram ?
				SCE_KERNEL_MEMBLOCK_TYPE_USER_CDRAM_RW :
				SCE_KERNEL_MEMBLOCK_TYPE_USER_MAIN_PHYCONT_NC_RW,
				b->size, NULL);
		b->cdram = cdram;
	}
	if (b->uid < 0) {
		vita_log("media: no %u KB for the %s (0x%08x)",
			 (unsigned int)(size / 1024), what,
			 (unsigned int)b->uid);
		return false;
	}
	if (sceKernelGetMemBlockBase(b->uid, &b->base) < 0) {
		sceKernelFreeMemBlock(b->uid);
		b->uid = -1;
		return false;
	}
	vproc_maps_changed();
	return true;
}

static void block_free(struct memblock *b)
{
	if (b->uid >= 0) {
		sceKernelFreeMemBlock(b->uid);
		vproc_maps_changed();
	}
	b->uid = -1;
	b->base = NULL;
}

static bool load_module(void)
{
	int ret;

	if (avc_module) {
		return true;
	}
	ret = sceSysmoduleLoadModule(SCE_SYSMODULE_AVCDEC);
	if (ret < 0) {
		vita_log("media: the decoder module would not load (0x%08x)",
			 (unsigned int)ret);
		return false;
	}
	avc_module = true;
	return true;
}

/* --- video ---------------------------------------------------------- */

struct backend_vdec {
	SceAvcdecCtrl ctrl;
	struct memblock frame_mem;	/* the decoder's own */
	struct memblock es;
	struct memblock pic;		/* the picture it writes */
	int w, h;			/* aligned to 16 */
	int pitch;			/* pixels */
	int show_w, show_h;
	int length_size;
	int refs;
	const uint8_t *config;
	uint8_t *config_copy;
	uint32_t config_len;
	bool sent_config;
	bool logged;
};

bool backend_video_supported(enum media_codec c, int profile, int level,
			     int width, int height)
{
	(void)level;
	if (c != MC_H264) {
		return false;
	}
	/* Baseline, Main and High at 8 bits 4:2:0; Hi10 and 4:2:2 are
	 * refused when the SPS is read */
	if (profile != 0 && profile != 66 && profile != 77 && profile != 100 &&
	    profile != 88) {
		return false;
	}
	/* a phone's upright video is as many pixels, the other way up; what
	 * the decoder will not open it says so of (backend_vdec_open) */
	return (width <= AVC_MAX_W && height <= AVC_MAX_H) ||
		(width <= AVC_MAX_H && height <= AVC_MAX_W);
}

static bool lib_init(int w, int h, int refs)
{
	SceVideodecQueryInitInfoHwAvcdec init;
	int ret;

	if (avc_lib_w >= w && avc_lib_h >= h) {
		return true;
	}
	if (avc_open > 0) {
		vita_log("media: a %dx%d video waits for the %dx%d one before it",
			 w, h, avc_lib_w, avc_lib_h);
		return false;
	}
	if (avc_lib_w > 0) {
		sceVideodecTermLibrary(SCE_VIDEODEC_TYPE_HW_AVCDEC);
		avc_lib_w = avc_lib_h = 0;
	}
	memset(&init, 0, sizeof(init));
	init.size = sizeof(init);
	init.horizontal = (uint32_t)w;
	init.vertical = (uint32_t)h;
	init.numOfRefFrames = (uint32_t)refs;
	init.numOfStreams = 1;
	ret = sceVideodecInitLibrary(SCE_VIDEODEC_TYPE_HW_AVCDEC, &init);
	if (ret < 0) {
		vita_log("media: the video decoder library would not start for "
			 "%dx%d with %d reference frames (0x%08x)", w, h, refs,
			 (unsigned int)ret);
		return false;
	}
	avc_lib_w = w;
	avc_lib_h = h;
	return true;
}

struct backend_vdec *backend_vdec_open(const struct media_track_info *info,
				       char *why, size_t why_len)
{
	struct backend_vdec *v;
	struct h264_sps sps;
	SceAvcdecQueryDecoderInfo q;
	SceAvcdecDecoderInfo di;
	int refs, ret;

	if (!h264_avcc_sps(info->config, info->config_len, &sps)) {
		snprintf(why, why_len, "the H.264 configuration is unreadable");
		return NULL;
	}
	if (sps.chroma_format != 1 || sps.bit_depth != 8) {
		snprintf(why, why_len, "H.264 at %d bits, chroma format %d",
			 sps.bit_depth, sps.chroma_format);
		return NULL;
	}
	if (!load_module()) {
		snprintf(why, why_len, "the decoder module would not load");
		return NULL;
	}
	v = calloc(1, sizeof(*v));
	if (v == NULL) {
		return NULL;
	}
	v->frame_mem.uid = v->es.uid = v->pic.uid = -1;
	v->w = ALIGN(sps.width, 16);
	v->h = ALIGN(sps.height, 16);
	v->pitch = v->w;
	v->show_w = sps.width;
	v->show_h = sps.height;
	refs = sps.max_ref_frames < 1 ? 1 :
		(sps.max_ref_frames > 16 ? 16 : sps.max_ref_frames);
	v->refs = refs;
	v->length_size = h264_avcc_length_size(info->config, info->config_len);
	v->config_copy = malloc(info->config_len);
	if (v->config_copy == NULL) {
		free(v);
		snprintf(why, why_len, "out of memory");
		return NULL;
	}
	memcpy(v->config_copy, info->config, info->config_len);
	v->config = v->config_copy;
	v->config_len = info->config_len;
	if (!lib_init(v->w, v->h, refs)) {
		snprintf(why, why_len, "the video decoder would not start");
		free(v->config_copy);
		free(v);
		return NULL;
	}
	memset(&q, 0, sizeof(q));
	q.horizontal = (uint32_t)v->w;
	q.vertical = (uint32_t)v->h;
	q.numOfRefFrames = (uint32_t)refs;
	memset(&di, 0, sizeof(di));
	ret = sceAvcdecQueryDecoderMemSize(SCE_VIDEODEC_TYPE_HW_AVCDEC, &q, &di);
	/*
	 * The decoder's working memory, its input and its picture in main
	 * memory,
	 * physically contiguous: given CDRAM, sceAvcdecCreateDecoder
	 * refused it as SCE_AVCDEC_ERROR_INVALID_POINTER (0x80620009),
	 * every YouTube video in build 965's log (VitaSurf).
	 */
	if (ret < 0 ||
	    !block_alloc_in(&v->frame_mem, di.frameMemSize, "video decoder",
			    true) ||
	    !block_alloc_in(&v->es, ES_SIZE, "video input", true) ||
	    !block_alloc_in(&v->pic, (uint32_t)(v->pitch * v->h * 4),
			    "video picture", true)) {
		vita_log("media: video decoder memory (0x%08x, %u KB)",
			 (unsigned int)ret, (unsigned int)(di.frameMemSize / 1024));
		snprintf(why, why_len, "no memory for the video decoder");
		backend_vdec_close(v);
		return NULL;
	}
	v->ctrl.frameBuf.pBuf = v->frame_mem.base;
	v->ctrl.frameBuf.size = v->frame_mem.size;
	ret = sceAvcdecCreateDecoder(SCE_VIDEODEC_TYPE_HW_AVCDEC, &v->ctrl, &q);
	if (ret < 0) {
		vita_log("media: the video decoder would not open for %dx%d, "
			 "%d reference frames (0x%08x), its %u KB in %s",
			 v->w, v->h, refs, (unsigned int)ret,
			 (unsigned int)(v->frame_mem.size / 1024),
			 v->frame_mem.cdram ? "CDRAM" : "main memory");
		snprintf(why, why_len, "the video decoder would not open");
		v->ctrl.handle = 0;
		backend_vdec_close(v);
		return NULL;
	}
	avc_open++;
	vita_log("media: H.264 profile %d level %d, %dx%d, %d reference "
		 "frames, on the hardware decoder (%u KB)", sps.profile,
		 sps.level, sps.width, sps.height, refs,
		 (unsigned int)(v->frame_mem.size / 1024));
	return v;
}

static void give_picture(struct backend_vdec *v, SceAvcdecPicture *pic,
			 vdec_out_fn out, void *ctx)
{
	struct media_frame f;
	int crop_l = (int)pic->frame.frameCropLeftOffset;
	int crop_t = (int)pic->frame.frameCropTopOffset;
	int w = (int)pic->frame.horizontalSize;
	int h = (int)pic->frame.verticalSize;

	memset(&f, 0, sizeof(f));
	if (w <= 0 || h <= 0) {
		w = v->show_w;
		h = v->show_h;
	} else {
		w -= crop_l + (int)pic->frame.frameCropRightOffset;
		h -= crop_t + (int)pic->frame.frameCropBottomOffset;
	}
	if (w <= 0 || w > v->w || h <= 0 || h > v->h) {
		w = v->show_w;
		h = v->show_h;
		crop_l = crop_t = 0;
	}
	f.stride = v->pitch * 4;
	f.rgba = (const uint8_t *)v->pic.base + (size_t)crop_t * f.stride +
		(size_t)crop_l * 4;
	f.width = w;
	f.height = h;
	f.pts_us = (int64_t)(((uint64_t)pic->info.pts.upper << 32) |
			     pic->info.pts.lower);
	out(ctx, &f);
}

static void setup_picture(struct backend_vdec *v, SceAvcdecPicture *pic,
			  SceAvcdecPicture **list, SceAvcdecArrayPicture *arr)
{
	memset(pic, 0, sizeof(*pic));
	pic->size = sizeof(*pic);
	pic->frame.pixelType = SCE_AVCDEC_PIXELFORMAT_RGBA8888;
	pic->frame.framePitch = (uint32_t)v->pitch;
	pic->frame.frameWidth = (uint32_t)v->w;
	pic->frame.frameHeight = (uint32_t)v->h;
	pic->frame.pPicture[0] = v->pic.base;
	list[0] = pic;
	memset(arr, 0, sizeof(*arr));
	arr->numOfElm = 1;
	arr->pPicture = list;
}

int backend_vdec_decode(struct backend_vdec *v, const uint8_t *data,
			uint32_t len, int64_t pts_us, bool key,
			vdec_out_fn out, void *ctx)
{
	SceAvcdecAu au;
	SceAvcdecPicture pic;
	SceAvcdecPicture *list[1];
	SceAvcdecArrayPicture arr;
	uint8_t *es = v->es.base;
	uint32_t n = 0, m;
	int ret;

	if (v->ctrl.handle == 0) {
		return -1;
	}
	if (key || !v->sent_config) {
		n = h264_avcc_to_annexb(v->config, v->config_len, es, ES_SIZE);
		v->sent_config = true;
	}
	m = h264_au_to_annexb(data, len, v->length_size, es + n, ES_SIZE - n);
	if (m == 0) {
		return -1;
	}
	memset(&au, 0, sizeof(au));
	au.es.pBuf = es;
	au.es.size = n + m;
	au.pts.upper = (uint32_t)((uint64_t)pts_us >> 32);
	au.pts.lower = (uint32_t)pts_us;
	au.dts.upper = 0xffffffffu;
	au.dts.lower = 0xffffffffu;
	setup_picture(v, &pic, list, &arr);
	ret = sceAvcdecDecode(&v->ctrl, &au, &arr);
	if (ret < 0) {
		if (!v->logged) {
			vita_log("media: the video decoder refused a picture "
				 "(0x%08x)", (unsigned int)ret);
			v->logged = true;
		}
		return -1;
	}
	if (arr.numOfOutput > 0) {
		give_picture(v, &pic, out, ctx);
	}
	return 0;
}

void backend_vdec_drain(struct backend_vdec *v, vdec_out_fn out, void *ctx)
{
	/* the SDK's headers do not all have sceAvcdecDecodeStop, which
	 * gives the pictures held for reordering: without it the last
	 * one or two of a stream with B-frames are not shown */
	(void)out;
	(void)ctx;
	v->sent_config = false;
}

void backend_vdec_flush(struct backend_vdec *v)
{
	SceAvcdecQueryDecoderInfo q;
	int ret;

	/* a seek: the decoder is made again in its own memory, which
	 * drops what it held */
	if (v->ctrl.handle != 0) {
		sceAvcdecDeleteDecoder(&v->ctrl);
		v->ctrl.handle = 0;
	}
	memset(&q, 0, sizeof(q));
	q.horizontal = (uint32_t)v->w;
	q.vertical = (uint32_t)v->h;
	q.numOfRefFrames = (uint32_t)v->refs;
	v->ctrl.frameBuf.pBuf = v->frame_mem.base;
	v->ctrl.frameBuf.size = v->frame_mem.size;
	ret = sceAvcdecCreateDecoder(SCE_VIDEODEC_TYPE_HW_AVCDEC, &v->ctrl, &q);
	if (ret < 0) {
		vita_log("media: the video decoder would not open again after "
			 "a seek (0x%08x)", (unsigned int)ret);
		v->ctrl.handle = 0;
		avc_open--;
	}
	v->sent_config = false;
}

void backend_vdec_close(struct backend_vdec *v)
{
	if (v == NULL) {
		return;
	}
	if (v->ctrl.handle != 0) {
		sceAvcdecDeleteDecoder(&v->ctrl);
		avc_open--;
	}
	block_free(&v->frame_mem);
	block_free(&v->es);
	block_free(&v->pic);
	free(v->config_copy);
	free(v);
}

/* --- audio ------------------------------------------------------------- */

struct backend_adec {
	SceAudiodecCtrl ctrl;
	SceAudiodecInfo info;
	uint32_t type;
	uint8_t *es;
	int16_t *pcm;
	bool adts;		/* packets carry their own header */
	int aac_object;
	int core_rate;		/* AAC: the rate in the ADTS header */
	int rate;		/* what comes out */
	int channels;
	bool logged;
};

bool backend_audio_supported(enum media_codec c)
{
	return c == MC_AAC || c == MC_MP3;
}

static bool adec_lib(uint32_t type)
{
	SceAudiodecInitParam p;
	bool *done = type == SCE_AUDIODEC_TYPE_AAC ? &adec_lib_aac : &adec_lib_mp3;
	SceUInt32 streams;
	int ret;

	if (*done) {
		return true;
	}
	/*
	 * As many streams as the library has: a page may hold several sounds
	 * ready beside what it plays. Of four, YouTube's video had one and
	 * the sounds of its voice search the rest, the last of them refused.
	 */
	for (streams = 8; ; streams /= 2) {
		memset(&p, 0, sizeof(p));
		if (type == SCE_AUDIODEC_TYPE_AAC) {
			p.aac.size = sizeof(p.aac);
			p.aac.totalStreams = streams;
		} else {
			p.mp3.size = sizeof(p.mp3);
			p.mp3.totalStreams = streams;
		}
		ret = sceAudiodecInitLibrary(type, &p);
		if (ret >= 0 || streams <= 2) {
			break;
		}
	}
	if (ret < 0) {
		vita_log("media: the %s decoder library would not start "
			 "(0x%08x)", type == SCE_AUDIODEC_TYPE_AAC ? "AAC" : "MP3",
			 (unsigned int)ret);
		return false;
	}
	*done = true;
	return true;
}

struct backend_adec *backend_adec_open(const struct media_track_info *info,
				       bool adts, char *why, size_t why_len)
{
	struct backend_adec *a;
	int ret;

	(void)load_module();
	a = calloc(1, sizeof(*a));
	if (a == NULL) {
		return NULL;
	}
	a->type = info->codec == MC_AAC ? SCE_AUDIODEC_TYPE_AAC :
		SCE_AUDIODEC_TYPE_MP3;
	a->adts = adts;
	a->aac_object = info->sbr ? 2 : (info->aac_object > 0 ?
					 info->aac_object : 2);
	a->channels = info->channels > 0 ? info->channels : 2;
	if (a->channels > 2) {
		/* the decoder's limit: SCE_AUDIODEC_AAC_MAX_CH_IN_DECODER */
		snprintf(why, why_len, "%d-channel sound", a->channels);
		free(a);
		return NULL;
	}
	a->rate = info->sample_rate;
	a->core_rate = info->sbr ? info->sample_rate / 2 : info->sample_rate;
	if (!adec_lib(a->type)) {
		snprintf(why, why_len, "the sound decoder would not start");
		free(a);
		return NULL;
	}
	memset(&a->info, 0, sizeof(a->info));
	if (a->type == SCE_AUDIODEC_TYPE_AAC) {
		a->info.aac.size = sizeof(a->info.aac);
		a->info.aac.isAdts = 1;
		a->info.aac.ch = (SceUInt32)a->channels;
		a->info.aac.samplingRate = (SceUInt32)a->core_rate;
		a->info.aac.isSbr = info->sbr ? 1 : 0;
	} else {
		a->info.mp3.size = sizeof(a->info.mp3);
		a->info.mp3.ch = (SceUInt32)a->channels;
		a->info.mp3.version = a->rate >= 32000 ? 3 :
			(a->rate >= 16000 ? 2 : 0);
	}
	a->ctrl.size = sizeof(a->ctrl);
	a->ctrl.wordLength = SCE_AUDIODEC_WORD_LENGTH_16BITS;
	a->ctrl.pInfo = &a->info;
	ret = sceAudiodecCreateDecoder(&a->ctrl, a->type);
	if (ret < 0) {
		vita_log("media: the %s decoder would not open, %d Hz, %d "
			 "channels (0x%08x)",
			 a->type == SCE_AUDIODEC_TYPE_AAC ? "AAC" : "MP3",
			 a->rate, a->channels, (unsigned int)ret);
		snprintf(why, why_len, "the sound decoder would not open");
		free(a);
		return NULL;
	}
	a->es = memalign(SCE_AUDIODEC_ALIGNMENT_SIZE,
			 SCE_AUDIODEC_ROUND_UP(a->ctrl.maxEsSize + 16));
	a->pcm = memalign(SCE_AUDIODEC_ALIGNMENT_SIZE,
			  SCE_AUDIODEC_ROUND_UP(a->ctrl.maxPcmSize));
	if (a->es == NULL || a->pcm == NULL) {
		snprintf(why, why_len, "out of memory");
		backend_adec_close(a);
		return NULL;
	}
	a->ctrl.pEs = a->es;
	a->ctrl.pPcm = a->pcm;
	return a;
}

int backend_adec_decode(struct backend_adec *a, const uint8_t *data,
			uint32_t len, int16_t *out, int max_frames,
			int *rate, int *channels)
{
	uint32_t n = 0;
	int ret, frames;

	if (a->type == SCE_AUDIODEC_TYPE_AAC && !a->adts) {
		if (len + 7 > a->ctrl.maxEsSize) {
			return -1;
		}
		audio_adts_header(a->es, a->aac_object, a->core_rate,
				  a->channels, len);
		n = 7;
	} else if (len > a->ctrl.maxEsSize) {
		return -1;
	}
	memcpy(a->es + n, data, len);
	a->ctrl.inputEsSize = 0;
	a->ctrl.outputPcmSize = 0;
	ret = sceAudiodecDecode(&a->ctrl);
	if (ret < 0) {
		if (!a->logged) {
			vita_log("media: the sound decoder refused a frame "
				 "(0x%08x)", (unsigned int)ret);
			a->logged = true;
		}
		return -1;
	}
	*channels = a->channels;
	frames = (int)(a->ctrl.outputPcmSize / (2u * (uint32_t)a->channels));
	if (frames > max_frames) {
		frames = max_frames;
	}
	/* HE-AAC comes out at twice the core rate */
	*rate = a->rate;
	memcpy(out, a->pcm, (size_t)frames * 2 * a->channels);
	return frames;
}

void backend_adec_flush(struct backend_adec *a)
{
	sceAudiodecClearContext(&a->ctrl);
}

void backend_adec_close(struct backend_adec *a)
{
	if (a == NULL) {
		return;
	}
	if (a->ctrl.handle != 0) {
		sceAudiodecDeleteDecoder(&a->ctrl);
	}
	free(a->es);
	free(a->pcm);
	free(a);
}

#endif
