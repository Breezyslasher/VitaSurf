/*
 * VitaSurf - NetSurf for the PS Vita
 *
 * This file is part of VitaSurf, licensed under the GNU GPL version 2.
 */

#ifndef VITASURF_JS_BLOBFETCH_H
#define VITASURF_JS_BLOBFETCH_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/**
 * Finds what an object URL stands for.
 *
 * \param url   the address, blob: and all
 * \param data  the bytes, the caller's to free
 * \param type  their content type, the caller's to free, perhaps empty
 * \return false if no page has one by that name
 */
typedef bool (*vita_blob_find)(const char *url, uint8_t **data, size_t *len,
			       char **type);

/** Take blob: addresses, each looked up as its fetch begins. */
void vita_blobfetch_init(vita_blob_find find);

#endif
