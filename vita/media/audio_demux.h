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
 * Audio that comes as a run of frames with no container around them:
 * MPEG audio (MP3) after any ID3v2 tag, AAC in ADTS, and WAV's PCM.
 */

#ifndef VITASURF_MEDIA_AUDIO_DEMUX_H
#define VITASURF_MEDIA_AUDIO_DEMUX_H

#include "media.h"

enum audio_format {
	AF_NONE = 0,
	AF_MP3,
	AF_ADTS,
	AF_WAV
};

struct audio_demux;

struct audio_demux *audio_demux_open(enum audio_format fmt);

void audio_demux_close(struct audio_demux *a);

/** As mp4_parse_header: MR_OK once the stream's format is known. */
int audio_demux_parse_header(struct audio_demux *a,
			     const struct media_reader *r);

const struct media_track_info *audio_demux_track(const struct audio_demux *a);

int64_t audio_demux_wanted_offset(const struct audio_demux *a);

/** The next frame, as mp4_next. */
int audio_demux_next(struct audio_demux *a, const struct media_reader *r,
		     struct media_packet *pkt);

/** Whether the duration was read (WAV, a Xing frame count), not guessed. */
bool audio_demux_duration_exact(const struct audio_demux *a);

/** Go to the frame at or before t; returns its time. */
int64_t audio_demux_seek(struct audio_demux *a, int64_t t_us,
			 const struct media_reader *r);

/** Is this the start of an MPEG audio frame or ADTS frame (for sniffing)? */
enum audio_format audio_demux_sniff(const uint8_t *p, uint32_t len);

/** The ADTS header for a raw AAC frame of len bytes (7 bytes). */
void audio_adts_header(uint8_t out[7], int aac_object, int sample_rate,
		       int channels, uint32_t len);

#endif
