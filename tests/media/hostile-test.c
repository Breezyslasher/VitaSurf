/*
 * Native check of the media code against input made to break it: byte
 * offsets, sizes, counts and rates no honest file or page gives. Each
 * made a buffer smaller than what was then written to it, or read past a
 * table's end, on a machine of 32 bits, so tests/media/run.sh runs it for
 * 32-bit ARM under qemu as well as natively under AddressSanitizer.
 */
#include <math.h>
#include <pthread.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "audio_out.h"
#include "bytestore.h"
#include "demux.h"
#include "media_sys.h"
#include "mp4.h"
#include "mse.h"
#include "webaudio.h"

void vita_log(const char *fmt, ...)
{
	(void)fmt;
}

static int bad;

static void t(const char *what, int ok)
{
	printf("%s %s\n", ok ? "PASS" : "FAIL", what);
	bad += !ok;
}

/* --- a buffer to write boxes into ------------------------------------- */

struct out {
	uint8_t d[1 << 16];
	uint32_t n;
};

static void u8(struct out *o, unsigned v)
{
	o->d[o->n++] = (uint8_t)v;
}

static void u16(struct out *o, unsigned v)
{
	u8(o, v >> 8);
	u8(o, v);
}

static void u32(struct out *o, uint32_t v)
{
	u16(o, v >> 16);
	u16(o, v & 0xffff);
}

static uint32_t box(struct out *o, const char *type)
{
	uint32_t at = o->n;

	u32(o, 0);
	memcpy(o->d + o->n, type, 4);
	o->n += 4;
	return at;
}

static void end(struct out *o, uint32_t at)
{
	uint32_t n = o->n - at;

	o->d[at] = (uint8_t)(n >> 24);
	o->d[at + 1] = (uint8_t)(n >> 16);
	o->d[at + 2] = (uint8_t)(n >> 8);
	o->d[at + 3] = (uint8_t)n;
}

/* a table box: version and flags, a count, then words */
static void table(struct out *o, const char *type, uint32_t count,
		  int words, ...)
{
	uint32_t at = box(o, type);
	va_list ap;
	int i;

	u32(o, 0);
	u32(o, count);
	va_start(ap, words);
	for (i = 0; i < words; i++) {
		u32(o, va_arg(ap, uint32_t));
	}
	va_end(ap);
	end(o, at);
}

/* the start of a moov with one AAC track, to inside its stbl */
static void track(struct out *o, uint32_t at[5])
{
	uint32_t b;
	int i;

	at[0] = box(o, "moov");
	at[1] = box(o, "trak");
	b = box(o, "tkhd");
	u32(o, 0); u32(o, 0); u32(o, 0); u32(o, 1);
	end(o, b);
	at[2] = box(o, "mdia");
	b = box(o, "mdhd");
	u32(o, 0); u32(o, 0); u32(o, 0); u32(o, 48000); u32(o, 48000);
	end(o, b);
	b = box(o, "hdlr");
	u32(o, 0); u32(o, 0); memcpy(o->d + o->n, "soun", 4); o->n += 4;
	end(o, b);
	at[3] = box(o, "minf");
	at[4] = box(o, "stbl");
	b = box(o, "stsd");
	u32(o, 0); u32(o, 1);
	{
		uint32_t e = box(o, "mp4a"), s, k;
		static const uint8_t esds[] = {
			3, 25, 0, 1, 0, 4, 17, 0x40, 0x15, 0, 0, 0,
			0, 0, 0, 0, 0, 0, 0, 0, 5, 2, 0x11, 0x90, 6, 1, 2
		};

		for (i = 0; i < 6; i++) u8(o, 0);
		u16(o, 1);
		u32(o, 0); u32(o, 0);
		u16(o, 2); u16(o, 16); u16(o, 0); u16(o, 0);
		u32(o, 48000u << 16);
		s = box(o, "esds");
		u32(o, 0);
		for (k = 0; k < sizeof(esds); k++) u8(o, esds[k]);
		end(o, s);
		end(o, e);
	}
	end(o, b);
}

