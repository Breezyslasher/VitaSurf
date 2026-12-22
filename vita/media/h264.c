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
 * H.264's sequence parameter set (7.3.2.1.1) and the AVCC to Annex B
 * rewriting.
 */

#include <string.h>

#include "h264.h"

/* an RBSP reader: emulation prevention bytes taken out as it reads */
struct rbsp {
	const uint8_t *p;
	uint32_t len;
	uint32_t byte;
	int bit;
	int zeros;
	bool err;
};

static int rbsp_bit(struct rbsp *r)
{
	int v;

	if (r->byte >= r->len) {
		r->err = true;
		return 0;
	}
	if (r->bit == 0) {
		/* 0x000003: the 3 is not part of the payload */
		if (r->zeros >= 2 && r->p[r->byte] == 3) {
			r->byte++;
			r->zeros = 0;
			if (r->byte >= r->len) {
				r->err = true;
				return 0;
			}
		}
		if (r->p[r->byte] == 0) {
			r->zeros++;
		} else {
			r->zeros = 0;
		}
	}
	v = (r->p[r->byte] >> (7 - r->bit)) & 1;
	if (++r->bit == 8) {
		r->bit = 0;
		r->byte++;
	}
	return v;
}

static uint32_t rbsp_bits(struct rbsp *r, int n)
{
	uint32_t v = 0;

	while (n-- > 0) {
		v = (v << 1) | (uint32_t)rbsp_bit(r);
	}
	return v;
}

static uint32_t rbsp_ue(struct rbsp *r)
{
	int zeros = 0;

	while (rbsp_bit(r) == 0 && !r->err) {
		if (++zeros > 31) {
			r->err = true;
			return 0;
		}
	}
	return ((1u << zeros) - 1) + rbsp_bits(r, zeros);
}

static int32_t rbsp_se(struct rbsp *r)
{
	uint32_t k = rbsp_ue(r);

	return (k & 1) ? (int32_t)((k + 1) / 2) : -(int32_t)(k / 2);
}

static void skip_scaling_list(struct rbsp *r, int size)
{
	int last = 8, next = 8, j;

	for (j = 0; j < size && !r->err; j++) {
		if (next != 0) {
			next = (last + rbsp_se(r) + 256) % 256;
		}
		last = next == 0 ? last : next;
	}
}

static bool parse_sps(const uint8_t *nal, uint32_t len, struct h264_sps *s)
{
	struct rbsp r = { nal, len, 1, 0, 0, false };	/* after the header */
	uint32_t poc_type, w_mbs, h_mbs;
	int frame_mbs_only;

	memset(s, 0, sizeof(*s));
	s->profile = (int)rbsp_bits(&r, 8);
	rbsp_bits(&r, 8);
	s->level = (int)rbsp_bits(&r, 8);
	rbsp_ue(&r);
	s->chroma_format = 1;
	s->bit_depth = 8;
	if (s->profile == 100 || s->profile == 110 || s->profile == 122 ||
	    s->profile == 244 || s->profile == 44 || s->profile == 83 ||
	    s->profile == 86 || s->profile == 118 || s->profile == 128 ||
	    s->profile == 138 || s->profile == 139 || s->profile == 134 ||
	    s->profile == 135) {
		s->chroma_format = (int)rbsp_ue(&r);
		if (s->chroma_format == 3) {
			rbsp_bit(&r);
		}
		s->bit_depth = 8 + (int)rbsp_ue(&r);
		rbsp_ue(&r);
		rbsp_bit(&r);
		if (rbsp_bit(&r)) {
			int i, n = s->chroma_format != 3 ? 8 : 12;

			for (i = 0; i < n && !r.err; i++) {
				if (rbsp_bit(&r)) {
					skip_scaling_list(&r, i < 6 ? 16 : 64);
				}
			}
		}
	}
	rbsp_ue(&r);			/* log2_max_frame_num_minus4 */
	poc_type = rbsp_ue(&r);
	if (poc_type == 0) {
		rbsp_ue(&r);
	} else if (poc_type == 1) {
		uint32_t n, i;

		rbsp_bit(&r);
		rbsp_se(&r);
		rbsp_se(&r);
		n = rbsp_ue(&r);
		for (i = 0; i < n && i < 256 && !r.err; i++) {
			rbsp_se(&r);
		}
	}
	s->max_ref_frames = (int)rbsp_ue(&r);
	rbsp_bit(&r);
	w_mbs = rbsp_ue(&r) + 1;
	h_mbs = rbsp_ue(&r) + 1;
	frame_mbs_only = rbsp_bit(&r);
	if (!frame_mbs_only) {
		rbsp_bit(&r);
	}
	rbsp_bit(&r);
	s->width = (int)w_mbs * 16;
	s->height = (int)h_mbs * 16 * (2 - frame_mbs_only);
	if (rbsp_bit(&r)) {
		int cx = s->chroma_format == 0 || s->chroma_format == 3 ? 1 : 2;
		int cy = (s->chroma_format == 1 ? 2 : 1) * (2 - frame_mbs_only);
		uint32_t l = rbsp_ue(&r), rt = rbsp_ue(&r);
		uint32_t t = rbsp_ue(&r), b = rbsp_ue(&r);

		s->width -= (int)(l + rt) * cx;
		s->height -= (int)(t + b) * cy;
	}
	return !r.err && s->width > 0 && s->height > 0;
}

