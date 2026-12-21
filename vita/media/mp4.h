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
 * The ISO base media file format (MP4, M4A, MOV's common part), as
 * ISO/IEC 14496-12 has it: a file whose moov holds the sample tables,
 * at its start or its end, or one whose samples come in fragments.
 *
 * The sample tables are kept as the file has them and read through a
 * cursor, rather than made into a table of every sample: a two-hour
 * film has some 480,000 samples between its tracks.
 */

#ifndef VITASURF_MEDIA_MP4_H
#define VITASURF_MEDIA_MP4_H

#include "media.h"

struct mp4_demux;

/** A demuxer for one resource. */
struct mp4_demux *mp4_open(void);

void mp4_close(struct mp4_demux *d);

/**
 * Find and read the movie header.
 *
 * \return MR_OK once the tracks are known, MR_WAIT to be asked again
 *         when more of the resource has come, MR_ERROR if this is not
 *         a file this reads
 */
int mp4_parse_header(struct mp4_demux *d, const struct media_reader *r);

/** Where the parse is waiting for bytes, for a reader that fetches. */
int64_t mp4_wanted_offset(const struct mp4_demux *d);

int mp4_track_count(const struct mp4_demux *d);

const struct media_track_info *mp4_track(const struct mp4_demux *d, int i);

/** The movie's length in microseconds, or -1. */
int64_t mp4_duration_us(const struct mp4_demux *d);

/**
 * The next packet of a track, in decode order.
 *
 * \return MR_OK with pkt filled in, MR_WAIT when what says where it is
 *         has not come yet, MR_END after the last
 */
int mp4_next(struct mp4_demux *d, int track, const struct media_reader *r,
	     struct media_packet *pkt);

/**
 * Put a track's cursor at the random access point at or before t.
 *
 * \return the presentation time of that point, or -1 if the track has
 *         no samples, or -2 when its fragments are not yet read that far
 */
int64_t mp4_seek(struct mp4_demux *d, int track, int64_t t_us,
		 const struct media_reader *r);

/** The bytes the demuxer holds, for the page's memory report. */
uint32_t mp4_bytes(const struct mp4_demux *d);

/* --- fragments handed in whole, for Media Source Extensions --------- */

/** A sample read from a fragment, with where its bytes are. */
struct mp4_frag_sample {
	struct media_packet pkt;	/**< offset is into the buffer given */
	int track;			/**< index among mp4_track */
	/* Common Encryption: whether its bytes are encrypted, its IV
	 * (iv_size 0: the track's constant IV), and its subsamples from
	 * the senc, six bytes each (a clear count of two bytes and an
	 * encrypted one of four, big-endian), in the buffer given */
	bool encrypted;
	uint8_t iv[16];
	uint8_t iv_size;
	uint16_t n_subs;
	const uint8_t *subs;
};

/**
 * The pssh boxes of the initialization segment, whole and one after
 * another, as Encrypted Media Extensions give them to a page as 'cenc'
 * init data; NULL if it had none.
 */
const uint8_t *mp4_pssh(const struct mp4_demux *d, uint32_t *len);

/**
 * Read an initialization segment (ftyp and moov) from a buffer.
 *
 * \return MR_OK, or MR_ERROR
 */
int mp4_parse_init(struct mp4_demux *d, const uint8_t *buf, uint32_t len);

/**
 * Read a moof box, given whole, and the samples it describes.
 *
 * \param moof_off where the moof starts in buf
 * \param cb called for each sample, in decode order per track
 * \return MR_OK, or MR_ERROR
 */
int mp4_parse_moof(struct mp4_demux *d, const uint8_t *buf, uint32_t len,
		   uint32_t moof_off,
		   void (*cb)(void *ctx, const struct mp4_frag_sample *s),
		   void *ctx);

/**
 * Leave the edit lists unapplied, as Media Source Extensions' byte
 * stream format has the timestamps as they are.
 */
void mp4_drop_edits(struct mp4_demux *d);

/** Parse an AudioSpecificConfig into the info's AAC fields. */
bool mp4_parse_asc(const uint8_t *p, uint32_t len,
		   struct media_track_info *info);

#endif