static void track_end(struct out *o, uint32_t at[5])
{
	int i;

	for (i = 4; i >= 0; i--) end(o, at[i]);
}

struct mem {
	const uint8_t *d;
	uint32_t n;
};

static int mem_read(void *ctx, int64_t off, void *buf, uint32_t len)
{
	struct mem *m = ctx;

	if (off < 0 || (uint64_t)off + len > m->n) return MR_END;
	memcpy(buf, m->d + off, len);
	return MR_OK;
}

/* read every packet a file gives and seek about in it */
static int walk(struct out *o)
{
	/* a copy with nothing after it, for a read past its end */
	uint8_t *copy = malloc(o->n);
	struct mem m = { copy, o->n };
	struct media_reader r = { mem_read, &m, o->n };
	struct demux *d = demux_open(DF_MP4);
	struct media_packet pkt;
	int n = 0, k;

	memcpy(copy, o->d, o->n);
	if (demux_parse_header(d, &r) == MR_OK) {
		for (k = 0; k < demux_track_count(d); k++) {
			while (n < 100000 && demux_next(d, k, &r, &pkt) == MR_OK) n++;
			demux_seek(d, k, 0, &r);
			demux_seek(d, k, 900000, &r);
			demux_next(d, k, &r, &pkt);
			demux_seek(d, k, INT64_MAX / 2, &r);
			demux_next(d, k, &r, &pkt);
		}
	}
	demux_close(d);
	free(copy);
	return n;
}

static struct out o;

static void mp4_tables(void)
{
	static const char *const names[] = { "stts", "ctts", "stsc", "stco", "stsz" };
	uint32_t at[5], b;
	unsigned i, k;

	for (i = 0; i < 5; i++) {
		o.n = 0;
		track(&o, at);
		table(&o, "stts", 1, 2, 10u, 1024u);
		table(&o, "ctts", 1, 2, 10u, 0u);
		table(&o, "stsc", 1, 3, 1u, 10u, 1u);
		table(&o, "stco", 1, 1, 0u);
		b = box(&o, "stsz");
		u32(&o, 0); u32(&o, 0); u32(&o, 10);
		for (k = 0; k < 10; k++) u32(&o, 4);
		end(&o, b);
		/* the same table again, saying more than it holds */
		b = box(&o, names[i]);
		u32(&o, 0);
		if (i == 4) u32(&o, 0);
		u32(&o, 0x01000000);
		end(&o, b);
		track_end(&o, at);
		walk(&o);
		printf("PASS a second %s that cannot be read\n", names[i]);
	}
	/* a compact table of sizes claiming more than it holds, after one
	 * that was good */
	for (k = 0; k < 3; k++) {
		static const uint8_t field[3] = { 4, 8, 16 };
		static const uint32_t count[3] = { 5, 4000000, 3 };

		o.n = 0;
		track(&o, at);
		table(&o, "stts", 1, 2, 0xffffffffu, 1024u);
		table(&o, "stsc", 1, 3, 1u, 0x7fffffffu, 1u);
		table(&o, "stco", 1, 1, 0u);
		b = box(&o, "stsz");
		u32(&o, 0); u32(&o, 0); u32(&o, 2); u32(&o, 4); u32(&o, 4);
		end(&o, b);
		b = box(&o, "stz2");
		u32(&o, 0); u32(&o, field[k]); u32(&o, count[k]);
		u16(&o, 0x1111);	/* two bytes: 4 samples of 4 bits */
		end(&o, b);
		track_end(&o, at);
		walk(&o);
		printf("PASS a %d-bit stz2 of %u samples in 2 bytes\n",
		       field[k], (unsigned)count[k]);
	}
	/* a fixed size and more samples than any loop should count */
	o.n = 0;
	track(&o, at);
	table(&o, "stts", 1, 2, 0xffffffffu, 1u);
	table(&o, "stsc", 1, 3, 1u, 0xffffffffu, 1u);
	table(&o, "stco", 1, 1, 0u);
	b = box(&o, "stsz");
	u32(&o, 0); u32(&o, 1); u32(&o, 0xffffffffu);
	end(&o, b);
	track_end(&o, at);
	t("four thousand million samples of a byte", walk(&o) == 100000);
}

