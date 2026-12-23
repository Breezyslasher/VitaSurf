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
 * The decoders that run on the processor: Opus and Vorbis, VP8 and VP9
 * (scripts/build-av-codecs.sh). The same on the Vita and natively.
 */

#ifndef VITASURF_MEDIA_CODEC_SOFT_H
#define VITASURF_MEDIA_CODEC_SOFT_H

#include "codec.h"

/* the largest picture decoded so: the Vita shows some of a larger one's
 * pictures a second */
#define SOFT_MAX_PIXELS (1280 * 720)

bool soft_audio_supported(enum media_codec c);
bool soft_video_supported(enum media_codec c, int width, int height);

struct soft_adec;
struct soft_adec *soft_adec_open(const struct media_track_info *info,
				 char *why, size_t why_len);
int soft_adec_decode(struct soft_adec *a, const uint8_t *data, uint32_t len,
		     int16_t *out, int max_frames, int *rate, int *channels);
void soft_adec_flush(struct soft_adec *a);
void soft_adec_close(struct soft_adec *a);

struct soft_vdec;
struct soft_vdec *soft_vdec_open(const struct media_track_info *info,
				 char *why, size_t why_len);
int soft_vdec_decode(struct soft_vdec *v, const uint8_t *data, uint32_t len,
		     int64_t pts_us, vdec_out_fn out, void *ctx);
void soft_vdec_flush(struct soft_vdec *v);
void soft_vdec_close(struct soft_vdec *v);

#endif
