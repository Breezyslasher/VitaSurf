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
 * The fetches behind a media element. Each asks for "bytes=N-", as
 * browsers ask for media, N a block's start; a 206 says where its bytes
 * go and how long the resource is, a 200 that the server sends the
 * whole of it from the start, in which case bytes before N are skipped
 * and later jumps wait for the one fetch rather than starting again.
 * A fetch failing after some of the resource has come is tried again,
 * three times, as Chrome does.
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

#include "utils/nsurl.h"
#include "content/fetch.h"

#include "media_fetch.h"
#include "bytestore.h"
#include "player.h"
#include "media_sys.h"
#include "vita_platform.h"

#define MF_REDIRECTS_MAX 10
#define MF_RETRIES 3
/* a jump this far beyond what is coming waits for it rather than
 * starting a fetch of its own */
#define MF_NEAR (512u * 1024)

struct media_fetch {
	struct nsurl *url;
	struct nsurl *referer;
	bool video;
	struct bytestore *store;
	struct fetch *fetch;

	int64_t req_off;	/* what the fetch running asked for */
	int64_t pos;		/* where its next byte goes */
	int64_t skip;		/* bytes of a 200 to throw away first */
	int status;
	bool headers_done;
	bool no_ranges;
	bool complete;
	bool had_data;
	const char *bad;	/* why what is coming is not to be kept */
	int redirects;
	int retries;
	int64_t retry_at;
	int error;
	uint64_t received;
};

static void mf_callback(const fetch_msg *msg, void *p);

/* a 64-bit number in decimal: the Vita's printf prints %lld wrong */
static void put_i64(char *out, size_t n, int64_t v)
{
	char tmp[24];
	int i = 0;
	size_t k = 0;
	uint64_t u = v < 0 ? (uint64_t)(-v) : (uint64_t)v;

	do {
		tmp[i++] = (char)('0' + (int)(u % 10));
		u /= 10;
	} while (u != 0 && i < (int)sizeof(tmp));
	if (v < 0 && k + 1 < n) {
		out[k++] = '-';
	}
	while (i > 0 && k + 1 < n) {
		out[k++] = tmp[--i];
	}
	out[k] = '\0';
}

static bool mf_start(struct media_fetch *mf, int64_t off)
{
	char range[64];
	const char *hdrs[4];
	char *referer_hdr = NULL;
	int n = 0;
	nserror err;

	if (mf->no_ranges) {
		/* the server sends it all from the start */
		snprintf(range, sizeof(range), "Range: bytes=0-");
		mf->skip = off;
		mf->req_off = 0;
	} else {
		char num[24];

		put_i64(num, sizeof(num), off);
		snprintf(range, sizeof(range), "Range: bytes=%s-", num);
		mf->skip = 0;
		mf->req_off = off;
	}
	hdrs[n++] = range;
	/* a media element's request, as Chrome sends it: a byte range of
	 * the encoding as it is */
	hdrs[n++] = "Accept-Encoding: identity;q=1, *;q=0";
	if (mf->referer != NULL) {
		referer_hdr = fetch_referer_header(mf->url, mf->referer);
		if (referer_hdr != NULL) {
			hdrs[n++] = referer_hdr;
		}
	}
	hdrs[n] = NULL;
	mf->pos = mf->req_off;
	mf->status = 0;
	mf->headers_done = false;
	mf->bad = NULL;
	err = fetch_start(mf->url, mf->referer, mf_callback, mf, false,
			  NULL, 0, NULL, false, false,
			  (mf->video ? FETCH_DEST_VIDEO : FETCH_DEST_AUDIO) <<
			  FETCH_META_DEST, hdrs, &mf->fetch);
	free(referer_hdr);
	if (err != NSERROR_OK) {
		mf->fetch = NULL;
		return false;
	}
	return true;
}

static void mf_stop(struct media_fetch *mf)
{
	if (mf->fetch != NULL) {
		fetch_abort(mf->fetch);
		mf->fetch = NULL;
	}
}

static void mf_fail(struct media_fetch *mf, const char *why)
{
	mf->fetch = NULL;
	if (mf->had_data && mf->retries < MF_RETRIES) {
		mf->retries++;
		mf->retry_at = media_now_us() + 1000000LL * mf->retries;
		vita_log("media: a fetch of %s failed (%s); trying again",
			 nsurl_access(mf->url), why);
		return;
	}
	mf->error = mf->had_data ? MP_ERR_NETWORK : MP_ERR_SRC_NOT_SUPPORTED;
	bytestore_fail(mf->store);
	vita_log("media: the fetch of %s failed: %s", nsurl_access(mf->url),
		 why);
}

static void mf_size(struct media_fetch *mf, int64_t size)
{
	if (bytestore_takes(size - 1)) {
		bytestore_set_size(mf->store, size);
	} else {
		mf->bad = "it says it is too large";
	}
}