/* --- the byte store ------------------------------------------------------ */

static void byte_store(void)
{
	static const int64_t offs[] = {
		(int64_t)0x3ffffff0 * BYTESTORE_BLOCK,
		(int64_t)0x40000000 * BYTESTORE_BLOCK,
		(int64_t)0xffffffff * BYTESTORE_BLOCK,
		(int64_t)1 << 48, INT64_MAX - 70000, INT64_MAX, -1
	};
	struct bytestore *s = bytestore_new(1024 * 1024);
	uint8_t data[1000], back[1000];
	unsigned i;

	memset(data, 7, sizeof(data));
	bytestore_write(s, 0, data, sizeof(data));
	for (i = 0; i < sizeof(offs) / sizeof(offs[0]); i++) {
		int64_t off = offs[i];

		bytestore_write(s, off, data, sizeof(data));
		bytestore_reading_at(s, off);
		t("nothing is read from where nothing can be kept",
		  bytestore_read(s, off, back, 10) != MR_OK);
		bytestore_have_until(s, off < 0 ? 0 : off);
	}
	bytestore_reading_at(s, 0);
	t("what came is there still",
	  bytestore_read(s, 0, back, 1000) == MR_OK &&
	  memcmp(back, data, 1000) == 0);
	t("sizes of 16 GB and no more are taken", bytestore_takes((1LL << 34) - 1) &&
	  !bytestore_takes(1LL << 34) && !bytestore_takes(-1));
	bytestore_set_size(s, INT64_MAX);
	bytestore_read(s, INT64_MAX - 5, back, 100);
	bytestore_free(s);
}

/* --- Web Audio ----------------------------------------------------------- */

static uint32_t wav(uint8_t *d, uint32_t rate, uint32_t frames)
{
	uint32_t data = frames * 2, v[] = { 36 + data, 16, rate, rate * 2, data };

	memcpy(d, "RIFF....WAVEfmt ....\1\0\1\0........\2\0\20\0data....", 44);
	memcpy(d + 4, &v[0], 4);
	memcpy(d + 16, &v[1], 4);
	memcpy(d + 24, &v[2], 4);
	memcpy(d + 28, &v[3], 4);
	memcpy(d + 40, &v[4], 4);
	memset(d + 44, 1, data);
	return 44 + data;
}

static void decode(void)
{
	static const uint32_t rates[] = { 1, 100, 0xffffffffu, 0x7fffffff, 3000, 8000 };
	uint8_t *d = malloc(1 << 20);
	unsigned i;

	/* 22370 frames at a rate of 1 are 2^30 + 18176 at 48 kHz, which in
	 * bytes was 72 KB on 32 bits */
	for (i = 0; i < sizeof(rates) / sizeof(rates[0]); i++) {
		uint32_t len = wav(d, rates[i], rates[i] == 1 ? 22370 : 90000),
			frames = 0;
		float **out = NULL;
		char why[128] = "";
		int n = wa_decode(d, len, 48000, &out, &frames, why, sizeof(why));
		char what[64];

		snprintf(what, sizeof(what), "a WAV of rate %u: %d channels, %u frames",
			 (unsigned)rates[i], n, (unsigned)frames);
		t(what, rates[i] == 3000 || rates[i] == 8000 ?
		  n == 1 && frames == 90000u * (48000 / rates[i]) : n == 0);
		while (n > 0) free(out[--n]);
		free(out);
	}
	{
		/* three minutes and a bit at 8 kHz, 24 MB of input's worth */
		uint32_t frames = 0, len;
		float **out = NULL;
		char why[128] = "";

		d = realloc(d, 44 + 2 * 8000 * 200);
		len = wav(d, 8000, 8000 * 200);
		t("more than three minutes is too long",
		  wa_decode(d, len, 48000, &out, &frames, why, sizeof(why)) == 0 &&
		  strstr(why, "too long") != NULL);
	}
	free(d);
}

