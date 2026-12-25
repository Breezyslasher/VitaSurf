/*
 * Copyright 2026 VitaSurf contributors
 *
 * This file is part of VitaSurf, a PS Vita port of NetSurf.
 * Licensed under the GNU General Public License version 2.
 */

/*
 * zlib for script: what CompressionStream and DecompressionStream
 * (vita/js/streams.js) put their chunks through.
 */

#include <stdbool.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <zlib.h>

#include "zstream.h"

/* a compressor holds some 256 KB: the most there may be at once */
#define ZSTREAM_MAX 32
/* the most one chunk may come to, as a small one can be inflated a
 * thousandfold */
#define ZSTREAM_OUT_MAX (32 * 1024 * 1024)

struct zstream {
	z_stream z;
	bool compress;
	bool ended;
};

static JSClassID zstream_class_id;
static unsigned zstream_live;

static void zstream_finalizer(JSRuntime *rt, JSValueConst val)
{
	struct zstream *s = JS_GetOpaque(val, zstream_class_id);

	(void) rt;
	if (s == NULL)
		return;
	if (s->compress)
		deflateEnd(&s->z);
	else
		inflateEnd(&s->z);
	free(s);
	zstream_live--;
}

static JSClassDef zstream_class = {
	"ZStream",
	.finalizer = zstream_finalizer,
};

/* exported function documented in zstream.h */
void vita_zstream_class(JSRuntime *rt)
{
	JS_NewClassID(rt, &zstream_class_id);
	JS_NewClass(rt, zstream_class_id, &zstream_class);
}

/** __vitaZNew(compress, format): a stream, or null for no such format. */
static JSValue zstream_new(JSContext *ctx, JSValueConst this_val, int argc,
		JSValueConst *argv)
{
	const char *format;
	struct zstream *s;
	JSValue obj;
	int bits, err;

	(void) this_val;
	if (argc < 2 || (format = JS_ToCString(ctx, argv[1])) == NULL)
		return JS_EXCEPTION;
	bits = strcmp(format, "gzip") == 0 ? 16 + MAX_WBITS :
			strcmp(format, "deflate") == 0 ? MAX_WBITS :
			strcmp(format, "deflate-raw") == 0 ? -MAX_WBITS : 0;
	JS_FreeCString(ctx, format);
	if (bits == 0)
		return JS_NULL;
	if (zstream_live >= ZSTREAM_MAX) {
		/* those nobody holds any more may only wait to be freed */
		JS_RunGC(JS_GetRuntime(ctx));
		if (zstream_live >= ZSTREAM_MAX)
			return JS_ThrowRangeError(ctx,
					"too many compression streams");
	}
	obj = JS_NewObjectClass(ctx, zstream_class_id);
	if (JS_IsException(obj))
		return obj;
	s = calloc(1, sizeof(*s));
	if (s == NULL) {
		JS_FreeValue(ctx, obj);
		return JS_ThrowOutOfMemory(ctx);
	}
	s->compress = JS_ToBool(ctx, argv[0]) > 0;
	err = s->compress ? deflateInit2(&s->z, Z_DEFAULT_COMPRESSION,
			Z_DEFLATED, bits, 8, Z_DEFAULT_STRATEGY) :
			inflateInit2(&s->z, bits);
	if (err != Z_OK) {
		free(s);
		JS_FreeValue(ctx, obj);
		return JS_ThrowOutOfMemory(ctx);
	}
	zstream_live++;
	JS_SetOpaque(obj, s);
	return obj;
}

static void zstream_free_buffer(JSRuntime *rt, void *opaque, void *ptr)
{
	(void) rt;
	(void) opaque;
	free(ptr);
}

