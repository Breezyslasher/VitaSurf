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
 * Decoders. On the Vita H.264, AAC and MP3 go to the system's hardware
 * decoders (SceAvcdec, SceAudiodec); natively, for the test harness,
 * to libavcodec. PCM is converted here on both, and Opus, Vorbis, VP8
 * and VP9 are decoded by the processor on both (codec_soft.c).
 *
 * A video decoder gives pictures as RGBA, red first in memory, or as
 * its three planes, with their presentation times; an audio decoder gives 16-bit stereo at
 * the stream's own rate, which the mixer resamples.
 */

#ifndef VITASURF_MEDIA_CODEC_H
#define VITASURF_MEDIA_CODEC_H

#include "media.h"
#include "yuv.h"

/** A decoded picture: the decoder's own memory, read before the next call. */
struct media_frame {
	const uint8_t *rgba;	/**< or NULL, and the planes are given */
	const uint8_t *yuv[3];	/**< 4:2:0 */
	struct yuv_colour colour;
	int stride;		/**< bytes between rows, luma's in planes */
	int uv_stride;
	int width, height;	/**< what is shown, cropped */
	int64_t pts_us;
};

typedef void (*vdec_out_fn)(void *ctx, const struct media_frame *f);

struct vdec;
struct adec;

/**
 * canPlayType's answer for a MIME type with any codecs parameter: 0
 * for "", 1 for "maybe", 2 for "probably", as the HTML standard has
 * them and Chrome gives them. With mse, isTypeSupported's: 0 or 2.
 */
int codec_can_play(const char *type, bool mse);

/** Can this build decode a track of this codec (and profile, for video)? */
bool codec_supported(enum media_codec c, int profile, int level,
		     int width, int height);

/**
 * A video decoder for a track.
 *
 * \param why what failed, for the log and the MediaError's message
 */
struct vdec *vdec_open(const struct media_track_info *info, char *why,
		       size_t why_len);
/** A video decoder that decrypts and decodes inside a Widevine instance. */
struct vdec *vdec_open_cdm(const struct media_track_info *info, int mk,
			   char *why, size_t why_len);
bool vdec_is_cdm(const struct vdec *v);

/**
 * Decode one access unit as the container gives it (AVCC: each NAL
 * unit after its length). Pictures come out in presentation order.
 *
 * \return 0, or -1 when the stream is broken
 */
int vdec_decode(struct vdec *v, const uint8_t *data, uint32_t len,
		int64_t pts_us, bool key, vdec_out_fn out, void *ctx);

/** Decode a sample that is still encrypted, inside the Widevine CDM. */
int vdec_decode_cdm(struct vdec *v, const uint8_t *data, uint32_t len,
		    int64_t pts_us, bool key, vdec_out_fn out, void *ctx,
		    const struct media_crypt *crypt, const uint8_t *iv,
		    uint8_t iv_size, const uint8_t *subs, uint16_t n_subs);

/** Give out the pictures held for reordering, at the end. */
void vdec_drain(struct vdec *v, vdec_out_fn out, void *ctx);

/** Drop everything held, for a seek. */
void vdec_flush(struct vdec *v);

void vdec_close(struct vdec *v);

/** The most samples one packet can give, a channel. */
#define ADEC_MAX_FRAMES 8192

/**
 * An audio decoder for a track.
 *
 * \param adts whether its packets carry ADTS headers already
 */
struct adec *adec_open(const struct media_track_info *info, bool adts,
		       char *why, size_t why_len);

/**
 * Decode one packet into interleaved 16-bit stereo.
 *
 * \param out room for ADEC_MAX_FRAMES frames of two samples
 * \param rate set to the rate of what came out
 * \return the frames written, or -1 when the packet would not decode
 */
int adec_decode(struct adec *a, const uint8_t *data, uint32_t len,
		int16_t *out, int *rate);

void adec_flush(struct adec *a);

void adec_close(struct adec *a);

/* --- what a backend gives (codec_vita.c, codec_native.c) --------------- */

bool backend_video_supported(enum media_codec c, int profile, int level,
			     int width, int height);
bool backend_audio_supported(enum media_codec c);

struct backend_vdec;
struct backend_vdec *backend_vdec_open(const struct media_track_info *info,
				       char *why, size_t why_len);
int backend_vdec_decode(struct backend_vdec *v, const uint8_t *data,
			uint32_t len, int64_t pts_us, bool key,
			vdec_out_fn out, void *ctx);
void backend_vdec_drain(struct backend_vdec *v, vdec_out_fn out, void *ctx);
void backend_vdec_flush(struct backend_vdec *v);
void backend_vdec_close(struct backend_vdec *v);

struct backend_adec;
struct backend_adec *backend_adec_open(const struct media_track_info *info,
				       bool adts, char *why, size_t why_len);
/* interleaved 16-bit samples, *channels of them a frame */
int backend_adec_decode(struct backend_adec *a, const uint8_t *data,
			uint32_t len, int16_t *out, int max_frames,
			int *rate, int *channels);
void backend_adec_flush(struct backend_adec *a);
void backend_adec_close(struct backend_adec *a);

#endif