static void delay(void)
{
	struct wa_ctx *c = wa_ctx_new(48000, true, 2, 128 * 4);
	int src = wa_node_new(c, WA_CONSTANT_SOURCE, 0, 1, 1);
	int merge = wa_node_new(c, WA_MERGER, 32, 1, 1);
	int d = wa_node_new(c, WA_DELAY, 1, 1, 2), i;
	float *chs[2];

	/* 32 channels of the length that makes channels * length * 4 come
	 * round to almost nothing in 32 bits */
	wa_node_set(c, d, 6, ((1u << 25) - 256) / 48000.0);
	for (i = 0; i < 32; i++) wa_connect(c, src, 0, merge, i);
	wa_connect(c, merge, 0, d, 0);
	wa_connect(c, d, 0, 0, 0);
	wa_node_start(c, src, 0, 0, -1);
	chs[0] = malloc(512 * sizeof(float));
	chs[1] = malloc(512 * sizeof(float));
	wa_render_offline(c, chs, 512);
	t("a delay of 32 channels past what memory there is", 1);
	free(chs[0]);
	free(chs[1]);
	wa_ctx_free(c);
}

/* --- Media Source ------------------------------------------------------- */

/* an initialization segment for sound of a rate and channels, so each is
 * another configuration */
static void init_segment(unsigned rate)
{
	uint32_t at[5], b;

	o.n = 0;
	track(&o, at);
	table(&o, "stts", 0, 0);
	table(&o, "stsc", 0, 0);
	table(&o, "stco", 0, 0);
	b = box(&o, "stsz");
	u32(&o, 0); u32(&o, 0); u32(&o, 0);
	end(&o, b);
	end(&o, at[4]); end(&o, at[3]); end(&o, at[2]); end(&o, at[1]);
	b = box(&o, "mvex");
	{
		uint32_t x = box(&o, "trex");

		u32(&o, 0); u32(&o, 1); u32(&o, 1); u32(&o, 1024);
		u32(&o, 0); u32(&o, 0);
		end(&o, x);
	}
	end(&o, b);
	end(&o, at[0]);
	/* the esds' AudioSpecificConfig: another rate index each time */
	for (b = 0; b + 4 < o.n; b++) {
		if (o.d[b] == 5 && o.d[b + 1] == 2 && o.d[b + 2] == 0x11) {
			o.d[b + 2] = (uint8_t)(0x10 | (rate & 7));
			break;
		}
	}
}

/* a media segment of n samples of 4 bytes from a decode time on */
static void media_segment(uint32_t dts, uint32_t n)
{
	uint32_t moof, traf, b, trun, i;

	o.n = 0;
	moof = box(&o, "moof");
	traf = box(&o, "traf");
	b = box(&o, "tfhd");
	u32(&o, 0x20000); u32(&o, 1);
	end(&o, b);
	b = box(&o, "tfdt");
	u32(&o, 0); u32(&o, dts);
	end(&o, b);
	trun = box(&o, "trun");
	u32(&o, 0x201); u32(&o, n); u32(&o, 0);
	for (i = 0; i < n; i++) u32(&o, 4);
	end(&o, trun);
	end(&o, traf);
	end(&o, moof);
	i = o.n + 8;		/* the data's offset from the moof */
	o.d[trun + 16] = (uint8_t)(i >> 24); o.d[trun + 17] = (uint8_t)(i >> 16);
	o.d[trun + 18] = (uint8_t)(i >> 8); o.d[trun + 19] = (uint8_t)i;
	b = box(&o, "mdat");
	for (i = 0; i < n; i++) u32(&o, 0x01020304);
	end(&o, b);
}

struct reader {
	struct mse_source *s;
	int stop;
	unsigned long read, changes, sum;
};

/* what the player's thread does with a configuration: reads it with no
 * lock held, for as long as it likes */