bool h264_avcc_sps(const uint8_t *avcc, uint32_t len, struct h264_sps *out)
{
	uint32_t n;

	if (avcc == NULL || len < 8 || avcc[0] != 1 || (avcc[5] & 0x1f) == 0) {
		return false;
	}
	n = media_be16(avcc + 6);
	if (n < 4 || 8 + n > len || (avcc[8] & 0x1f) != 7) {
		return false;
	}
	return parse_sps(avcc + 8, n, out);
}

int h264_avcc_length_size(const uint8_t *avcc, uint32_t len)
{
	if (avcc == NULL || len < 5) {
		return 4;
	}
	return (avcc[4] & 3) + 1;
}

static const uint8_t start_code[4] = { 0, 0, 0, 1 };

uint32_t h264_avcc_to_annexb(const uint8_t *avcc, uint32_t len,
			     uint8_t *out, uint32_t room)
{
	uint32_t at = 5, w = 0;
	int set;

	if (avcc == NULL || len < 7) {
		return 0;
	}
	for (set = 0; set < 2; set++) {
		uint32_t count, i;

		if (at >= len) {
			return 0;
		}
		count = set == 0 ? (avcc[at] & 0x1f) : avcc[at];
		at++;
		for (i = 0; i < count; i++) {
			uint32_t n;

			if (at + 2 > len) {
				return 0;
			}
			n = media_be16(avcc + at);
			at += 2;
			if (at + n > len || w + 4 + n > room) {
				return 0;
			}
			memcpy(out + w, start_code, 4);
			memcpy(out + w + 4, avcc + at, n);
			w += 4 + n;
			at += n;
		}
	}
	return w;
}

uint32_t h264_au_to_annexb(const uint8_t *in, uint32_t len, int length_size,
			   uint8_t *out, uint32_t room)
{
	uint32_t at = 0, w = 0;

	while (at + (uint32_t)length_size <= len) {
		uint32_t n = 0;
		int i;

		for (i = 0; i < length_size; i++) {
			n = (n << 8) | in[at + i];
		}
		at += (uint32_t)length_size;
		if (n > len - at || w + 4 + n > room) {
			return 0;
		}
		memcpy(out + w, start_code, 4);
		memcpy(out + w + 4, in + at, n);
		w += 4 + n;
		at += n;
	}
	return at == len ? w : 0;
}

bool h264_au_disposable(const uint8_t *in, uint32_t len, int length_size)
{
	uint32_t at = 0;
	bool slice = false;

	if (in == NULL || length_size < 1 || length_size > 4) {
		return false;
	}
	while (at + (uint32_t)length_size < len) {
		uint32_t n = 0;
		int i, type;

		for (i = 0; i < length_size; i++) {
			n = (n << 8) | in[at + i];
		}
		at += (uint32_t)length_size;
		if (n == 0 || n > len - at) {
			return false;
		}
		type = in[at] & 0x1f;
		if (type == 5) {
			return false;
		}
		if (type == 1 || type == 2) {
			if ((in[at] & 0x60) != 0) {
				return false;
			}
			slice = true;
		}
		at += n;
	}
	return slice && at == len;
}
