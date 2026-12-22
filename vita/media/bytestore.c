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
 * The blocks of a media resource that have come. Each block holds what
 * came from its start onward; a fetch is always begun at a block's
 * start, so a block is filled from its start and a write that would
 * leave a gap is not kept.
 */

#include <stdlib.h>
#include <string.h>

#include "bytestore.h"
#include "media_sys.h"

/* behind where the player reads, what is kept before anything ahead
 * goes: a seek back a little need not fetch again */
#define KEEP_BEHIND (2u * 1024 * 1024)

/* the most blocks a resource may have, 16 GB of them: the list of them is
 * then a megabyte, and no offset a server gives makes its size more than
 * 32 bits say (a Content-Range that began near 2^46 had it wrap to a few
 * bytes, and the block's pointer written far past them) */
#define BLOCKS_MAX (1u << 18)

struct block {
	uint32_t filled;
	uint8_t data[BYTESTORE_BLOCK];
};

struct bytestore {
	media_mutex lock;
	struct block **blocks;
	uint32_t n_blocks;	/* slots in blocks */
	uint32_t held;		/* blocks allocated */
	uint32_t budget;	/* in blocks */
	int64_t size;
	int64_t reading;
	int64_t missed;
	bool failed;
};

struct bytestore *bytestore_new(uint32_t budget)
{
	struct bytestore *s = calloc(1, sizeof(*s));

	if (s == NULL) {
		return NULL;
	}
	media_mutex_init(&s->lock, "vitasurf_bytes");
	s->budget = budget / BYTESTORE_BLOCK;
	if (s->budget < 8) {
		s->budget = 8;
	}
	s->size = -1;
	s->missed = -1;
	return s;
}

void bytestore_free(struct bytestore *s)
{
	uint32_t i;

	if (s == NULL) {
		return;
	}
	for (i = 0; i < s->n_blocks; i++) {
		free(s->blocks[i]);
	}
	free(s->blocks);
	media_mutex_destroy(&s->lock);
	free(s);
}

/* which block an offset is in: BLOCKS_MAX for one past any there can be */
static uint32_t block_of(int64_t off)
{
	int64_t bi = off / BYTESTORE_BLOCK;

	return off < 0 || bi > BLOCKS_MAX ? BLOCKS_MAX : (uint32_t)bi;
}

bool bytestore_takes(int64_t off)
{
	return off >= 0 && block_of(off) < BLOCKS_MAX;
}

void bytestore_set_size(struct bytestore *s, int64_t size)
{
	media_lock(&s->lock);
	s->size = size;
	media_unlock(&s->lock);
}

int64_t bytestore_size(struct bytestore *s)
{
	int64_t v;

	media_lock(&s->lock);
	v = s->size;
	media_unlock(&s->lock);
	return v;
}

void bytestore_fail(struct bytestore *s)
{
	media_lock(&s->lock);
	s->failed = true;
	media_unlock(&s->lock);
}

/* let go of one block, the farthest from where the player reads,
 * behind first; false when none may go */
static uint32_t keep_behind_blocks(const struct bytestore *s)
{
	uint32_t behind = KEEP_BEHIND / BYTESTORE_BLOCK;

	return behind < s->budget / 4 ? behind : s->budget / 4;
}

/* a block ahead goes only when it is farther ahead than the one written,
 * which needs the room more: the one before it had gone, leaving a hole
 * the fetch went back for, and that refill took the next block in turn */
static bool evict_one(struct bytestore *s, uint32_t keep)
{
	uint32_t at = block_of(s->reading);
	uint32_t behind = keep_behind_blocks(s);
	uint32_t i;

	for (i = 0; i + behind < at && i < s->n_blocks; i++) {
		if (s->blocks[i] != NULL && i != keep) {
			free(s->blocks[i]);
			s->blocks[i] = NULL;
			s->held--;
			return true;
		}
	}
	for (i = s->n_blocks; i > at + 1 && i - 1 > keep; i--) {
		if (s->blocks[i - 1] != NULL && i - 1 != keep) {
			free(s->blocks[i - 1]);
			s->blocks[i - 1] = NULL;
			s->held--;
			return true;
		}
	}
	return false;
}

