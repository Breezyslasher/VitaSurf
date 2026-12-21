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
 * Fetching a media resource into a bytestore as its player reads it:
 * one fetch at a time, each a Range request from a block's start, a
 * new one where the player jumps beyond what is coming, and none past
 * how far ahead the player is let read.
 */

#ifndef VITASURF_MEDIA_FETCH_H
#define VITASURF_MEDIA_FETCH_H

#include <stdbool.h>
#include <stdint.h>

struct nsurl;
struct bytestore;
struct media_fetch;

/**
 * Start fetching url for a media element.
 *
 * \param video whether the element is a video, for Sec-Fetch-Dest
 */
struct media_fetch *media_fetch_new(struct nsurl *url, struct nsurl *referer,
				    bool video, struct bytestore *store);

void media_fetch_free(struct media_fetch *mf);

/**
 * Keep the bytes coming: from where the player reads, or where it
 * waits, up to ahead bytes beyond.
 */
void media_fetch_pump(struct media_fetch *mf, int64_t read_off,
		      int64_t wanted_off, uint32_t ahead);

/** 0, or MP_ERR_NETWORK or MP_ERR_SRC_NOT_SUPPORTED once it failed. */
int media_fetch_error(struct media_fetch *mf);

/** Whether a fetch is running. */
bool media_fetch_active(struct media_fetch *mf);

/** Whether the whole resource has come. */
bool media_fetch_complete(struct media_fetch *mf);

/** The bytes received so far, every fetch together. */
uint64_t media_fetch_received(struct media_fetch *mf);

#endif
