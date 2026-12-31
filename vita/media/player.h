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
 * Playing one media resource for one element: the bytes come through a
 * bytestore that the caller fills; a media thread, shared by every
 * player, demuxes and decodes ahead; the main thread asks for the
 * player's state and the picture to show at each tick, which keeps
 * time by the sound heard, or by the clock for video without sound.
 */

#ifndef VITASURF_MEDIA_PLAYER_H
#define VITASURF_MEDIA_PLAYER_H

#include "media.h"
#include "bytestore.h"

/* HTMLMediaElement's readyState */
enum {
	MP_HAVE_NOTHING = 0,
	MP_HAVE_METADATA = 1,
	MP_HAVE_CURRENT_DATA = 2,
	MP_HAVE_FUTURE_DATA = 3,
	MP_HAVE_ENOUGH_DATA = 4
};

/* MediaError's codes */
enum {
	MP_ERR_ABORTED = 1,
	MP_ERR_NETWORK = 2,
	MP_ERR_DECODE = 3,
	MP_ERR_SRC_NOT_SUPPORTED = 4
};

/* what happened since the last status, for the element's events */
enum {
	MPE_METADATA = 1 << 0,	/* duration and size known */
	MPE_DURATION = 1 << 1,
	MPE_RESIZE = 1 << 2,
	MPE_ENDED = 1 << 3,
	MPE_ERROR = 1 << 4,
	MPE_SEEKED = 1 << 5,
	MPE_WAITING = 1 << 6,
	MPE_PLAYING = 1 << 7,	/* playing again after waiting */
	MPE_FRAME = 1 << 8	/* a new picture to show */
};

struct mplayer;

struct mplayer_status {
	int ready_state;
	bool has_video;
	bool has_audio;
	int video_width, video_height;	/* the picture's size as shown */
	double duration;		/* seconds, NaN not known */
	double current_time;
	double buffered_end;		/* seconds ahead are in hand to here */
	bool ended;
	bool waiting;
	bool seeking;
	int error;			/* an MP_ERR_*, or 0 */
	char error_msg[96];
	uint32_t events;
	const char *format;		/* the container, for the log */
};

/** A player reading through store, which it does not own. */
struct mplayer *mplayer_new(struct bytestore *store);

struct mse_source;

/** A player of a MediaSource's buffers, which it holds a reference to. */
struct mplayer *mplayer_new_mse(struct mse_source *src);

/** Stop and free; the store is the caller's to free after. */
void mplayer_free(struct mplayer *p);

void mplayer_play(struct mplayer *p);

void mplayer_pause(struct mplayer *p);

void mplayer_seek(struct mplayer *p, double t);

void mplayer_volume(struct mplayer *p, double volume, bool muted);

void mplayer_rate(struct mplayer *p, double rate);

/**
 * Where its sound goes instead of the output (a MediaElementAudioSourceNode),
 * or NULL for the output again. fn is called on the media thread with the
 * player's lock held: with pcm NULL for the frames it has room for, else
 * with interleaved stereo frames at rate, and the element's volume.
 */
typedef int (*mplayer_sink_fn)(void *ctx, const int16_t *pcm, int frames,
			       int rate, double volume, bool muted);
void mplayer_set_sink(struct mplayer *p, mplayer_sink_fn fn, void *ctx);

/**
 * The player's state now, with the events since the last call: called
 * each tick on the main thread, which moves the clock on and chooses
 * the picture.
 */
void mplayer_status(struct mplayer *p, struct mplayer_status *st);

/**
 * Copy the picture to show into dst, scaled to w by h, if it changed.
 *
 * \return true when dst was written
 */
/** Where the video or sound is now, in seconds, between two ticks too
 * (VitaSurf). */
double mplayer_time(struct mplayer *p);

/** Whether a picture is waiting for mplayer_take_frame (VitaSurf). */
bool mplayer_frame_waiting(struct mplayer *p);

bool mplayer_take_frame(struct mplayer *p, uint8_t *dst, int dst_stride,
			int w, int h, bool bgra);

/**
 * Memory for decoded pictures that the GPU can draw from (VitaSurf): set
 * before a player is made, by a frontend that composites video on the
 * GPU, and kept by that player. alloc gives a picture w by h, its first byte and its row
 * stride, and a handle the frontend knows it by, or NULL, when the
 * picture goes to ordinary memory; release lets a handle go, from any
 * thread, the frontend freeing it once the GPU no longer reads it.
 * Without them every picture is in ordinary memory, as in the harness.
 * copy, or NULL, puts len bytes of a decoder's picture there with something
 * quicker than the processor, or says false and the processor does.
 */
struct mplayer_frame_mem {
	void *(*alloc)(int w, int h, uint8_t **pixels, int *stride);
	void (*release)(void *handle);
	bool (*copy)(void *to, const void *from, size_t len);
};
void mplayer_set_frame_mem(const struct mplayer_frame_mem *mem);

/**
 * The picture to show, if it changed, as the handle its memory has
 * (mplayer_frame_mem), without copying it (VitaSurf). The slot is held,
 * neither written nor given out again, until mplayer_release_slot(),
 * since the GPU may read it after another is shown.
 *
 * 
eturn true with *handle, its size and *slot set; false when no new
 *         picture waits, or it is in ordinary memory (take it with
 *         mplayer_take_frame instead)
 */
bool mplayer_take_handle(struct mplayer *p, void **handle, int *w, int *h,
			 int *slot);

/**
 * The picture due now by the clock while it plays, taken as
 * mplayer_take_handle() takes one (VitaSurf), for a thread other than
 * the main one: the surface puts video pictures up at their own times
 * while the main thread is busy, where they had waited for its next
 * screen, ten a second while youtube.com's controls showed in build
 * 1007's log. A seek, a pause, the first picture and the events stay
 * with mplayer_status() on the main thread.
 *
 * \return true with *handle, its size and *slot set; false when none
 *         is due, it is not playing, or the picture is not the GPU's
 */
bool mplayer_take_due_handle(struct mplayer *p, void **handle, int *w,
			     int *h, int *slot);

/** How it plays, for the log (VitaSurf). */
void mplayer_describe(struct mplayer *p, char *buf, size_t len);

/** The GPU has done with a slot mplayer_take_handle gave out. */
void mplayer_release_slot(struct mplayer *p, int slot);

/** Where the player reads, and where it waits for bytes (or -1). */
int64_t mplayer_read_offset(struct mplayer *p);
int64_t mplayer_wanted_offset(struct mplayer *p);

/** Whether the player is playing, or will be once it can. */
bool mplayer_wants_data(struct mplayer *p);

/** The bytes it holds, decoded pictures and tables. */
uint32_t mplayer_bytes(struct mplayer *p);

#endif