/** The bytes of an ArrayBuffer or a view of one; false if it is neither. */
static bool bytes_of(JSContext *ctx, JSValueConst v, uint8_t **data,
		size_t *len)
{
	size_t off = 0, size, whole;
	JSValue buf;

	if (JS_GetTypedArrayType(v) >= 0) {
		buf = JS_GetTypedArrayBuffer(ctx, v, &off, len, &size);
		if (JS_IsException(buf))
			return false;
		*data = JS_GetArrayBuffer(ctx, &whole, buf);
		JS_FreeValue(ctx, buf);
		if (*data == NULL)
			return false;
		*data += off;
		return true;
	}
	*data = JS_GetArrayBuffer(ctx, len, v);
	return *data != NULL;
}

/**
 * __vitaZRun(stream, bytes): what the bytes come to, an ArrayBuffer, or null
 * for nothing yet; with undefined for the bytes, what is left at their end.
 * Data that is not what the stream takes throws a TypeError.
 */
static JSValue zstream_run(JSContext *ctx, JSValueConst this_val, int argc,
		JSValueConst *argv)
{
	struct zstream *s = argc < 2 ? NULL :
			JS_GetOpaque(argv[0], zstream_class_id);
	uint8_t *in = NULL, *out = NULL, *more;
	size_t len = 0, used = 0, size = 0;
	bool finish;
	int err = Z_OK;

	(void) this_val;
	if (s == NULL)
		return JS_ThrowTypeError(ctx, "not a stream");
	finish = JS_IsUndefined(argv[1]);
	if (!finish && !bytes_of(ctx, argv[1], &in, &len))
		return JS_ThrowTypeError(ctx, "The chunk is not a buffer");
	if (len > 0 && s->ended)
		return JS_ThrowTypeError(ctx,
				"Junk found after end of compressed data.");
	s->z.next_in = in;
	s->z.avail_in = (uInt) len;
	while (!s->ended) {
		if (size - used < 1024) {
			size = size == 0 ? 16384 : size * 2;
			more = size > ZSTREAM_OUT_MAX ? NULL :
					realloc(out, size);
			if (more == NULL) {
				free(out);
				return JS_ThrowRangeError(ctx, "what one "
						"chunk comes to is too large");
			}
			out = more;
		}
		s->z.next_out = out + used;
		s->z.avail_out = (uInt) (size - used);
		err = s->compress ? deflate(&s->z, finish ? Z_FINISH :
				Z_NO_FLUSH) : inflate(&s->z, Z_NO_FLUSH);
		used = size - s->z.avail_out;
		if (err == Z_STREAM_END)
			s->ended = true;
		else if ((err != Z_OK && err != Z_BUF_ERROR) ||
				s->z.avail_out > 0)
			break;	/* wrong, or it wants more to go on */
	}
	if (err != Z_OK && err != Z_BUF_ERROR && err != Z_STREAM_END) {
		free(out);
		return JS_ThrowTypeError(ctx, "The compressed data was not "
				"valid: %s.", s->z.msg != NULL ? s->z.msg :
				"unknown compression method");
	}
	if (s->ended && s->z.avail_in > 0) {
		free(out);
		return JS_ThrowTypeError(ctx,
				"Junk found after end of compressed data.");
	}
	if (finish && !s->ended) {
		free(out);
		return JS_ThrowTypeError(ctx,
				"Compressed input was truncated.");
	}
	if (used == 0) {
		free(out);
		return JS_NULL;
	}
	more = realloc(out, used);
	if (more != NULL)
		out = more;
	return JS_NewArrayBuffer(ctx, out, used, zstream_free_buffer, NULL,
			false);
}

/* exported function documented in zstream.h */
void vita_zstream_register(JSContext *ctx, JSValueConst global)
{
	JS_SetPropertyStr(ctx, global, "__vitaZNew",
			JS_NewCFunction(ctx, zstream_new, "__vitaZNew", 2));
	JS_SetPropertyStr(ctx, global, "__vitaZRun",
			JS_NewCFunction(ctx, zstream_run, "__vitaZRun", 2));
}
