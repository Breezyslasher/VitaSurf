/*
 * Native check of the Web Audio engine through offline rendering:
 *
 *   gcc -O1 -g -I vita/media -I vita/platform tests/media/webaudio-test.c \
 *       vita/media/webaudio.c vita/media/audio_out.c vita/media/demux.c \
 *       vita/media/mp4.c vita/media/audio_demux.c vita/media/codec.c \
 *       vita/media/codec_native.c vita/media/h264.c \
 *       -lavcodec -lavutil -lpthread -lm -o webaudio-test
 *   webaudio-test [tone.mp3]
 *
 * Each case renders a small graph and compares what came out with what
 * the specification's formulas give; a file given is decoded too.
 */
#include <math.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "webaudio.h"

void vita_log(const char *fmt, ...)
{
	va_list ap;
	va_start(ap, fmt);
	fprintf(stderr, "log: ");
	vfprintf(stderr, fmt, ap);
	fputc('\n', stderr);
	va_end(ap);
}

static int fails;

static void check(const char *what, double got, double want, double tol)
{
	bool ok = fabs(got - want) <= tol || (isnan(got) && isnan(want));

	printf("%s %s: %.6f (want %.6f)\n", ok ? "ok  " : "FAIL", what, got,
	       want);
	if (!ok) {
		fails++;
	}
}

#define RATE 48000.0f

static struct wa_ctx *ctx(uint32_t len, int ch)
{
	return wa_ctx_new(RATE, true, ch, len);
}

static float **render(struct wa_ctx *c, uint32_t len, int ch)
{
	float **o = calloc((size_t)ch, sizeof(float *));
	int i;

	for (i = 0; i < ch; i++) {
		o[i] = calloc(len, sizeof(float));
	}
	wa_render_offline(c, o, len / 2);
	{
		float *rest[8];

		for (i = 0; i < ch; i++) rest[i] = o[i] + len / 2;
		wa_render_offline(c, rest, len - len / 2);
	}
	return o;
}

static void unrender(float **o, int ch)
{
	int i;

	for (i = 0; i < ch; i++) {
		free(o[i]);
	}
	free(o);
}

static int param_node(struct wa_ctx *c, enum wa_type t, int in, int out,
		      int ch)
{
	return wa_node_new(c, t, in, out, ch);
}

