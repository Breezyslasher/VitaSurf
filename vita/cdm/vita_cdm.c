/*
 * Copyright 2026 VitaSurf contributors
 *
 * This file is part of VitaSurf, a PS Vita port of NetSurf.
 * Licensed under the GNU General Public License version 2.
 */

#include <stdbool.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

#include "vita_platform.h"

#include "cdm_host.h"
#include "cdm_log.h"
#include "glibc_shim.h"
#include "vita_cdm.h"

#define CDM_MODULE VITASURF_CDM_DIR "/libwidevinecdm.so"
#define CDM_STORE VITASURF_CDM_DIR "/store"

static bool started, reported;
static uint8_t pssh[64];
static struct vita_cdm_test test;

static void emit(const char *line)
{
	vita_log("%s", line);
}

/* the module is stopping the program: what it said, on the card first */
static void fatal(const char *why)
{
	cdm_log_drain(emit);
	vita_log("cdm: %s; VitaSurf stops here", why);
	vita_log_flush();
}

void vita_cdm_startup(void)
{
	static const uint8_t kid[16] = { 0 };
	struct stat st;

	if (!vita_flag_at_start(VITA_FLAG_CDM_TEST))
		return;
	mkdir(VITASURF_CDM_DIR, 0777);
	if (stat(CDM_MODULE, &st) != 0) {
		vita_log("cdm: the module test is on (Settings, Images and "
			 "video), but there is no module at %s", CDM_MODULE);
		return;
	}
	vita_log("cdm: testing the module at %s (%u KB), on a thread of "
		 "its own", CDM_MODULE, (unsigned int)(st.st_size >> 10));
	glibc_shim_set_fatal(fatal);
	memset(&test, 0, sizeof(test));
	test.module = CDM_MODULE;
	test.store = CDM_STORE;
	test.key_system = "com.widevine.alpha";
	test.init_len = vita_cdm_widevine_pssh(kid, pssh, sizeof(pssh));
	test.init_data = pssh;
	started = vita_cdm_test_start(&test);
	if (!started)
		vita_log("cdm: the module test's thread could not be made");
}

void vita_cdm_tick(void)
{
	bool passed = false;
	unsigned int lost;

	if (!started || reported)
		return;
	lost = cdm_log_drain(emit);
	if (lost != 0)
		vita_log("cdm: %u of the module's log lines were lost", lost);
	if (vita_cdm_test_done(&passed)) {
		cdm_log_drain(emit);
		vita_log("cdm: the module test %s", passed ? "passed" :
			 "did not pass");
		reported = true;
	}
}
