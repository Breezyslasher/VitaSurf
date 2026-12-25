/*
 * Copyright 2026 VitaSurf contributors
 *
 * This file is part of VitaSurf, a PS Vita port of NetSurf.
 * Licensed under the GNU General Public License version 2.
 */

/*
 * Widevine through Chromium's CDM interface for the browser's Encrypted
 * Media Extensions (VitaSurf).  The module is loaded as it is; this side
 * is its host, one service thread for the module's calls and one CDM
 * instance per MediaKeys.
 */
#ifndef VITASURF_CDM_EME_H
#define VITASURF_CDM_EME_H

#include <stdbool.h>
#include <stdint.h>

#include "media.h"

#ifdef __cplusplus
extern "C" {
#endif

/** Whether the user's Widevine module file is there. */
bool vita_cdm_widevine_available(void);

/** Create a CDM instance (a MediaKeys); 0 when it could not be made. */
int vita_cdm_media_keys_new(void);
void vita_cdm_media_keys_free(int mk);

struct vita_cdm_message {
	uint8_t *data;
	uint32_t len;
	uint32_t type;		/* cdm::MessageType */
};

struct vita_cdm_key {
	uint8_t *kid;
	uint32_t kid_len;
	uint32_t status;	/* cdm::KeyStatus */
};

struct vita_cdm_result {
	bool ok;
	uint32_t exception;	/* cdm::Exception when rejected */
	uint32_t system_code;
	char error[160];
	char *session_id;	/* NUL terminated, length separate */
	uint32_t session_id_len;
	struct vita_cdm_message *messages;
	uint32_t n_messages;
	struct vita_cdm_key *keys;
	uint32_t n_keys;
};

void vita_cdm_result_free(struct vita_cdm_result *r);

/** Create a session and generate its first message (licence request). */
bool vita_cdm_generate(int mk, const char *init_type,
		       const uint8_t *init, uint32_t init_len,
		       struct vita_cdm_result *out);

/** Update a session with a licence (or other response). */
bool vita_cdm_update(int mk, const char *sid, uint32_t sid_len,
		     const uint8_t *response, uint32_t response_len,
		     struct vita_cdm_result *out);

/** Close a session. */
bool vita_cdm_close(int mk, const char *sid, uint32_t sid_len,
		    struct vita_cdm_result *out);

/**
 * Decrypt one sample with the instance's CDM, in place into a new buffer.
 * Returns true with *out and *out_len set (a buffer allocated (free with vita_cdm_free) when
 * by malloc; free with vita_cdm_free) when the CDM had the key; false
 * when it did not (or failed).
 */
bool vita_cdm_decrypt(int mk, const struct media_crypt *crypt,
		      uint8_t *data, uint32_t size,
		      const uint8_t *iv, uint32_t iv_size,
		      const uint8_t *subs, uint32_t n_subs,
		      int64_t timestamp, uint8_t **out, uint32_t *out_len);
void vita_cdm_free(void *p);

#ifdef __cplusplus
}
#endif

#endif