static void *reading(void *arg)
{
	struct reader *r = arg;
	struct mse_cursor cur;
	struct media_packet pkt;
	uint8_t *buf = NULL;
	uint32_t cap = 0, i;

	memset(&cur, 0, sizeof(cur));
	while (!__atomic_load_n(&r->stop, __ATOMIC_ACQUIRE)) {
		bool changed = false;

		if (mse_next(r->s, MK_AUDIO, &cur, &pkt, &buf, &cap,
			     &changed) != MR_OK) {
			mse_seek(r->s, &cur, 0);
			usleep(100);
			continue;
		}
		r->read++;
		r->changes += changed;
		for (i = 0; i < cur.cfg->config_len; i++) {
			r->sum += cur.cfg->config[i];
			if (changed && i == 0) usleep(50);
		}
	}
	mse_cfg_unref(cur.cfg);
	free(buf);
	return NULL;
}

static void media_source(void)
{
	struct mse_source *s = mse_source_new();
	struct mse_buffer *b = NULL;
	struct reader r = { s, 0, 0, 0, 0 };
	const struct media_track_info *v, *a = NULL;
	char why[96];
	pthread_t th;
	unsigned i, k, failed = 0;

	pthread_create(&th, NULL, reading, &r);
	/* a page switching renditions 400 times, and taking the buffer out
	 * and making another every 100, while the player reads */
	for (i = 0; i < 400; i++) {
		if (i % 100 == 0) {
			mse_buffer_free(b);
			b = mse_buffer_new(s, "audio/mp4", 1024 * 1024);
		}
		init_segment(i);
		failed += mse_append(b, o.d, o.n, 0, why, sizeof(why)) != MSE_OK;
		media_segment(i % 100 * 10 * 1024, 10);
		failed += mse_append(b, o.d, o.n, 0, why, sizeof(why)) != MSE_OK;
		if (i % 8 == 0) usleep(300);
	}
	t("400 changes of configuration were appended", failed == 0);
	t("the tracks are there", mse_tracks(s, &v, &a) && a != NULL);
	mse_buffer_free(b);
	t("a configuration outlives its buffer", a != NULL &&
	  a->config_len == 2 && (a->config[0] & 0xf8) == 0x10);
	mse_cfg_unref(a);
	__atomic_store_n(&r.stop, 1, __ATOMIC_RELEASE);
	pthread_join(th, NULL);
	printf("read %lu frames and %lu changes\n", r.read, r.changes);

	/* parts of a segment that never ends, and one that says it is more
	 * than the buffer may hold */
	b = mse_buffer_new(s, "audio/mp4", 1024 * 1024);
	o.n = 0;
	u32(&o, 1000 * 1024);
	memcpy(o.d + 4, "mdat", 4);
	o.n = 60000;
	for (i = k = 0; i < 40; i++) {
		k += mse_append(b, o.d, o.n, 0, why, sizeof(why)) == MSE_OK;
		memset(o.d, 0, 8);
	}
	t("an input buffer holds its quota and no more", k == 17);
	mse_buffer_free(b);
	b = mse_buffer_new(s, "audio/mp4", 1024 * 1024);
	o.n = 0;
	u32(&o, 1025 * 1024);
	memcpy(o.d + 4, "mdat", 4);
	o.n = 100;
	t("a box larger than the quota is refused at once",
	  mse_append(b, o.d, o.n, 0, why, sizeof(why)) == MSE_DECODE_ERROR);
	mse_buffer_free(b);
	mse_source_unref(s);
}

/* --- the sound output ----------------------------------------------------- */

static void *voice(void *arg)
{
	(void)arg;
	return aout_voice_new();
}

static void output(void)
{
	pthread_t th[8];
	void *v;
	int i, n = 0;

	/* the harness runs one mixing thread: under ThreadSanitizer two
	 * would race on what it mixes into */
	for (i = 0; i < 8; i++) pthread_create(&th[i], NULL, voice, NULL);
	for (i = 0; i < 8; i++) {
		pthread_join(th[i], &v);
		n += v != NULL;
		aout_voice_free(v);
	}
	t("eight threads ask for sound at once", n == 8);
}

/* --- WebM and Ogg with bytes changed ------------------------------------ */

struct clip {
	uint8_t d[8192];
	uint32_t n, have;
	uint32_t reads;
};

