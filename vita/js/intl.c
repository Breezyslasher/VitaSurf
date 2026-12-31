/*
 * Copyright 2026 VitaSurf contributors
 *
 * This file is part of VitaSurf, a PS Vita port of NetSurf.
 * Licensed under the GNU General Public License version 2.
 */

/*
 * The reader of the locale data Intl is built on (VitaSurf).
 *
 * The engine has no Intl, and a page that finds the prelude's stand-in
 * wanting loads a polyfill: Home Assistant loads FormatJS's, with every
 * time zone in the world as JSON, and spent eight seconds of a cold load
 * on a Vita unpacking it. Intl is instead written in JavaScript from ICU's
 * own data (vita/js/intl*.js), which is resources/intl.pak; this hands
 * them its entries as JSON text, as __vitaIntl.pak(name) and
 * __vitaIntl.has(name).
 */

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <zlib.h>

#include "timezone.h"
#include "intl.h"
#include "vita_platform.h"

/*
 * resources/intl.pak, from scripts/gen-intl-numbers.mjs: "VSIP", a count,
 * then for each entry its name and where its zlib stream lies, then the
 * streams. The index is read the first time an entry is asked for and
 * kept; an entry is read and inflated each time it is asked for, which
 * the modules do once per locale and kind of data, and keep.
 */
struct pak_entry {
	uint32_t name;			/* offset into pak_names */
	uint32_t off, zlen, len;
};

static struct pak_entry *pak;
static char *pak_names;
static unsigned int pak_count;
static int pak_tried;

static uint32_t le32(const unsigned char *b)
{
	return (uint32_t) b[0] | (uint32_t) b[1] << 8 |
		(uint32_t) b[2] << 16 | (uint32_t) b[3] << 24;
}

static void pak_open(void)
{
	unsigned char head[8], rec[12];
	FILE *f;
	unsigned int i, used = 0, room = 0;
	int ok = 0;

	pak_tried = 1;
	f = vita_fopen_buffered(VITASURF_INTL_PAK, "rb");
	if (f == NULL) {
		vita_log("intl: no %s", VITASURF_INTL_PAK);
		return;
	}
	if (fread(head, 1, 8, f) != 8 || memcmp(head, "VSIP", 4) != 0)
		goto out;
	pak_count = le32(head + 4);
	if (pak_count == 0 || pak_count > 65536)
		goto out;
	pak = calloc(pak_count, sizeof(*pak));
	room = pak_count * 16;
	pak_names = malloc(room);
	if (pak == NULL || pak_names == NULL)
		goto out;
	for (i = 0; i < pak_count; i++) {
		int n = fgetc(f);

		if (n == EOF || used + (unsigned int) n + 1 > room)
			goto out;
		if (fread(pak_names + used, 1, (size_t) n, f) != (size_t) n ||
		    fread(rec, 1, 12, f) != 12)
			goto out;
		pak_names[used + (unsigned int) n] = '\0';
		pak[i].off = le32(rec);
		pak[i].zlen = le32(rec + 4);
		pak[i].len = le32(rec + 8);
		pak[i].name = used;
		used += (unsigned int) n + 1;
	}
	ok = 1;
out:
	fclose(f);
	if (!ok) {
		vita_log("intl: %s is damaged", VITASURF_INTL_PAK);
		free(pak);
		free(pak_names);
		pak = NULL;
		pak_names = NULL;
		pak_count = 0;
	}
}

static const struct pak_entry *pak_find(const char *name)
{
	unsigned int lo = 0, hi, mid;

	if (!pak_tried)
		pak_open();
	hi = pak_count;
	while (lo < hi) {
		int c;

		mid = (lo + hi) / 2;
		c = strcmp(name, pak_names + pak[mid].name);
		if (c == 0)
			return &pak[mid];
		if (c < 0)
			hi = mid;
		else
			lo = mid + 1;
	}
	return NULL;
}

/* has(name): whether the pack has the entry */
static JSValue js_pak_has(JSContext *ctx, JSValueConst this_val, int argc,
			  JSValueConst *argv)
{
	const char *name = JS_ToCString(ctx, argv[0]);
	int found;

	if (name == NULL)
		return JS_EXCEPTION;
	found = pak_find(name) != NULL;
	JS_FreeCString(ctx, name);
	return JS_NewBool(ctx, found);
}

