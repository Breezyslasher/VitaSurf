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
 * The demuxer for whichever container a resource turns out to be.
 */

#include <stdlib.h>
#include <string.h>

#include "demux.h"
#include "mp4.h"
#include "audio_demux.h"
#include "ogg.h"
#include "webm.h"

struct demux {
	enum demux_format fmt;
	struct mp4_demux *mp4;
	struct audio_demux *audio;
	struct webm_demux *webm;
	struct ogg_demux *ogg;
};

/* the MIME Sniffing standard's "matches the signature for MP4" */
static bool sniff_mp4(const uint8_t *p, uint32_t len)
{
	uint32_t box, i;

	if (len < 12) {
		return false;
	}
	box = media_be32(p);
	if (len < box || box % 4 != 0 || box < 12 ||
	    memcmp(p + 4, "ftyp", 4) != 0) {
		return false;
	}
	if (memcmp(p + 8, "mp4", 3) == 0) {
		return true;
	}
	for (i = 16; i + 4 <= box; i += 4) {
		if (memcmp(p + i, "mp4", 3) == 0) {
			return true;
		}
	}
	/* brands browsers play that the standard's rule leaves out:
	 * QuickTime, ISO, M4A, DASH, CMAF */
	if (memcmp(p + 8, "qt  ", 4) == 0 || memcmp(p + 8, "iso", 3) == 0 ||
	    memcmp(p + 8, "M4A ", 4) == 0 || memcmp(p + 8, "M4V ", 4) == 0 ||
	    memcmp(p + 8, "dash", 4) == 0 || memcmp(p + 8, "avc1", 4) == 0 ||
	    memcmp(p + 8, "cmf", 3) == 0 || memcmp(p + 8, "MSNV", 4) == 0) {
		return true;
	}
	return false;
}

enum demux_format demux_sniff(const uint8_t *p, uint32_t len)
{
	if (sniff_mp4(p, len)) {
		return DF_MP4;
	}
	if (len >= 8 && memcmp(p + 4, "moov", 4) == 0) {
		return DF_MP4;
	}
	if (len >= 8 && (memcmp(p + 4, "free", 4) == 0 ||
			 memcmp(p + 4, "mdat", 4) == 0 ||
			 memcmp(p + 4, "wide", 4) == 0 ||
			 memcmp(p + 4, "skip", 4) == 0)) {
		return DF_MP4;
	}
	if (len >= 4 && p[0] == 0x1a && p[1] == 0x45 && p[2] == 0xdf &&
	    p[3] == 0xa3) {
		return DF_WEBM;
	}
	if (len >= 5 && memcmp(p, "OggS", 5) == 0) {
		return DF_OGG;
	}
	switch (audio_demux_sniff(p, len)) {
	case AF_MP3:
		return DF_MP3;
	case AF_ADTS:
		return DF_ADTS;
	case AF_WAV:
		return DF_WAV;
	default:
		break;
	}
	return DF_NONE;
}

const char *demux_format_name(enum demux_format f)
{
	switch (f) {
	case DF_MP4: return "MP4";
	case DF_MP3: return "MPEG audio";
	case DF_ADTS: return "AAC (ADTS)";
	case DF_WAV: return "WAV";
	case DF_WEBM: return "WebM";
	case DF_OGG: return "Ogg";
	default: return "unknown";
	}
}

struct demux *demux_open(enum demux_format f)
{
	struct demux *d;

	if (f == DF_NONE) {
		return NULL;
	}
	d = calloc(1, sizeof(*d));
	if (d == NULL) {
		return NULL;
	}
	d->fmt = f;
	switch (f) {
	case DF_MP4:
		d->mp4 = mp4_open();
		break;
	case DF_WEBM:
		d->webm = webm_open();
		break;
	case DF_OGG:
		d->ogg = ogg_open();
		break;
	default:
		d->audio = audio_demux_open(f == DF_MP3 ? AF_MP3 :
					    (f == DF_ADTS ? AF_ADTS : AF_WAV));
		break;
	}
	if (d->mp4 == NULL && d->audio == NULL && d->webm == NULL &&
	    d->ogg == NULL) {
		free(d);
		return NULL;
	}
	return d;
}