static int clip_read(void *ctx, int64_t off, void *buf, uint32_t len)
{
	struct clip *c = ctx;

	c->reads++;
	if (off < 0 || off + (int64_t)len > (int64_t)c->n) {
		return MR_END;
	}
	if (off + (int64_t)len > (int64_t)c->have) {
		return MR_WAIT;
	}
	memcpy(buf, c->d + off, len);
	return MR_OK;
}

/* everything asked of a demuxer, over whatever the bytes are now: how many
 * packets, or -1 where one of them is not in the file or there is no end */
static int clip_walk(struct clip *c, int64_t seek, uint32_t step, bool size)
{
	struct media_reader r = { clip_read, c, size ? (int64_t)c->n : -1 };
	struct demux *d = demux_open(demux_sniff(c->d, 512));
	struct media_packet p;
	int ret, i, n = 0, turns;
	uint32_t sum = 0;

	if (d == NULL) {
		return 0;
	}
	c->have = step > 0 ? step : c->n;
	while ((ret = demux_parse_header(d, &r)) == MR_WAIT && c->have < c->n) {
		c->have += step;
	}
	for (i = 0; ret == MR_OK && i < demux_track_count(d); i++) {
		(void)demux_track(d, i);
		for (turns = 0; turns < 100000; turns++) {
			int k = demux_next(d, i, &r, &p);

			if (k == MR_WAIT && c->have < c->n) {
				c->have += step;
				continue;
			}
			if (k != MR_OK) {
				break;
			}
			n++;
			if (p.data != NULL) {
				sum += p.size > 0 ? p.data[p.size - 1] : 0;
			}
			if (n == 50 && seek >= 0) {
				demux_seek(d, i, seek, &r);
			}
		}
		if (turns == 100000) {
			n = -1;
			break;
		}
		if (seek >= 0) {
			demux_seek(d, i, seek, &r);
			(void)demux_next(d, i, &r, &p);
		}
	}
	demux_close(d);
	return n + (sum == 0xffffffffu);
}

static uint32_t rnd(uint32_t *s)
{
	*s ^= *s << 13;
	*s ^= *s >> 17;
	*s ^= *s << 5;
	return *s;
}

static void webm_ogg(void)
{
	static const struct {
		const char *name;
		int packets;
	} clips[] = {
		{ "vp8-vorbis.webm", 0 }, { "vp9-opus.webm", 0 },
		{ "tone.ogg", 0 }, { "tone.opus", 0 },
	};
	static struct clip was, now;
	uint32_t seed = 1234567, i, k;

	for (i = 0; i < sizeof(clips) / sizeof(clips[0]); i++) {
		char path[128];
		FILE *f;
		int whole, endless = 0;

		snprintf(path, sizeof(path), "tests/media/clips/%s",
			 clips[i].name);
		f = fopen(path, "rb");
		if (f == NULL) {
			t(path, 0);
			continue;
		}
		was.n = (uint32_t)fread(was.d, 1, sizeof(was.d), f);
		fclose(f);
		now = was;
		whole = clip_walk(&now, -1, 0, true);
		t(clips[i].name, whole > 20 && whole < 200 &&
		  clip_walk(&now, -1, 37, true) == whole &&
		  clip_walk(&now, -1, 37, false) == whole);
		for (k = 0; k < 3000; k++) {
			uint32_t n = 1 + rnd(&seed) % 6;

			now = was;
			while (n-- > 0) {
				/* the headers more than the rest */
				uint32_t at = rnd(&seed) % ((n & 1) ? 700 :
							    was.n);

				at = at < was.n ? at : 0;
				now.d[at] = (rnd(&seed) & 1) ?
					(uint8_t)rnd(&seed) :
					((rnd(&seed) & 1) ? 0xff : 0);
			}
			if (rnd(&seed) % 4 == 0) {
				now.n = 512 + rnd(&seed) % (was.n - 512);
			}
			endless += clip_walk(&now, rnd(&seed) % 1200000,
					     (k & 1) ? 401 : 0, k % 3 != 0) < 0;
		}
		t("  3000 broken ones of it, each with an end", endless == 0);
	}
}

/* --- clear samples of a protected track -------------------------------- */

