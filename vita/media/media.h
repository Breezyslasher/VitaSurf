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
 * What the media code shares: codecs, packets and the byte reader the
 * demuxers read through.
 *
 * A demuxer never has the whole file: what it asks for may not have
 * come yet, so every read answers whether the bytes are there, and a
 * demuxer that meets bytes not yet there says so and is asked again.
 */

#ifndef VITASURF_MEDIA_H
#define VITASURF_MEDIA_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/** A codec this browser knows the name of, decodable or not. */
enum media_codec {
	MC_NONE = 0,
	MC_H264,
	MC_AAC,
	MC_MP3,
	MC_PCM_S16LE,
	MC_PCM_U8,
	MC_PCM_S24LE,
	MC_PCM_F32LE,
	MC_OPUS,
	MC_VORBIS,
	MC_FLAC,
	MC_HEVC,
	MC_VP8,
	MC_VP9,
	MC_AV1,
	MC_OTHER
};

/** What a read through a media_reader found. */
enum media_read {
	MR_OK = 1,	/**< every byte asked for is in the buffer */
	MR_WAIT = 0,	/**< some have not come yet; ask again */
	MR_END = -1,	/**< past the end of the resource */
	MR_ERROR = -2	/**< the resource failed */
};

/**
 * Read len bytes at off into buf.
 *
 * \return a media_read
 */
typedef int (*media_read_fn)(void *ctx, int64_t off, void *buf, uint32_t len);

struct media_reader {
	media_read_fn read;
	void *ctx;
	int64_t size;		/**< the resource's length, or -1 not known */
};

/** One coded frame, an access unit, from a demuxer. */
struct media_packet {
	int64_t pts_us;		/**< when it is shown, in microseconds */
	int64_t dts_us;		/**< when it is decoded */
	int64_t dur_us;		/**< how long it lasts, 0 not known */
	int64_t offset;		/**< where it is in the resource */
	uint32_t size;		/**< its bytes */
	bool key;		/**< a random access point */
	uint32_t end_trim;	/**< samples at its end that are not heard */
	/** its bytes, where the demuxer has them, until it is asked for the
	 * next; else NULL, and they are read from offset */
	const uint8_t *data;
};

/**
 * A track's protection, as ISO/IEC 23001-7 (Common Encryption) writes it
 * in its sample entry's sinf: the scheme and the defaults of its tenc.
 * A scheme of 0 is a track in the clear.
 */
struct media_crypt {
	uint32_t scheme;		/**< 'cenc', 'cbcs', 'cens', 'cbc1' */
	bool is_protected;		/**< tenc's default_isProtected */
	uint8_t kid[16];		/**< tenc's default_KID */
	uint8_t iv_size;		/**< a sample's own IV: 0, 8 or 16 */
	uint8_t const_iv[16];		/**< with iv_size 0 */
	uint8_t const_iv_size;
	uint8_t crypt, skip;		/**< the pattern, in 16-byte blocks */
};

/** What a track holds. */
enum media_kind {
	MK_OTHER = 0,
	MK_VIDEO,
	MK_AUDIO
};

/** What a decoder needs to know of a track. */
struct media_track_info {
	enum media_kind kind;
	enum media_codec codec;
	uint32_t id;
	int width, height;		/**< video: the coded picture's size */
	int display_width;		/**< with the pixel aspect applied */
	int display_height;
	int sample_rate, channels;	/**< audio */
	int bits;			/**< PCM: bits a sample */
	int aac_object;			/**< AAC: the audio object type */
	bool sbr;			/**< AAC: HE-AAC's spectral replication */
	int h264_profile, h264_level;
	const uint8_t *config;		/**< avcC, or AudioSpecificConfig */
	uint32_t config_len;
	int64_t duration_us;		/**< -1 not known */
	struct media_crypt crypt;	/**< scheme 0 in the clear */
};

/** The name a codecs string gives a codec, as RFC 6381 writes it. */
enum media_codec media_codec_from_rfc6381(const char *s, size_t len);

static inline uint32_t media_be32(const uint8_t *p)
{
	return ((uint32_t)p[0] << 24) | ((uint32_t)p[1] << 16) |
		((uint32_t)p[2] << 8) | (uint32_t)p[3];
}

static inline uint32_t media_be24(const uint8_t *p)
{
	return ((uint32_t)p[0] << 16) | ((uint32_t)p[1] << 8) | (uint32_t)p[2];
}

static inline uint16_t media_be16(const uint8_t *p)
{
	return (uint16_t)(((uint32_t)p[0] << 8) | (uint32_t)p[1]);
}

static inline uint64_t media_be64(const uint8_t *p)
{
	return ((uint64_t)media_be32(p) << 32) | media_be32(p + 4);
}

static inline uint32_t media_le32(const uint8_t *p)
{
	return ((uint32_t)p[3] << 24) | ((uint32_t)p[2] << 16) |
		((uint32_t)p[1] << 8) | (uint32_t)p[0];
}

static inline uint16_t media_le16(const uint8_t *p)
{
	return (uint16_t)(((uint32_t)p[1] << 8) | (uint32_t)p[0]);
}

/** value * num / den without overflow for media time scales */
static inline int64_t media_rescale(int64_t value, int64_t num, int64_t den)
{
	if (den == 0) {
		return 0;
	}
	if (value >= 0 && value < ((int64_t)1 << 40) && num < 1000000000) {
		return value * num / den;
	}
	return (int64_t)((double)value * (double)num / (double)den);
}

#endif
