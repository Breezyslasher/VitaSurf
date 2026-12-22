/*
 * Copyright 2026 VitaSurf contributors
 *
 * This file is part of VitaSurf, a PS Vita port of NetSurf.
 * Licensed under the GNU General Public License version 2.
 */

#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

#include "libnsfb.h"
#include "vita_platform.h"
#include "vita_settings.h"

#include "cdm_fetch.h"
#include "cdm_host.h"
#include "cdm_log.h"
#include "cdm_trace.h"
#include "elf_arm.h"
#include "glibc_shim.h"
#include "vita_cdm.h"

#define CDM_MODULE VITASURF_CDM_MODULE
#define CDM_STORE VITASURF_CDM_DIR "/store"
/* Google's list of Chrome OS recovery images, which Chrome OS Recovery
   and InputStream Helper read */
#define CDM_RECOVERY_LIST \
	"https://dl.google.com/dl/edgedl/chromeos/recovery/recovery.json"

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
	/* off before any of its code runs, as a module that crashes would
	   otherwise crash every start after this one */
	vita_flag_save(VITA_FLAG_CDM_TEST, false);
	vita_log("cdm: the test runs once: Settings turns it on again");
	vita_log_flush();
	{
		unsigned int kb;
		int e;

		vita_heap_cdm_info(&kb, &e);
		if (kb != 0)
			vita_log("cdm: %u KB were set aside before the heap "
				 "was taken, for the module to run from", kb);
		else if (e == -1)
			vita_log("cdm: nothing was set aside for the module, "
				 "as it could not be read as a 32-bit ARM ELF "
				 "file");
		else if (e != 0)
			vita_log("cdm: the memory for the module could not "
				 "be set aside (0x%08x)", (unsigned int)e);
	}
	glibc_shim_set_fatal(fatal);
	glibc_shim_install_syscall_handler();
	if (vita_flag_at_start(VITA_FLAG_CDM_TRACE)) {
		if (cdm_trace_start(VITASURF_CDM_TRACE)) {
			elf_set_call_hook(cdm_trace_wrap);
			vita_log("cdm: every call the module makes into VitaSurf "
				 "goes to %s as it is made", VITASURF_CDM_TRACE);
		} else {
			vita_log("cdm: the trace of the module's calls could "
				 "not be made at %s", VITASURF_CDM_TRACE);
		}
	}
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

static bool fetching;

void vita_cdm_fetch_toggle(void)
{
	struct cdm_fetch_config c;

	if (cdm_fetch_running()) {
		vita_log("cdm: getting the module: asked to stop");
		cdm_fetch_cancel();
		return;
	}
	c.dir = VITASURF_CDM_DIR;
	c.list_url = CDM_RECOVERY_LIST;
	c.ca_bundle = VITASURF_CA_BUNDLE;
	c.boards = NULL;
	vita_log("cdm: getting Google's Widevine module from a Chrome OS "
		 "recovery image, as the user asked");
	fetching = cdm_fetch_start(&c);
}

void vita_cdm_fetch_describe(char *label, size_t llen, char *about,
			     size_t alen)
{
	struct cdm_fetch_status s;
	struct stat st;
	bool have = stat(VITASURF_CDM_DIR "/libwidevinecdm.so", &st) == 0;

	cdm_fetch_get_status(&s);
	switch (s.phase) {
	case CDM_FETCH_LIST:
		snprintf(label, llen, "Getting the module: reading Google's list");
		break;
	case CDM_FETCH_DOWNLOAD:
		snprintf(label, llen, "Getting the module: downloading, %u of %u MB",
			 (unsigned int)(s.done >> 20), (unsigned int)(s.total >> 20));
		break;
	case CDM_FETCH_VERIFY:
		snprintf(label, llen, "Getting the module: checking, %u of %u MB",
			 (unsigned int)(s.done >> 20), (unsigned int)(s.total >> 20));
		break;
	case CDM_FETCH_UNPACK:
		snprintf(label, llen, "Getting the module: unpacking (pass %u), "
			 "%u of %u MB", s.pass, (unsigned int)(s.done >> 20),
			 (unsigned int)(s.total >> 20));
		break;
	case CDM_FETCH_DONE:
		snprintf(label, llen, "Got the Widevine module (%s)", s.why);
		break;
	case CDM_FETCH_FAILED:
		snprintf(label, llen, "Getting the module failed: Cross tries again");
		break;
	case CDM_FETCH_CANCELLED:
		snprintf(label, llen, "Getting the module stopped: Cross carries on");
		break;
	default:
		snprintf(label, llen, "Get the Widevine module from Google%s",
			 have ? " (there is one)" : "");
		break;
	}
	if (cdm_fetch_running())
		snprintf(about, alen, "Cross stops it. What was downloaded is "
			 "kept, and getting the module again carries on from "
			 "there. The download is %s's Chrome OS %s.",
			 s.board[0] ? s.board : "a Chromebook",
			 s.version[0] ? s.version : "image");
	else if (s.phase == CDM_FETCH_FAILED || s.phase == CDM_FETCH_CANCELLED)
		snprintf(about, alen, "%s. The log says more.", s.why);
	else
		snprintf(about, alen, "Downloads Google's Chrome OS recovery "
			 "image for a 32-bit ARM Chromebook (1.2 GB: the card "
			 "needs that free), takes Google's Widevine module out "
			 "of it into ux0:data/VitaSurf/cdm and deletes the "
			 "image, as Kodi's InputStream Helper does. It is "
			 "Google's software, under Google's terms. Press Cross "
			 "twice to start.");
}

void vita_cdm_tick(void)
{
	bool passed = false;
	unsigned int lost;

	if (fetching) {
		static unsigned long long last;
		unsigned long long now = vita_now_us();

		cdm_log_drain(emit);
		if (!cdm_fetch_running())
			fetching = false;
		/* the row's progress, while Settings is open */
		if (now - last > 500000 || !fetching) {
			last = now;
			if (vita_settings_is_open())
				vita_settings_refresh();
		}
	}
	if (!started || reported)
		goto written;
	lost = cdm_log_drain(emit);
	if (lost != 0)
		vita_log("cdm: %u of the module's log lines were lost", lost);
	if (vita_cdm_test_done(&passed)) {
		cdm_log_drain(emit);
		vita_log("cdm: the module test %s", passed ? "passed" :
			 "did not pass");
		reported = true;
	}
written:
	/* on the card before the module's code runs (cdm_log_settle) */
	if (cdm_log_unwritten() != 0) {
		vita_log_flush();
		cdm_log_written();
	}
}
