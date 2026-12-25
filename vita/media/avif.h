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
 * AVIF pictures: the HEIF container read here, the AV1 in it by dav1d.
 */

#ifndef VITASURF_MEDIA_AVIF_H
#define VITASURF_MEDIA_AVIF_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

struct avif_info {
	int width, height;	/**< as shown, turned */
	bool alpha;		/**< some of it may be seen through */
	bool premultiplied;	/**< its colours are multiplied by that */
};

/** Whether bytes start as an AVIF file does; 12 at least are looked at. */
bool vita_avif_is(const uint8_t *data, size_t size);

/** Read a file's head. False when it holds no picture we could decode. */
bool vita_avif_info(const uint8_t *data, size_t size, struct avif_info *info);

/**
 * Decode a file's picture, any thread. Red is first in memory.
 *
 * \param shrink  1, 2, 4 or 8: each pixel is the average of a square of so
 *                many a side, the last of a row or column of what is left
 * \param out     (width + shrink - 1) / shrink pixels a row, as many rows
 * \param stride  bytes from a row to the next
 */
bool vita_avif_decode(const uint8_t *data, size_t size, int shrink,
		      uint8_t *out, size_t stride);

#endif
