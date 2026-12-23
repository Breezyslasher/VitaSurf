/*
 * VitaSurf - NetSurf for the PS Vita
 *
 * This file is part of VitaSurf, licensed under the GNU GPL version 2.
 */

/**
 * \file
 * A fetcher for blob: addresses (VitaSurf).
 *
 * URL.createObjectURL names a Blob a script holds, and a page shows one by
 * giving the name to an <img>, a style sheet or a frame: a picture chosen
 * for upload is previewed so, and many sites fetch their pictures
 * themselves. Script's own fetch() read the table the names are kept in,
 * and nothing else did, so such an image never loaded nor failed.
 *
 * The bytes are asked for when the fetch is made, not when it runs, as a
 * page may take the name back straight after using it.
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <libwapcaplet/libwapcaplet.h>

#include "utils/nsurl.h"
#include "content/fetch.h"
#include "content/fetchers.h"

#include "blobfetch.h"

/** A fetch under way. */
struct blob_fetch {
	struct fetch *parent;
	uint8_t *data;
	size_t len;
	char *type;
	bool found;
	bool aborted;
	bool started;
	bool sending;		/**< its callbacks are being called */
	struct blob_fetch *next;
};

static struct blob_fetch *blob_fetches;
static vita_blob_find blob_find;

static bool blob_initialise(lwc_string *scheme)
{
	(void) scheme;
	return true;
}

static void blob_finalise(lwc_string *scheme)
{
	(void) scheme;
}

static bool blob_acceptable(const struct nsurl *url)
{
	(void) url;
	return true;
}

static void *blob_setup(struct fetch *parent, struct nsurl *url,
			bool only_2xx, bool downgrade_tls,
			const char *post_urlenc,
			const struct fetch_multipart_data *post_multipart,
			const char **headers)
{
	struct blob_fetch *b = calloc(1, sizeof(*b));
	struct blob_fetch **end;

	(void) only_2xx;
	(void) downgrade_tls;
	(void) post_urlenc;
	(void) post_multipart;
	(void) headers;
	if (b == NULL) {
		return NULL;
	}
	b->parent = parent;
	b->found = blob_find(nsurl_access(url), &b->data, &b->len, &b->type);
	for (end = &blob_fetches; *end != NULL; end = &(*end)->next) {
		;
	}
	*end = b;
	return b;
}

static bool blob_start(void *pw)
{
	((struct blob_fetch *) pw)->started = true;
	return true;
}

static void blob_abort(void *pw)
{
	/* the poll finishes it: it may be in one of its own callbacks */
	((struct blob_fetch *) pw)->aborted = true;
}

static void blob_free(void *pw)
{
	struct blob_fetch *b = pw;

	free(b->data);
	free(b->type);
	free(b);
}

/** Say something of a fetch, unless it has been given up. */
static void blob_send(struct blob_fetch *b, fetch_msg_type type,
		      const void *buf, size_t len)
{
	fetch_msg msg;

	if (b->aborted) {
		return;
	}
	memset(&msg, 0, sizeof(msg));
	msg.type = type;
	if (type == FETCH_ERROR) {
		msg.data.error = buf;
	} else {
		msg.data.header_or_data.buf = buf;
		msg.data.header_or_data.len = len;
	}
	b->sending = true;
	fetch_send_callback(&msg, b->parent);
	b->sending = false;
}

static void blob_poll(lwc_string *scheme)
{
	struct blob_fetch **at = &blob_fetches, *b;
	char header[256];
	int n;

	(void) scheme;
	while ((b = *at) != NULL) {
		if (b->sending || !(b->started || b->aborted)) {
			at = &b->next;
			continue;
		}
		if (!b->found) {
			blob_send(b, FETCH_ERROR, "No such object URL", 0);
		} else {
			fetch_set_http_code(b->parent, 200);
			if (b->type != NULL && b->type[0] != '\0') {
				n = snprintf(header, sizeof(header),
					     "Content-Type: %s", b->type);
				if (n > 0 && n < (int) sizeof(header)) {
					blob_send(b, FETCH_HEADER, header,
						  (size_t) n);
				}
			}
			n = snprintf(header, sizeof(header),
				     "Content-Length: %u", (unsigned) b->len);
			blob_send(b, FETCH_HEADER, header, (size_t) n);
			blob_send(b, FETCH_DATA, b->data, b->len);
			blob_send(b, FETCH_FINISHED, NULL, 0);
		}
		/* what was called may have begun others, or a poll within
		   this one */
		for (at = &blob_fetches; *at != NULL && *at != b;
		     at = &(*at)->next) {
			;
		}
		if (*at == b) {
			*at = b->next;
		}
		fetch_remove_from_queues(b->parent);
		fetch_free(b->parent);
		at = &blob_fetches;
	}
}

/* exported function documented in blobfetch.h */
void vita_blobfetch_init(vita_blob_find find)
{
	static const struct fetcher_operation_table ops = {
		.initialise = blob_initialise,
		.acceptable = blob_acceptable,
		.setup = blob_setup,
		.start = blob_start,
		.abort = blob_abort,
		.free = blob_free,
		.poll = blob_poll,
		.finalise = blob_finalise
	};
	lwc_string *scheme;

	blob_find = find;
	if (lwc_intern_string("blob", 4, &scheme) == lwc_error_ok) {
		fetcher_add(scheme, &ops);
	}
}
