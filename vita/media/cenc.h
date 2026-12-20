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
 * Common Encryption's decryption of a sample (ISO/IEC 23001-7), for
 * Encrypted Media Extensions' Clear Key: 'cenc', AES-128 in counter mode,
 * and 'cbcs', AES-128 in cipher block chaining mode with a pattern of
 * encrypted and clear blocks.
 */

#ifndef VITASURF_MEDIA_CENC_H
#define VITASURF_MEDIA_CENC_H

#include <stdbool.h>
#include <stdint.h>

#define CENC_SCHEME(a, b, c, d) (((uint32_t)(a) << 24) | \
	((uint32_t)(b) << 16) | ((uint32_t)(c) << 8) | (uint32_t)(d))

/** Whether this build decrypts a scheme. */
bool cenc_scheme_supported(uint32_t scheme);

/**
 * Decrypt a sample in place.
 *
 * \param scheme	'cenc' or 'cbcs'
 * \param key		the 16-byte content key
 * \param iv		its IV, iv_size bytes (8 is padded with zeros)
 * \param crypt, skip	cbcs's pattern in 16-byte blocks (0 and 0: every
 *			block, as audio is written)
 * \param subs		n_subs entries of six bytes, big-endian: the clear
 *			bytes (two) and the encrypted bytes (four); with
 *			none the whole sample is encrypted
 * \return false if the subsamples do not fit the sample or the scheme
 *	   is not one this decrypts
 */
bool cenc_decrypt(uint32_t scheme, const uint8_t key[16],
		  const uint8_t *iv, unsigned int iv_size,
		  unsigned int crypt, unsigned int skip,
		  uint8_t *data, uint32_t size,
		  const uint8_t *subs, unsigned int n_subs);

#endif
