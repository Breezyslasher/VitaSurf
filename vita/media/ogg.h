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
 * Sound in Ogg (RFC 3533): Vorbis and Opus (RFC 7845). One stream of it
 * is played, the first there is; a chain of them, as a radio station
 * sends one after another, goes on into each.
 */

#ifndef VITASURF_MEDIA_OGG_H
#define VITASURF_MEDIA_OGG_H

#include "media.h"

struct ogg_demux;

struct ogg_demux *ogg_open(void);

void ogg_close(struct ogg_demux *o);

int ogg_parse_header(struct ogg_demux *o, const struct media_reader *r);

const struct media_track_info *ogg_track(const struct ogg_demux *o);

int64_t ogg_wanted_offset(const struct ogg_demux *o);

bool ogg_duration_exact(const struct ogg_demux *o);

/** The next packet, its bytes with it: a packet may lie in several pages. */
int ogg_next(struct ogg_demux *o, const struct media_reader *r,
	     struct media_packet *pkt);

/** Go to t: found as the next packet is asked for. */
int64_t ogg_seek(struct ogg_demux *o, int64_t t_us);

/** Whether the track has changed since this was last asked: the next
 * stream of a chain. */
bool ogg_changed(struct ogg_demux *o);

uint32_t ogg_bytes(const struct ogg_demux *o);

/* --- what the packets of these codecs say, for WebM too ---------------- */

/** The samples at 48 kHz in an Opus packet, or 0. */
int opus_packet_samples(const uint8_t *p, uint32_t len);

/** What a Vorbis stream's packets last: its two block sizes and which of
 * them each of its modes has. */
struct vorbis_modes {
	int size[2];
	int n;
	uint8_t big[64];
	int bits;		/**< of the mode number in a packet */
};

/** Read from the identification and setup headers. */
bool vorbis_read_modes(struct vorbis_modes *m, const uint8_t *id,
		       uint32_t id_len, const uint8_t *setup,
		       uint32_t setup_len);

/** A packet's block size, or 0. */
int vorbis_packet_block(const struct vorbis_modes *m, const uint8_t *p,
			uint32_t len);

/** The three headers of a Vorbis configuration, laced as Matroska has them. */
bool vorbis_split_config(const uint8_t *c, uint32_t len,
			 const uint8_t *h[3], uint32_t n[3]);

#endif
