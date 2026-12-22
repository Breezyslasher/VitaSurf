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
 * The mixer. Each voice holds a ring of 48 kHz stereo frames, filled by
 * its player through a linear resampler; the mixer thread takes a grain
 * from each voice that is playing, scales and sums them, and hands the
 * grain to the output, which on the Vita is a port of SceAudioOut whose
 * output call waits for room and so paces the thread. Natively the
 * thread sleeps a grain's time instead, and VITASURF_AUDIO_WAV names a
 * file to write what was mixed to.
 */

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "audio_out.h"

#ifdef __vita__
#include <psp2/audioout.h>
#include <psp2/kernel/threadmgr.h>
#else
#include <pthread.h>
#include <time.h>
#include <unistd.h>
#endif

#include "vita_platform.h"

#define GRAIN 512		/* frames a mix, 10.7 ms */
#define RING_FRAMES 16384	/* a voice's queue, 341 ms */
#define VOICES_MAX 16

struct aout_voice {
	bool used;
	int16_t ring[RING_FRAMES * 2];
	uint32_t head;		/* written, in frames, ever increasing */
	uint32_t tail;		/* mixed */
	int vol_q15;		/* 0 to 32768, with mute */
	bool paused;
	double speed;

	/* the resampler: where the next output frame is, in input frames
	 * after the last one taken; and that last one */
	double frac;
	int16_t last_l, last_r;
	bool have_last;

	double in_taken;	/* input frames used, since the flush */
	double step;		/* input frames an output frame */
	uint64_t mixed;		/* output frames mixed since the flush */
};

static struct aout_voice *voices[VOICES_MAX];
/* set up once, by the first to ask: a media thread opening a file and the
 * page's thread starting an AudioContext may both, and each made a mutex,
 * a port and a thread of its own over the other's */
enum { AOUT_NONE, AOUT_MAKING, AOUT_READY, AOUT_FAILED };
static int aout_state = AOUT_NONE;
static int aout_latency;	/* frames the output holds past the mix */

#ifdef __vita__
static SceKernelLwMutexWork aout_mutex;
static SceUID aout_sema = -1;
static int aout_port = -1;
static void lock(void) { sceKernelLockLwMutex(&aout_mutex, 1, NULL); }
static void unlock(void) { sceKernelUnlockLwMutex(&aout_mutex, 1); }
static void wake(void) { if (aout_sema >= 0) sceKernelSignalSema(aout_sema, 1); }
#else
static pthread_mutex_t aout_mutex = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t aout_cond = PTHREAD_COND_INITIALIZER;
static FILE *aout_wav;
static uint32_t aout_wav_frames;
static void lock(void) { pthread_mutex_lock(&aout_mutex); }
static void unlock(void) { pthread_mutex_unlock(&aout_mutex); }
static void wake(void) { pthread_cond_signal(&aout_cond); }
#endif

/* any voice playing with something queued: the thread has work */
static bool busy_locked(void)
{
	int i;

	for (i = 0; i < VOICES_MAX; i++) {
		struct aout_voice *v = voices[i];

		if (v != NULL && !v->paused && v->head != v->tail) {
			return true;
		}
	}
	return false;
}

/* mix a grain into out; false when nothing played */
static bool mix_grain(int16_t *out)
{
	static int32_t acc[GRAIN * 2];
	bool any = false;
	int i, k;

	memset(acc, 0, sizeof(acc));
	lock();
	for (i = 0; i < VOICES_MAX; i++) {
		struct aout_voice *v = voices[i];
		uint32_t n;

		if (v == NULL || v->paused || v->head == v->tail) {
			continue;
		}
		n = v->head - v->tail;
		if (n > GRAIN) {
			n = GRAIN;
		}
		for (k = 0; k < (int)n; k++) {
			uint32_t at = ((v->tail + (uint32_t)k) % RING_FRAMES) * 2;

			acc[2 * k] += (v->ring[at] * v->vol_q15) >> 15;
			acc[2 * k + 1] += (v->ring[at + 1] * v->vol_q15) >> 15;
		}
		v->tail += n;
		v->mixed += n;
		any = true;
	}
	unlock();
	for (k = 0; k < GRAIN * 2; k++) {
		int32_t s = acc[k];

		out[k] = (int16_t)(s > 32767 ? 32767 : (s < -32768 ? -32768 : s));
	}
	return any;
}

