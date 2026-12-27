/*
 * Copyright 2026 VitaSurf contributors
 *
 * This file is part of VitaSurf, a PS Vita port of NetSurf.
 * Licensed under the GNU General Public License version 2.
 */

/*
 * The module test (vita/cdm) on Linux ARM, under qemu-arm: the stand-in
 * module (fake-cdm.cpp) is loaded by VitaSurf's own loader with the
 * glibc stand-ins, as the Vita loads a real one, and taken through
 * initialisation (a timer and a file), a session, a licence and a
 * Decrypt. tests/cdm/run.sh builds and runs it.
 *
 *   cdm-load-test MODULE STORE_DIR
 */

#include <stdbool.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>

#include "cdm_host.h"
#include "cdm_log.h"
#include "cdm_trace.h"
#include "elf_arm.h"

static void emit(const char *line)
{
	printf("%s\n", line);
}

int main(int argc, char **argv)
{
	static uint8_t key[16], kid[16], iv[16], sample[64], expect[64];
	static uint8_t pssh[64];
	struct vita_cdm_test t;
	unsigned int i, waited = 0;
	bool passed = false;

	if (argc < 3) {
		fprintf(stderr, "usage: cdm-load-test MODULE STORE_DIR "
			"[TRACE_FILE]\n");
		return 2;
	}
	setvbuf(stdout, NULL, _IOLBF, 0);
	if (argc > 3) {
		if (!cdm_trace_start(argv[3])) {
			fprintf(stderr, "the trace could not be made at %s\n",
				argv[3]);
			return 2;
		}
		elf_set_call_hook(cdm_trace_wrap);
	}
	for (i = 0; i < 16; i++) {
		key[i] = (uint8_t)(0x10 + i);
		kid[i] = (uint8_t)(0xa0 + i);
		iv[i] = (uint8_t)(0x40 + 3 * i);
	}
	for (i = 0; i < sizeof(sample); i++) {
		expect[i] = (uint8_t)("plain text of a sample, sixty-four bytes long, in the clear....."[i]);
		sample[i] = expect[i] ^ key[i % 16] ^ iv[i % 16];
	}
	memset(&t, 0, sizeof(t));
	t.module = argv[1];
	t.store = argv[2];
	t.key_system = "org.vitasurf.fake";
	t.init_len = vita_cdm_widevine_pssh(kid, pssh, sizeof(pssh));
	t.init_data = pssh;
	t.licence = key;
	t.licence_len = 16;
	t.key_id = kid;
	t.sample = sample;
	t.sample_len = sizeof(sample);
	t.iv = iv;
	t.expect = expect;
	if (!vita_cdm_test_start(&t)) {
		printf("FAIL: the test did not start\n");
		return 1;
	}
	while (!vita_cdm_test_done(&passed) && waited < 40000) {
		cdm_log_drain(emit);
		fflush(stdout);
		cdm_log_written();
		usleep(20000);
		waited += 20;
	}
	usleep(400000);
	cdm_log_drain(emit);
	printf("%s\n", passed ? "PASS" : "FAIL");
	return passed ? 0 : 1;
}
