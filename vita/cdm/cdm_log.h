/*
 * Copyright 2026 VitaSurf contributors
 *
 * This file is part of VitaSurf, a PS Vita port of NetSurf.
 * Licensed under the GNU General Public License version 2.
 */

/*
 * The content decryption module's log lines (VitaSurf). The module runs
 * on threads of its own, and the browser's log is the main thread's, so
 * each line is kept under a lock until the main thread takes it.
 */
#ifndef VITASURF_CDM_LOG_H
#define VITASURF_CDM_LOG_H

#include <stdbool.h>
#include <stddef.h>

/** Keep a line for the main thread's log; safe from any thread. */
void cdm_log(const char *fmt, ...) __attribute__((format(printf, 1, 2)));

/**
 * Hand each line kept so far to emit, in order, and forget them.
 *
 * \return how many lines were dropped since the last drain, the queue
 *	   having been full
 */
unsigned int cdm_log_drain(void (*emit)(const char *line));

/**
 * The drain's side: how many lines it has taken that are not yet known to
 * be written where they go, and that they now are (after the log file is
 * flushed, as a crash loses what its buffer holds).
 */
unsigned int cdm_log_unwritten(void);
void cdm_log_written(void);

/**
 * Wait up to `ms` for every line logged so far to be drained and written
 * (true when they were). The module's code runs on the thread that logs,
 * and a crash in it takes the lines still queued, or still in the log
 * file's buffer, with it, so the loader waits before running any.
 */
bool cdm_log_settle(unsigned int ms);

#endif
