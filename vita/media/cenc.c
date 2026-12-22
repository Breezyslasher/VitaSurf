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
 * Common Encryption's decryption of a sample (ISO/IEC 23001-7, 9 and 10).
 *
 * A subsample is a run of clear bytes and then a run of encrypted ones;
 * a sample with none is encrypted whole. 'cenc' encrypts with AES-CTR, the
 * counter running on across the encrypted runs of a sample. 'cbcs'
 * encrypts with AES-CBC, starting again from the IV at each subsample,
 * in a pattern of crypt blocks encrypted and skip blocks clear, the chain
 * running on across the encrypted blocks; what is left of a run short of
 * a block is clear. Counter mode is done here over the block cipher, as
 * subtle.c does, so as not to rest on a mode the system's mbedTLS may be
 * built without.
 */

#include <string.h>

#include <mbedtls/aes.h>

#include "cenc.h"

#define SCHEME_CENC CENC_SCHEME('c', 'e', 'n', 'c')
#define SCHEME_CBCS CENC_SCHEME('c', 'b', 'c', 's')

bool cenc_scheme_supported(uint32_t scheme)
{
	return scheme == SCHEME_CENC || scheme == SCHEME_CBCS;
}

/* the runs of a sample: with no subsamples, the whole as one encrypted run */
struct runs {
	const uint8_t *subs;
	unsigned int n, i;
	uint32_t size, at;
};

static bool next_run(struct runs *r, uint32_t *clear, uint32_t *enc)
{
	if (r->n == 0) {
		if (r->i++ > 0) {
			return false;
		}
		*clear = 0;
		*enc = r->size;
		return true;
	}
	if (r->i >= r->n) {
		return false;
	}
	{
		const uint8_t *p = r->subs + (size_t)r->i * 6;

		*clear = ((uint32_t)p[0] << 8) | p[1];
		*enc = ((uint32_t)p[2] << 24) | ((uint32_t)p[3] << 16) |
			((uint32_t)p[4] << 8) | p[5];
	}
	r->i++;
	return true;
}

static void counter_next(uint8_t ctr[16])
{
	int i;

	for (i = 15; i >= 0; i--) {
		if (++ctr[i] != 0) {
			break;
		}
	}
}

bool cenc_decrypt(uint32_t scheme, const uint8_t key[16],
		  const uint8_t *iv, unsigned int iv_size,
		  unsigned int crypt, unsigned int skip,
		  uint8_t *data, uint32_t size,
		  const uint8_t *subs, unsigned int n_subs)
{
	struct runs r = { subs, n_subs, 0, size, 0 };
	mbedtls_aes_context aes;
	uint8_t ivb[16];
	uint32_t clear, enc, at = 0;
	bool ok = true;

	if (!cenc_scheme_supported(scheme) || iv_size > 16 ||
	    (n_subs > 0 && subs == NULL)) {
		return false;
	}
	/* the runs must fit the sample before a byte is touched */
	while (next_run(&r, &clear, &enc)) {
		if (clear > size - at || enc > size - at - clear) {
			return false;
		}
		at += clear + enc;
	}
	/* what the subsamples leave out at the end is clear */
	r.i = 0;
	at = 0;
	memset(ivb, 0, sizeof(ivb));
	memcpy(ivb, iv, iv_size);
	mbedtls_aes_init(&aes);
	if (scheme == SCHEME_CENC) {
		uint8_t ks[16];
		unsigned int used = 16;

		if (mbedtls_aes_setkey_enc(&aes, key, 128) != 0) {
			mbedtls_aes_free(&aes);
			return false;
		}
		while (next_run(&r, &clear, &enc)) {
			uint8_t *p = data + at + clear;
			uint32_t k;

			for (k = 0; k < enc; k++) {
				if (used == 16) {
					if (mbedtls_aes_crypt_ecb(&aes,
					    MBEDTLS_AES_ENCRYPT, ivb, ks) != 0) {
						ok = false;
						break;
					}
					counter_next(ivb);
					used = 0;
				}
				p[k] ^= ks[used++];
			}
			at += clear + enc;
		}
	} else {
		if (mbedtls_aes_setkey_dec(&aes, key, 128) != 0) {
			mbedtls_aes_free(&aes);
			return false;
		}
		if (crypt == 0 && skip == 0) {
			crypt = 1;
		}
		while (ok && next_run(&r, &clear, &enc)) {
			uint8_t *p = data + at + clear;
			uint32_t blocks = enc / 16;
			uint8_t chain[16];

			/* each subsample starts again from the IV */
			memcpy(chain, ivb, 16);
			while (blocks > 0) {
				uint32_t n = blocks < crypt ? blocks : crypt;

				if (n > 0 && mbedtls_aes_crypt_cbc(&aes,
				    MBEDTLS_AES_DECRYPT, (size_t)n * 16, chain,
				    p, p) != 0) {
					ok = false;
					break;
				}
				p += n * 16;
				blocks -= n;
				n = blocks < skip ? blocks : skip;
				p += n * 16;
				blocks -= n;
				if (crypt == 0) {
					break;
				}
			}
			at += clear + enc;
		}
	}
	mbedtls_aes_free(&aes);
	return ok;
}
