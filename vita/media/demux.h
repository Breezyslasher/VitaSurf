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
 * One face over every container: the format is found from the first
 * bytes, as the MIME Sniffing standard's rules for audio and video
 * find it, not from what the server called it.
 */

#ifndef VITASURF_MEDIA_DEMUX_H
#define VITASURF_MEDIA_DEMUX_H

#include "media.h"

/** The bytes sniffing looks at. */
#define DEMUX_SNIFF_BYTES 512

enum demux_format {
	DF_NONE = 0,
	DF_MP4,
	DF_MP3,
	DF_ADTS,
	DF_WAV,
	DF_WEBM,
	DF_OGG
};

struct demux;

/** Which container the first bytes are, or DF_NONE. */
enum demux_format demux_sniff(const uint8_t *head, uint32_t len);

const char *demux_format_name(enum demux_format f);

/** A demuxer for a format this reads, or NULL. */
struct demux *demux_open(enum demux_format f);

void demux_close(struct demux *d);

int demux_parse_header(struct demux *d, const struct media_reader *r);

int64_t demux_wanted_offset(const struct demux *d);

int demux_track_count(const struct demux *d);

const struct media_track_info *demux_track(const struct demux *d, int i);

int64_t demux_duration_us(const struct demux *d);

int demux_next(struct demux *d, int track, const struct media_reader *r,
	       struct media_packet *pkt);

int64_t demux_seek(struct demux *d, int track, int64_t t_us,
		   const struct media_reader *r);

/** Is the duration read from the resource rather than estimated? */
bool demux_duration_exact(const struct demux *d);

/** Does a track's packet need an ADTS header to stand alone? */
bool demux_is_adts(const struct demux *d);

/** Is each track read from a place of its own, or all of them from one? */
bool demux_track_places(const struct demux *d);

/** Whether the track is another than when this was last asked, and needs a
 * decoder of its own: the next stream of a chain in Ogg. */
bool demux_changed(struct demux *d);

uint32_t demux_bytes(const struct demux *d);

#endif
