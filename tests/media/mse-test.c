/*
 * Native check of the Media Source buffers and the player reading them:
 *
 *   mse-test V180.mp4 V360.mp4 A.m4a [CHUNK [EVERY_MS]]
 *
 * three fragmented MP4s of 6 s (two video renditions with a key frame a
 * second, and an AAC track). The video buffer gets the low rendition's
 * first three seconds and then the high one's init segment and last
 * three, the audio buffer all of its file, each in appends of CHUNK
 * bytes; with EVERY_MS one append goes in each EVERY_MS while playing,
 * so the player waits for them. Prints the ranges, the picture sizes
 * played and the time it took.
 */
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include "mse.h"
#include "player.h"
#include "media_sys.h"

void vita_log(const char *fmt, ...)
{
	va_list ap;
	va_start(ap, fmt);
	fprintf(stderr, "log: ");
	vfprintf(stderr, fmt, ap);
	fputc('\n', stderr);
	va_end(ap);
}

static uint8_t *slurp(const char *f, long *len)
{
	FILE *fp = fopen(f, "rb");
	uint8_t *d;
	if (!fp) exit(1);
	fseek(fp, 0, SEEK_END); *len = ftell(fp); fseek(fp, 0, SEEK_SET);
	d = malloc(*len);
	if (fread(d, 1, *len, fp) != (size_t)*len) exit(1);
	fclose(fp);
	return d;
}

/* the byte offset of the nth moof, or the length */
static long moof_at(const uint8_t *d, long len, int nth)
{
	long i = 0;
	int n = 0;
	while (i + 8 <= len) {
		uint32_t sz = (uint32_t)d[i] << 24 | d[i+1] << 16 | d[i+2] << 8 | d[i+3];
		if (memcmp(d + i + 4, "moof", 4) == 0 && n++ == nth) return i;
		if (sz < 8) break;
		i += sz;
	}
	return len;
}

struct feed { struct mse_buffer *b; const uint8_t *d; long from, to, at; };

static int feed(struct feed *f, long chunk)
{
	long n = f->to - f->at;
	char why[96];
	if (n <= 0) return 0;
	if (n > chunk) n = chunk;
	if (mse_append(f->b, f->d + f->at, (uint32_t)n, 0, why, sizeof(why)) != MSE_OK) {
		printf("append failed: %s\n", why);
		exit(2);
	}
	f->at += n;
	return 1;
}

static void ranges(const char *name, int64_t *r, int n)
{
	int i;
	printf("%s:", name);
	for (i = 0; i < n; i++) printf(" [%.3f, %.3f)", r[2*i] / 1e6, r[2*i+1] / 1e6);
	printf("\n");
}

int main(int argc, char **argv)
{
	long l1, l2, l3, chunk = argc > 4 ? atol(argv[4]) : 7777;
	int every = argc > 5 ? atoi(argv[5]) : 0;
	uint8_t *v1 = slurp(argv[1], &l1), *v2 = slurp(argv[2], &l2), *a = slurp(argv[3], &l3);
	struct mse_source *s = mse_source_new();
	struct mse_buffer *bv = mse_buffer_new(s, "video/mp4; codecs=\"avc1.4d401e\"", 24u << 20);
	struct mse_buffer *ba = mse_buffer_new(s, "audio/mp4; codecs=\"mp4a.40.2\"", 4u << 20);
	long init2 = moof_at(v2, l2, 0);
	struct feed fv1 = { bv, v1, 0, moof_at(v1, l1, 3), 0 };
	struct feed fv2i = { bv, v2, 0, init2, 0 };
	struct feed fv2 = { bv, v2, moof_at(v2, l2, 3), l2, moof_at(v2, l2, 3) };
	struct feed fa = { ba, a, 0, l3, 0 };
	struct mplayer *p;
	int64_t r[64], start;
	int n, ticks, last_w = 0;
	uint8_t *pic = malloc(1920 * 1088 * 4);
	int frames = 0, sizes = 0;

	if (!every) {
		while (feed(&fv1, chunk) | feed(&fa, chunk)) {}
		while (feed(&fv2i, chunk)) {}
		while (feed(&fv2, chunk)) {}
		mse_set_ended(s, true);
		n = mse_buffer_ranges(bv, r, 32); ranges("video buffered", r, n);
		n = mse_buffer_ranges(ba, r, 32); ranges("audio buffered", r, n);
		n = mse_source_ranges(s, r, 32); ranges("source buffered", r, n);
		printf("duration %.3f highest %.3f\n", mse_duration(s) / 1e6, mse_highest_end(s) / 1e6);
	} else {
		/* the first second, so it can start */
		while (fv1.at < moof_at(v1, l1, 1) && feed(&fv1, chunk)) {}
		while (fa.at < moof_at(a, l3, 1) && feed(&fa, chunk)) {}
	}
	p = mplayer_new_mse(s);
	mplayer_play(p);
	start = media_now_us();
	for (ticks = 0; ticks < 3000; ticks++) {
		struct mplayer_status st;
		double ms = (media_now_us() - start) / 1000.0;

		if (every && ticks % (every / 10 > 0 ? every / 10 : 1) == 0) {
			if (!(feed(&fv1, chunk) || feed(&fv2i, chunk) || feed(&fv2, chunk)))
				;
			feed(&fa, chunk);
			if (fv2.at >= fv2.to && fa.at >= fa.to && !mse_ended(s)) {
				mse_set_ended(s, true);
				printf("%8.1f ended\n", ms);
			}
		}
		mplayer_status(p, &st);
		if (st.events & ~MPE_FRAME)
			printf("%8.1f events %03x ready %d t %.3f dur %.3f %dx%d%s err %d %s\n",
			       ms, st.events & ~MPE_FRAME, st.ready_state, st.current_time,
			       st.duration, st.video_width, st.video_height,
			       st.waiting ? " waiting" : "", st.error, st.error_msg);
		if ((st.events & MPE_FRAME) && st.video_width > 0 &&
		    mplayer_take_frame(p, pic, st.video_width * 4, st.video_width,
				       st.video_height, false)) {
			frames++;
			if (st.video_width != last_w) {
				printf("%8.1f picture %dx%d at %.3f\n", ms, st.video_width,
				       st.video_height, st.current_time);
				last_w = st.video_width;
				sizes++;
			}
		}
		if (st.error || st.ended) break;
		/* MSE_TEST_STALL_MS holds the loop that long three seconds
		 * in, as a page's script holds the main thread, while the
		 * sound's clock goes on; the player is to catch up after
		 * (VitaSurf) */
		if (ticks == 300 && getenv("MSE_TEST_STALL_MS") != NULL)
			usleep(atoi(getenv("MSE_TEST_STALL_MS")) * 1000);
		usleep(10000);
	}
	printf("played in %.0f ms, %d pictures, %d sizes\n",
	       (media_now_us() - start) / 1000.0, frames, sizes);
	mplayer_free(p);
	mse_buffer_free(bv);
	mse_buffer_free(ba);
	mse_source_unref(s);
	return 0;
}