/* pak(name): the entry's JSON text, or undefined */
static JSValue js_pak(JSContext *ctx, JSValueConst this_val, int argc,
		      JSValueConst *argv)
{
	const char *name = JS_ToCString(ctx, argv[0]);
	const struct pak_entry *e;
	unsigned char *z = NULL;
	char *raw = NULL;
	uLongf len;
	JSValue r = JS_UNDEFINED;
	FILE *f = NULL;

	if (name == NULL)
		return JS_EXCEPTION;
	e = pak_find(name);
	JS_FreeCString(ctx, name);
	if (e == NULL)
		return JS_UNDEFINED;
	z = malloc(e->zlen);
	raw = malloc(e->len + 1);
	f = vita_fopen_buffered(VITASURF_INTL_PAK, "rb");
	len = e->len;
	if (z != NULL && raw != NULL && f != NULL &&
	    fseek(f, (long) e->off, SEEK_SET) == 0 &&
	    fread(z, 1, e->zlen, f) == e->zlen &&
	    uncompress((Bytef *) raw, &len, z, e->zlen) == Z_OK &&
	    len == e->len)
		r = JS_NewStringLen(ctx, raw, len);
	else
		vita_log("intl: could not read %s from %s",
			 pak_names + e->name, VITASURF_INTL_PAK);
	if (f != NULL)
		fclose(f);
	free(z);
	free(raw);
	return r;
}

/* the characters a collation table covers, and the words each has: its
 * state (0 not looked at yet, 1 fit, 2 not) with its primary's second
 * part above, its primary's first part, its secondary, its tertiary */
#define COLLATE_CHARS 0x3000
#define COLLATE_WORDS 4

static inline uint32_t collate_char(const uint8_t *s8, const uint16_t *s16,
			     uint32_t i)
{
	return s8 != NULL ? s8[i] : s16[i];
}

/* one level of two strings, by the table: the first weight that differs,
 * else the one with fewer; weights of 0 are not at that level */
static int collate_level(const uint32_t *t, int level,
			 const uint8_t *a8, const uint16_t *a16, uint32_t la,
			 const uint8_t *b8, const uint16_t *b16, uint32_t lb)
{
	uint32_t i = 0, j = 0;
	uint64_t x = 0, y = 0;

	for (;;) {
		while (i < la) {
			const uint32_t *w = t + collate_char(a8, a16, i) *
				COLLATE_WORDS;

			x = level == 1 ? ((uint64_t) w[1] << 16) | (w[0] >> 16) :
				w[level];
			if (x != 0)
				break;
			i++;
		}
		while (j < lb) {
			const uint32_t *w = t + collate_char(b8, b16, j) *
				COLLATE_WORDS;

			y = level == 1 ? ((uint64_t) w[1] << 16) | (w[0] >> 16) :
				w[level];
			if (y != 0)
				break;
			j++;
		}
		if (i >= la || j >= lb)
			return i < la ? 1 : j < lb ? -1 : 0;
		if (x != y)
			return x < y ? -1 : 1;
		i++;
		j++;
	}
}

/* 0 where a character is compared by the table; else what collate answers
 * for a string with it in */
static inline int collate_fits(const uint32_t *t, uint32_t c)
{
	uint32_t is;

	if (c >= COLLATE_CHARS)
		return 2;
	is = t[c * COLLATE_WORDS] & 0xffff;
	return is == 1 ? 0 : is == 0 ? 16 + (int) c : 2;
}

/*
 * collate(table, a, b, strength): a and b compared by a table of each
 * character's weights (VitaSurf), as their sort keys would compare: -1, 0
 * or 1; 2 where a character is outside the table or does not fit it;
 * 16 + c where character c has not been looked at yet, for the caller to
 * fill in and ask again. A page sorting with localeCompare had each
 * comparison look both strings' keys up, hashing them whole.
 */