#ifdef __vita__
static int aout_thread(SceSize args, void *argp)
{
	static int16_t buf[2][GRAIN * 2];
	int which = 0, quiet = 0;

	(void)args;
	(void)argp;
	for (;;) {
		bool any;

		lock();
		any = busy_locked();
		unlock();
		if (!any && quiet > 8) {
			/* nothing to play: wait to be woken, after a few
			 * grains of silence so the end is not cut */
			sceKernelWaitSema(aout_sema, 1, NULL);
			quiet = 0;
			continue;
		}
		any = mix_grain(buf[which]);
		quiet = any ? 0 : quiet + 1;
		sceAudioOutOutput(aout_port, buf[which]);
		which ^= 1;
	}
	return 0;
}
#else
static void wav_header(FILE *f, uint32_t frames)
{
	uint8_t h[44];
	uint32_t data = frames * 4;

	memcpy(h, "RIFF", 4);
	h[4] = (uint8_t)(data + 36); h[5] = (uint8_t)((data + 36) >> 8);
	h[6] = (uint8_t)((data + 36) >> 16); h[7] = (uint8_t)((data + 36) >> 24);
	memcpy(h + 8, "WAVEfmt ", 8);
	h[16] = 16; h[17] = h[18] = h[19] = 0;
	h[20] = 1; h[21] = 0; h[22] = 2; h[23] = 0;
	h[24] = 0x80; h[25] = 0xbb; h[26] = 0; h[27] = 0;	/* 48000 */
	h[28] = 0x00; h[29] = 0xee; h[30] = 0x02; h[31] = 0;	/* 192000 */
	h[32] = 4; h[33] = 0; h[34] = 16; h[35] = 0;
	memcpy(h + 36, "data", 4);
	h[40] = (uint8_t)data; h[41] = (uint8_t)(data >> 8);
	h[42] = (uint8_t)(data >> 16); h[43] = (uint8_t)(data >> 24);
	fseek(f, 0, SEEK_SET);
	fwrite(h, 1, 44, f);
	fseek(f, 0, SEEK_END);
}

static void *aout_thread(void *arg)
{
	static int16_t buf[GRAIN * 2];
	struct timespec next;
	int quiet = 0;

	(void)arg;
	clock_gettime(CLOCK_MONOTONIC, &next);
	for (;;) {
		bool any;

		pthread_mutex_lock(&aout_mutex);
		while (!busy_locked() && quiet > 8) {
			pthread_cond_wait(&aout_cond, &aout_mutex);
			quiet = 0;
			clock_gettime(CLOCK_MONOTONIC, &next);
		}
		pthread_mutex_unlock(&aout_mutex);
		any = mix_grain(buf);
		quiet = any ? 0 : quiet + 1;
		if (aout_wav != NULL && any) {
			fwrite(buf, 4, GRAIN, aout_wav);
			aout_wav_frames += GRAIN;
			wav_header(aout_wav, aout_wav_frames);
			fflush(aout_wav);
		}
		next.tv_nsec += (long)(GRAIN * 1000000000LL / AOUT_RATE);
		while (next.tv_nsec >= 1000000000L) {
			next.tv_nsec -= 1000000000L;
			next.tv_sec++;
		}
		clock_nanosleep(CLOCK_MONOTONIC, TIMER_ABSTIME, &next, NULL);
	}
	return NULL;
}
#endif

