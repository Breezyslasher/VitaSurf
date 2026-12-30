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
 * The decoders' common front: PCM, and every audio made stereo.
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <ctype.h>

#include "codec.h"
#include "codec_soft.h"
#include "media_sys.h"
#include "../cdm/cdm_eme.h"

void vita_log(const char *fmt, ...);

/*
 * The times of the units handed to a decoder and not yet given back as
 * pictures (VitaSurf). A decoder gives its pictures in display order, so
 * each takes the earliest time still waiting, or the one it says where
 * that is waiting: the Vita's hardware decoder is given each unit's time
 * and hands back what its picture carries, and if that is not what it
 * was given every picture is due at a time the clock never reaches, the
 * player's queue fills, decoding stops and nothing is shown while the
 * sound plays on; YouTube's player reported itself playing with no
 * picture drawn in build 975's log.
 */
#define VDEC_PENDING 32

struct vdec {
	struct backend_vdec *b;
	struct soft_vdec *soft;		/* or decoded by the processor */
	bool cdm;			/* or inside the Widevine CDM */
	int cdm_mk;
	int64_t pend[VDEC_PENDING];
	int n_pend;
	unsigned fed, given, own_time, lost;
	int64_t dec_us, dec_max_us;	/* in the backend's decode */
	bool told;
	vdec_out_fn out;
	void *out_ctx;
};

static int pend_min(const struct vdec *v)
{
	int i, m = 0;

	for (i = 1; i < v->n_pend; i++) {
		if (v->pend[i] < v->pend[m]) {
			m = i;
		}
	}
	return m;
}

static void pend_drop(struct vdec *v, int i)
{
	v->pend[i] = v->pend[--v->n_pend];
}

/* the picture's time: what the decoder said where that was waiting, else
 * the earliest waiting */
static int64_t pend_take(struct vdec *v, int64_t said)
{
	int i, m;
	int64_t t;

	if (v->n_pend == 0) {
		return said;
	}
	for (i = 0; i < v->n_pend; i++) {
		if (v->pend[i] == said) {
			pend_drop(v, i);
			return said;
		}
	}
	m = pend_min(v);
	t = v->pend[m];
	pend_drop(v, m);
	v->own_time++;
	if (!v->told) {
		v->told = true;
		vita_log("media: the video decoder gave a picture the time "
			 "%d ms where %d ms was waiting; the times it was given "
			 "are used, in display order",
			 (int)(said / 1000), (int)(t / 1000));
	}
	return t;
}

static void vdec_give(void *ctx, const struct media_frame *f)
{
	struct vdec *v = ctx;
	struct media_frame g = *f;

	g.pts_us = pend_take(v, f->pts_us);
	v->given++;
	v->out(v->out_ctx, &g);
}

struct adec {
	struct backend_adec *b;
	struct soft_adec *soft;
	enum media_codec codec;
	int rate, channels, bits;
	int16_t *tmp;		/* the backend's output, before stereo */
};

bool codec_supported(enum media_codec c, int profile, int level,
		     int width, int height)
{
	switch (c) {
	case MC_PCM_S16LE:
	case MC_PCM_U8:
	case MC_PCM_S24LE:
	case MC_PCM_F32LE:
		return true;
	case MC_VP8:
	case MC_VP9:
		return soft_video_supported(c, width, height);
	case MC_OPUS:
	case MC_VORBIS:
		return soft_audio_supported(c);
	case MC_H264:
	case MC_HEVC:
	case MC_AV1:
		return backend_video_supported(c, profile, level, width, height);
	default:
		return backend_audio_supported(c);
	}
}

struct vdec *vdec_open(const struct media_track_info *info, char *why,
		       size_t why_len)
{
	struct vdec *v;

	if (!codec_supported(info->codec, info->h264_profile,
			     info->h264_level, info->width, info->height)) {
		snprintf(why, why_len, "no decoder for this video");
		return NULL;
	}
	v = calloc(1, sizeof(*v));
	if (v == NULL) {
		snprintf(why, why_len, "out of memory");
		return NULL;
	}
	if (info->codec == MC_VP8 || info->codec == MC_VP9) {
		v->soft = soft_vdec_open(info, why, why_len);
	} else {
		v->b = backend_vdec_open(info, why, why_len);
	}
	if (v->b == NULL && v->soft == NULL) {
		free(v);
		return NULL;
	}
	return v;
}