static int collate_strings(JSContext *ctx, const uint32_t *t,
			   JSValueConst a, JSValueConst b, int32_t strength)
{
	JSValue ha = JS_UNDEFINED, hb = JS_UNDEFINED;
	const uint8_t *a8 = NULL, *b8 = NULL;
	const uint16_t *a16 = NULL, *b16 = NULL;
	uint32_t la = 0, lb = 0, i, c, n, same;
	int r = 2, level;

	if (!JS_GetStringChars(ctx, a, &ha, &a8, &a16, &la) ||
	    !JS_GetStringChars(ctx, b, &hb, &b8, &b16, &lb))
		goto out;
	/* what both begin with weighs the same at every level: looked at
	 * once and left out of what is compared. A list of dates has little
	 * else, and cnn.com sorts its prices by them */
	n = la < lb ? la : lb;
	for (same = 0; same < n; same++) {
		c = collate_char(a8, a16, same);
		if (c != collate_char(b8, b16, same))
			break;
		r = collate_fits(t, c);
		if (r != 0)
			goto out;
	}
	for (i = same; i < la; i++) {
		r = collate_fits(t, collate_char(a8, a16, i));
		if (r != 0)
			goto out;
	}
	for (i = same; i < lb; i++) {
		r = collate_fits(t, collate_char(b8, b16, i));
		if (r != 0)
			goto out;
	}
	if (a8 != NULL)
		a8 += same;
	else
		a16 += same;
	if (b8 != NULL)
		b8 += same;
	else
		b16 += same;
	la -= same;
	lb -= same;
	r = 0;
	for (level = 1; level <= strength && level <= 3 && r == 0; level++)
		r = collate_level(t, level, a8, a16, la, b8, b16, lb);
out:
	JS_FreeValue(ctx, ha);
	JS_FreeValue(ctx, hb);
	return r;
}

/* the table in an ArrayBuffer big enough to hold it, or NULL */
static const uint32_t *collate_table(JSContext *ctx, JSValueConst v)
{
	size_t size = 0;
	uint8_t *buf;

	if (!JS_IsObject(v))
		return NULL;
	buf = JS_GetArrayBuffer(ctx, &size, v);
	if (buf == NULL) {
		JS_FreeValue(ctx, JS_GetException(ctx));
		return NULL;
	}
	if (size < (size_t) COLLATE_CHARS * COLLATE_WORDS * sizeof(uint32_t))
		return NULL;
	return (const void *) buf;
}

static JSValue js_collate(JSContext *ctx, JSValueConst this_val, int argc,
			  JSValueConst *argv)
{
	const uint32_t *t;
	int32_t strength = 3;

	(void) this_val;
	if (argc < 4)
		return JS_NewInt32(ctx, 2);
	t = collate_table(ctx, argv[0]);
	if (t == NULL || JS_ToInt32(ctx, &strength, argv[3]) != 0)
		return JS_NewInt32(ctx, 2);
	return JS_NewInt32(ctx, collate_strings(ctx, t, argv[1], argv[2],
						strength));
}

/*
 * String.prototype.localeCompare itself (VitaSurf): this and that made
 * strings, in the specification's order, and with neither locales nor
 * options given compared at once by the default collator's table, which
 * the script side puts in data[1] ([table, strength]) once it has one.
 * Anything else, or a character the table does not hold yet, goes to the
 * script's own localeCompare (data[0]) with the strings. A page sorting
 * with localeCompare had each comparison enter a script function first:
 * cnn.com's sort was 6 % of its script at its first two lines in build
 * 882's log. With magic 1 it is a Collator's bound compare instead: its
 * two arguments made strings, and the fallback called with them.
 */
