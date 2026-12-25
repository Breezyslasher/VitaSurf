/*
 * Native check of the demuxers: prints each track's packets as
 * "track pts dts dur size key offset", for comparison with
 *   ffprobe -show_packets.
 * With a second argument N the bytes arrive N at a time, so every
 * MR_WAIT path is taken.
 *
 *   gcc -O1 -g -I vita/media tests/media/demux-test.c vita/media/mp4.c \
 *       vita/media/audio_demux.c vita/media/demux.c vita/media/webm.c \
 *       vita/media/ogg.c
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "demux.h"

static uint8_t *data;
static long data_len, have;

static int rd(void *ctx, int64_t off, void *buf, uint32_t len)
{
	(void)ctx;
	if (off < 0 || off + len > data_len) return MR_END;
	if (off + len > have) return MR_WAIT;
	memcpy(buf, data + off, len);
	return MR_OK;
}

int main(int argc, char **argv)
{
	FILE *f = fopen(argv[1], "rb");
	long step = argc > 2 ? atol(argv[2]) : 0;
	struct demux *d;
	struct media_reader r = { rd, NULL, -1 };
	int i, ret, waits = 0;

	if (!f) return 1;
	fseek(f, 0, SEEK_END); data_len = ftell(f); fseek(f, 0, SEEK_SET);
	data = malloc(data_len);
	if (fread(data, 1, data_len, f) != (size_t)data_len) return 1;
	fclose(f);
	r.size = data_len;
	have = step > 0 ? step : data_len;
	d = demux_open(demux_sniff(data, data_len < DEMUX_SNIFF_BYTES ?
				     (uint32_t)data_len : DEMUX_SNIFF_BYTES));
	if (d == NULL) { printf("not sniffed\n"); return 2; }
	while ((ret = demux_parse_header(d, &r)) == MR_WAIT) {
		waits++;
		have += step;
	}
	if (ret != MR_OK) { printf("header %d\n", ret); return 2; }
	printf("duration %lld tracks %d\n", (long long)demux_duration_us(d),
	       demux_track_count(d));
	for (i = 0; i < demux_track_count(d); i++) {
		const struct media_track_info *t = demux_track(d, i);
		printf("track %d kind %d codec %d %dx%d rate %d ch %d aot %d sbr %d prof %d lvl %d cfg %u dur %lld\n",
		       i, t->kind, t->codec, t->width, t->height,
		       t->sample_rate, t->channels, t->aac_object, t->sbr,
		       t->h264_profile, t->h264_level, t->config_len,
		       (long long)t->duration_us);
	}
	for (i = 0; i < demux_track_count(d); i++) {
		struct media_packet p;
		int n = 0;
		while ((ret = demux_next(d, i, &r, &p)) != MR_END) {
			if (ret == MR_WAIT) { waits++; have += step ? step : 1; continue; }
			if (ret != MR_OK) { printf("next %d\n", ret); break; }
			printf("pkt %d %lld %lld %lld %u %d %lld\n", i,
			       (long long)p.pts_us, (long long)p.dts_us,
			       (long long)p.dur_us, p.size, p.key,
			       (long long)p.offset);
			n++;
		}
		printf("track %d packets %d\n", i, n);
	}
	if (argc > 3) {
		long long t = atoll(argv[3]);
		for (i = 0; i < demux_track_count(d); i++) {
			struct media_packet p;
			int64_t at = demux_seek(d, i, t, &r);
			while ((ret = demux_next(d, i, &r, &p)) == MR_WAIT) {
				have += step ? step : 1;
			}
			printf("seek %d to %lld: at %lld first pts %lld key %d\n",
			       i, t, (long long)at, (long long)p.pts_us, p.key);
		}
	}
	fprintf(stderr, "waits %d\n", waits);
	demux_close(d);
	free(data);
	return 0;
}