static bool aout_make(void)
{
#ifdef __vita__
	{
		SceUID thid;
		int vol[2] = { SCE_AUDIO_OUT_MAX_VOL, SCE_AUDIO_OUT_MAX_VOL };

		if (sceKernelCreateLwMutex(&aout_mutex, "vitasurf_aout", 0, 0,
					   NULL) < 0) {
			return false;
		}
		aout_sema = sceKernelCreateSema("vitasurf_aout", 0, 0, 1, NULL);
		aout_port = sceAudioOutOpenPort(SCE_AUDIO_OUT_PORT_TYPE_MAIN,
						GRAIN, AOUT_RATE,
						SCE_AUDIO_OUT_MODE_STEREO);
		if (aout_port < 0 || aout_sema < 0) {
			vita_log("media: no audio output (0x%08x)",
				 (unsigned int)aout_port);
			return false;
		}
		sceAudioOutSetVolume(aout_port, SCE_AUDIO_VOLUME_FLAG_L_CH |
				     SCE_AUDIO_VOLUME_FLAG_R_CH, vol);
		/* above everything else, as a late grain is heard: on the
		 * third core, which the main thread is not on */
		thid = sceKernelCreateThread("vitasurf_audio", aout_thread,
					     0x10000100 - 20, 32 * 1024, 0,
					     SCE_KERNEL_CPU_MASK_USER_2, NULL);
		if (thid < 0 || sceKernelStartThread(thid, 0, NULL) < 0) {
			vita_log("media: no audio thread (0x%08x)",
				 (unsigned int)thid);
			return false;
		}
		/* the output holds the grain being played and the one
		 * handed to it */
		aout_latency = GRAIN * 2;
	}
#else
	{
		pthread_t t;
		pthread_attr_t attr;
		const char *wav = getenv("VITASURF_AUDIO_WAV");

		if (wav != NULL) {
			aout_wav = fopen(wav, "wb");
			if (aout_wav != NULL) {
				wav_header(aout_wav, 0);
			}
		}
		pthread_attr_init(&attr);
		pthread_attr_setstacksize(&attr, 64 * 1024);
		pthread_attr_setdetachstate(&attr, PTHREAD_CREATE_DETACHED);
		if (pthread_create(&t, &attr, aout_thread, NULL) != 0) {
			pthread_attr_destroy(&attr);
			return false;
		}
		pthread_attr_destroy(&attr);
		aout_latency = 0;
	}
#endif
	vita_log("media: audio out at %d Hz, %d frames a mix", AOUT_RATE,
		 GRAIN);
	return true;
}

bool aout_init(void)
{
	int state = AOUT_NONE;

	if (__atomic_compare_exchange_n(&aout_state, &state, AOUT_MAKING, false,
					__ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE)) {
		state = aout_make() ? AOUT_READY : AOUT_FAILED;
		__atomic_store_n(&aout_state, state, __ATOMIC_RELEASE);
	}
	/* another thread is at it: a few milliseconds */
	while (state == AOUT_MAKING) {
#ifdef __vita__
		sceKernelDelayThread(1000);
#else
		usleep(1000);
#endif
		state = __atomic_load_n(&aout_state, __ATOMIC_ACQUIRE);
	}
	return state == AOUT_READY;
}

struct aout_voice *aout_voice_new(void)
{
	struct aout_voice *v;
	int i;

	if (!aout_init()) {
		return NULL;
	}
	v = calloc(1, sizeof(*v));
	if (v == NULL) {
		return NULL;
	}
	v->vol_q15 = 32768;
	v->speed = 1.0;
	v->paused = true;
	lock();
	for (i = 0; i < VOICES_MAX; i++) {
		if (voices[i] == NULL) {
			voices[i] = v;
			v->used = true;
			break;
		}
	}
	unlock();
	if (!v->used) {
		free(v);
		return NULL;
	}
	return v;
}

void aout_voice_free(struct aout_voice *v)
{
	int i;

	if (v == NULL) {
		return;
	}
	lock();
	for (i = 0; i < VOICES_MAX; i++) {
		if (voices[i] == v) {
			voices[i] = NULL;
		}
	}
	unlock();
	free(v);
}

