/*
 * Copyright 2026 VitaSurf contributors
 *
 * This file is part of VitaSurf, a port of NetSurf, http://www.netsurf-browser.org/
 *
 * VitaSurf is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation; version 2 of the License.
 */

/**
 * \file
 * Media Source Extensions' buffers, as the W3C specification has them:
 * a source for each MediaSource attached to an element, a buffer for
 * each SourceBuffer, and in each buffer a track buffer for each track
 * its initialization segment names. Appended bytes go through the
 * segment parser loop (ISO BMFF: init segments and moof/mdat media
 * segments) and each coded frame through the coded frame processing
 * algorithm, into frames kept in decode order with their bytes. The
 * player reads them through a cursor of its own. Appends, removals and
 * the rest run on the main thread; the player reads on the media
 * thread; the source's lock is around both.
 */

#ifndef VITASURF_MEDIA_MSE_H
#define VITASURF_MEDIA_MSE_H

#include "media.h"

struct mse_source;
struct mse_buffer;

/** What an append came to. */
enum mse_result {
	MSE_OK = 0,
	MSE_DECODE_ERROR = 1,	/**< the bytes are not a valid stream */
	MSE_QUOTA = 2		/**< no room, after eviction */
};

struct mse_source *mse_source_new(void);

/** A source is held by its element's player and by the page. */
void mse_source_ref(struct mse_source *s);
void mse_source_unref(struct mse_source *s);

/**
 * A buffer for a MIME type isTypeSupported accepts.
 *
 * \param quota the bytes its frames may hold
 */
struct mse_buffer *mse_buffer_new(struct mse_source *s, const char *type,
				  uint32_t quota);

/** removeSourceBuffer: its frames go with it. */
void mse_buffer_free(struct mse_buffer *b);

/**
 * appendBuffer's bytes, through the segment parser loop and the coded
 * frame processing algorithm.
 *
 * \param now_us the element's current time, which eviction keeps
 */
enum mse_result mse_append(struct mse_buffer *b, const uint8_t *data,
			   uint32_t len, int64_t now_us, char *why,
			   size_t why_len);

/** abort(): the parser starts again, as the reset parser state has it. */
void mse_reset_parser(struct mse_buffer *b);

/** remove(start, end), in microseconds. */
void mse_remove(struct mse_buffer *b, int64_t start, int64_t end);

void mse_set_offset(struct mse_buffer *b, int64_t offset_us);
int64_t mse_get_offset(struct mse_buffer *b);
void mse_set_sequence(struct mse_buffer *b, bool sequence);
void mse_set_window(struct mse_buffer *b, int64_t start, int64_t end);

/** Whether its first initialization segment has come. */
bool mse_buffer_initialised(struct mse_buffer *b);

/** The buffer's ranges: the intersection of its tracks' (pairs, us). */
int mse_buffer_ranges(struct mse_buffer *b, int64_t *out, int max);

/** The source's ranges, the intersection of every buffer's. */
int mse_source_ranges(struct mse_source *s, int64_t *out, int max);

/** The highest end time of any frame in any buffer, or 0. */
int64_t mse_highest_end(struct mse_source *s);

/** The duration, -1 for NaN, INT64_MAX for +Infinity. */
void mse_set_duration(struct mse_source *s, int64_t us);
int64_t mse_duration(struct mse_source *s);

/** endOfStream() (true), or an append reopening it (false). */
void mse_set_ended(struct mse_source *s, bool ended);

/** The bytes its frames hold. */
uint32_t mse_bytes(struct mse_source *s);

/* --- the player's side ------------------------------------------------ */

/**
 * A configuration's references: it stays as it is until the last goes,
 * whatever becomes of the buffer it came in. Any thread, no lock.
 */
const struct media_track_info *mse_cfg_ref(const struct media_track_info *cfg);
void mse_cfg_unref(const struct media_track_info *cfg);

struct mse_cursor {
	int64_t last_dts;	/* the last frame taken */
	bool started;
	bool seeking;
	int64_t seek_us;
	/* the configuration of the last frame taken, or the one the player
	 * opened with: a reference */
	const struct media_track_info *cfg;
	/* when video is decoded inside the CDM: the last frame's encryption
	 * details and the subsamples copied for its decoder */
	bool cdm_encrypted;
	struct media_crypt cdm_crypt;
	uint8_t cdm_iv[16];
	uint8_t cdm_iv_size;
	uint16_t cdm_n_subs;
	uint8_t *cdm_subs;
	uint32_t cdm_subs_cap;
};
void mse_cursor_clear(struct mse_cursor *cur);

/**
 * The tracks to play, once every buffer has had its first
 * initialization segment: false until then. Each configuration given is a
 * reference the caller lets go of with mse_cfg_unref().
 */
bool mse_tracks(struct mse_source *s, const struct media_track_info **video,
		const struct media_track_info **audio);

/**
 * The next frame of the video (MK_VIDEO) or audio track, its bytes
 * copied into *buf.
 *
 * \param changed set when it was coded with another configuration than the
 *        cursor's, which is now its
 * \return MR_OK, MR_WAIT until more is appended, MR_END after endOfStream
 */
int mse_next(struct mse_source *s, enum media_kind kind,
	     struct mse_cursor *cur, struct media_packet *pkt, uint8_t **buf,
	     uint32_t *cap, bool *changed);

/** Put a cursor at the random access point at or before t. */
void mse_seek(struct mse_source *s, struct mse_cursor *cur, int64_t t);

/**
 * Seconds in hand ahead of now on every track, or a large number
 * when the source has ended and they reach its end.
 */
double mse_ahead(struct mse_source *s, int64_t now_us);

/** Whether the source has ended. */
bool mse_ended(struct mse_source *s);

/* --- Encrypted Media Extensions ----------------------------------------- */

/**
 * A content key for a key ID: frames waiting for it are decrypted, and
 * those appended later decrypt as they come.
 */
void mse_add_key(struct mse_source *s, const uint8_t kid[16],
		 const uint8_t key[16]);

/**
 * The next init data an initialization segment's pssh boxes gave, for
 * the element's encrypted event; the caller frees *data.
 */
bool mse_take_init_data(struct mse_source *s, uint8_t **data, uint32_t *len);

/** Whether the player waits at a frame whose key has not come. */
bool mse_waiting_for_key(struct mse_source *s);

/** The frames decrypted since last asked and the time it took. */
void mse_decrypt_stats(struct mse_source *s, unsigned int *frames,
		       unsigned int *us);

/**
 * A decryption of encrypted frames other than Clear Key (Widevine on
 * Vita): called on the media thread with the frame's bytes and Common
 * Encryption fields, decrypting in place when it has the key.  NULL goes
 * back to Clear Key.
 */
typedef bool (*mse_decrypt_fn)(void *ctx, const struct media_crypt *crypt,
			       uint8_t *data, uint32_t size,
			       const uint8_t *iv, uint32_t iv_size,
			       const uint8_t *subs, uint32_t n_subs,
			       int64_t timestamp);
void mse_set_decryptor(struct mse_source *s, mse_decrypt_fn fn, void *ctx);

/** Decode video frames inside a Widevine instance (0 returns to player
 * decoding). */
void mse_set_cdm_decoder(struct mse_source *s, int mk);
int mse_cdm_handle(struct mse_source *s);

typedef bool (*mse_key_check_fn)(void *ctx, const uint8_t kid[16]);
void mse_set_key_checker(struct mse_source *s, mse_key_check_fn fn,
			 void *ctx);

#endif
