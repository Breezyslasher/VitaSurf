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

#define ALIGN(x, a) (((x) + (a) - 1) & ~((a) - 1))
/* the decoder's limit */
#define AVC_MAX_W 1920
#define AVC_MAX_H 1088
/* an access unit, as Annex B, at most */
#define ES_SIZE (2u * 1024 * 1024)
/* how often a decoder that has run out of room is made again with more */
#define AVC_GROW_MAX 3

/* the pictures a decoder still holds at the end of a stream, one a call; in
 * the SDK's library and not in all of its headers */
int sceAvcdecDecodeStop(const SceAvcdecCtrl *decoder,
			SceAvcdecArrayPicture *array_picture);

static bool avc_module;
static int avc_lib_w, avc_lib_h, avc_lib_refs;	/* what the library was set up for */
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
	return true;
}

static void block_free(struct memblock *b)
{
	if (b->uid >= 0) {
		sceKernelFreeMemBlock(b->uid);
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
	bool stopped;			/* its last pictures were taken: it is
					 * made again before it decodes more */
	int max_refs;			/* what it may be made with */
	int grown;
	int last_error;
	unsigned int errors;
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

/* the library is let go of once no decoder is open: one refused may leave it
 * of no use to the next */
static void lib_term(void)
{
	if (avc_lib_w > 0 && avc_open == 0) {
		sceVideodecTermLibrary(SCE_VIDEODEC_TYPE_HW_AVCDEC);
		avc_lib_w = avc_lib_h = avc_lib_refs = 0;
	}
}

static bool lib_init(int w, int h, int refs)
{
	SceVideodecQueryInitInfoHwAvcdec init;
	int ret;

	if (avc_lib_w >= w && avc_lib_h >= h && avc_lib_refs >= refs) {
		return true;
	}
	if (avc_open > 0) {
		vita_log("media: a %dx%d video of %d pictures waits for the "
			 "%dx%d one of %d before it", w, h, refs, avc_lib_w,
			 avc_lib_h, avc_lib_refs);
		return false;
	}
	lib_term();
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
	avc_lib_refs = refs;
	return true;
}

/**
 * Make the decoder, for so many pictures held (VitaSurf). Its working memory
 * is taken again where what it has is too small.
 *
 * \return 0, or an error of the system's, or -1 without one
 */
static int decoder_make(struct backend_vdec *v, int refs)
{
	SceAvcdecQueryDecoderInfo q;
	SceAvcdecDecoderInfo di;
	int ret;

	v->ctrl.handle = 0;
	if (!lib_init(v->w, v->h, refs)) {
		return -1;
	}
	memset(&q, 0, sizeof(q));
	q.horizontal = (uint32_t)v->w;
	q.vertical = (uint32_t)v->h;
	q.numOfRefFrames = (uint32_t)refs;
	memset(&di, 0, sizeof(di));
	ret = sceAvcdecQueryDecoderMemSize(SCE_VIDEODEC_TYPE_HW_AVCDEC, &q, &di);
	if (ret < 0) {
		vita_log("media: the video decoder did not say what %d "
			 "pictures of %dx%d take (0x%08x)", refs, v->w, v->h,
			 (unsigned int)ret);
		lib_term();
		return ret;
	}
	/*
	 * The decoder's working memory, its input and its picture in main
	 * memory,
	 * physically contiguous: given CDRAM, sceAvcdecCreateDecoder
	 * refused it as SCE_AVCDEC_ERROR_INVALID_POINTER (0x80620009),
	 * every YouTube video in build 965's log (VitaSurf).
	 */
	if (v->frame_mem.uid < 0 || v->frame_mem.size < di.frameMemSize) {
		block_free(&v->frame_mem);
		if (!block_alloc_in(&v->frame_mem, di.frameMemSize,
				    "video decoder", true)) {
			lib_term();
			return -1;
		}
	}
	v->ctrl.frameBuf.pBuf = v->frame_mem.base;
	v->ctrl.frameBuf.size = v->frame_mem.size;
	ret = sceAvcdecCreateDecoder(SCE_VIDEODEC_TYPE_HW_AVCDEC, &v->ctrl, &q);
	if (ret < 0) {
		vita_log("media: the video decoder would not open for %dx%d, "
			 "%d pictures (0x%08x), its %u KB in %s",
			 v->w, v->h, refs, (unsigned int)ret,
			 (unsigned int)(v->frame_mem.size / 1024),
			 v->frame_mem.cdram ? "CDRAM" : "main memory");
		v->ctrl.handle = 0;
		lib_term();
		return ret;
	}
	avc_open++;
	v->refs = refs;
	v->sent_config = false;
	v->stopped = false;
	return 0;
}

static void decoder_drop(struct backend_vdec *v)
{
	if (v->ctrl.handle != 0) {
		sceAvcdecDeleteDecoder(&v->ctrl);
		v->ctrl.handle = 0;
		avc_open--;
	}
}

struct backend_vdec *backend_vdec_open(const struct media_track_info *info,
				       char *why, size_t why_len)
{
	struct backend_vdec *v;
	struct h264_sps sps;
	int plan[3], n, i, ret = -1;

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
	n = h264_ref_plan(&sps, plan);
	v->max_refs = H264_VITA_REF_MBS / sps.mbs;
	if (v->max_refs > 16) {
		v->max_refs = 16;
	}
	/* its input and its picture first, which it does without no less */
	if (!block_alloc_in(&v->es, ES_SIZE, "video input", true) ||
	    !block_alloc_in(&v->pic, (uint32_t)(v->pitch * v->h * 4),
			    "video picture", true)) {
		snprintf(why, why_len, "no memory for the video decoder");
		backend_vdec_close(v);
		return NULL;
	}
	for (i = 0; i < n && ret != 0; i++) {
		ret = decoder_make(v, plan[i]);
	}
	if (ret != 0) {
		snprintf(why, why_len, "the video decoder would not open");
		backend_vdec_close(v);
		return NULL;
	}
	vita_log("media: H.264 profile %d level %d, %dx%d%s, %d reference "
		 "frames and %d pictures held of %d, on the hardware decoder "
		 "(%u KB)", sps.profile, sps.level, sps.width, sps.height,
		 sps.interlaced ? ", which may be interlaced" : "",
		 sps.max_ref_frames, v->refs, sps.dpb_frames,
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

/**
 * A picture was refused. A decoder that has run out of room for the pictures
 * it holds gives none again, a key frame or not, as an Apple stream of 5
 * reference frames showed on the console: it is made again with more.
 */
static void decode_refused(struct backend_vdec *v, int err)
{
	int refs = v->refs, more;

	v->errors++;
	if (err != v->last_error || v->errors <= 3) {
		vita_log("media: the video decoder refused a picture (0x%08x), "
			 "%u so far", (unsigned int)err, v->errors);
		v->last_error = err;
	}
	if (err != (int)SCE_AVCDEC_ERROR_OUT_OF_MEMORY ||
	    v->grown >= AVC_GROW_MAX) {
		return;
	}
	v->grown++;
	more = refs + 4 > v->max_refs ? v->max_refs : refs + 4;
	if (more < refs) {
		more = refs;
	}
	decoder_drop(v);
	if (decoder_make(v, more) != 0 &&
	    (more == refs || decoder_make(v, refs) != 0)) {
		vita_log("media: the video decoder could not be made again");
		return;
	}
	vita_log("media: the video decoder holds %d pictures now, %d before",
		 v->refs, refs);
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

	if (v->stopped) {
		backend_vdec_flush(v);
	}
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
		decode_refused(v, ret);
		return -1;
	}
	if (arr.numOfOutput > 0) {
		give_picture(v, &pic, out, ctx);
	}
	return 0;
}

void backend_vdec_drain(struct backend_vdec *v, vdec_out_fn out, void *ctx)
{
	SceAvcdecPicture pic;
	SceAvcdecPicture *list[1];
	SceAvcdecArrayPicture arr;
	int i, ret = 0, n = 0;

	v->sent_config = false;
	if (v->ctrl.handle == 0 || v->stopped) {
		return;
	}
	/* the pictures held to be shown in their order, which the last one or
	 * two of a stream with B-frames were lost with */
	for (i = 0; i < 17; i++) {
		setup_picture(v, &pic, list, &arr);
		ret = sceAvcdecDecodeStop(&v->ctrl, &arr);
		if (ret < 0 || arr.numOfOutput == 0) {
			break;
		}
		give_picture(v, &pic, out, ctx);
		n++;
	}
	v->stopped = true;
	if (n > 0 || ret < 0) {
		vita_log("media: %d pictures the video decoder held at the end "
			 "(0x%08x)", n, (unsigned int)ret);
	}
}

void backend_vdec_flush(struct backend_vdec *v)
{
	/* a seek: the decoder is made again in its own memory, which
	 * drops what it held */
	decoder_drop(v);
	if (decoder_make(v, v->refs) != 0) {
		vita_log("media: the video decoder would not open again after "
			 "a seek");
	}
}

void backend_vdec_close(struct backend_vdec *v)
{
	if (v == NULL) {
		return;
	}
	decoder_drop(v);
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