static void mf_header(struct media_fetch *mf, const char *h, size_t len)
{
	char line[256];
	size_t n = len < sizeof(line) - 1 ? len : sizeof(line) - 1;

	memcpy(line, h, n);
	line[n] = '\0';
	while (n > 0 && (line[n - 1] == '\r' || line[n - 1] == '\n')) {
		line[--n] = '\0';
	}
	if (strncasecmp(line, "HTTP/", 5) == 0) {
		int code = 0;

		if (sscanf(line, "HTTP/%*[0-9.] %d", &code) == 1) {
			mf->status = code;
		}
		mf->headers_done = false;
		return;
	}
	if (mf->status == 0) {
		/* a file on the card, whose answer has no status line */
		mf->status = (int)fetch_http_code(mf->fetch);
	}
	if (n == 0) {
		mf->headers_done = true;
		if (mf->status == 200 && mf->req_off > 0) {
			/* no ranges here: it all comes again from 0 */
			mf->no_ranges = true;
			mf->skip = mf->req_off;
			mf->pos = 0;
		} else if (mf->status == 200) {
			mf->pos = 0;
		}
		return;
	}
	if (strncasecmp(line, "Content-Range:", 14) == 0) {
		const char *v = line + 14;
		char *end;
		long long a, total;

		while (*v == ' ') {
			v++;
		}
		/* "bytes a-b/total", total possibly "*" */
		if (strncasecmp(v, "bytes", 5) == 0) {
			v += 5;
			while (*v == ' ') {
				v++;
			}
			a = strtoll(v, &end, 10);
			if (end != v && *end == '-') {
				/* the range asked for and no other: where the
				 * bytes go is not the server's to say */
				if (a != mf->req_off) {
					mf->bad = "a range not asked for";
				}
				end = strchr(end, '/');
				if (end != NULL && end[1] != '*') {
					total = strtoll(end + 1, NULL, 10);
					if (total > 0) {
						mf_size(mf, total);
					}
				}
			}
		}
	} else if (strncasecmp(line, "Content-Length:", 15) == 0 &&
		   mf->status == 200) {
		long long l = strtoll(line + 15, NULL, 10);

		if (l > 0) {
			mf_size(mf, l);
		}
	} else if (strncasecmp(line, "Accept-Ranges:", 14) == 0 &&
		   strstr(line + 14, "none") != NULL) {
		mf->no_ranges = true;
	}
}

static void mf_callback(const fetch_msg *msg, void *p)
{
	struct media_fetch *mf = p;

	switch (msg->type) {
	case FETCH_HEADER:
		mf_header(mf, (const char *)msg->data.header_or_data.buf,
			  msg->data.header_or_data.len);
		break;
	case FETCH_DATA: {
		const uint8_t *d = msg->data.header_or_data.buf;
		size_t len = msg->data.header_or_data.len;

		if ((mf->status != 200 && mf->status != 206) ||
		    mf->bad != NULL) {
			break;
		}
		mf->received += len;
		mf->had_data = true;
		mf->retries = 0;
		if (mf->skip > 0) {
			size_t s = (int64_t)len < mf->skip ? len :
				(size_t)mf->skip;

			mf->skip -= (int64_t)s;
			mf->pos += (int64_t)s;
			d += s;
			len -= s;
		}
		if (len > 0) {
			bytestore_write(mf->store, mf->pos, d, (uint32_t)len);
			mf->pos += (int64_t)len;
		}
		break;
	}
	case FETCH_REDIRECT: {
		struct nsurl *next = NULL;

		mf->fetch = NULL;
		if (++mf->redirects > MF_REDIRECTS_MAX ||
		    msg->data.redirect == NULL ||
		    nsurl_join(mf->url, msg->data.redirect, &next) != NSERROR_OK) {
			mf_fail(mf, "a bad redirect");
			break;
		}
		if (strncmp(nsurl_access(next), "http", 4) != 0) {
			/* a site does not send the player to a file here */
			nsurl_unref(next);
			mf_fail(mf, "a redirect to no http address");
			break;
		}
		nsurl_unref(mf->url);
		mf->url = next;
		if (!mf_start(mf, mf->req_off + mf->skip)) {
			mf_fail(mf, "the fetch would not start");
		}
		break;
	}
	case FETCH_FINISHED:
		mf->fetch = NULL;
		if (mf->status == 416) {
			/* asked from past the end: the end is there */
			if (bytestore_size(mf->store) < 0) {
				bytestore_set_size(mf->store, mf->req_off);
			}
			mf->complete = true;
			break;
		}
		if (mf->bad != NULL) {
			mf->had_data = false;
			mf_fail(mf, mf->bad);
			break;
		}
		if (mf->status != 200 && mf->status != 206) {
			char why[32];

			snprintf(why, sizeof(why), "HTTP %d", mf->status);
			mf->had_data = false;
			mf_fail(mf, why);
			break;
		}
		if (bytestore_size(mf->store) < 0) {
			bytestore_set_size(mf->store, mf->pos);
		}
		if (mf->pos >= bytestore_size(mf->store)) {
			mf->complete = true;
		}
		break;
	case FETCH_TIMEDOUT:
		mf_fail(mf, "timed out");
		break;
	case FETCH_CERT_ERR:
		mf_fail(mf, "a certificate error");
		break;
	case FETCH_SSL_ERR:
		mf_fail(mf, "a secure connection failed");
		break;
	case FETCH_ERROR:
		mf_fail(mf, msg->data.error != NULL ? msg->data.error :
			"a fetch error");
		break;
	default:
		break;
	}
}