struct vdec *vdec_open_cdm(const struct media_track_info *info, int mk,
			   char *why, size_t why_len)
{
	struct vdec *v;

	if (mk <= 0) {
		snprintf(why, why_len, "no Widevine instance");
		return NULL;
	}
	if (!vita_cdm_video_open(mk, info, why, why_len))
		return NULL;
	v = calloc(1, sizeof(*v));
	if (v == NULL) {
		vita_cdm_video_close(mk);
		snprintf(why, why_len, "out of memory");
		return NULL;
	}
	v->cdm = true;
	v->cdm_mk = mk;
	return v;
}

bool vdec_is_cdm(const struct vdec *v)
{
	return v != NULL && v->cdm;
}

int vdec_decode(struct vdec *v, const uint8_t *data, uint32_t len,
		int64_t pts_us, bool key, vdec_out_fn out, void *ctx)
{
	int ret;

	if (v->cdm)
		return -1;
	if (v->n_pend == VDEC_PENDING) {
		/* the decoder kept units it never gave pictures for: the
		 * earliest waiting is one of them */
		pend_drop(v, pend_min(v));
		v->lost++;
	}
	v->pend[v->n_pend++] = pts_us;
	v->fed++;
	v->out = out;
	v->out_ctx = ctx;
	{
		int64_t t0 = media_now_us();

		ret = v->soft != NULL ?
			soft_vdec_decode(v->soft, data, len, pts_us,
					 vdec_give, v) :
			backend_vdec_decode(v->b, data, len, pts_us, key,
					    vdec_give, v);
		t0 = media_now_us() - t0;
		v->dec_us += t0;
		if (t0 > v->dec_max_us) {
			v->dec_max_us = t0;
		}
	}
	if (ret < 0) {
		/* a unit refused gives no picture */
		int i;

		for (i = v->n_pend - 1; i >= 0; i--) {
			if (v->pend[i] == pts_us) {
				pend_drop(v, i);
				break;
			}
		}
	}
	return ret;
}

static void cdm_emit_frame(struct vdec *v, const struct vita_cdm_frame *f)
{
	struct media_frame m;

	memset(&m, 0, sizeof(m));
	m.yuv[0] = f->data + f->offset[0];
	m.yuv[1] = f->data + f->offset[1];
	m.yuv[2] = f->data + f->offset[2];
	m.stride = (int)f->stride[0];
	m.uv_stride = (int)f->stride[1];
	m.width = f->width;
	m.height = f->height;
	m.pts_us = f->timestamp;
	m.colour.hd = f->height > 576;
	vdec_give(v, &m);
}

int vdec_decode_cdm(struct vdec *v, const uint8_t *data, uint32_t len,
		    int64_t pts_us, bool key, vdec_out_fn out, void *ctx,
		    const struct media_crypt *crypt, const uint8_t *iv,
		    uint8_t iv_size, const uint8_t *subs, uint16_t n_subs)
{
	struct vita_cdm_frame f;
	int ret;

	(void)key;
	if (!v->cdm)
		return -1;
	if (v->n_pend == VDEC_PENDING) {
		pend_drop(v, pend_min(v));
		v->lost++;
	}
	v->pend[v->n_pend++] = pts_us;
	v->fed++;
	v->out = out;
	v->out_ctx = ctx;
	{
		int64_t t0 = media_now_us();

		ret = vita_cdm_video_decode(v->cdm_mk, crypt, data, len,
					    iv, iv_size, subs, n_subs,
					    pts_us, &f);
		t0 = media_now_us() - t0;
		v->dec_us += t0;
		if (t0 > v->dec_max_us)
			v->dec_max_us = t0;
	}
	if (ret == 1) {
		cdm_emit_frame(v, &f);
		vita_cdm_frame_free(&f);
		return 0;
	}
	if (ret == 0)
		return 0;
	{
		int i;

		for (i = v->n_pend - 1; i >= 0; i--) {
			if (v->pend[i] == pts_us) {
				pend_drop(v, i);
				break;
			}
		}
	}
	return -1;
}

