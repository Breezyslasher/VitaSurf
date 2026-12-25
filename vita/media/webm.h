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
 * WebM, and the Matroska it is a part of (RFC 8794, RFC 9559).
 */

#ifndef VITASURF_MEDIA_WEBM_H
#define VITASURF_MEDIA_WEBM_H

#include "media.h"

struct webm_demux;

struct webm_demux *webm_open(void);

void webm_close(struct webm_demux *d);

int webm_parse_header(struct webm_demux *d, const struct media_reader *r);

int64_t webm_wanted_offset(const struct webm_demux *d);

int webm_track_count(const struct webm_demux *d);

const struct media_track_info *webm_track(const struct webm_demux *d, int i);

int64_t webm_duration_us(const struct webm_demux *d);

int webm_next(struct webm_demux *d, int track, const struct media_reader *r,
	      struct media_packet *pkt);

/** Go to t: found as the next packet is asked for. */
int64_t webm_seek(struct webm_demux *d, int track, int64_t t_us);

uint32_t webm_bytes(const struct webm_demux *d);

#endif
