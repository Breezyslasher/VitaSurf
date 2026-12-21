/*
 * Copyright 2026 VitaSurf contributors
 *
 * This file is part of VitaSurf, a PS Vita port of NetSurf.
 * Licensed under the GNU General Public License version 2.
 */

#include <pthread.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>
#ifdef __vita__
#include <psp2/kernel/threadmgr.h>
#else
#include <unistd.h>
#endif

#include "cdm_log.h"

/* a ring of lines, oldest first; 128 KB at most */
#define LOG_LINES 512
#define LOG_LINE 256

static pthread_mutex_t lock = PTHREAD_MUTEX_INITIALIZER;
static char lines[LOG_LINES][LOG_LINE];
static unsigned int head, count, dropped;

void cdm_log(const char *fmt, ...)
{
	char buf[LOG_LINE];
	va_list ap;

	va_start(ap, fmt);
	vsnprintf(buf, sizeof(buf), fmt, ap);
	va_end(ap);
	pthread_mutex_lock(&lock);
	if (count == LOG_LINES) {
		dropped++;
	} else {
		memcpy(lines[(head + count) % LOG_LINES], buf, LOG_LINE);
		count++;
	}
	pthread_mutex_unlock(&lock);
}

unsigned int cdm_log_drain(void (*emit)(const char *line))
{
	char buf[LOG_LINE];
	unsigned int lost;

	for (;;) {
		pthread_mutex_lock(&lock);
		if (count == 0) {
			lost = dropped;
			dropped = 0;
			pthread_mutex_unlock(&lock);
			return lost;
		}
		memcpy(buf, lines[head], LOG_LINE);
		head = (head + 1) % LOG_LINES;
		count--;
		pthread_mutex_unlock(&lock);
		emit(buf);
	}
}

bool cdm_log_settle(unsigned int ms)
{
	unsigned int waited = 0, left;

	for (;;) {
		pthread_mutex_lock(&lock);
		left = count;
		pthread_mutex_unlock(&lock);
		if (left == 0)
			return true;
		if (waited >= ms)
			return false;
#ifdef __vita__
		sceKernelDelayThread(20000);
#else
		usleep(20000);
#endif
		waited += 20;
	}
}
