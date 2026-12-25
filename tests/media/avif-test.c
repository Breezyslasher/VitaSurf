/*
 * vita/media/avif.c over tests/images/avif: what each file is, that shrinking
 * it averages it, and some thousands of files broken at random, which must
 * fail or decode without touching what is not theirs (run.sh builds it under
 * AddressSanitizer). The colours are held to Chrome's by
 * tests/images/avif.html.
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "avif.h"

#define DIR "tests/images/avif/"
#define ROUNDS 3000

static const struct {
	const char *name;
	int width, height, alpha, premultiplied;
	int off;	/* how far a shrunk pixel may be from the average */
} files[] = {
	{ "a420", 128, 128, 0, 0, 3 }, { "y444", 128, 128, 0, 0, 3 },
	{ "l709", 128, 128, 0, 0, 4 }, { "gray", 128, 128, 0, 0, 2 },
	{ "d10", 128, 128, 0, 0, 2 }, { "d12l", 128, 128, 0, 0, 2 },
	{ "alpha", 128, 128, 1, 0, 3 }, { "alphap", 128, 128, 1, 1, 3 },
	/* 127 by 101 before they are turned: no square of it is another's */
	{ "rot1", 101, 127, 0, 0, 255 }, { "both3", 101, 127, 0, 0, 255 },
	{ "grid", 128, 128, 0, 0, 3 }, { "prog", 128, 128, 0, 0, 3 },
};
#define FILES (sizeof(files) / sizeof(files[0]))

static int failed;

static void t(const char *name, const char *what, bool ok)
{
	if (!ok) {
		printf("FAIL %s: %s\n", name, what);
		failed++;
	}
}

static uint8_t *decode(const uint8_t *data, size_t size, int shrink, int *w,
		       int *h)
{
	struct avif_info info;
	uint8_t *out;

	if (!vita_avif_info(data, size, &info) ||
	    (int64_t)info.width * info.height > 4000000) return NULL;
	*w = (info.width + shrink - 1) / shrink;
	*h = (info.height + shrink - 1) / shrink;
	out = malloc((size_t)*w * (size_t)*h * 4);
	if (vita_avif_decode(data, size, shrink, out, (size_t)*w * 4)) {
		return out;
	}
	free(out);
	return NULL;
}

/* the furthest a shrunk picture is from the averages of the whole one */
static int distance(const uint8_t *all, int w, int h, const uint8_t *small,
		    int sw, int sh, int k)
{
	int x, y, c, i, j, worst = 0;

	for (y = 0; y < sh; y++) for (x = 0; x < sw; x++) for (c = 0; c < 4; c++) {
		int sum = 0, n = 0, d;

		for (j = y * k; j < (y + 1) * k && j < h; j++) {
			for (i = x * k; i < (x + 1) * k && i < w; i++) {
				sum += all[(j * w + i) * 4 + c];
				n++;
			}
		}
		d = abs(sum / n - small[(y * sw + x) * 4 + c]);
		if (d > worst) worst = d;
	}
	return worst;
}

static void broken(uint8_t *const *data, const size_t *size)
{
	static const uint8_t large[4] = { 0x7f, 0xff, 0xff, 0xff };
	int round, decoded = 0;

	srand(1);
	for (round = 0; round < ROUNDS; round++) {
		int f = rand() % (int)FILES, w, h, n = rand() % 6 + 1;
		size_t len = size[f];
		uint8_t *copy, *out;

		if (rand() % 4 == 0) len = (size_t)rand() % len + 1;
		copy = malloc(len);
		memcpy(copy, data[f], len);
		while (n-- > 0) {
			/* mostly its boxes, which come first */
			size_t at = (size_t)rand() %
				(rand() % 3 && len > 700 ? 700 : len);

			switch (rand() % 4) {
			case 0: copy[at] = (uint8_t)rand(); break;
			case 1: copy[at] ^= (uint8_t)(1 << rand() % 8); break;
			case 2: copy[at] = rand() % 2 ? 255 : 0; break;
			default:
				if (at + 4 <= len) memcpy(copy + at, large, 4);
				break;
			}
		}
		out = decode(copy, len, 1 << rand() % 4, &w, &h);
		decoded += out != NULL;
		free(out);
		free(copy);
	}
	printf("%d broken files, %d of them still a picture\n", ROUNDS,
	       decoded);
	t("broken files", "none decoded, or all",
	  decoded > 0 && decoded < ROUNDS);
}

int main(void)
{
	uint8_t *data[FILES];
	size_t size[FILES], i;

	for (i = 0; i < FILES; i++) {
		char path[256];
		struct avif_info info = { 0 };
		const char *name = files[i].name;
		uint8_t *all;
		FILE *f;
		int w, h, k;

		snprintf(path, sizeof(path), DIR "%s.avif", name);
		f = fopen(path, "rb");
		if (f == NULL) {
			printf("FAIL no %s\n", path);
			return 1;
		}
		data[i] = malloc(65536);
		size[i] = fread(data[i], 1, 65536, f);
		fclose(f);

		t(name, "is not known", vita_avif_is(data[i], size[i]) &&
		  vita_avif_info(data[i], size[i], &info));
		t(name, "size", info.width == files[i].width &&
		  info.height == files[i].height);
		t(name, "alpha", info.alpha == (files[i].alpha != 0) &&
		  info.premultiplied == (files[i].premultiplied != 0));
		all = decode(data[i], size[i], 1, &w, &h);
		t(name, "does not decode", all != NULL);
		for (k = 2; all != NULL && k <= 8; k *= 2) {
			int sw, sh;
			uint8_t *shrunk = decode(data[i], size[i], k, &sw, &sh);

			t(name, "does not shrink", shrunk != NULL);
			if (shrunk != NULL) {
				t(name, "is not its average",
				  distance(all, w, h, shrunk, sw, sh, k) <=
				  files[i].off);
			}
			free(shrunk);
		}
		free(all);
	}
	broken(data, size);
	for (i = 0; i < FILES; i++) free(data[i]);
	printf("%d failed\n", failed);
	return failed != 0;
}
