/*
 * Copyright 2026 VitaSurf contributors
 *
 * This file is part of VitaSurf, a PS Vita port of NetSurf.
 * Licensed under the GNU General Public License version 2.
 */

/*
 * A content decryption module the user has put on the memory card
 * (VitaSurf), run through the CDM interface it is built for (Chromium's,
 * vita/cdm/api), as a browser runs it: on a thread of its own, called
 * only from there, its calls to the host answered there. No module
 * comes with VitaSurf. The module is loaded as it is and used as it is
 * made to be used; nothing is read out of it.
 *
 * So far this is the module test: load it, start an instance, initialise
 * it and ask it for a licence request, logging each step and every
 * import, file or call it wanted that this system does not have. Where
 * the module refuses, the test stops there.
 */
#ifndef VITASURF_CDM_HOST_H
#define VITASURF_CDM_HOST_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

struct vita_cdm_test {
	const char *module;	/**< the module's path */
	const char *store;	/**< a directory for its own files */
	const char *key_system;	/**< e.g. com.widevine.alpha */
	const uint8_t *init_data; /**< cenc init data (pssh boxes) */
	size_t init_len;
	/* for a module the test can give a licence to (the test module):
	 * the licence, and a sample to decrypt with what it gives */
	const uint8_t *licence;
	size_t licence_len;
	const uint8_t *key_id;	/**< 16 bytes */
	const uint8_t *sample;
	size_t sample_len;
	const uint8_t *iv;	/**< 16 bytes */
	const uint8_t *expect;	/**< the sample decrypted */
};

/**
 * Begin the module test on a thread of its own; its lines go to the
 * CDM log (cdm_log.h). The test's strings and buffers must live until
 * it is done.
 *
 * \return false where the thread could not be made
 */
bool vita_cdm_test_start(const struct vita_cdm_test *t);

/**
 * Whether the test has ended, and if so whether every step it took
 * succeeded.
 */
bool vita_cdm_test_done(bool *passed);

/** Widevine's cenc init data (a pssh box) for one key ID, for the test. */
size_t vita_cdm_widevine_pssh(const uint8_t key_id[16], uint8_t *out,
			      size_t cap);

#ifdef __cplusplus
}
#endif

#endif