static void seig_group(int clear, int iv)
{
	int i;

	u8(&o, 0); u8(&o, 0); u8(&o, !clear); u8(&o, iv);
	for (i = 0; i < 16; i++) u8(&o, 0x11);
}

static void sgpd(const int *clear, int n, int version)
{
	uint32_t b = box(&o, "sgpd");
	int i;

	u32(&o, (uint32_t)version << 24);
	memcpy(o.d + o.n, "seig", 4); o.n += 4;
	if (version == 1) u32(&o, 20);
	else u32(&o, 0);
	u32(&o, (uint32_t)n);
	for (i = 0; i < n; i++) seig_group(clear[i], clear[i] ? 0 : 8);
	end(&o, b);
}

/* a moov whose track has a clear sample entry and a protected one, in the
 * order asked, and two groups, the second clear */
static uint32_t sample_entry(int protected)
{
	uint32_t b = box(&o, protected ? "enca" : "Opus"), c, d, e;
	int i;

	for (i = 0; i < 6; i++) u8(&o, 0);
	u16(&o, 1);
	u32(&o, 0); u32(&o, 0);
	u16(&o, 2); u16(&o, 16); u32(&o, 0); u32(&o, 48000u << 16);
	if (protected) {
		c = box(&o, "sinf");
		d = box(&o, "frma");
		memcpy(o.d + o.n, "Opus", 4); o.n += 4;
		end(&o, d);
		d = box(&o, "schm");
		u32(&o, 0); memcpy(o.d + o.n, "cenc", 4); o.n += 4;
		u32(&o, 0x10000);
		end(&o, d);
		d = box(&o, "schi");
		e = box(&o, "tenc");
		u32(&o, 0); u16(&o, 0); u8(&o, 1); u8(&o, 8);
		for (i = 0; i < 16; i++) u8(&o, 0x11);
		end(&o, e); end(&o, d); end(&o, c);
	}
	end(&o, b);
	return b;
}

static struct mp4_demux *protected_track(bool clear_first)
{
	static const int groups[2] = { 0, 1 };
	struct mp4_demux *d = mp4_open();
	uint32_t moov, trak, mdia, minf, stbl, b, x;

	o.n = 0;
	moov = box(&o, "moov");
	trak = box(&o, "trak");
	b = box(&o, "tkhd");
	u32(&o, 0); u32(&o, 0); u32(&o, 0); u32(&o, 1);
	end(&o, b);
	mdia = box(&o, "mdia");
	b = box(&o, "mdhd");
	u32(&o, 0); u32(&o, 0); u32(&o, 0); u32(&o, 48000); u32(&o, 0);
	end(&o, b);
	b = box(&o, "hdlr");
	u32(&o, 0); u32(&o, 0); memcpy(o.d + o.n, "soun", 4); o.n += 4;
	end(&o, b);
	minf = box(&o, "minf");
	stbl = box(&o, "stbl");
	b = box(&o, "stsd");
	u32(&o, 0); u32(&o, 2);
	sample_entry(!clear_first);
	sample_entry(clear_first);
	end(&o, b);
	sgpd(groups, 2, 1);
	end(&o, stbl); end(&o, minf); end(&o, mdia); end(&o, trak);
	b = box(&o, "mvex");
	x = box(&o, "trex");
	u32(&o, 0); u32(&o, 1); u32(&o, clear_first ? 2 : 1); u32(&o, 960);
	u32(&o, 4); u32(&o, 0);
	end(&o, x); end(&o, b); end(&o, moov);
	if (mp4_parse_init(d, o.d, o.n) != MR_OK) {
		mp4_close(d);
		return NULL;
	}
	return d;
}

struct seen {
	char s[64];
	int n;
};

/* c clear, e encrypted with the IV expected of it, ! with none, and ? with
 * another */
static void see(void *ctx, const struct mp4_frag_sample *s)
{
	struct seen *v = ctx;
	char c = !s->encrypted ? 'c' : s->iv_size == 0xff ? '!' :
		s->iv_size == 8 && s->iv[0] == v->n ? 'e' : '?';

	if (v->n < 63) v->s[v->n++] = c;
	v->s[v->n] = '\0';
}