static JSValue js_locale_compare(JSContext *ctx, JSValueConst this_val,
				 int argc, JSValueConst *argv, int magic,
				 JSValue *data)
{
	JSValue a, b, r, args[3];
	JSValue tv = JS_UNDEFINED, sv = JS_UNDEFINED;
	const uint32_t *t;
	int32_t strength;
	int c;

	if (magic == 1) {
		a = JS_ToString(ctx, argc > 0 ? argv[0] : JS_UNDEFINED);
		if (JS_IsException(a))
			return a;
		b = JS_ToString(ctx, argc > 1 ? argv[1] : JS_UNDEFINED);
	} else {
		if (JS_IsNull(this_val) || JS_IsUndefined(this_val))
			return JS_ThrowTypeError(ctx, "String.prototype."
						 "localeCompare called on "
						 "null or undefined");
		a = JS_ToString(ctx, this_val);
		if (JS_IsException(a))
			return a;
		b = JS_ToString(ctx, argc > 0 ? argv[0] : JS_UNDEFINED);
	}
	if (JS_IsException(b)) {
		JS_FreeValue(ctx, a);
		return b;
	}
	if (magic == 1 || ((argc < 2 || JS_IsUndefined(argv[1])) &&
			   (argc < 3 || JS_IsUndefined(argv[2])))) {
		tv = JS_GetPropertyUint32(ctx, data[1], 0);
		sv = JS_GetPropertyUint32(ctx, data[1], 1);
		if (JS_IsException(tv) || JS_IsException(sv)) {
			JS_FreeValue(ctx, JS_GetException(ctx));
		} else if ((t = collate_table(ctx, tv)) != NULL &&
			   JS_VALUE_GET_TAG(sv) == JS_TAG_INT) {
			strength = JS_VALUE_GET_INT(sv);
			c = collate_strings(ctx, t, a, b, strength);
			if (c < 2) {
				JS_FreeValue(ctx, tv);
				JS_FreeValue(ctx, a);
				JS_FreeValue(ctx, b);
				return JS_NewInt32(ctx, c);
			}
		}
		JS_FreeValue(ctx, tv);
		JS_FreeValue(ctx, sv);
	}
	if (magic == 1) {
		args[0] = a;
		args[1] = b;
		r = JS_Call(ctx, data[0], JS_UNDEFINED, 2, args);
	} else {
		args[0] = b;
		args[1] = argc > 1 ? argv[1] : JS_UNDEFINED;
		args[2] = argc > 2 ? argv[2] : JS_UNDEFINED;
		r = JS_Call(ctx, data[0], a, 3, args);
	}
	JS_FreeValue(ctx, a);
	JS_FreeValue(ctx, b);
	return r;
}

/* localeCompare(fallback, holder[, 1]): the native localeCompare above,
 * or with 1 a Collator's compare */
static JSValue js_make_locale_compare(JSContext *ctx, JSValueConst this_val,
				      int argc, JSValueConst *argv)
{
	JSValueConst data[2];
	int32_t kind = 0;

	(void) this_val;
	if (argc > 2 && JS_ToInt32(ctx, &kind, argv[2]) != 0)
		return JS_EXCEPTION;
	if (argc < 2 || !JS_IsFunction(ctx, argv[0]) || !JS_IsObject(argv[1]))
		return JS_ThrowTypeError(ctx, "localeCompare: bad arguments");
	data[0] = argv[0];
	data[1] = argv[1];
	return JS_NewCFunctionData(ctx, js_locale_compare, kind == 1 ? 2 : 1,
				   kind == 1, 2, data);
}

/* zone(): the zone Date works in, or null where it is not known */
static JSValue js_zone(JSContext *ctx, JSValueConst this_val, int argc,
		       JSValueConst *argv)
{
	(void) this_val;
	(void) argc;
	(void) argv;
	return vita_zone_name() != NULL ?
			JS_NewString(ctx, vita_zone_name()) : JS_NULL;
}

static const JSCFunctionListEntry intl_funcs[] = {
	JS_CFUNC_DEF("zone", 0, js_zone),
	JS_CFUNC_DEF("pak", 1, js_pak),
	JS_CFUNC_DEF("has", 1, js_pak_has),
	JS_CFUNC_DEF("collate", 4, js_collate),
	JS_CFUNC_DEF("localeCompare", 2, js_make_locale_compare),
};

void vita_intl_register(JSContext *ctx, JSValueConst global)
{
	JSValue obj = JS_NewObject(ctx);

	JS_SetPropertyFunctionList(ctx, obj, intl_funcs,
				   sizeof(intl_funcs) / sizeof(intl_funcs[0]));
	JS_SetPropertyStr(ctx, global, "__vitaIntl", obj);
}