void vdec_drain(struct vdec *v, vdec_out_fn out, void *ctx)
{
	v->out = out;
	v->out_ctx = ctx;
	if (v->cdm) {
		for (;;) {
			struct vita_cdm_frame f;
			int r = vita_cdm_video_decode(v->cdm_mk, NULL, NULL,
						      0, NULL, 0, NULL, 0,
						      0, &f);

			if (r != 1)
				break;
			cdm_emit_frame(v, &f);
			vita_cdm_frame_free(&f);
		}
		v->n_pend = 0;
		return;
	}
	if (v->b != NULL) {
		backend_vdec_drain(v->b, vdec_give, v);
	}
	v->n_pend = 0;
}

void vdec_flush(struct vdec *v)
{
	if (v->cdm) {
		vita_cdm_video_reset(v->cdm_mk);
	} else if (v->soft != NULL) {
		soft_vdec_flush(v->soft);
	} else {
		backend_vdec_flush(v->b);
	}
	v->n_pend = 0;
}

void vdec_close(struct vdec *v)
{
	if (v != NULL) {
		/* what the decoder did, for the log (VitaSurf) */
		vita_log("media: the video decoder took %u units and gave %u "
			 "pictures, %u with a time of its own, %u units given "
			 "no picture; a unit took %u us to decode on "
			 "average, %u us at most", v->fed, v->given, v->own_time,
			 v->lost, (unsigned int)(v->fed > 0 ?
				v->dec_us / v->fed : 0),
			 (unsigned int)v->dec_max_us);
		if (v->cdm) {
			vita_cdm_video_close(v->cdm_mk);
		} else if (v->b != NULL) {
			backend_vdec_close(v->b);
		} else {
			soft_vdec_close(v->soft);
		}
		free(v);
	}
}

static bool is_pcm(enum media_codec c)
{
	return c == MC_PCM_S16LE || c == MC_PCM_U8 || c == MC_PCM_S24LE ||
		c == MC_PCM_F32LE;
}

struct adec *adec_open(const struct media_track_info *info, bool adts,
		       char *why, size_t why_len)
{
	struct adec *a;

	if (!codec_supported(info->codec, 0, 0, 0, 0)) {
		snprintf(why, why_len, "no decoder for this audio");
		return NULL;
	}
	a = calloc(1, sizeof(*a));
	if (a == NULL) {
		snprintf(why, why_len, "out of memory");
		return NULL;
	}
	a->codec = info->codec;
	a->rate = info->sample_rate;
	a->channels = info->channels > 0 ? info->channels : 2;
	a->bits = info->bits;
	a->tmp = malloc((size_t)ADEC_MAX_FRAMES * 8 * sizeof(int16_t));
	if (a->tmp == NULL) {
		free(a);
		snprintf(why, why_len, "out of memory");
		return NULL;
	}
	if (!is_pcm(info->codec)) {
		if (soft_audio_supported(info->codec)) {
			a->soft = soft_adec_open(info, why, why_len);
		} else {
			a->b = backend_adec_open(info, adts, why, why_len);
		}
		if (a->b == NULL && a->soft == NULL) {
			free(a->tmp);
			free(a);
			return NULL;
		}
	}
	return a;
}

static int clamp16(int v)
{
	return v > 32767 ? 32767 : (v < -32768 ? -32768 : v);
}

/* n frames of ch channels in tmp, to stereo in out */
static void to_stereo(const int16_t *in, int n, int ch, int16_t *out)
{
	int i;

	if (ch == 2) {
		memcpy(out, in, (size_t)n * 4);
		return;
	}
	for (i = 0; i < n; i++) {
		const int16_t *f = in + (size_t)i * ch;

		if (ch == 1) {
			out[2 * i] = out[2 * i + 1] = f[0];
		} else {
			/* front left and right, with the centre and the
			 * rest at half, as ITU-R BS.775 folds them */
			int l = f[0], r = f[1], c = ch > 2 ? f[2] : 0;
			int sl = ch > 4 ? f[4] : 0, sr = ch > 5 ? f[5] : 0;

			out[2 * i] = (int16_t)clamp16(l + (c * 7) / 10 +
						      (sl * 7) / 10);
			out[2 * i + 1] = (int16_t)clamp16(r + (c * 7) / 10 +
							  (sr * 7) / 10);
		}
	}
}

