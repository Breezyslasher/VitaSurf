/*
 * Native check of the player: feeds a file into a bytestore at a given
 * rate, plays it, ticks every 10 ms as the main thread will, and prints
 * each event and what the clock and pictures did.
 *
 *   player-test FILE [BYTES_PER_TICK [SEEK_AT_MS SEEK_TO_MS]]
 *
 * VITASURF_AUDIO_WAV=out.wav writes what was mixed. PT_GPU=1 gives the
 * player memory as the Vita's GPU drawing does (mplayer_set_frame_mem):
 * each picture is taken by its handle and its slot let go two ticks
 * later, as the GPU lets go of a texture, and every picture is checked
 * to be the size it says and every handle to be let go exactly once.
 * PT_PRESENT=1 with it also runs a thread that takes the picture due
 * every 4 ms (mplayer_take_due_handle), as the Vita surface's video
 * thread does, giving each slot back at its next take, while the main
 * loop ticks every 40 ms as a busy main thread would.
 */
#include <stdarg.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <pthread.h>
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

/* the Vita GPU memory's stand-in: a block with a header to check */
#define GPU_MAGIC 0x56495441u
struct gpu_pic { unsigned magic; int w, h, stride; int live; uint8_t px[]; };
static int gpu_allocs, gpu_releases;

static void *gpu_alloc(int w, int h, uint8_t **pixels, int *stride)
{
	int st = ((w + 7) & ~7) * 4;	/* rows padded, as a texture's */
	struct gpu_pic *g = malloc(sizeof(*g) + (size_t)st * h);

	if (g == NULL) return NULL;
	g->magic = GPU_MAGIC; g->w = w; g->h = h; g->stride = st; g->live = 1;
	*pixels = g->px; *stride = st;
	gpu_allocs++;
	return g;
}

static void gpu_release(void *handle)
{
	struct gpu_pic *g = handle;

	if (g->magic != GPU_MAGIC || g->live != 1) {
		printf("gpu: a handle let go twice or not one of ours\n");
		exit(1);
	}
	g->live = 0;
	gpu_releases++;
	free(g);
}

static const struct mplayer_frame_mem gpu_mem = { gpu_alloc, gpu_release };

static struct mplayer *pt_player;
static volatile int pt_quit;
static int pt_presented, pt_bad;

static void *pt_present_main(void *arg)
{
	int prev = -1;

	(void)arg;
	while (!pt_quit) {
		void *hd;
		int w, h, slot;

		usleep(4000);
		if (mplayer_take_due_handle(pt_player, &hd, &w, &h, &slot)) {
			struct gpu_pic *g = hd;

			if (g->magic != GPU_MAGIC || g->live != 1 ||
			    g->w != w || g->h != h)
				pt_bad++;
			if (prev >= 0 && prev != slot)
				mplayer_release_slot(pt_player, prev);
			prev = slot;
			pt_presented++;
		}
	}
	if (prev >= 0)
		mplayer_release_slot(pt_player, prev);
	return NULL;
}

int main(int argc, char **argv)
{
	FILE *f = fopen(argv[1], "rb");
	long rate = argc > 2 ? atol(argv[2]) : 1 << 30;
	long seek_at = argc > 4 ? atol(argv[3]) : -1;
	double seek_to = argc > 4 ? atol(argv[4]) / 1000.0 : 0;
	uint8_t *data;
	long len, fed = 0;
	struct bytestore *bs;
	struct mplayer *p;
	int64_t start;
	int frames = 0, ticks;
	double max_lag = 0, last_t = -1;
	uint8_t *pic = malloc(1920 * 1088 * 4);

	if (!f) return 1;
	fseek(f, 0, SEEK_END); len = ftell(f); fseek(f, 0, SEEK_SET);
	data = malloc(len);
	if (fread(data, 1, len, f) != (size_t)len) return 1;
	fclose(f);
	bool gpu = getenv("PT_GPU") != NULL;
	int held[2] = { -1, -1 }, gpu_shown = 0;

	bool present = gpu && getenv("PT_PRESENT") != NULL;
	pthread_t pres;

	if (gpu)
		mplayer_set_frame_mem(&gpu_mem);
	bs = bytestore_new(16 << 20);
	p = mplayer_new(bs);
	mplayer_play(p);
	if (present) {
		pt_player = p;
		pthread_create(&pres, NULL, pt_present_main, NULL);
	}
	start = media_now_us();
	for (ticks = 0; ticks < 6000; ticks++) {
		struct mplayer_status st;
		long n = len - fed < rate ? len - fed : rate;
		double ms = (media_now_us() - start) / 1000.0;

		if (n > 0) {
			bytestore_write(bs, fed, data + fed, (uint32_t)n);
			fed += n;
			if (fed == len) bytestore_set_size(bs, len);
		}
		if (seek_at >= 0 && ms >= seek_at) {
			printf("%8.1f seek to %.3f\n", ms, seek_to);
			mplayer_seek(p, seek_to);
			seek_at = -1;
		}
		mplayer_status(p, &st);
		if (st.events & ~MPE_FRAME)
			printf("%8.1f events %03x ready %d t %.3f dur %.3f %dx%d%s%s%s err %d %s\n",
			       ms, st.events & ~MPE_FRAME, st.ready_state,
			       st.current_time, st.duration, st.video_width,
			       st.video_height, st.waiting ? " waiting" : "",
			       st.seeking ? " seeking" : "",
			       st.ended ? " ended" : "", st.error, st.error_msg);
		if (getenv("PT_TRACE") && ticks % 100 == 0) printf("%8.1f t %.3f buffered_end %.3f ready %d%s\n", ms, st.current_time, st.buffered_end, st.ready_state, st.waiting ? " waiting" : "");
		if (st.current_time < last_t - 0.001)
			printf("%8.1f clock went back %.3f -> %.3f\n", ms, last_t, st.current_time);
		last_t = st.current_time;
		if (gpu) {
			void *hd; int w, h, slot;

			/* the slot shown two ticks ago is let go */
			if (held[1] >= 0) mplayer_release_slot(p, held[1]);
			held[1] = held[0]; held[0] = -1;
			if ((st.events & MPE_FRAME) &&
			    mplayer_take_handle(p, &hd, &w, &h, &slot)) {
				struct gpu_pic *g = hd;

				if (g->magic != GPU_MAGIC || g->live != 1 ||
				    g->w != w || g->h != h || w != st.video_width) {
					printf("gpu: a picture is not what it says\n");
					return 1;
				}
				held[0] = slot;
				frames++;
				gpu_shown++;
			}
		} else if ((st.events & MPE_FRAME) && st.video_width > 0 &&
		    mplayer_take_frame(p, pic, st.video_width * 4,
				       st.video_width, st.video_height, false)) {
			frames++;
		}
		if (st.error || st.ended) break;
		(void)max_lag;
		usleep(present ? 40000 : 10000);
	}
	if (present) {
		pt_quit = 1;
		pthread_join(pres, NULL);
		printf("gpu: the presenting thread put up %d pictures, %d not "
		       "what they said\n", pt_presented, pt_bad);
	}
	{
		char how[320];

		mplayer_describe(p, how, sizeof(how));
		printf("at the end: %s\n", how);
	}
	printf("played to the end in %.0f ms, %d pictures shown\n",
	       (media_now_us() - start) / 1000.0, frames);
	mplayer_free(p);
	bytestore_free(bs);
	if (gpu) {
		/* the player's thread lets a freed player go */
		usleep(300000);
		printf("gpu: %d pictures by handle, %d blocks made, %d let go\n",
		       gpu_shown, gpu_allocs, gpu_releases);
	}
	return 0;
}
