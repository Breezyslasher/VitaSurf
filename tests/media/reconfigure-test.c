/*
 * A Media Source whose track goes over to a configuration that cannot be
 * opened (VitaSurf): the player fails with a decode error, and never hands
 * the frame to the decoder there is not. Run for the video and the sound.
 *
 * The Media Source and the decoders are stood in for (run.sh links with
 * --wrap), so this needs no media and no codec.
 */
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "codec.h"
#include "demux.h"
#include "media_sys.h"
#include "mse.h"
#include "player.h"

static struct media_track_info first[2], second[2];
static int opened[2], given[2], change;
static char decoder[2];

void vita_log(const char *fmt, ...) { (void)fmt; }

bool __wrap_mse_tracks(struct mse_source *s, const struct media_track_info **v,
		const struct media_track_info **a);
bool __wrap_mse_tracks(struct mse_source *s, const struct media_track_info **v,
		const struct media_track_info **a)
{
	(void)s;
	*v = &first[0];
	*a = &first[1];
	return true;
}

void __wrap_mse_cfg_unref(const struct media_track_info *cfg);
void __wrap_mse_cfg_unref(const struct media_track_info *cfg) { (void)cfg; }

int __wrap_mse_next(struct mse_source *s, enum media_kind kind,
		struct mse_cursor *cur, struct media_packet *pkt,
		uint8_t **buf, uint32_t *cap, bool *changed);
int __wrap_mse_next(struct mse_source *s, enum media_kind kind,
		struct mse_cursor *cur, struct media_packet *pkt,
		uint8_t **buf, uint32_t *cap, bool *changed)
{
	int k = kind == MK_VIDEO ? 0 : 1;

	(void)s;
	if (given[k] >= 4)
		return MR_WAIT;
	if (*cap < 64) {
		*buf = realloc(*buf, 64);
		*cap = 64;
	}
	memset(*buf, 0, 64);
	memset(pkt, 0, sizeof(*pkt));
	pkt->size = 64;
	pkt->pts_us = given[k] * 40000;
	pkt->dur_us = 40000;
	pkt->key = true;
	*changed = false;
	if (++given[k] == 3 && k == change) {
		cur->cfg = &second[k];
		*changed = true;
	}
	return MR_OK;
}

struct vdec *__wrap_vdec_open(const struct media_track_info *info, char *why,
		size_t len);
struct vdec *__wrap_vdec_open(const struct media_track_info *info, char *why,
		size_t len)
{
	snprintf(why, len, "no");
	return opened[0]++ == 0 && info == &first[0] ?
			(struct vdec *)(void *)&decoder[0] : NULL;
}

struct adec *__wrap_adec_open(const struct media_track_info *info, bool adts,
		char *why, size_t len);
struct adec *__wrap_adec_open(const struct media_track_info *info, bool adts,
		char *why, size_t len)
{
	(void)adts;
	snprintf(why, len, "no");
	return opened[1]++ == 0 && info == &first[1] ?
			(struct adec *)(void *)&decoder[1] : NULL;
}

static void decode(void *d, int k)
{
	if (d != NULL)
		return;
	printf("FAIL %s: a frame was given to no decoder\n",
			k ? "sound" : "video");
	fflush(stdout);
	_exit(1);
}

int __wrap_vdec_decode(struct vdec *v, const uint8_t *data, uint32_t len,
		int64_t pts, bool key, vdec_out_fn out, void *ctx);
int __wrap_vdec_decode(struct vdec *v, const uint8_t *data, uint32_t len,
		int64_t pts, bool key, vdec_out_fn out, void *ctx)
{
	(void)data; (void)len; (void)pts; (void)key; (void)out; (void)ctx;
	decode(v, 0);
	return 0;
}

int __wrap_adec_decode(struct adec *a, const uint8_t *data, uint32_t len,
		int16_t *out, int *rate);
int __wrap_adec_decode(struct adec *a, const uint8_t *data, uint32_t len,
		int16_t *out, int *rate)
{
	(void)data; (void)len; (void)out;
	decode(a, 1);
	*rate = 48000;
	return 0;
}

void __wrap_vdec_close(struct vdec *v);
void __wrap_vdec_close(struct vdec *v) { (void)v; }
void __wrap_vdec_drain(struct vdec *v, vdec_out_fn out, void *ctx);
void __wrap_vdec_drain(struct vdec *v, vdec_out_fn out, void *ctx)
{ (void)v; (void)out; (void)ctx; }
void __wrap_vdec_flush(struct vdec *v);
void __wrap_vdec_flush(struct vdec *v) { (void)v; }
void __wrap_adec_close(struct adec *a);
void __wrap_adec_close(struct adec *a) { (void)a; }
void __wrap_adec_flush(struct adec *a);
void __wrap_adec_flush(struct adec *a) { (void)a; }

int main(int argc, char **argv)
{
	struct mse_source *s = mse_source_new();
	struct mplayer_status st;
	struct mplayer *p;
	int i;

	change = argc > 1 && strcmp(argv[1], "sound") == 0;
	for (i = 0; i < 2; i++) {
		first[i].kind = second[i].kind = i ? MK_AUDIO : MK_VIDEO;
		first[i].codec = second[i].codec = i ? MC_AAC : MC_H264;
		first[i].width = 640;
		first[i].height = 360;
		second[i].width = 1280;
		second[i].height = 720;
		first[i].sample_rate = second[i].sample_rate = 48000;
		first[i].channels = second[i].channels = 2;
	}
	p = mplayer_new_mse(s);
	mplayer_play(p);
	for (i = 0; i < 300; i++) {
		mplayer_status(p, &st);
		if (st.error != 0)
			break;
		usleep(10000);
	}
	usleep(50000);
	if (st.error != MP_ERR_DECODE) {
		printf("FAIL %s: the player's error is %d\n",
				change ? "sound" : "video", st.error);
		_exit(1);
	}
	printf("PASS %s: a new configuration that cannot be opened\n",
			change ? "sound" : "video");
	fflush(stdout);
	_exit(0);
}
