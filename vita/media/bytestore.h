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
 * What has come of a media resource, held in blocks of 64 KB by their
 * place in it, within a budget: past it the blocks farthest behind
 * where the player reads go first, then those farthest ahead. Written
 * on the main thread as fetches bring data, read on the media thread.
 */

#ifndef VITASURF_MEDIA_BYTESTORE_H
#define VITASURF_MEDIA_BYTESTORE_H

#include "media.h"

#define BYTESTORE_BLOCK (64u * 1024)

struct bytestore;

struct bytestore *bytestore_new(uint32_t budget);

void bytestore_free(struct bytestore *s);

/** Whether a byte at off may be kept: not past the most a resource has. */
bool bytestore_takes(int64_t off);

/** The resource's length, once known. */
void bytestore_set_size(struct bytestore *s, int64_t size);

int64_t bytestore_size(struct bytestore *s);

/** Bytes that came at off. */
void bytestore_write(struct bytestore *s, int64_t off, const uint8_t *data,
		     uint32_t len);

/** The resource failed: reads of what is not there say so. */
void bytestore_fail(struct bytestore *s);

/** A media_read_fn over the store; ctx is the store. */
int bytestore_read(void *ctx, int64_t off, void *buf, uint32_t len);

/** The first byte at or after off that has not come. */
int64_t bytestore_have_until(struct bytestore *s, int64_t off);

/** Where the player is reading, which eviction keeps around. */
void bytestore_reading_at(struct bytestore *s, int64_t off);

int64_t bytestore_reading(struct bytestore *s);

/** Where a read last found nothing, or -1. */
int64_t bytestore_missed(struct bytestore *s);

uint32_t bytestore_bytes(struct bytestore *s);

uint32_t bytestore_budget(struct bytestore *s);

/**
 * How far ahead of where the player reads the store can hold: its budget
 * less what it keeps behind and the block being read.
 */
uint32_t bytestore_room_ahead(struct bytestore *s);

#endif