static double step_of(const struct aout_voice *v, int rate)
{
	return (double)rate * v->speed / AOUT_RATE;
}

int aout_voice_room(struct aout_voice *v, int rate)
{
	uint32_t free_out;
	double step = step_of(v, rate);

	lock();
	free_out = RING_FRAMES - (v->head - v->tail);
	unlock();
	if (free_out < 4) {
		return 0;
	}
	return (int)((double)(free_out - 2) * step);
}

int aout_voice_push(struct aout_voice *v, const int16_t *in, int frames,
		    int rate)
{
	double step = step_of(v, rate);
	uint32_t free_out, w = 0;
	int used;

	if (frames <= 0 || rate <= 0) {
		return 0;
	}
	lock();
	free_out = RING_FRAMES - (v->head - v->tail);
	unlock();
	v->step = step;
	if (!v->have_last) {
		v->last_l = in[0];
		v->last_r = in[1];
		v->have_last = true;
		v->frac = 1.0;
	}
	/* output frame at position frac between input i-1 (or last) and i */
	while (w < free_out) {
		int i = (int)v->frac;
		double f = v->frac - i;
		int l0, r0, l1, r1;
		uint32_t at;

		if (i >= frames) {
			break;
		}
		if (i == 0) {
			l0 = v->last_l;
			r0 = v->last_r;
		} else {
			l0 = in[2 * (i - 1)];
			r0 = in[2 * (i - 1) + 1];
		}
		l1 = in[2 * i];
		r1 = in[2 * i + 1];
		at = ((v->head + w) % RING_FRAMES) * 2;
		v->ring[at] = (int16_t)(l0 + (int)((l1 - l0) * f));
		v->ring[at + 1] = (int16_t)(r0 + (int)((r1 - r0) * f));
		w++;
		v->frac += step;
	}
	used = (int)v->frac;
	if (used > frames) {
		used = frames;
	}
	if (used > 0) {
		v->last_l = in[2 * (used - 1)];
		v->last_r = in[2 * (used - 1) + 1];
		v->frac -= used;
	}
	lock();
	v->head += w;
	v->in_taken += used;
	unlock();
	wake();
	return used;
}

void aout_voice_volume(struct aout_voice *v, float volume, bool muted)
{
	if (volume < 0) volume = 0;
	if (volume > 1) volume = 1;
	/* a perceived loudness: the HTML standard leaves the curve to
	 * the browser, and browsers apply it linearly */
	v->vol_q15 = muted ? 0 : (int)(volume * 32768.0f);
}

void aout_voice_speed(struct aout_voice *v, double speed)
{
	if (speed < 0.0625) speed = 0.0625;
	if (speed > 16) speed = 16;
	lock();
	v->speed = speed;
	unlock();
}

void aout_voice_pause(struct aout_voice *v, bool paused)
{
	lock();
	v->paused = paused;
	unlock();
	wake();
}

void aout_voice_flush(struct aout_voice *v)
{
	lock();
	v->tail = v->head;
	v->in_taken = 0;
	v->mixed = 0;
	v->frac = 1.0;
	v->have_last = false;
	unlock();
}

double aout_voice_heard(struct aout_voice *v)
{
	double h;
	uint32_t queued;

	lock();
	queued = v->head - v->tail;
	h = v->in_taken - ((double)queued + (double)aout_latency) * v->step;
	if (v->mixed < (uint64_t)aout_latency) {
		h = v->in_taken - (double)queued * v->step -
			(double)v->mixed * v->step;
	}
	unlock();
	return h > 0 ? h : 0;
}

int aout_voice_queued(struct aout_voice *v)
{
	int n;

	lock();
	n = (int)(v->head - v->tail);
	unlock();
	return n;
}

bool aout_voice_drained(struct aout_voice *v)
{
	bool d;

	lock();
	d = v->head == v->tail;
	unlock();
	return d;
}