struct media_fetch *media_fetch_new(struct nsurl *url, struct nsurl *referer,
				    bool video, struct bytestore *store)
{
	struct media_fetch *mf = calloc(1, sizeof(*mf));

	if (mf == NULL) {
		return NULL;
	}
	mf->url = nsurl_ref(url);
	mf->referer = referer != NULL ? nsurl_ref(referer) : NULL;
	mf->video = video;
	mf->store = store;
	if (!mf_start(mf, 0)) {
		mf->error = MP_ERR_SRC_NOT_SUPPORTED;
		bytestore_fail(store);
	}
	return mf;
}

void media_fetch_free(struct media_fetch *mf)
{
	if (mf == NULL) {
		return;
	}
	mf_stop(mf);
	nsurl_unref(mf->url);
	if (mf->referer != NULL) {
		nsurl_unref(mf->referer);
	}
	free(mf);
}

void media_fetch_pump(struct media_fetch *mf, int64_t read_off,
		      int64_t wanted_off, uint32_t ahead)
{
	int64_t size = bytestore_size(mf->store);
	uint32_t room = bytestore_room_ahead(mf->store);
	int64_t need;

	if (mf->error != 0) {
		return;
	}
	if (mf->fetch != NULL && mf->bad != NULL) {
		mf_stop(mf);
		mf->had_data = false;
		mf_fail(mf, mf->bad);
		return;
	}
	/* a fetch stops at ahead and a little more: no further than the
	 * store holds, or what comes evicts what is next to be read, and
	 * the fetch goes back for it (an audio store of 4 MB, asked 8 MB
	 * ahead, sent a request every 30 ms) */
	room = room > MF_NEAR + BYTESTORE_BLOCK ?
		room - MF_NEAR - BYTESTORE_BLOCK : BYTESTORE_BLOCK;
	if (ahead > room) {
		ahead = room;
	}
	if (read_off < 0) {
		read_off = 0;
	}
	need = wanted_off >= 0 ? wanted_off :
		bytestore_have_until(mf->store, read_off);
	if (size >= 0 && need >= size) {
		/* everything from the read place on is here */
		if (wanted_off < 0) {
			mf->complete = mf->complete || read_off == 0;
			return;
		}
		need = size;
	}
	if (mf->fetch != NULL) {
		bool behind = need < mf->pos - (mf->no_ranges ? 0 :
						 (int64_t)BYTESTORE_BLOCK) &&
			bytestore_have_until(mf->store, need) <= need;
		bool far = need > mf->pos + (int64_t)MF_NEAR;

		if (mf->no_ranges) {
			/* only a jump back to what is gone starts again */
			if (!behind) {
				return;
			}
		} else if (!behind && !far &&
			   mf->pos - read_off <= (int64_t)ahead + MF_NEAR) {
			return;
		} else if (!behind && !far) {
			/* far enough ahead: stop until the player catches
			 * up */
			mf_stop(mf);
			return;
		}
		mf_stop(mf);
	}
	if (mf->retry_at != 0 && media_now_us() < mf->retry_at) {
		return;
	}
	mf->retry_at = 0;
	if (need - read_off > (int64_t)ahead && wanted_off < 0) {
		return;
	}
	if (size >= 0 && need >= size) {
		return;
	}
	need -= need % BYTESTORE_BLOCK;
	if (!mf_start(mf, need)) {
		mf_fail(mf, "the fetch would not start");
	}
}

int media_fetch_error(struct media_fetch *mf)
{
	return mf->error;
}

bool media_fetch_active(struct media_fetch *mf)
{
	return mf->fetch != NULL;
}

bool media_fetch_complete(struct media_fetch *mf)
{
	int64_t size = bytestore_size(mf->store);

	return mf->complete || (size >= 0 &&
				bytestore_have_until(mf->store, 0) >= size);
}

uint64_t media_fetch_received(struct media_fetch *mf)
{
	return mf->received;
}
