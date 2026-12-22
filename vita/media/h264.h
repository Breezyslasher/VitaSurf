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
 * What a decoder needs of H.264 (ITU-T H.264) beyond the container: the
 * sequence parameter set's picture format and reference frames, and
 * the AVCC form a container keeps NAL units in turned into the Annex B
 * byte stream a hardware decoder reads.
 */

#ifndef VITASURF_MEDIA_H264_H
#define VITASURF_MEDIA_H264_H

#include "media.h"

struct h264_sps {
	int profile, level;
	int chroma_format;	/* 1 for 4:2:0 */
	int bit_depth;
	int max_ref_frames;
	int width, height;	/* cropped */
};

/** Read the first SPS of an avcC record. */
bool h264_avcc_sps(const uint8_t *avcc, uint32_t len, struct h264_sps *out);

/** The length of an avcC record's NAL unit length fields (1, 2 or 4). */
int h264_avcc_length_size(const uint8_t *avcc, uint32_t len);

/**
 * The parameter sets of an avcC record as Annex B.
 *
 * \return the bytes written, or 0 if they do not fit
 */
uint32_t h264_avcc_to_annexb(const uint8_t *avcc, uint32_t len,
			     uint8_t *out, uint32_t room);

/**
 * Whether an access unit in length-prefixed form is a picture nothing
 * else refers to (ITU-T H.264 7.4.1: every slice has nal_ref_idc 0 and
 * none is an IDR), so a decoder that is behind may leave it out.
 */
bool h264_au_disposable(const uint8_t *in, uint32_t len, int length_size);

/**
 * One access unit from AVCC to Annex B.
 *
 * \return the bytes written, or 0 if broken or they do not fit
 */
uint32_t h264_au_to_annexb(const uint8_t *in, uint32_t len, int length_size,
			   uint8_t *out, uint32_t room);

#endif
