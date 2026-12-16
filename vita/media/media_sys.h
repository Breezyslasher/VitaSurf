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
 * Locks and a clock for the media code, on the Vita's kernel or POSIX.
 */

#ifndef VITASURF_MEDIA_SYS_H
#define VITASURF_MEDIA_SYS_H

#include <stdint.h>

#ifdef __vita__
#include <psp2/kernel/threadmgr.h>
#include <psp2/kernel/processmgr.h>

typedef struct {
	SceKernelLwMutexWork w;
	int made;
} media_mutex;

static inline void media_mutex_init(media_mutex *m, const char *name)
{
	m->made = sceKernelCreateLwMutex(&m->w, name, 0, 0, NULL) >= 0;
}

static inline void media_mutex_destroy(media_mutex *m)
{
	if (m->made) {
		sceKernelDeleteLwMutex(&m->w);
		m->made = 0;
	}
}

static inline void media_lock(media_mutex *m)
{
	sceKernelLockLwMutex(&m->w, 1, NULL);
}

static inline void media_unlock(media_mutex *m)
{
	sceKernelUnlockLwMutex(&m->w, 1);
}

static inline int64_t media_now_us(void)
{
	return (int64_t)sceKernelGetProcessTimeWide();
}
#else
#include <pthread.h>
#include <time.h>

typedef struct {
	pthread_mutex_t m;
} media_mutex;

static inline void media_mutex_init(media_mutex *m, const char *name)
{
	(void)name;
	pthread_mutex_init(&m->m, NULL);
}

static inline void media_mutex_destroy(media_mutex *m)
{
	pthread_mutex_destroy(&m->m);
}

static inline void media_lock(media_mutex *m)
{
	pthread_mutex_lock(&m->m);
}

static inline void media_unlock(media_mutex *m)
{
	pthread_mutex_unlock(&m->m);
}

static inline int64_t media_now_us(void)
{
	struct timespec ts;

	clock_gettime(CLOCK_MONOTONIC, &ts);
	return (int64_t)ts.tv_sec * 1000000 + ts.tv_nsec / 1000;
}
#endif

#endif
