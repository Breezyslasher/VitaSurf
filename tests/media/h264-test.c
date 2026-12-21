/*
 * Native check of h264.c: prints the SPS of each video track, and writes
 * the track as an Annex B stream to OUT, for ffprobe to count:
 *   h264-test FILE.mp4 OUT.h264
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "demux.h"
#include "h264.h"

static uint8_t *data; static long len;
static int rd(void *c, int64_t off, void *buf, uint32_t n)
{ (void)c; if (off + n > len) return MR_END; memcpy(buf, data + off, n); return MR_OK; }

int main(int argc, char **argv)
{
	FILE *f = fopen(argv[1], "rb"), *o = fopen(argv[2], "wb");
	struct media_reader r = { rd, NULL, 0 };
	struct demux *d; int i; static uint8_t out[4 << 20];
	fseek(f, 0, SEEK_END); len = ftell(f); fseek(f, 0, SEEK_SET);
	data = malloc(len); if (fread(data, 1, len, f) != (size_t)len) return 1;
	r.size = len;
	d = demux_open(demux_sniff(data, 512));
	if (demux_parse_header(d, &r) != MR_OK) return 2;
	for (i = 0; i < demux_track_count(d); i++) {
		const struct media_track_info *t = demux_track(d, i);
		struct h264_sps s; struct media_packet p; int frames = 0, ls;
		uint32_t n;
		if (t->codec != MC_H264) continue;
		if (!h264_avcc_sps(t->config, t->config_len, &s)) { printf("no sps\n"); return 3; }
		printf("sps profile %d level %d chroma %d depth %d refs %d %dx%d\n",
		       s.profile, s.level, s.chroma_format, s.bit_depth,
		       s.max_ref_frames, s.width, s.height);
		ls = h264_avcc_length_size(t->config, t->config_len);
		n = h264_avcc_to_annexb(t->config, t->config_len, out, sizeof(out));
		fwrite(out, 1, n, o);
		while (demux_next(d, i, &r, &p) == MR_OK) {
			n = h264_au_to_annexb(data + p.offset, p.size, ls, out, sizeof(out));
			if (n == 0) { printf("bad au\n"); return 4; }
			fwrite(out, 1, n, o); frames++;
		}
		printf("frames %d\n", frames);
	}
	fclose(o);
	return 0;
}
