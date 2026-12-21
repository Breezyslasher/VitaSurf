/*
 * Copyright 2026 VitaSurf contributors
 *
 * This file is part of VitaSurf, a PS Vita port of NetSurf.
 * Licensed under the GNU General Public License version 2.
 */

/*
 * Getting Google's Widevine module from Google (VitaSurf), as Kodi's
 * InputStream Helper gets it for 32-bit ARM Linux: Google's list of
 * Chrome OS recovery images is read, the newest and smallest image of a
 * 32-bit ARM Chromebook (bob, kevin, scarlet) is downloaded to the card,
 * resuming where a drop left it, and checked against the list's SHA-1;
 * the image in it is unpacked as a stream, never written out whole, and
 * the module's file copied from the root filesystem; the download is
 * then deleted. Only when the user asks, from Settings, after saying
 * what it is: the module is Google's, under Google's terms.
 */
#ifndef VITASURF_CDM_FETCH_H
#define VITASURF_CDM_FETCH_H

#include <stdbool.h>
#include <stdint.h>

enum cdm_fetch_phase {
	CDM_FETCH_IDLE,
	CDM_FETCH_LIST,		/* reading Google's list of images */
	CDM_FETCH_DOWNLOAD,	/* the image's zip, done of total bytes */
	CDM_FETCH_VERIFY,	/* its SHA-1, done of total bytes */
	CDM_FETCH_UNPACK,	/* the image, done of total bytes, a pass */
	CDM_FETCH_DONE,
	CDM_FETCH_FAILED,
	CDM_FETCH_CANCELLED,
};

struct cdm_fetch_config {
	const char *dir;	/* where the download and the module go */
	const char *list_url;	/* Google's recovery.json */
	const char *ca_bundle;	/* NULL for the system's */
	/* the boards whose images carry a 32-bit ARM module, comma
	 * separated; NULL for bob,kevin,scarlet */
	const char *boards;
};

struct cdm_fetch_status {
	enum cdm_fetch_phase phase;
	uint64_t done, total;
	unsigned int pass;	/* the unpacking's pass over the image */
	char board[16];
	char version[24];
	char why[120];		/* what went wrong, or what was got */
};

/** Begin on a thread of its own; false where one is under way already. */
bool cdm_fetch_start(const struct cdm_fetch_config *c);

/** Stop at the next step; what was downloaded is kept to resume from. */
void cdm_fetch_cancel(void);

/** Where it is. */
void cdm_fetch_get_status(struct cdm_fetch_status *out);

/** Whether a thread is running. */
bool cdm_fetch_running(void);

#endif
