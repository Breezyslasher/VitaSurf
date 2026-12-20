/*
 * Copyright 2026 VitaSurf contributors
 *
 * This file is part of VitaSurf, a PS Vita port of NetSurf.
 * Licensed under the GNU General Public License version 2.
 */

/*
 * The content decryption module test on the Vita (VitaSurf): with
 * Settings' "Test a content decryption module" on, the module the user
 * has put at ux0:data/VitaSurf/cdm/libwidevinecdm.so is loaded as the
 * browser starts and asked for a licence request (cdm_host.h), its lines
 * going to the log from the main loop.
 */
#ifndef VITASURF_VITA_CDM_H
#define VITASURF_VITA_CDM_H

/** From vita_platform_init(): begin the test where it is asked for. */
void vita_cdm_startup(void);

/** From the main loop: the module's log lines into the log. */
void vita_cdm_tick(void);

#endif
