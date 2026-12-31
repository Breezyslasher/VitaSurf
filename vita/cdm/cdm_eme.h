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
#include <stddef.h>
#include <stdint.h>

#include "media.h"

#ifdef __cplusplus
extern "C" {
#endif

/** Whether the user's Widevine module file is there. */
bool vita_cdm_widevine_available(void);

/**
 * Begin to make a CDM instance (a MediaKeys), loading the module first if
 * this is the first: it may take seconds, on the module's own thread, and
 * poll's OP event for *op says how it went. 0 when it could not be begun.
 */
int vita_cdm_media_keys_new(bool persistent_state, uint32_t *op);
/**
 * Let an instance go, whatever was asked of it: from here on no call knows
 * its handle. The module's side goes on the module's thread.
 */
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

enum vita_cdm_event {
	VITA_CDM_EVENT_NONE = 0,
	VITA_CDM_EVENT_MESSAGE,
	VITA_CDM_EVENT_KEYS,
	VITA_CDM_EVENT_EXPIRATION,
	VITA_CDM_EVENT_CLOSED,
	VITA_CDM_EVENT_OP
};

struct vita_cdm_result {
	bool ok;
	uint32_t event;		/* enum vita_cdm_event from poll */
	uint32_t op_id;		/* asynchronous operation, when event is OP */
	bool op_ok;		/* whether that operation succeeded */
	uint32_t exception;	/* cdm::Exception when rejected */
	uint32_t system_code;
	char error[160];
	char *session_id;	/* NUL terminated, length separate */
	uint32_t session_id_len;
	struct vita_cdm_message *messages;
	uint32_t n_messages;
	struct vita_cdm_key *keys;
	uint32_t n_keys;
	bool has_expiration;
	double expiration;	/* cdm::Time, seconds; 0 when none */
	bool not_found;		/* load: the CDM has no such session */
	uint32_t status;	/* policy: the cdm::KeyStatus a key would have */
};

void vita_cdm_result_free(struct vita_cdm_result *r);

/** Create a session and generate its first message (licence request). */
bool vita_cdm_generate(int mk, bool persistent_license,
		       const char *init_type, const uint8_t *init,
		       uint32_t init_len, struct vita_cdm_result *out);

/** Update a session with a licence (or other response). */
bool vita_cdm_update(int mk, const char *sid, uint32_t sid_len,
		     const uint8_t *response, uint32_t response_len,
		     struct vita_cdm_result *out);

/** Load a persistent-licence session. */
bool vita_cdm_load(int mk, const char *sid, uint32_t sid_len,
		   struct vita_cdm_result *out);

/** Close a session. */
bool vita_cdm_close(int mk, const char *sid, uint32_t sid_len,
		    struct vita_cdm_result *out);

/** Remove a session's stored licence data. */
bool vita_cdm_remove(int mk, const char *sid, uint32_t sid_len,
		     struct vita_cdm_result *out);

/** Give the CDM a certificate for messages to its licence server. */
bool vita_cdm_set_server_certificate(int mk, const uint8_t *cert,
				     uint32_t cert_len,
				     struct vita_cdm_result *out);

/** Queue asynchronous operations; they return an id (>0) for poll's OP
 * event, or 0 when the request could not be queued. */
uint32_t vita_cdm_start_generate(int mk, bool persistent_license,
				 const char *init_type, const uint8_t *init,
				 uint32_t init_len);
uint32_t vita_cdm_start_update(int mk, const char *sid, uint32_t sid_len,
			       const uint8_t *response,
			       uint32_t response_len);
uint32_t vita_cdm_start_close(int mk, const char *sid, uint32_t sid_len);
uint32_t vita_cdm_start_set_server_certificate(int mk, const uint8_t *cert,
					       uint32_t cert_len);
/** The status a key would have if it asked for this cdm::HdcpVersion. */
uint32_t vita_cdm_start_policy(int mk, uint32_t hdcp);
uint32_t vita_cdm_start_load(int mk, const char *sid, uint32_t sid_len);
uint32_t vita_cdm_start_remove(int mk, const char *sid, uint32_t sid_len);

/** Take one asynchronous session or operation event, false when none. */
bool vita_cdm_poll(int mk, struct vita_cdm_result *out);

/** Whether any session of the instance has this key as usable. */
bool vita_cdm_key_usable(int mk, const uint8_t kid[16]);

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

/* ---- video decoding inside the module --------------------------------- */
struct vita_cdm_frame {
	uint8_t *data;		/* canonical I420: Y, then U, then V */
	uint32_t size;
	int width, height;
	uint32_t stride[3];
	uint32_t offset[3];
	int64_t timestamp;
};

bool vita_cdm_video_open(int mk, const struct media_track_info *info,
			 char *why, size_t why_len);
/**
 * Decrypt and decode one video sample, or decode one that is clear when
 * crypt is NULL. Returns 1 with out filled, 0 when the decoder needs more
 * data (out untouched), -1 on failure.
 * data == NULL with size == 0 drains the decoder.
 */
int vita_cdm_video_decode(int mk, const struct media_crypt *crypt,
			  const uint8_t *data, uint32_t size,
			  const uint8_t *iv, uint32_t iv_size,
			  const uint8_t *subs, uint32_t n_subs,
			  int64_t timestamp, struct vita_cdm_frame *out);
void vita_cdm_video_reset(int mk);
void vita_cdm_video_close(int mk);
void vita_cdm_frame_free(struct vita_cdm_frame *f);

#ifdef __cplusplus
}
#endif

#endif
