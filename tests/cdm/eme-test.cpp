/*
 * Copyright 2026 VitaSurf contributors
 *
 * This file is part of VitaSurf, a PS Vita port of NetSurf.
 * Licensed under the GNU General Public License version 2.
 */

/*
 * The Encrypted Media Extensions host (vita/cdm/cdm_eme.cpp) with the
 * stand-in module eme-cdm.cpp, for what a page cannot show: samples of a
 * protected track that are clear, instances let go with work under way, a
 * module that cannot be loaded. eme-test.sh runs it.
 *
 *	eme-test DIR		DIR holds libwidevinecdm.so
 *	eme-test DIR broken	it is not a module
 */

#include <dlfcn.h>
#include <pthread.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "cdm_eme.h"

static const char *dir;
static int failed;

extern "C" const char *harness_cdm_path(const char *name)
{
	static __thread char path[1024];

	snprintf(path, sizeof(path), "%s%s", dir, name);
	return path;
}

extern "C" void cdm_log(const char *fmt, ...)
{
	va_list ap;

	if (getenv("VERBOSE") == NULL)
		return;
	va_start(ap, fmt);
	vfprintf(stderr, fmt, ap);
	va_end(ap);
	fputc('\n', stderr);
}

static void check(const char *what, bool ok)
{
	printf("%s: %s\n", ok ? "PASS" : "FAIL", what);
	if (!ok)
		failed = 1;
}

/* the answer to an operation, the events before it dropped */
static bool answer(int mk, uint32_t op, struct vita_cdm_result *r)
{
	int i;

	for (i = 0; i < 1000 && op != 0; i++) {
		if (!vita_cdm_poll(mk, r)) {
			usleep(5000);
			continue;
		}
		if (r->event == VITA_CDM_EVENT_OP && r->op_id == op)
			return true;
		vita_cdm_result_free(r);
	}
	memset(r, 0, sizeof(*r));
	return false;
}

static bool ok(int mk, uint32_t op)
{
	struct vita_cdm_result r;
	bool good = answer(mk, op, &r) && r.op_ok;

	vita_cdm_result_free(&r);
	return good;
}

static int make(void)
{
	uint32_t op;
	int mk = vita_cdm_media_keys_new(true, &op);

	return mk > 0 && ok(mk, op) ? mk : 0;
}

static struct media_crypt crypt_cenc(void)
{
	struct media_crypt c;

	memset(&c, 0, sizeof(c));
	c.scheme = 'c' << 24 | 'e' << 16 | 'n' << 8 | 'c';
	c.is_protected = 1;
	memset(c.kid, 0xaa, 16);
	return c;
}

/* a session with its key; its ID in sid */
static bool licensed(int mk, char sid[64])
{
	struct vita_cdm_result r;
	uint8_t l[32];
	bool good;

	good = answer(mk, vita_cdm_start_generate(mk, false, "cenc",
			(const uint8_t *)"init", 4), &r) && r.op_ok &&
		r.n_messages == 1 && r.messages[0].len == 4;
	snprintf(sid, 64, "%s", r.session_id != NULL ? r.session_id : "");
	vita_cdm_result_free(&r);
	memset(l, 0xaa, 16);
	memset(l + 16, 1, 16);
	return good && ok(mk, vita_cdm_start_update(mk, sid,
			(uint32_t)strlen(sid), l, sizeof(l)));
}

static int stop;
static int shared;

static void *decrypting(void *arg)
{
	struct media_crypt c = crypt_cenc();
	uint8_t data[256] = { 0 }, iv[8] = { 1 }, *out;
	uint32_t n;

	(void)arg;
	while (!__atomic_load_n(&stop, __ATOMIC_SEQ_CST)) {
		if (vita_cdm_decrypt(__atomic_load_n(&shared,
				__ATOMIC_SEQ_CST), &c, data, sizeof(data), iv, 8,
				     NULL, 0, 0, &out, &n))
			vita_cdm_free(out);
	}
	return NULL;
}

