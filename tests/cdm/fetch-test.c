/*
 * Copyright 2026 VitaSurf contributors
 *
 * This file is part of VitaSurf, a PS Vita port of NetSurf.
 * Licensed under the GNU General Public License version 2.
 */

/*
 * The module fetcher (vita/cdm/cdm_fetch.c) natively, against the stand-in
 * image make-recovery.py makes and recovery-server.py serves; run by
 * tests/cdm/fetch-test.sh.
 *
 *   fetch-test DIR LIST_URL
 */

#include <stdio.h>
#include <unistd.h>

#include "cdm_fetch.h"
#include "cdm_log.h"

static void emit(const char *line)
{
	printf("%s\n", line);
}

int main(int argc, char **argv)
{
	struct cdm_fetch_config c = { 0 };
	struct cdm_fetch_status s;
	unsigned int ticks = 0;

	if (argc < 3)
		return 2;
	setvbuf(stdout, NULL, _IOLBF, 0);
	c.dir = argv[1];
	c.list_url = argv[2];
	if (!cdm_fetch_start(&c))
		return 1;
	while (cdm_fetch_running() && ticks < 6000) {
		usleep(20000);
		cdm_log_drain(emit);
		if (++ticks % 50 == 0) {
			cdm_fetch_get_status(&s);
			printf("status: phase %d, %u of %u KB, pass %u\n",
			       (int)s.phase, (unsigned int)(s.done >> 10),
			       (unsigned int)(s.total >> 10), s.pass);
		}
	}
	cdm_log_drain(emit);
	cdm_fetch_get_status(&s);
	printf("end: phase %d, board %s, version %s: %s\n", (int)s.phase,
	       s.board, s.version, s.why);
	return s.phase == CDM_FETCH_DONE ? 0 : 1;
}
