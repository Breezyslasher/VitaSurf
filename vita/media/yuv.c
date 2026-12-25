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
 * YUV 4:2:0 to RGBA, eight pixels at a time with NEON and one at a time
 * without; both give the same bytes (tests/media/yuv-test.c). The factors
 * have six bits after the point, which keeps every sum in 16 bits:
 * within two of 255 of the standards' own values.
 */

#include <stddef.h>

#include "yuv.h"

#ifdef __ARM_NEON
#include <arm_neon.h>
#endif

struct factors {
	int y, rv, gu, gv, bu, black;
};

/* 64 times the standards' matrices, the limited ones stretched by
 * 255/219 for luma and 255/224 for colour */
static const struct factors table[2][2] = {
	{ { 75, 102, 25, 52, 129, 16 }, { 64, 90, 22, 46, 113, 0 } },
	{ { 75, 115, 14, 34, 135, 16 }, { 64, 101, 12, 30, 119, 0 } }
};

static inline int sat16(int v)
{
	return v > 32767 ? 32767 : (v < -32768 ? -32768 : v);
}

static inline uint8_t clip(int v)
{
	v = sat16(v);
	v = (v + 32) >> 6;
	return (uint8_t)(v < 0 ? 0 : (v > 255 ? 255 : v));
}

static void row(const uint8_t *y, const uint8_t *u, const uint8_t *v,
		int from, int width, const struct factors *f, uint8_t *o)
{
	int x;

	for (x = from; x < width; x++) {
		int c = (y[x] > f->black ? y[x] - f->black : 0) * f->y;
		int d = u[x / 2] - 128, e = v[x / 2] - 128;

		o[4 * x] = clip(c + f->rv * e);
		o[4 * x + 1] = clip(c - (f->gu * d + f->gv * e));
		o[4 * x + 2] = clip(c + f->bu * d);
		o[4 * x + 3] = 255;
	}
}

#ifdef __ARM_NEON
static inline uint8x8_t half(int16x8_t c, int16x8_t d)
{
	return vqrshrun_n_s16(vqaddq_s16(c, d), 6);
}

static int row_neon(const uint8_t *y, const uint8_t *u, const uint8_t *v,
		    int width, const struct factors *f, uint8_t *o)
{
	const uint8x8_t black = vdup_n_u8((uint8_t)f->black);
	const uint8x8_t ky = vdup_n_u8((uint8_t)f->y);
	const uint8x8_t mid = vdup_n_u8(128);
	const int16_t rv = (int16_t)f->rv, gu = (int16_t)-f->gu;
	const int16_t gv = (int16_t)-f->gv, bu = (int16_t)f->bu;
	int x;

	for (x = 0; x + 16 <= width; x += 16) {
		uint8x16_t yy = vld1q_u8(y + x);
		int16x8_t d = vreinterpretq_s16_u16(vsubl_u8(vld1_u8(u + x / 2),
							     mid));
		int16x8_t e = vreinterpretq_s16_u16(vsubl_u8(vld1_u8(v + x / 2),
							     mid));
		int16x8_t r = vmulq_n_s16(e, rv);
		int16x8_t g = vmlaq_n_s16(vmulq_n_s16(d, gu), e, gv);
		int16x8_t b = vmulq_n_s16(d, bu);
		int16x8x2_t r2 = vzipq_s16(r, r), g2 = vzipq_s16(g, g);
		int16x8x2_t b2 = vzipq_s16(b, b);
		int16x8_t c0 = vreinterpretq_s16_u16(vmull_u8(
			vqsub_u8(vget_low_u8(yy), black), ky));
		int16x8_t c1 = vreinterpretq_s16_u16(vmull_u8(
			vqsub_u8(vget_high_u8(yy), black), ky));
		uint8x16x4_t px;

		px.val[0] = vcombine_u8(half(c0, r2.val[0]), half(c1, r2.val[1]));
		px.val[1] = vcombine_u8(half(c0, g2.val[0]), half(c1, g2.val[1]));
		px.val[2] = vcombine_u8(half(c0, b2.val[0]), half(c1, b2.val[1]));
		px.val[3] = vdupq_n_u8(255);
		vst4q_u8(o + 4 * x, px);
	}
	return x;
}
#endif

void yuv420_to_rgba(const uint8_t *y, int y_stride, const uint8_t *u,
		    const uint8_t *v, int uv_stride, int width, int height,
		    struct yuv_colour c, uint8_t *out, int stride)
{
	const struct factors *f = &table[c.hd ? 1 : 0][c.full ? 1 : 0];
	int r;

	for (r = 0; r < height; r++) {
		const uint8_t *py = y + (ptrdiff_t)r * y_stride;
		const uint8_t *pu = u + (ptrdiff_t)(r / 2) * uv_stride;
		const uint8_t *pv = v + (ptrdiff_t)(r / 2) * uv_stride;
		uint8_t *o = out + (ptrdiff_t)r * stride;
		int x = 0;

#ifdef __ARM_NEON
		x = row_neon(py, pu, pv, width, f, o);
#endif
		row(py, pu, pv, x, width, f, o);
	}
}