static int pcm_decode(struct adec *a, const uint8_t *p, uint32_t len,
		      int16_t *tmp)
{
	int ch = a->channels > 8 ? 8 : a->channels;
	int bytes = a->codec == MC_PCM_U8 ? 1 :
		(a->codec == MC_PCM_S16LE ? 2 :
		 (a->codec == MC_PCM_S24LE ? 3 : 4));
	int n = (int)(len / (uint32_t)(bytes * a->channels));
	int i, c;

	if (n > ADEC_MAX_FRAMES) {
		n = ADEC_MAX_FRAMES;
	}
	for (i = 0; i < n; i++) {
		const uint8_t *f = p + (size_t)i * bytes * a->channels;

		for (c = 0; c < ch; c++) {
			const uint8_t *s = f + c * bytes;
			int v;

			switch (a->codec) {
			case MC_PCM_U8:
				v = ((int)s[0] - 128) << 8;
				break;
			case MC_PCM_S16LE:
				v = (int16_t)media_le16(s);
				break;
			case MC_PCM_S24LE:
				v = (int16_t)media_le16(s + 1);
				break;
			default: {
				float x;
				uint32_t u = media_le32(s);

				memcpy(&x, &u, 4);
				v = clamp16((int)(x * 32767.0f));
				break;
			}
			}
			tmp[i * ch + c] = (int16_t)v;
		}
	}
	return n;
}

int adec_decode(struct adec *a, const uint8_t *data, uint32_t len,
		int16_t *out, int *rate)
{
	int n, ch = a->channels;

	if (a->soft != NULL) {
		n = soft_adec_decode(a->soft, data, len, a->tmp,
				     ADEC_MAX_FRAMES, rate, &ch);
	} else if (a->b == NULL) {
		n = pcm_decode(a, data, len, a->tmp);
		if (ch > 8) {
			ch = 8;
		}
		*rate = a->rate;
	} else {
		n = backend_adec_decode(a->b, data, len, a->tmp,
					ADEC_MAX_FRAMES, rate, &ch);
	}
	if (n <= 0) {
		return n;
	}
	to_stereo(a->tmp, n, ch, out);
	return n;
}

void adec_flush(struct adec *a)
{
	if (a->b != NULL) {
		backend_adec_flush(a->b);
	}
	if (a->soft != NULL) {
		soft_adec_flush(a->soft);
	}
}

void adec_close(struct adec *a)
{
	if (a == NULL) {
		return;
	}
	if (a->b != NULL) {
		backend_adec_close(a->b);
	}
	soft_adec_close(a->soft);
	free(a->tmp);
	free(a);
}

/* --- canPlayType -------------------------------------------------------- */

enum media_codec media_codec_from_rfc6381(const char *s, size_t len)
{
	char c[32];
	size_t i;

	while (len > 0 && (*s == ' ' || *s == '\t')) {
		s++;
		len--;
	}
	while (len > 0 && (s[len - 1] == ' ' || s[len - 1] == '\t')) {
		len--;
	}
	if (len == 0 || len >= sizeof(c)) {
		return MC_NONE;
	}
	for (i = 0; i < len; i++) {
		c[i] = (char)tolower((unsigned char)s[i]);
	}
	c[len] = '\0';
	if (strncmp(c, "avc1", 4) == 0 || strncmp(c, "avc3", 4) == 0) {
		return MC_H264;
	}
	if (strcmp(c, "mp4a.40.2") == 0 || strcmp(c, "mp4a.40.5") == 0 ||
	    strcmp(c, "mp4a.40.29") == 0 || strcmp(c, "mp4a.40") == 0 ||
	    strcmp(c, "mp4a.67") == 0 || strcmp(c, "aac") == 0 ||
	    strcmp(c, "mp4a.40.02") == 0 || strcmp(c, "mp4a.40.05") == 0) {
		return MC_AAC;
	}
	if (strcmp(c, "mp4a.69") == 0 || strcmp(c, "mp4a.6b") == 0 ||
	    strcmp(c, "mp3") == 0 || strcmp(c, "mp4a.40.34") == 0) {
		return MC_MP3;
	}
	if (strcmp(c, "opus") == 0) return MC_OPUS;
	if (strcmp(c, "vorbis") == 0) return MC_VORBIS;
	if (strcmp(c, "flac") == 0 || strcmp(c, "flac.") == 0) return MC_FLAC;
	if (strncmp(c, "hev1", 4) == 0 || strncmp(c, "hvc1", 4) == 0) return MC_HEVC;
	if (strcmp(c, "vp8") == 0 || strcmp(c, "vp8.0") == 0) return MC_VP8;
	if (strcmp(c, "vp9") == 0 || strcmp(c, "vp9.0") == 0 ||
	    strncmp(c, "vp09.", 5) == 0) return MC_VP9;
	if (strncmp(c, "av01", 4) == 0) return MC_AV1;
	if (strcmp(c, "1") == 0) return MC_PCM_S16LE;
	return MC_OTHER;
}