/* a fragment of four samples; desc its sample entry or 0, groups a run of
 * two samples in each of two groups, senc the samples it lists by bit */
static const char *protected_fragment(struct mp4_demux *d, uint32_t desc,
		const uint32_t *groups, int version, unsigned senc, bool all)
{
	static const int own[2] = { 1, 0 };
	static struct seen v;
	uint32_t moof, traf, b;
	int i, n = 0, k;

	o.n = 0;
	moof = box(&o, "moof");
	traf = box(&o, "traf");
	b = box(&o, "tfhd");
	u32(&o, desc != 0 ? 0x20002 : 0x20000); u32(&o, 1);
	if (desc != 0) u32(&o, desc);
	end(&o, b);
	b = box(&o, "trun");
	u32(&o, 0); u32(&o, 4);
	end(&o, b);
	if (groups != NULL) {
		sgpd(own, 2, version);
		b = box(&o, "sbgp");
		u32(&o, 0); memcpy(o.d + o.n, "seig", 4); o.n += 4;
		u32(&o, 2);
		u32(&o, 2); u32(&o, groups[0]);
		u32(&o, 2); u32(&o, groups[1]);
		end(&o, b);
	}
	for (i = 0; i < 4; i++) n += senc >> i & 1;
	if (senc != 0) {
		b = box(&o, "senc");
		u32(&o, 0); u32(&o, all ? 4 : (uint32_t)n);
		for (i = 0; i < 4; i++) {
			if (senc >> i & 1) {
				u8(&o, (unsigned)i);
				for (k = 0; k < 7; k++) u8(&o, 0);
			}
		}
		end(&o, b);
	}
	end(&o, traf);
	end(&o, moof);
	memset(&v, 0, sizeof(v));
	mp4_parse_moof(d, o.d, o.n, 0, see, &v);
	return v.s;
}

static void clear_samples(void)
{
	static const uint32_t own[2] = { 0x10001, 0x10002 };
	static const uint32_t none[2] = { 0x10001, 0 };
	static const uint32_t moovs[2] = { 1, 2 };
	static const uint32_t past[2] = { 0x10021, 0xffffffff };
	int first;

	for (first = 0; first < 2; first++) {
		struct mp4_demux *d = protected_track(first);
		uint32_t enc = first ? 2 : 1, clear = first ? 1 : 2;

		t("a track of a clear entry and a protected one", d != NULL &&
		  mp4_track(d, 0)->crypt.is_protected);
		if (d == NULL) return;
		t("a fragment of the protected entry", !strcmp(
		  protected_fragment(d, enc, NULL, 1, 15, true), "eeee"));
		t("one of the entry the moov says", !strcmp(
		  protected_fragment(d, 0, NULL, 1, 15, true), "eeee"));
		t("one of the clear entry", !strcmp(
		  protected_fragment(d, clear, NULL, 1, 0, false), "cccc"));
		t("one with no IVs is refused", !strcmp(
		  protected_fragment(d, enc, NULL, 1, 0, false), "!!!!"));
		t("a clear group, the IVs of the others alone", !strcmp(
		  protected_fragment(d, enc, own, 1, 12, false), "ccee"));
		t("a clear group, every sample in the list", !strcmp(
		  protected_fragment(d, enc, own, 1, 12, true), "ccee"));
		t("the others in no group", !strcmp(
		  protected_fragment(d, enc, none, 2, 12, false), "ccee"));
		t("the moov's groups", !strcmp(
		  protected_fragment(d, enc, moovs, 1, 3, false), "eecc"));
		t("groups there are none of", !strcmp(
		  protected_fragment(d, enc, past, 1, 15, true), "eeee"));
		t("an entry there is none of", !strcmp(
		  protected_fragment(d, 77, NULL, 1, 15, true), "eeee"));
		mp4_close(d);
	}
}

int main(void)
{
	setvbuf(stdout, NULL, _IOLBF, 0);
	byte_store();
	mp4_tables();
	decode();
	delay();
	media_source();
	clear_samples();
	webm_ogg();
	output();
	printf(bad ? "%d FAILED\n" : "all passed\n", bad);
	return bad != 0;
}