int main(int argc, char **argv)
{
	struct wa_ctx *c;
	float **o;
	int osc, g, src, k, i;

	/* a sine at 440 Hz */
	c = ctx(4800, 1);
	osc = param_node(c, WA_OSCILLATOR, 0, 1, 2);
	wa_param_range(c, osc, 0, 440, -24000, 24000, true);
	wa_node_set(c, osc, 4, 0);
	wa_connect(c, osc, 0, 1, 0);
	wa_node_start(c, osc, 0, 0, -1);
	o = render(c, 4800, 1);
	{
		double err = 0;

		for (i = 0; i < 4800; i++) {
			double e = fabs(o[0][i] - sin(2 * M_PI * 440 * i / RATE));

			if (e > err) err = e;
		}
		check("sine against sin()", err, 0, 1e-4);
	}
	unrender(o, 1);
	wa_ctx_free(c);

	/* a square's band-limited samples average to its square wave's */
	c = ctx(48000, 1);
	osc = param_node(c, WA_OSCILLATOR, 0, 1, 2);
	wa_param_range(c, osc, 0, 100, -24000, 24000, true);
	wa_node_set(c, osc, 4, 1);
	wa_connect(c, osc, 0, 1, 0);
	wa_node_start(c, osc, 0, 0, -1);
	o = render(c, 48000, 1);
	{
		double sum = 0, peak = 0;

		for (i = 0; i < 48000; i++) {
			sum += o[0][i];
			if (fabs(o[0][i]) > peak) peak = fabs(o[0][i]);
		}
		check("square's mean", sum / 48000, 0, 1e-3);
		check("square's peak", peak, 1, 0.01);
		check("square's first quarter", o[0][120], 0.85, 0.15);
	}
	unrender(o, 1);
	wa_ctx_free(c);

	/* a linear ramp of a constant source's offset, 0 to 1 over 1 s */
	c = ctx(48000, 1);
	src = param_node(c, WA_CONSTANT_SOURCE, 0, 1, 2);
	wa_param_range(c, src, 0, 1, -3.4e38f, 3.4e38f, true);
	wa_param_event(c, src, 0, WA_EV_SET, 0, 0, 0, NULL, 0);
	wa_param_event(c, src, 0, WA_EV_LINEAR, 1, 1, 0, NULL, 0);
	wa_connect(c, src, 0, 1, 0);
	wa_node_start(c, src, 0, 0, -1);
	o = render(c, 48000, 1);
	check("linear ramp at 0.5 s", o[0][24000], 0.5, 1e-4);
	check("linear ramp at 0.25 s", o[0][12000], 0.25, 1e-4);
	unrender(o, 1);
	wa_ctx_free(c);

	/* exponential from 1 to 0.01 over 1 s; setTarget toward 0 */
	c = ctx(96000, 1);
	src = param_node(c, WA_CONSTANT_SOURCE, 0, 1, 2);
	wa_param_range(c, src, 0, 1, -3.4e38f, 3.4e38f, true);
	wa_param_event(c, src, 0, WA_EV_SET, 0, 1, 0, NULL, 0);
	wa_param_event(c, src, 0, WA_EV_EXP, 1, 0.01f, 0, NULL, 0);
	wa_param_event(c, src, 0, WA_EV_TARGET, 1, 0, 0.1, NULL, 0);
	wa_connect(c, src, 0, 1, 0);
	wa_node_start(c, src, 0, 0, -1);
	o = render(c, 96000, 1);
	check("exponential ramp at 0.5 s", o[0][24000], 0.1, 1e-4);
	check("setTarget 0.1 s after", o[0][48000 + 4800], 0.01 * exp(-1), 1e-5);
	unrender(o, 1);
	wa_ctx_free(c);

	/* a value curve [0, 1, 0] over 1 s from 0.5 s */
	c = ctx(96000, 1);
	src = param_node(c, WA_CONSTANT_SOURCE, 0, 1, 2);
	wa_param_range(c, src, 0, 1, -3.4e38f, 3.4e38f, true);
	{
		float curve[3] = { 0, 1, 0 };

		wa_param_event(c, src, 0, WA_EV_CURVE, 0.5, 0, 1, curve, 3);
	}
	wa_connect(c, src, 0, 1, 0);
	wa_node_start(c, src, 0, 0, -1);
	o = render(c, 96000, 1);
	check("before the curve", o[0][12000], 1, 0);
	check("curve at a quarter", o[0][24000 + 12000], 0.5, 1e-4);
	check("curve's middle", o[0][48000], 1, 1e-4);
	check("after the curve", o[0][90000], 0, 0);
	unrender(o, 1);
	wa_ctx_free(c);

	/* a buffer at half speed, looped, and its ended */
	c = ctx(4800, 1);
	src = param_node(c, WA_BUFFER_SOURCE, 0, 1, 2);
	wa_param_range(c, src, 0, 0.5f, -3.4e38f, 3.4e38f, false);
	wa_param_range(c, src, 1, 0, -3.4e38f, 3.4e38f, false);
	{
		float ramp[100];
		const float *ch[1] = { ramp };

		for (i = 0; i < 100; i++) ramp[i] = (float)i;
		wa_node_data(c, src, 0, ch, 1, 100, RATE);
	}
	wa_node_set(c, src, 1, 1);
	wa_connect(c, src, 0, 1, 0);
	wa_node_start(c, src, 0, 0, -1);
	wa_node_stop(c, src, 0.05);
	o = render(c, 4800, 1);
	check("half speed, frame 3", o[0][3], 1.5, 1e-5);
	check("looped, frame 201", o[0][201], 0.5, 1e-5);
	check("stopped at 0.05 s", o[0][2400], 0, 0);
	{
		int ended[4];

		check("ended told", wa_ended(c, ended, 4), 1, 0);
	}
	unrender(o, 1);
	wa_ctx_free(c);

	/* gain of 0.5 on a stereo buffer: both channels halved */
	c = ctx(256, 2);
	src = param_node(c, WA_BUFFER_SOURCE, 0, 1, 2);
	wa_param_range(c, src, 0, 1, -3.4e38f, 3.4e38f, false);
	g = param_node(c, WA_GAIN, 1, 1, 2);
	wa_param_range(c, g, 0, 0.5f, -3.4e38f, 3.4e38f, true);
	{
		float l[256], r[256];
		const float *ch[2] = { l, r };

		for (i = 0; i < 256; i++) {
			l[i] = 1;
			r[i] = -1;
		}
		wa_node_data(c, src, 0, ch, 2, 256, RATE);
	}
	wa_connect(c, src, 0, g, 0);
	wa_connect(c, g, 0, 1, 0);
	wa_node_start(c, src, 0, 0, -1);
	o = render(c, 256, 2);
	check("gain left", o[0][10], 0.5, 0);
	check("gain right", o[1][10], -0.5, 0);
	unrender(o, 2);
	wa_ctx_free(c);

	/* a mono source into a stereo destination: both speakers */
	c = ctx(256, 2);
	src = param_node(c, WA_CONSTANT_SOURCE, 0, 1, 2);
	wa_param_range(c, src, 0, 0.25f, -3.4e38f, 3.4e38f, true);
	wa_connect(c, src, 0, 1, 0);
	wa_node_start(c, src, 0, 0, -1);
	o = render(c, 256, 2);
	check("up-mixed left", o[0][5], 0.25, 0);
	check("up-mixed right", o[1][5], 0.25, 0);
	unrender(o, 2);
	wa_ctx_free(c);

	/* a stereo panner at -1: all to the left */
	c = ctx(256, 2);
	src = param_node(c, WA_CONSTANT_SOURCE, 0, 1, 2);
	wa_param_range(c, src, 0, 1, -3.4e38f, 3.4e38f, true);
	k = param_node(c, WA_STEREO_PANNER, 1, 1, 2);
	wa_node_channels(c, k, 2, 1, 0);
	wa_param_range(c, k, 0, -1, -1, 1, true);
	wa_connect(c, src, 0, k, 0);
	wa_connect(c, k, 0, 1, 0);
	wa_node_start(c, src, 0, 0, -1);
	o = render(c, 256, 2);
	check("panned left", o[0][5], 1, 1e-6);
	check("panned right", o[1][5], 0, 1e-6);
	unrender(o, 2);
	wa_ctx_free(c);

	/* a delay of 100 frames */
	c = ctx(512, 1);
	src = param_node(c, WA_BUFFER_SOURCE, 0, 1, 2);
	wa_param_range(c, src, 0, 1, -3.4e38f, 3.4e38f, false);
	{
		float one[1] = { 1 };
		const float *ch[1] = { one };

		wa_node_data(c, src, 0, ch, 1, 1, RATE);
	}
	k = param_node(c, WA_DELAY, 1, 1, 2);
	wa_node_set(c, k, 6, 1);
	wa_param_range(c, k, 0, 100 / RATE, 0, 1, true);
	wa_connect(c, src, 0, k, 0);
	wa_connect(c, k, 0, 1, 0);
	wa_node_start(c, src, 0, 0, -1);
	o = render(c, 512, 1);
	check("delayed impulse at 100", o[0][100], 1, 1e-5);
	check("nothing at 99", o[0][99], 0, 1e-5);
	unrender(o, 1);
	wa_ctx_free(c);

	/* a convolver whose response is an impulse at 300 frames, halved */
	c = ctx(1024, 1);
	src = param_node(c, WA_BUFFER_SOURCE, 0, 1, 2);
	wa_param_range(c, src, 0, 1, -3.4e38f, 3.4e38f, false);
	{
		float one[3] = { 1, 2, 3 };
		const float *ch[1] = { one };

		wa_node_data(c, src, 0, ch, 1, 3, RATE);
	}
	k = param_node(c, WA_CONVOLVER, 1, 1, 2);
	wa_node_channels(c, k, 2, 1, 0);
	wa_node_set(c, k, 19, 0);
	{
		float ir[400];
		const float *ch[1] = { ir };

		memset(ir, 0, sizeof(ir));
		ir[300] = 0.5f;
		wa_node_data(c, k, 3, ch, 1, 400, RATE);
	}
	wa_connect(c, src, 0, k, 0);
	wa_connect(c, k, 0, 1, 0);
	wa_node_start(c, src, 0, 0, -1);
	o = render(c, 1024, 1);
	check("convolved at 300", o[0][300], 0.5, 1e-5);
	check("convolved at 302", o[0][302], 1.5, 1e-5);
	check("convolved at 299", o[0][299], 0, 1e-5);
	unrender(o, 1);
	wa_ctx_free(c);

	/* a lowpass biquad's response at its cut-off is Q: at -3.01 dB, 0.707 */
	c = ctx(128, 1);
	k = param_node(c, WA_BIQUAD, 1, 1, 2);
	wa_node_set(c, k, 5, 0);
	wa_param_range(c, k, 0, 1000, 0, 24000, true);
	wa_param_range(c, k, 1, 0, -153600, 153600, true);
	wa_param_range(c, k, 2, -3.0103f, -3.4e38f, 3.4e38f, true);
	wa_param_range(c, k, 3, 0, -3.4e38f, 1541, true);
	{
		float f[2] = { 1000, 30000 }, m[2], p[2];

		wa_frequency_response(c, k, f, m, p, 2);
		check("lowpass at its cut-off", m[0], sqrt(0.5), 1e-3);
		check("past the Nyquist frequency", m[1], NAN, 0);
	}
	wa_ctx_free(c);

	/* an analyser of a 1500 Hz sine: the peak's bin */
	c = ctx(8192, 1);
	osc = param_node(c, WA_OSCILLATOR, 0, 1, 2);
	wa_param_range(c, osc, 0, 1500, -24000, 24000, true);
	wa_node_set(c, osc, 4, 0);
	k = param_node(c, WA_ANALYSER, 1, 1, 2);
	wa_node_set(c, k, 18, 0);
	wa_connect(c, osc, 0, k, 0);
	wa_node_start(c, osc, 0, 0, -1);
	o = render(c, 8192, 1);
	{
		float spec[1024];
		int n = wa_analyser(c, k, 1, spec, 1024), best = 0;

		for (i = 1; i < n; i++) {
			if (spec[i] > spec[best]) best = i;
		}
		check("analyser's peak bin", best, 1500.0 * 2048 / RATE, 1);
		check("its level", spec[best], 20 * log10(0.5 * 0.42), 3);
	}
	unrender(o, 1);
	wa_ctx_free(c);

	/* a cycle through a delay renders */
	c = ctx(1024, 1);
	src = param_node(c, WA_BUFFER_SOURCE, 0, 1, 2);
	wa_param_range(c, src, 0, 1, -3.4e38f, 3.4e38f, false);
	{
		float one[1] = { 1 };
		const float *ch[1] = { one };

		wa_node_data(c, src, 0, ch, 1, 1, RATE);
	}
	k = param_node(c, WA_DELAY, 1, 1, 2);
	wa_node_set(c, k, 6, 1);
	wa_param_range(c, k, 0, 128 / RATE, 0, 1, true);
	g = param_node(c, WA_GAIN, 1, 1, 2);
	wa_param_range(c, g, 0, 0.5f, -3.4e38f, 3.4e38f, true);
	wa_connect(c, src, 0, k, 0);
	wa_connect(c, k, 0, g, 0);
	wa_connect(c, g, 0, k, 0);
	wa_connect(c, k, 0, 1, 0);
	wa_node_start(c, src, 0, 0, -1);
	o = render(c, 1024, 1);
	check("echo 1", o[0][128], 1, 1e-5);
	check("echo 2", o[0][256], 0.5, 1e-5);
	check("echo 3", o[0][384], 0.25, 1e-5);
	unrender(o, 1);
	wa_ctx_free(c);

	if (argc > 1) {
		FILE *f = fopen(argv[1], "rb");
		static uint8_t data[8 << 20];
		size_t len = f ? fread(data, 1, sizeof(data), f) : 0;
		float **out = NULL;
		uint32_t frames = 0;
		char why[128] = "";
		struct wa_decode_job *j;
		int ch;

		if (f) fclose(f);
		j = wa_decode_start(data, (uint32_t)len, RATE);
		while ((ch = wa_decode_poll(j, &out, &frames, why,
					    sizeof(why))) < 0) {
		}
		printf("decoded %s: %d channels, %u frames at 48 kHz (%s)\n",
		       argv[1], ch, (unsigned)frames, why);
		if (ch > 0) {
			double peak = 0;

			for (i = 0; i < (int)frames; i++)
				if (fabs(out[0][i]) > peak) peak = fabs(out[0][i]);
			printf("its peak %.3f\n", peak);
			for (i = 0; i < ch; i++) free(out[i]);
			free(out);
		}
	}
	printf("%d failed\n", fails);
	return fails != 0;
}