void demux_close(struct demux *d)
{
	if (d == NULL) {
		return;
	}
	mp4_close(d->mp4);
	audio_demux_close(d->audio);
	webm_close(d->webm);
	ogg_close(d->ogg);
	free(d);
}

int demux_parse_header(struct demux *d, const struct media_reader *r)
{
	switch (d->fmt) {
	case DF_MP4: return mp4_parse_header(d->mp4, r);
	case DF_WEBM: return webm_parse_header(d->webm, r);
	case DF_OGG: return ogg_parse_header(d->ogg, r);
	default: return audio_demux_parse_header(d->audio, r);
	}
}

int64_t demux_wanted_offset(const struct demux *d)
{
	switch (d->fmt) {
	case DF_MP4: return mp4_wanted_offset(d->mp4);
	case DF_WEBM: return webm_wanted_offset(d->webm);
	case DF_OGG: return ogg_wanted_offset(d->ogg);
	default: return audio_demux_wanted_offset(d->audio);
	}
}

int demux_track_count(const struct demux *d)
{
	switch (d->fmt) {
	case DF_MP4: return mp4_track_count(d->mp4);
	case DF_WEBM: return webm_track_count(d->webm);
	default: return 1;
	}
}

const struct media_track_info *demux_track(const struct demux *d, int i)
{
	switch (d->fmt) {
	case DF_MP4: return mp4_track(d->mp4, i);
	case DF_WEBM: return webm_track(d->webm, i);
	case DF_OGG: return i == 0 ? ogg_track(d->ogg) : NULL;
	default: return i == 0 ? audio_demux_track(d->audio) : NULL;
	}
}

int64_t demux_duration_us(const struct demux *d)
{
	switch (d->fmt) {
	case DF_MP4: return mp4_duration_us(d->mp4);
	case DF_WEBM: return webm_duration_us(d->webm);
	case DF_OGG: return ogg_track(d->ogg)->duration_us;
	default: return audio_demux_track(d->audio)->duration_us;
	}
}

int demux_next(struct demux *d, int track, const struct media_reader *r,
	       struct media_packet *pkt)
{
	int ret;

	switch (d->fmt) {
	case DF_MP4:
		ret = mp4_next(d->mp4, track, r, pkt);
		break;
	case DF_WEBM:
		return webm_next(d->webm, track, r, pkt);
	case DF_OGG:
		return track == 0 ? ogg_next(d->ogg, r, pkt) : MR_END;
	default:
		ret = track == 0 ? audio_demux_next(d->audio, r, pkt) : MR_END;
		break;
	}
	pkt->data = NULL;
	pkt->end_trim = 0;
	return ret;
}

int64_t demux_seek(struct demux *d, int track, int64_t t_us,
		   const struct media_reader *r)
{
	switch (d->fmt) {
	case DF_MP4: return mp4_seek(d->mp4, track, t_us, r);
	case DF_WEBM: return webm_seek(d->webm, track, t_us);
	case DF_OGG: return track == 0 ? ogg_seek(d->ogg, t_us) : -1;
	default: return track == 0 ? audio_demux_seek(d->audio, t_us, r) : -1;
	}
}

bool demux_duration_exact(const struct demux *d)
{
	switch (d->fmt) {
	case DF_MP4: return true;
	case DF_WEBM: return webm_duration_us(d->webm) > 0;
	case DF_OGG: return ogg_duration_exact(d->ogg);
	default: return audio_demux_duration_exact(d->audio);
	}
}

bool demux_is_adts(const struct demux *d)
{
	return d->fmt == DF_ADTS;
}

bool demux_track_places(const struct demux *d)
{
	return d->fmt == DF_MP4 || d->fmt == DF_WEBM;
}

bool demux_changed(struct demux *d)
{
	return d->fmt == DF_OGG && ogg_changed(d->ogg);
}

uint32_t demux_bytes(const struct demux *d)
{
	switch (d->fmt) {
	case DF_MP4: return mp4_bytes(d->mp4);
	case DF_WEBM: return webm_bytes(d->webm);
	case DF_OGG: return ogg_bytes(d->ogg);
	default: return 0;
	}
}
