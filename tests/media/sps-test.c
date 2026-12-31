/*
 * What h264.c reads of a sequence parameter set and how many pictures the
 * Vita's decoder is asked to hold for it. The headers are x264's, as ffmpeg
 * wrote them, and what they say is ffmpeg's trace_headers' reading of them;
 * each is also cut short and spoilt bit by bit, which must neither read past
 * its end nor give a number a decoder cannot take.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "h264.h"

static int bad;

static void is(const char *what, int got, int want)
{
	if (got != want) {
		printf("FAIL %s: %d, not %d\n", what, got, want);
		bad++;
	}
}

static uint32_t avcc_of(const char *hex, uint8_t *out)
{
	uint32_t n = 0;
	unsigned int b;

	while (sscanf(hex + 2 * n, "%2x", &b) == 1) {
		out[8 + n++] = (uint8_t)b;
	}
	out[0] = 1;
	out[1] = out[9];
	out[2] = out[10];
	out[3] = out[11];
	out[4] = 0xff;
	out[5] = 0xe1;
	out[6] = (uint8_t)(n >> 8);
	out[7] = (uint8_t)n;
	return 8 + n;
}

struct want {
	const char *name, *hex;
	int level, refs, w, h, dpb, interlaced;
	int plan[3], n;
};

static const struct want wants[] = {
	{ "480x272, 5 reference frames, its rate's limits given",
	  "67640015acd981e08ec044000003000400000300c192000c3500186a930c01e2c5b34",
	  21, 5, 480, 272, 5, 0, { 5 }, 1 },
	{ "1280x720 with no B-frames",
	  "674d401fdb014016ec0440000003004000000f03c60cb8",
	  31, 2, 1280, 720, 2, 0, { 2 }, 1 },
	/* 8160 blocks a picture: the chip is said to take two */
	{ "1920x1080 with fields",
	  "67640028acd94078044fde0220000003002000000643e2c5b2c0",
	  40, 4, 1920, 1080, 4, 1, { 4, 2 }, 2 },
};

int main(void)
{
	unsigned int i, j;
	struct h264_sps s;
	uint8_t a[256], *exact;
	int plan[3], n;

	for (i = 0; i < sizeof(wants) / sizeof(wants[0]); i++) {
		const struct want *w = &wants[i];
		uint32_t len = avcc_of(w->hex, a), cut;

		printf("-- %s\n", w->name);
		is("read", h264_avcc_sps(a, len, &s), 1);
		is("level", s.level, w->level);
		is("reference frames", s.max_ref_frames, w->refs);
		is("width", s.width, w->w);
		is("height", s.height, w->h);
		is("pictures held", s.dpb_frames, w->dpb);
		is("interlaced", s.interlaced, w->interlaced);
		n = h264_ref_plan(&s, plan);
		is("plans", n, w->n);
		for (j = 0; j < (unsigned int)n && j < 3; j++) {
			is("plan", plan[j], w->plan[j]);
		}
		/* one cut short within what comes after its size still plays,
		 * held to its level */
		for (cut = len - 1; cut > 8; cut--) {
			exact = malloc(cut);
			memcpy(exact, a, cut);
			exact[6] = (uint8_t)((cut - 8) >> 8);
			exact[7] = (uint8_t)(cut - 8);
			if (h264_avcc_sps(exact, cut, &s)) {
				is("cut, width", s.width, w->w);
				if (s.dpb_frames < w->refs || s.dpb_frames > 16) {
					is("cut, pictures held", s.dpb_frames,
					   w->dpb);
				}
			}
			free(exact);
		}
		for (j = 0; j < (len - 8) * 8; j++) {
			a[8 + j / 8] ^= (uint8_t)(0x80 >> (j % 8));
			if (h264_avcc_sps(a, len, &s)) {
				n = h264_ref_plan(&s, plan);
				if (n < 1 || n > 3 || s.mbs < 1 ||
				    s.dpb_frames < 1 || s.dpb_frames > 16 ||
				    plan[0] < 1 || plan[0] > 16 ||
				    plan[n - 1] < 1 || plan[n - 1] > 16) {
					is("a bit spoilt", (int)j, -1);
				}
			}
			a[8 + j / 8] ^= (uint8_t)(0x80 >> (j % 8));
		}
	}

	/* by the level, where the stream does not say */
	{
		static const struct { int mbs, refs, dpb, first, n; } t[] = {
			{ 3600, 1, 5, 5, 2 },	/* 720p, level 3.1 */
			{ 3600, 9, 9, 9, 2 },	/* 720p, level 4: 5 after */
			{ 3600, 3, 9, 5, 2 },
			{ 8160, 2, 4, 2, 1 },	/* 1080p */
			{ 510, 5, 9, 9, 2 },
			{ 510, 5, 16, 16, 2 },
			{ 99, 1, 16, 16, 2 },
			{ 510, 0, 1, 1, 1 },
		};

		for (i = 0; i < sizeof(t) / sizeof(t[0]); i++) {
			memset(&s, 0, sizeof(s));
			s.mbs = t[i].mbs;
			s.max_ref_frames = t[i].refs;
			s.dpb_frames = t[i].dpb;
			n = h264_ref_plan(&s, plan);
			is("first asked for", plan[0], t[i].first);
			is("asked for", n, t[i].n);
		}
	}
	printf(bad ? "%d failed\n" : "PASS\n", bad);
	return bad != 0;
}
