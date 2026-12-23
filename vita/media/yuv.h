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
 * A decoder's 4:2:0 picture to RGBA, red first in memory.
 */

#ifndef VITASURF_MEDIA_YUV_H
#define VITASURF_MEDIA_YUV_H

#include <stdbool.h>
#include <stdint.h>

/** The colours of a picture's planes. */
struct yuv_colour {
	bool hd;	/**< ITU-R BT.709, or BT.601 */
	bool full;	/**< luma from 0 to 255, or 16 to 235 */
};

/**
 * Convert a picture. A plane's stride is in bytes; an odd width or height
 * has the last column or row of colour to itself.
 */
void yuv420_to_rgba(const uint8_t *y, int y_stride, const uint8_t *u,
		    const uint8_t *v, int uv_stride, int width, int height,
		    struct yuv_colour c, uint8_t *out, int stride);

#endif