void bytestore_write(struct bytestore *s, int64_t off, const uint8_t *data,
		     uint32_t len)
{
	media_lock(&s->lock);
	while (len > 0 && bytestore_takes(off)) {
		uint32_t bi = block_of(off);
		uint32_t in = (uint32_t)(off % BYTESTORE_BLOCK);
		uint32_t n = BYTESTORE_BLOCK - in;
		struct block *b;

		if (n > len) {
			n = len;
		}
		if (bi >= s->n_blocks) {
			uint32_t nn = bi + 16 > s->n_blocks * 2 ? bi + 16 :
				s->n_blocks * 2;
			struct block **g = realloc(s->blocks, nn * sizeof(*g));

			if (g == NULL) {
				break;
			}
			memset(g + s->n_blocks, 0,
			       (nn - s->n_blocks) * sizeof(*g));
			s->blocks = g;
			s->n_blocks = nn;
		}
		b = s->blocks[bi];
		if (b == NULL) {
			if (in != 0) {
				/* a gap before it: not kept */
				goto next;
			}
			while (s->held >= s->budget && evict_one(s, bi)) {
			}
			if (s->held >= s->budget) {
				/* nothing may go: what is ahead waits for
				 * another fetch */
				break;
			}
			b = malloc(sizeof(*b));
			if (b == NULL) {
				break;
			}
			b->filled = 0;
			s->blocks[bi] = b;
			s->held++;
		}
		if (in <= b->filled) {
			memcpy(b->data + in, data, n);
			if (in + n > b->filled) {
				b->filled = in + n;
			}
		}
next:
		off += n;
		data += n;
		len -= n;
	}
	media_unlock(&s->lock);
}

int bytestore_read(void *ctx, int64_t off, void *buf, uint32_t len)
{
	struct bytestore *s = ctx;
	uint8_t *out = buf;
	int ret = MR_OK;

	media_lock(&s->lock);
	if (off < 0 || (s->size >= 0 && off > s->size - (int64_t)len)) {
		media_unlock(&s->lock);
		return MR_END;
	}
	while (len > 0) {
		uint32_t bi = block_of(off);
		uint32_t in = (uint32_t)(off % BYTESTORE_BLOCK);
		uint32_t n = BYTESTORE_BLOCK - in;
		struct block *b = bi < s->n_blocks ? s->blocks[bi] : NULL;

		if (n > len) {
			n = len;
		}
		if (b == NULL || b->filled < in + n) {
			ret = s->failed || bi >= BLOCKS_MAX ? MR_ERROR :
				MR_WAIT;
			s->missed = b == NULL ? off : off + (b->filled - in);
			break;
		}
		memcpy(out, b->data + in, n);
		off += n;
		out += n;
		len -= n;
	}
	media_unlock(&s->lock);
	return ret;
}

int64_t bytestore_have_until(struct bytestore *s, int64_t off)
{
	media_lock(&s->lock);
	for (;;) {
		uint32_t bi = block_of(off);
		uint32_t in = (uint32_t)(off % BYTESTORE_BLOCK);
		struct block *b = bi < s->n_blocks ? s->blocks[bi] : NULL;

		if (s->size >= 0 && off >= s->size) {
			off = s->size;
			break;
		}
		if (b == NULL || b->filled <= in) {
			break;
		}
		off += b->filled - in;
		if (b->filled < BYTESTORE_BLOCK) {
			break;
		}
	}
	media_unlock(&s->lock);
	return off;
}

void bytestore_reading_at(struct bytestore *s, int64_t off)
{
	media_lock(&s->lock);
	s->reading = off;
	media_unlock(&s->lock);
}

int64_t bytestore_reading(struct bytestore *s)
{
	int64_t v;

	media_lock(&s->lock);
	v = s->reading;
	media_unlock(&s->lock);
	return v;
}

int64_t bytestore_missed(struct bytestore *s)
{
	int64_t v;

	media_lock(&s->lock);
	v = s->missed;
	s->missed = -1;
	media_unlock(&s->lock);
	return v;
}

uint32_t bytestore_bytes(struct bytestore *s)
{
	uint32_t v;

	media_lock(&s->lock);
	v = s->held * (uint32_t)sizeof(struct block);
	media_unlock(&s->lock);
	return v;
}

uint32_t bytestore_budget(struct bytestore *s)
{
	return s->budget * BYTESTORE_BLOCK;
}

uint32_t bytestore_room_ahead(struct bytestore *s)
{
	return (s->budget - keep_behind_blocks(s) - 1) * BYTESTORE_BLOCK;
}
