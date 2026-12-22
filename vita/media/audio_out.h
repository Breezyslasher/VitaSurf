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
 * The sound the browser makes: one output at 48 kHz stereo, mixed on a
 * thread of its own from voices, one for each element playing and one
 * for each AudioContext. A voice is fed 16-bit stereo at any rate and
 * resamples it as it takes it; what it has played is the clock its
 * player keeps to.
 */

#ifndef VITASURF_MEDIA_AUDIO_OUT_H
#define VITASURF_MEDIA_AUDIO_OUT_H

#include <stdbool.h>
#include <stdint.h>

#define AOUT_RATE 48000

struct aout_voice;

/** Start the output: false if there is no sound to be had. */
bool aout_init(void);

/** A voice, silent until fed; NULL when the output is not there. */
struct aout_voice *aout_voice_new(void);

void aout_voice_free(struct aout_voice *v);

/**
 * How many frames at rate the voice can take now, at its playback
 * rate.
 */
int aout_voice_room(struct aout_voice *v, int rate);

/**
 * Feed interleaved stereo frames at rate.
 *
 * \return the frames taken, at most what aout_voice_room said
 */
int aout_voice_push(struct aout_voice *v, const int16_t *in, int frames,
		    int rate);

/** Its loudness, 0 to 1, and whether it is muted. */
void aout_voice_volume(struct aout_voice *v, float volume, bool muted);

/** How fast what it is fed plays, 1 the rate it was made at. */
void aout_voice_speed(struct aout_voice *v, double speed);

void aout_voice_pause(struct aout_voice *v, bool paused);

/** Drop what is queued and count from 0 again. */
void aout_voice_flush(struct aout_voice *v);

/**
 * The frames of input heard since the last flush, at the input's rate,
 * less what the output still holds: the player's clock.
 */
double aout_voice_heard(struct aout_voice *v);

/** The output frames queued, not yet mixed. */
int aout_voice_queued(struct aout_voice *v);

/** Whether everything fed has been heard. */
bool aout_voice_drained(struct aout_voice *v);

#endif