int main(int argc, char **argv)
{
	static const uint8_t iv[8] = { 1, 2, 3, 4, 5, 6, 7, 8 };
	struct media_crypt c = crypt_cenc();
	struct media_track_info info;
	struct vita_cdm_frame f;
	struct vita_cdm_result r;
	uint8_t data[64], subs[6] = { 0, 16, 0, 0, 0, 48 }, *out, *back;
	uint32_t n, op;
	char sid[64], why[96];
	int (*live)(void), mk, i;
	pthread_t th;

	dir = argc > 1 ? argv[1] : ".";
	if (argc > 2) {
		mk = vita_cdm_media_keys_new(true, &op);
		check("a file that is no module is refused, not waited for",
		      mk > 0 ? answer(mk, op, &r) && !r.op_ok : true);
		check("and refused again", vita_cdm_media_keys_new(true, &op) ==
		      0 || op != 0);
		vita_cdm_media_keys_free(mk);
		return failed;
	}

	mk = make();
	check("an instance", mk > 0);
	check("a session and its licence", licensed(mk, sid));
	check("its key is usable", vita_cdm_key_usable(mk, c.kid));

	/* CTR both ways: decrypting twice gives back what there was, and the
	 * clear run is left alone */
	for (i = 0; i < 64; i++)
		data[i] = (uint8_t)i;
	out = back = NULL;
	check("a sample decrypts", vita_cdm_decrypt(mk, &c, data, 64, iv, 8,
			subs, 1, 7, &out, &n) && n == 64 &&
	      memcmp(out, data, 16) == 0 && memcmp(out + 16, data + 16, 48) != 0);
	check("as AES-CTR does", out != NULL && vita_cdm_decrypt(mk, &c, out,
			64, iv, 8, subs, 1, 7, &back, &n) &&
	      memcmp(back, data, 64) == 0);
	vita_cdm_free(out);
	vita_cdm_free(back);

	memset(&info, 0, sizeof(info));
	info.codec = MC_H264;
	info.width = 32;
	info.height = 16;
	info.crypt = c;
	check("the module's video decoder", vita_cdm_video_open(mk, &info, why,
							      sizeof(why)));
	check("a clear sample of a protected track", vita_cdm_video_decode(mk,
			NULL, data, 64, NULL, 0, NULL, 0, 40, &f) == 1 &&
	      f.width == 32 && f.height == 16 && f.timestamp == 40);
	vita_cdm_frame_free(&f);
	check("then an encrypted one", vita_cdm_video_decode(mk, &c, data, 64,
			iv, 8, subs, 1, 80, &f) == 1 && f.timestamp == 80);
	vita_cdm_frame_free(&f);

	check("the session closes", ok(mk, vita_cdm_start_close(mk, sid,
			(uint32_t)strlen(sid))));
	check("and its key with it", !vita_cdm_key_usable(mk, c.kid));
	while (vita_cdm_poll(mk, &r))
		vita_cdm_result_free(&r);

	/* let go with operations unanswered and another thread decrypting */
	live = (int (*)(void))dlsym(dlopen(harness_cdm_path(
			"/libwidevinecdm.so"), RTLD_NOW), "EmeCdmLive");
	check("one instance is live", live != NULL && live() == 1);
	pthread_create(&th, NULL, decrypting, NULL);
	for (i = 0; i < 20; i++) {
		int k = i % 2 ? make() : vita_cdm_media_keys_new(false, &op);

		__atomic_store_n(&shared, k, __ATOMIC_SEQ_CST);
		if (i % 2)
			licensed(k, sid);
		vita_cdm_start_generate(k, false, "cenc",
					(const uint8_t *)"init", 4);
		vita_cdm_media_keys_free(k);
		if (vita_cdm_start_policy(k, 0) != 0)
			check("a handle let go answers nothing", false);
	}
	vita_cdm_media_keys_free(mk);
	vita_cdm_media_keys_free(mk);
	for (i = 0; i < 400 && live != NULL && live() != 0; i++)
		usleep(5000);
	__atomic_store_n(&stop, 1, __ATOMIC_SEQ_CST);
	pthread_join(th, NULL);
	usleep(150000);		/* what the last left among the tasks */
	check("every instance has gone", live != NULL && live() == 0);
	mk = make();
	check("and another can be made", mk > 0);
	vita_cdm_media_keys_free(mk);
	usleep(100000);
	return failed;
}
