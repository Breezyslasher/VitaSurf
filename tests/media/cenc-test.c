/*
 * Native check of Common Encryption in the Media Source buffers:
 *
 *   cenc-test CLEAR.mp4 ENCRYPTED.mp4 KID KEY
 *
 * ENCRYPTED is CLEAR as tests/media/cenc-pack.py encrypts it. Each is
 * appended to a buffer of its own; the encrypted one first without its
 * key, when its frames must wait (and the source say so) and its pssh
 * must be there for the page, then with the key added, when every frame
 * must read back as the clear file's. A second source has the key before
 * the appends, so its frames are decrypted as they come; a third the
 * wrong key, whose frames must not match. Prints PASS or FAIL lines.
 */
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "mse.h"
#include "media_sys.h"

static int fails;

void vita_log(const char *fmt, ...)
{
	va_list ap;
	va_start(ap, fmt);
	fprintf(stderr, "log: ");
	vfprintf(stderr, fmt, ap);
	fputc('\n', stderr);
	va_end(ap);
}

static void t(const char *what, int ok)
{
	printf("%s %s\n", ok ? "PASS" : "FAIL", what);
	if (!ok) fails++;
}

static uint8_t *slurp(const char *f, long *len)
{
	FILE *fp = fopen(f, "rb");
	uint8_t *d;
	if (!fp) { perror(f); exit(2); }
	fseek(fp, 0, SEEK_END); *len = ftell(fp); fseek(fp, 0, SEEK_SET);
	d = malloc(*len);
	if (fread(d, 1, *len, fp) != (size_t)*len) exit(2);
	fclose(fp);
	return d;
}

static void hex(const char *s, uint8_t out[16])
{
	int i;
	for (i = 0; i < 16; i++) {
		unsigned v;
		sscanf(s + 2 * i, "%2x", &v);
		out[i] = (uint8_t)v;
	}
}

static struct mse_source *load(const uint8_t *d, long len, const char *type,
			       const uint8_t *kid, const uint8_t *key)
{
	struct mse_source *s = mse_source_new();
	struct mse_buffer *b = mse_buffer_new(s, type, 64u * 1024 * 1024);
	char why[96] = "";
	enum mse_result r;

	if (kid != NULL) mse_add_key(s, kid, key);
	r = mse_append(b, d, (uint32_t)len, 0, why, sizeof(why));
	if (r != MSE_OK) printf("append: %d %s\n", (int)r, why);
	mse_set_ended(s, true);
	return s;
}

/* every frame of a kind: their bytes one after another, and how many */
static uint8_t *frames(struct mse_source *s, enum media_kind kind, long *len,
		       int *n, int *ret)
{
	struct mse_cursor cur;
	struct media_packet pkt;
	uint8_t *buf = NULL, *all = NULL;
	uint32_t cap = 0;
	bool changed;
	int r;

	memset(&cur, 0, sizeof(cur));
	*len = 0; *n = 0;
	while ((r = mse_next(s, kind, &cur, &pkt, &buf, &cap, &changed)) == MR_OK) {
		all = realloc(all, *len + pkt.size);
		memcpy(all + *len, buf, pkt.size);
		*len += pkt.size;
		(*n)++;
	}
	*ret = r;
	mse_cfg_unref(cur.cfg);
	free(buf);
	return all;
}

int main(int argc, char **argv)
{
	long cl, el, a_len, b_len;
	uint8_t *clear, *enc, kid[16], key[16], wrong[16];
	struct mse_source *sc, *se, *sk, *sw;
	const struct media_track_info *v = NULL, *a = NULL;
	enum media_kind kind;
	uint8_t *fa, *fb, *init;
	uint32_t init_len;
	int na, nb, ra, rb;
	const char *type;

	if (argc < 5) return 2;
	setvbuf(stdout, NULL, _IOLBF, 0);
	clear = slurp(argv[1], &cl);
	enc = slurp(argv[2], &el);
	hex(argv[3], kid);
	hex(argv[4], key);
	memcpy(wrong, key, 16);
	wrong[15] ^= 1;
	type = strstr(argv[1], ".m4a") ? "audio/mp4" : "video/mp4";
	kind = strstr(argv[1], ".m4a") ? MK_AUDIO : MK_VIDEO;

	sc = load(clear, cl, type, NULL, NULL);
	se = load(enc, el, type, NULL, NULL);
	t("the encrypted file's tracks", mse_tracks(se, &v, &a));
	{
		const struct media_track_info *ti = kind == MK_VIDEO ? v : a;
		t("its track is protected with the key ID",
		  ti != NULL && ti->crypt.is_protected &&
		  memcmp(ti->crypt.kid, kid, 16) == 0);
		t("its codec read through frma", ti != NULL &&
		  ti->codec == (kind == MK_VIDEO ? MC_H264 : MC_AAC));
	}
	mse_cfg_unref(v);
	mse_cfg_unref(a);
	t("its pssh is init data for the page",
	  mse_take_init_data(se, &init, &init_len) && init_len > 32 &&
	  memcmp(init + 4, "pssh", 4) == 0);
	free(init);
	fb = frames(se, kind, &b_len, &nb, &rb);
	t("without the key no frame is handed on", nb == 0 && rb == MR_WAIT);
	t("and the source waits for a key", mse_waiting_for_key(se));
	free(fb);

	mse_add_key(se, kid, key);
	t("the key ends the wait", !mse_waiting_for_key(se));
	fa = frames(sc, kind, &a_len, &na, &ra);
	fb = frames(se, kind, &b_len, &nb, &rb);
	printf("clear %d frames %ld bytes, decrypted %d frames %ld bytes\n",
	       na, a_len, nb, b_len);
	t("every frame decrypted later reads as the clear file's",
	  na > 0 && na == nb && a_len == b_len && memcmp(fa, fb, a_len) == 0);
	free(fb);

	sk = load(enc, el, type, kid, key);
	fb = frames(sk, kind, &b_len, &nb, &rb);
	t("every frame decrypted as appended reads as the clear file's",
	  na == nb && a_len == b_len && memcmp(fa, fb, a_len) == 0);
	free(fb);

	sw = load(enc, el, type, kid, wrong);
	fb = frames(sw, kind, &b_len, &nb, &rb);
	t("the wrong key gives other bytes",
	  na == nb && a_len == b_len && memcmp(fa, fb, a_len) != 0);
	free(fb);
	{
		unsigned int nf, us;
		mse_decrypt_stats(se, &nf, &us);
		printf("decrypted %u frames in %u us\n", nf, us);
	}
	free(fa);
	mse_source_unref(sc);
	mse_source_unref(se);
	mse_source_unref(sk);
	mse_source_unref(sw);
	free(clear);
	free(enc);
	printf("%s\n", fails ? "FAILED" : "all passed");
	return fails != 0;
}