/* an avc1.PPCCLL string's profile and level, as RFC 6381 writes them */
static bool avc_profile_ok(const char *s, size_t len)
{
	unsigned int pp = 0, ll = 0;
	char hex[8];

	if (len < 11) {
		/* "avc1" alone says nothing more */
		return true;
	}
	memcpy(hex, s + 5, 2);
	hex[2] = '\0';
	pp = (unsigned int)strtoul(hex, NULL, 16);
	memcpy(hex, s + 9, 2);
	hex[2] = '\0';
	ll = (unsigned int)strtoul(hex, NULL, 16);
	if (pp != 66 && pp != 77 && pp != 88 && pp != 100) {
		return false;
	}
	/* up to level 5.1, which a 1920 by 1088 picture needs at most */
	return ll <= 51;
}

/* a vp09.PP.LL.DD string: profile 0, 4:2:0 at 8 bits, is what is drawn */
static bool vp9_profile_ok(const char *s, size_t len)
{
	if (strncasecmp(s, "vp09.", 5) != 0) {
		return true;
	}
	return len >= 13 && strncmp(s + 5, "00", 2) == 0 && s[7] == '.' &&
		s[10] == '.' && strncmp(s + 11, "08", 2) == 0;
}

int codec_can_play(const char *type, bool mse)
{
	const char *semi = strchr(type, ';');
	size_t tl = semi ? (size_t)(semi - type) : strlen(type);
	const char *codecs = NULL;
	bool mp4 = false, mpeg = false, aac = false, wav = false;
	bool audio_only = false, webm = false, ogg = false, soft = false;
	int any = 0;

	while (tl > 0 && type[tl - 1] == ' ') {
		tl--;
	}
#define IS(t) (tl == sizeof(t) - 1 && strncasecmp(type, t, tl) == 0)
	if (IS("video/mp4") || IS("audio/mp4") || IS("video/x-m4v") ||
	    IS("audio/x-m4a") || IS("video/quicktime")) {
		mp4 = true;
		audio_only = IS("audio/mp4") || IS("audio/x-m4a");
	} else if (IS("audio/mpeg") || IS("audio/mp3") ||
		   IS("audio/x-mp3") || IS("audio/mpeg3")) {
		mpeg = true;
	} else if (IS("audio/aac") || IS("audio/aacp") || IS("audio/x-aac")) {
		aac = true;
	} else if (IS("audio/wav") || IS("audio/x-wav") || IS("audio/wave") ||
		   IS("audio/vnd.wave")) {
		wav = true;
	} else if (IS("video/webm") || IS("audio/webm") ||
		   IS("video/x-matroska") || IS("audio/x-matroska") ||
		   IS("video/matroska") || IS("audio/matroska")) {
		webm = true;
		audio_only = strncasecmp(type, "audio", 5) == 0;
	} else if (IS("audio/ogg") || IS("video/ogg") ||
		   IS("application/ogg")) {
		ogg = true;
		audio_only = true;
	} else {
		return 0;
	}
#undef IS
	if (mse && !mp4) {
		/* Media Source here takes ISO BMFF fragments, and MPEG
		 * audio and ADTS byte streams */
		if (!mpeg && !aac) {
			return 0;
		}
	}
	if (semi != NULL) {
		const char *p = semi + 1;

		while (*p != '\0') {
			while (*p == ' ' || *p == ';') {
				p++;
			}
			if (strncasecmp(p, "codecs=", 7) == 0) {
				codecs = p + 7;
				break;
			}
			p = strchr(p, ';');
			if (p == NULL) {
				break;
			}
		}
	}
	/* the size and rate a player asks about with them, as YouTube
	 * does to find the largest stream a device decodes */
	if (semi != NULL) {
		const char *p = semi;
		long wide = 0, high = 0;

		while ((p = strchr(p, ';')) != NULL) {
			p++;
			while (*p == ' ') {
				p++;
			}
			if (strncasecmp(p, "width=", 6) == 0) {
				wide = strtol(p + 6 + (p[6] == '"'), NULL, 10);
			}
			if (strncasecmp(p, "height=", 7) == 0) {
				high = strtol(p + 7 + (p[7] == '"'), NULL, 10);
			}
			if (strncasecmp(p, "framerate=", 10) == 0 &&
			    strtod(p + 10 + (p[10] == '"'), NULL) > 60.5) {
				return 0;
			}
			if (strncasecmp(p, "channels=", 9) == 0 &&
			    strtol(p + 9 + (p[9] == '"'), NULL, 10) > 8) {
				return 0;
			}
		}
		/* either way up, as the decoder takes them */
		if (wide > 1920 || high > 1920 || (wide > 1088 && high > 1088)) {
			return 0;
		}
	}
	if (codecs == NULL) {
		/* a container alone may hold what cannot be played; Media
		 * Source asks for the codecs of video and audio in MP4 */
		if (mse) {
			return mp4 && !audio_only ? 0 : 2;
		}
		return 1;
	}
	{
		char list[256];
		size_t n = 0;
		char *item, *save = NULL;
		bool quoted = *codecs == '"';

		if (quoted) {
			codecs++;
		}
		while (codecs[n] != '\0' && n < sizeof(list) - 1 &&
		       !(quoted ? codecs[n] == '"' : codecs[n] == ';')) {
			list[n] = codecs[n];
			n++;
		}
		list[n] = '\0';
		for (item = strtok_r(list, ",", &save); item != NULL;
		     item = strtok_r(NULL, ",", &save)) {
			enum media_codec c;
			size_t il;

			while (*item == ' ') {
				item++;
			}
			il = strlen(item);
			c = media_codec_from_rfc6381(item, il);
			any++;
			switch (c) {
			case MC_H264:
				if (!(mp4 || webm) || audio_only ||
				    strncasecmp(type, "video/webm", 10) == 0 ||
				    !avc_profile_ok(item, il) ||
				    !codec_supported(MC_H264, 0, 0, 0, 0))
					return 0;
				break;
			case MC_AAC:
				if (!(mp4 || aac) ||
				    !codec_supported(MC_AAC, 0, 0, 0, 0))
					return 0;
				break;
			case MC_MP3:
				if (!(mp4 || mpeg) ||
				    !codec_supported(MC_MP3, 0, 0, 0, 0))
					return 0;
				break;
			case MC_PCM_S16LE:
				if (!wav)
					return 0;
				break;
			case MC_OPUS:
			case MC_VORBIS:
				/* Media Source has the hardware's codecs
				 * alone, as the player asking has them */
				if (!(webm || ogg || (mp4 && c == MC_OPUS)) ||
				    mse || !codec_supported(c, 0, 0, 0, 0))
					return 0;
				break;
			case MC_VP8:
			case MC_VP9:
				/* these names' case counts, and in MP4 VP9's
				 * is the long one */
				if (!(webm || (mp4 && strncmp(item, "vp09.",
							      5) == 0)) ||
				    strncmp(item, "vp", 2) != 0 || mse ||
				    audio_only || !vp9_profile_ok(item, il) ||
				    !codec_supported(c, 0, 0, 0, 0))
					return 0;
				soft = true;
				break;
			default:
				return 0;
			}
		}
	}
	/* pictures the processor decodes may come too slowly: the hardware's
	 * are the better choice of a player that compares the answers */
	return any > 0 && !soft ? 2 : (mse ? 0 : 1);
}
