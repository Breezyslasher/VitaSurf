/*
 * Copyright 2026 VitaSurf contributors
 *
 * This file is part of VitaSurf, a port of NetSurf, http://www.netsurf-browser.org/
 *
 * VitaSurf is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation; version 2 of the License.
 */

/**
 * \file
 * The Web Audio API's rendering. Section numbers are the W3C Web Audio
 * API 1.1 specification's. A render quantum pulls the destination,
 * which pulls each node feeding it once (a node met again on a cycle
 * gives what it gave the last quantum, as a DelayNode in a cycle does);
 * each input is mixed to its computed channel count (1.5.2), each
 * parameter's timeline and inputs worked out (1.6.3), and the node's
 * kernel run. The context's lock is held around a quantum, and the
 * page's changes take it too.
 */

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifdef __vita__
#include <psp2/kernel/threadmgr.h>
#else
#include <pthread.h>
#include <unistd.h>
#endif

#include "webaudio.h"
#include "audio_out.h"
#include "demux.h"
#include "codec.h"
#include "media_sys.h"
#include "vita_platform.h"

#define Q WA_QUANTUM
#define ENDED_MAX 256
#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif

/* --- buses ---------------------------------------------------------------- */

struct bus {
	int ch;
	int cap;
	float *d;		/* cap channels of Q frames */
};

/* a * b floats of 0, or NULL where that many bytes cannot be said in a
 * size_t, which is 32 bits on the Vita: 32 channels of three minutes'
 * delay came to a small number, and the ring was written past its end */
static float *floats_new(size_t a, size_t b)
{
	if (a == 0 || b == 0 || a > SIZE_MAX / sizeof(float) / b) {
		return NULL;
	}
	return calloc(a * b, sizeof(float));
}

/* a bus with no memory for a channel has it written and read here, where
 * nothing is heard */
static float no_channel[Q];

static float *bus_ch(struct bus *b, int k)
{
	return k < b->cap ? b->d + (size_t)k * Q : no_channel;
}

static bool bus_size(struct bus *b, int ch)
{
	if (ch < 1) {
		ch = 1;
	}
	if (ch > WA_MAX_CHANNELS) {
		ch = WA_MAX_CHANNELS;
	}
	if (ch > b->cap) {
		float *n = realloc(b->d, (size_t)ch * Q * sizeof(float));

		if (n == NULL) {
			return false;
		}
		b->d = n;
		b->cap = ch;
	}
	b->ch = ch;
	return true;
}

static void bus_zero(struct bus *b)
{
	memset(b->d, 0, (size_t)b->ch * Q * sizeof(float));
}

/* --- parameters ------------------------------------------------------- */

struct event {
	int type;
	double time;
	float value;
	double tau;		/* setTarget's time constant, a curve's duration */
	float *curve;
	int curve_n;
	double t0;		/* a ramp with nothing before it: when asked */
	float v0;		/* the value as it began */
};

struct conn {
	int node;
	int output;
};

struct param {
	float value;		/* [[current value]] */
	float intrinsic;	/* the last value without inputs */
	float def, lo, hi;
	bool arate;
	struct event *ev;
	int n_ev, cap_ev;
	int k;			/* the last event begun, or -1 */
	float last;		/* the value of the last frame computed */
	struct conn *in;
	int n_in, cap_in;
	float buf[Q];
	bool varies;		/* buf differs across the quantum */
};

/* --- nodes ---------------------------------------------------------------- */

struct wavetable;

struct wa_buf {
	int refs;
	int ch;
	uint32_t len;
	float rate;
	float **d;
};

struct input {
	struct conn *c;
	int n, cap;
};

struct node {
	int id;
	enum wa_type type;
	bool released;
	int n_in, n_out;
	struct input *in;
	struct bus *inb;	/* each input, mixed */
	struct bus *out;
	int ch_count, ch_mode, ch_interp;
	struct param *p;	/* its parameters, n_p of them */
	int n_p;
	uint64_t done_q;
	bool visiting;

	/* a scheduled source */
	int sched;		/* 0 not started, 1 started, 2 playing, 3 ended */
	double start, stop, offset, duration;
	bool ended_told;
	/* the buffer source */
	struct wa_buf *buf;
	double pos;		/* in the buffer's frames */
	double played;		/* seconds of buffer played since start */
	bool loop;
	double loop_start, loop_end;
	/* the oscillator */
	int wave;		/* 0 sine, 1 square, 2 sawtooth, 3 triangle, 4 custom */
	double phase;		/* 0 to 1 */
	const struct wavetable *wt;
	struct wavetable *own_wt;	/* a custom wave's */
	/* the biquad and IIR filters */
	int ftype;
	double fs[WA_MAX_CHANNELS][4];	/* x1 x2 y1 y2 */
	double ff[20], fb[20];
	int n_ff, n_fb;
	double *hist;		/* IIR: channels x (n_ff + n_fb) */
	int hist_ch;
	/* the delay */
	float *ring;
	int ring_len, ring_ch, ring_w;
	double max_delay;
	/* the panner */
	int pan_model, dist_model;
	double ref_dist, max_dist, rolloff, cone_in, cone_out, cone_gain;
	/* the analyser */
	float *aring;
	int aring_len, aring_w;
	int fft_size;
	uint64_t fft_q;		/* the quantum its spectrum was last made in */
	double min_db, max_db, smoothing;
	float *smooth;
	/* the wave shaper */
	float *curve;
	int curve_n;
	/* the compressor */
	double env, reduction;
	/* the convolver */
	bool normalize;
	struct wa_buf *ir;
	int parts;		/* partitions of the impulse response */
	float *irf;		/* each partition's FFT: ir channels x parts x 2N */
	float *fdl;		/* the input's past FFTs: 2 x parts x 2N */
	int fdl_at;
	float *ola;		/* overlap: 2 x Q */
	int conv_ch;
	/* a script node and a media element source: rings of frames */
	float *rin, *rout;
	int r_len, r_ch_in, r_ch_out;
	uint32_t in_w, in_r, out_w, out_r;
	int block;
	/* the media element source's resampler */
	double mfrac;
	/* an AudioWorkletNode: its processor, its outputs' channels (0 as
	 * its first input's) and whether process() still wants calling */
	void *proc;
	int *out_ch;
	bool proc_done;
};

struct wa_ctx {
	media_mutex lock;
	struct wa_ctx *next;
	float rate;
	bool offline;
	int channels;
	uint32_t length;
	uint64_t frame;
	uint64_t q;
	bool running;
	struct node **nodes;
	int n_nodes;
	struct aout_voice *voice;
	int ended[ENDED_MAX];
	int n_ended;
	struct node *listener;	/* the AudioListener's nine parameters */
	const struct wa_worklet_hooks *wk;	/* its AudioWorkletGlobalScope */
	void *wk_scope;
	float (*hold)[Q];	/* offline: a quantum rendered, not yet taken */
	uint32_t held;
	int16_t mix[Q * 2];
};

static struct wa_ctx *live;
static media_mutex live_lock;
static bool thread_on;

static struct node *node_of(struct wa_ctx *c, int id)
{
	return id > 0 && id < c->n_nodes ? c->nodes[id] : NULL;
}

static void buf_unref(struct wa_buf *b)
{
	int i;

	if (b == NULL || --b->refs > 0) {
		return;
	}
	for (i = 0; i < b->ch; i++) {
		free(b->d[i]);
	}
	free(b->d);
	free(b);
}

static struct wa_buf *buf_make(const float *const *chs, int n, uint32_t len,
			       float rate)
{
	struct wa_buf *b = calloc(1, sizeof(*b));
	int i;

	if (b == NULL) {
		return NULL;
	}
	b->refs = 1;
	b->ch = n;
	b->len = len;
	b->rate = rate;
	b->d = calloc((size_t)n, sizeof(float *));
	if (b->d == NULL) {
		free(b);
		return NULL;
	}
	for (i = 0; i < n; i++) {
		b->d[i] = floats_new(1, len > 0 ? len : 1);
		if (b->d[i] == NULL) {
			b->ch = i;
			buf_unref(b);
			return NULL;
		}
		if (chs != NULL && chs[i] != NULL) {
			memcpy(b->d[i], chs[i], (size_t)len * sizeof(float));
		}
	}
	return b;
}

static void node_free(struct node *n)
{
	int i, k;

	/* a node of no inputs or outputs still has one bus of each */
	for (i = 0; i < (n->n_in > 0 ? n->n_in : 1); i++) {
		if (n->in != NULL) {
			free(n->in[i].c);
		}
		if (n->inb != NULL) {
			free(n->inb[i].d);
		}
	}
	for (i = 0; n->out != NULL && i < (n->n_out > 0 ? n->n_out : 1); i++) {
		free(n->out[i].d);
	}
	for (i = 0; i < n->n_p; i++) {
		for (k = 0; k < n->p[i].n_ev; k++) {
			free(n->p[i].ev[k].curve);
		}
		free(n->p[i].ev);
		free(n->p[i].in);
	}
	free(n->p);
	free(n->out_ch);
	free(n->in);
	free(n->inb);
	free(n->out);
	buf_unref(n->buf);
	buf_unref(n->ir);
	free(n->own_wt);
	free(n->hist);
	free(n->ring);
	free(n->aring);
	free(n->smooth);
	free(n->curve);
	free(n->irf);
	free(n->fdl);
	free(n->ola);
	free(n->rin);
	free(n->rout);
	free(n);
}

/* --- the timeline of a parameter (1.6.3) --------------------------------- */

static float clampf(float v, float lo, float hi)
{
	return v < lo ? lo : (v > hi ? hi : v);
}

/* the value before any event, or an event's value as it ends */
static float event_end(const struct event *e)
{
	switch (e->type) {
	case WA_EV_CURVE:
		return e->curve_n > 0 ? e->curve[e->curve_n - 1] : e->value;
	case WA_EV_TARGET:
		return e->v0;
	default:
		return e->value;
	}
}

static float ramp(int type, double t, double t0, float v0, double t1,
		  float v1)
{
	double f;

	if (t1 <= t0 || t >= t1) {
		return v1;
	}
	f = (t - t0) / (t1 - t0);
	if (type == WA_EV_LINEAR) {
		return (float)(v0 + (v1 - v0) * f);
	}
	/* exponential: held where the two have opposite signs or the
	 * first is 0 */
	if (v0 == 0 || (v0 < 0) != (v1 < 0)) {
		return v0;
	}
	return (float)(v0 * pow((double)v1 / v0, f));
}

static float timeline_at(struct param *p, double t)
{
	struct event *e, *next;

	while (p->k + 1 < p->n_ev && p->ev[p->k + 1].time <= t) {
		struct event *b = &p->ev[p->k + 1];

		/* an event begins: what the value was as it did */
		if (b->type != WA_EV_LINEAR && b->type != WA_EV_EXP) {
			b->v0 = p->last;
		}
		p->k++;
	}
	if (p->k >= 16) {
		/* only the event begun last counts from here on */
		int j;

		for (j = 0; j < p->k; j++) {
			free(p->ev[j].curve);
		}
		memmove(p->ev, p->ev + p->k,
			(size_t)(p->n_ev - p->k) * sizeof(*p->ev));
		p->n_ev -= p->k;
		p->k = 0;
	}
	if (p->k < 0) {
		next = p->n_ev > 0 ? &p->ev[0] : NULL;
		if (next != NULL && (next->type == WA_EV_LINEAR ||
				     next->type == WA_EV_EXP)) {
			return ramp(next->type, t, next->t0, next->v0,
				    next->time, next->value);
		}
		return p->intrinsic;
	}
	e = &p->ev[p->k];
	next = p->k + 1 < p->n_ev ? &p->ev[p->k + 1] : NULL;
	if (next != NULL && (next->type == WA_EV_LINEAR ||
			     next->type == WA_EV_EXP)) {
		return ramp(next->type, t, e->time, event_end(e), next->time,
			    next->value);
	}
	switch (e->type) {
	case WA_EV_TARGET:
		return (float)(e->value + (e->v0 - e->value) *
			       exp(-(t - e->time) / (e->tau > 0 ? e->tau : 1e-9)));
	case WA_EV_CURVE: {
		double f;
		double at;
		int i;

		if (e->curve_n < 1) {
			return e->value;
		}
		if (t >= e->time + e->tau || e->tau <= 0) {
			return e->curve[e->curve_n - 1];
		}
		f = (t - e->time) / e->tau;
		at = f * (e->curve_n - 1);
		i = (int)at;
		if (i >= e->curve_n - 1) {
			return e->curve[e->curve_n - 1];
		}
		return (float)(e->curve[i] + (e->curve[i + 1] - e->curve[i]) *
			       (at - i));
	}
	default:
		return e->value;
	}
}

static void param_init(struct param *p, float def, float lo, float hi,
		       bool arate)
{
	memset(p, 0, sizeof(*p));
	p->value = p->intrinsic = p->last = def;
	p->def = def;
	p->lo = lo;
	p->hi = hi;
	p->arate = arate;
	p->k = -1;
}

static void process(struct wa_ctx *c, struct node *n);
static void mix_input(struct wa_ctx *c, struct node *n, int i, int want_ch,
		      bool force);

/* the values of a parameter over this quantum, with its inputs */
static void param_compute(struct wa_ctx *c, struct param *p)
{
	double t = (double)c->frame / c->rate;
	int i, k;
	bool varies = false;

	if (p->n_ev == 0 && p->n_in == 0) {
		float v = clampf(p->intrinsic, p->lo, p->hi);

		for (i = 0; i < Q; i++) {
			p->buf[i] = v;
		}
		p->value = p->last = v;
		p->varies = false;
		return;
	}
	if (p->arate) {
		for (i = 0; i < Q; i++) {
			float v = timeline_at(p, t + i / (double)c->rate);

			p->last = v;
			p->buf[i] = v;
		}
		varies = true;
	} else {
		float v = timeline_at(p, t);

		p->last = v;
		for (i = 0; i < Q; i++) {
			p->buf[i] = v;
		}
	}
	p->intrinsic = p->last;
	/* the nodes connected to it, made mono and added: every frame for
	 * an a-rate parameter, the quantum's first for a k-rate one */
	for (k = 0; k < p->n_in; k++) {
		struct node *src = node_of(c, p->in[k].node);
		struct bus *b;
		int ch;

		if (src == NULL) {
			continue;
		}
		process(c, src);
		b = &src->out[p->in[k].output];
		for (i = 0; i < (p->arate ? Q : 1); i++) {
			float x = 0;

			for (ch = 0; ch < b->ch; ch++) {
				x += bus_ch(b, ch)[i];
			}
			if (b->ch == 2) {
				x *= 0.5f;
			}
			if (p->arate) {
				p->buf[i] += x;
			} else {
				int j;

				for (j = 0; j < Q; j++) {
					p->buf[j] += x;
				}
			}
		}
		varies |= p->arate;
	}
	for (i = 0; i < Q; i++) {
		/* a sum that is not a number is the default value (1.6.3) */
		p->buf[i] = isnan(p->buf[i]) ? p->def :
			clampf(p->buf[i], p->lo, p->hi);
	}
	p->value = p->buf[Q - 1];
	p->varies = varies;
}

/* --- mixing an input (1.5.2, 1.5.3) ----------------------------------- */

static void up_down(const struct bus *src, struct bus *dst, bool speakers)
{
	int i, k;
	int s = src->ch, d = dst->ch;

	if (speakers && s == 1 && d >= 2) {
		const float *m = bus_ch((struct bus *)src, 0);

		if (d == 2 || d == 4) {
			for (i = 0; i < Q; i++) {
				bus_ch(dst, 0)[i] += m[i];
				bus_ch(dst, 1)[i] += m[i];
			}
		} else {
			/* 5.1: to the centre */
			for (i = 0; i < Q; i++) {
				bus_ch(dst, 2)[i] += m[i];
			}
		}
		return;
	}
	if (speakers && d == 1 && s >= 2) {
		float *o = bus_ch(dst, 0);

		if (s == 2) {
			for (i = 0; i < Q; i++) {
				o[i] += 0.5f * (bus_ch((struct bus *)src, 0)[i] +
						bus_ch((struct bus *)src, 1)[i]);
			}
		} else if (s == 4) {
			for (i = 0; i < Q; i++) {
				float x = 0;

				for (k = 0; k < 4; k++)
					x += bus_ch((struct bus *)src, k)[i];
				o[i] += 0.25f * x;
			}
		} else if (s == 6) {
			const float sq = 0.7071067811865476f;

			for (i = 0; i < Q; i++) {
				const struct bus *b = src;

				o[i] += sq * (bus_ch((struct bus *)b, 0)[i] +
					      bus_ch((struct bus *)b, 1)[i]) +
					bus_ch((struct bus *)b, 2)[i] +
					0.5f * (bus_ch((struct bus *)b, 4)[i] +
						bus_ch((struct bus *)b, 5)[i]);
			}
		} else {
			for (k = 0; k < s; k++)
				for (i = 0; i < Q; i++)
					o[i] += bus_ch((struct bus *)src, k)[i];
		}
		return;
	}
	if (speakers && s == 6 && d == 2) {
		const float sq = 0.7071067811865476f;

		for (i = 0; i < Q; i++) {
			struct bus *b = (struct bus *)src;
			float cc = sq * bus_ch(b, 2)[i];

			bus_ch(dst, 0)[i] += bus_ch(b, 0)[i] + cc +
				sq * bus_ch(b, 4)[i];
			bus_ch(dst, 1)[i] += bus_ch(b, 1)[i] + cc +
				sq * bus_ch(b, 5)[i];
		}
		return;
	}
	if (speakers && s == 4 && d == 2) {
		for (i = 0; i < Q; i++) {
			struct bus *b = (struct bus *)src;

			bus_ch(dst, 0)[i] += 0.5f * (bus_ch(b, 0)[i] + bus_ch(b, 2)[i]);
			bus_ch(dst, 1)[i] += 0.5f * (bus_ch(b, 1)[i] + bus_ch(b, 3)[i]);
		}
		return;
	}
	/* discrete: channel by channel, extra ones dropped or silent */
	for (k = 0; k < s && k < d; k++) {
		const float *a = bus_ch((struct bus *)src, k);
		float *o = bus_ch(dst, k);

		for (i = 0; i < Q; i++) {
			o[i] += a[i];
		}
	}
}

/* input i of n, mixed to its computed number of channels; want_ch > 0
 * forces it */
static void mix_input(struct wa_ctx *c, struct node *n, int i, int want_ch,
		      bool force)
{
	struct input *in = &n->in[i];
	struct bus *dst = &n->inb[i];
	int k, maxch = 0, ch;

	for (k = 0; k < in->n; k++) {
		struct node *src = node_of(c, in->c[k].node);

		if (src != NULL) {
			process(c, src);
			if (src->out[in->c[k].output].ch > maxch) {
				maxch = src->out[in->c[k].output].ch;
			}
		}
	}
	if (force) {
		ch = want_ch;
	} else if (n->ch_mode == 2) {
		ch = n->ch_count;
	} else if (n->ch_mode == 1) {
		ch = maxch < n->ch_count ? maxch : n->ch_count;
	} else {
		ch = maxch;
	}
	if (ch < 1) {
		ch = 1;
	}
	bus_size(dst, ch);
	bus_zero(dst);
	for (k = 0; k < in->n; k++) {
		struct node *src = node_of(c, in->c[k].node);

		if (src != NULL) {
			up_down(&src->out[in->c[k].output], dst,
				n->ch_interp == 0);
		}
	}
}

/* --- the kernels ------------------------------------------------------- */

static int sched_frames(struct wa_ctx *c, struct node *n, int *from, int *to)
{
	double t0 = (double)c->frame / c->rate;
	double t1 = (double)(c->frame + Q) / c->rate;
	int a, b;

	if (n->sched == 0 || n->sched == 3) {
		return 0;
	}
	if (n->start >= t1) {
		return 0;
	}
	a = n->start > t0 ? (int)((n->start - t0) * c->rate + 0.5) : 0;
	b = Q;
	if (n->stop < t1) {
		b = n->stop > t0 ? (int)((n->stop - t0) * c->rate + 0.5) : 0;
	}
	if (a > Q) a = Q;
	if (b < a) b = a;
	*from = a;
	*to = b;
	if (n->sched == 1 && a < Q) {
		n->sched = 2;
	}
	return b - a;
}

static void end_source(struct wa_ctx *c, struct node *n)
{
	if (n->sched == 3) {
		return;
	}
	n->sched = 3;
	if (!n->ended_told && c->n_ended < ENDED_MAX) {
		c->ended[c->n_ended++] = n->id;
		n->ended_told = true;
	}
}

static void k_buffer_source(struct wa_ctx *c, struct node *n)
{
	struct bus *o = &n->out[0];
	struct wa_buf *b = n->buf;
	int from = 0, to = 0, i, ch;
	double t1 = (double)(c->frame + Q) / c->rate;

	bus_size(o, b != NULL ? b->ch : 1);
	bus_zero(o);
	if (sched_frames(c, n, &from, &to) == 0 || b == NULL || b->len == 0) {
		if (n->sched == 2 && n->stop <= t1) {
			end_source(c, n);
		} else if (n->sched == 2 && b == NULL) {
			/* playing nothing: silent until stopped */
		}
		return;
	}
	{
		double ls = n->loop_start * b->rate, le = n->loop_end * b->rate;
		double step;

		if (!(le > 0 && le <= b->len && ls < le)) {
			ls = 0;
			le = b->len;
		}
		if (ls < 0) ls = 0;
		for (i = from; i < to; i++) {
			double rate = n->p[0].buf[i] *
				pow(2.0, n->p[1].buf[i] / 1200.0);
			uint32_t x0;
			double f;

			step = rate * b->rate / c->rate;
			if (n->duration >= 0 && n->played >= n->duration) {
				end_source(c, n);
				break;
			}
			if (n->loop) {
				if (n->pos >= le) {
					n->pos = ls + fmod(n->pos - ls, le - ls);
				} else if (n->pos < ls && step < 0) {
					n->pos = le - fmod(ls - n->pos, le - ls);
				}
			} else if (n->pos >= b->len || n->pos < 0) {
				end_source(c, n);
				break;
			}
			/* a rate past what a double steps by, or a wrap that
			 * came out at the very end */
			if (!(n->pos >= 0 && n->pos < b->len)) {
				n->pos = ls;
			}
			x0 = (uint32_t)n->pos;
			f = n->pos - x0;
			for (ch = 0; ch < b->ch; ch++) {
				float s0 = b->d[ch][x0];
				uint32_t x1 = x0 + 1;
				float s1;

				if (x1 >= (n->loop ? (uint32_t)le : b->len)) {
					x1 = n->loop ? (uint32_t)ls : x0;
				}
				s1 = b->d[ch][x1 < b->len ? x1 : x0];
				bus_ch(o, ch)[i] = (float)(s0 + (s1 - s0) * f);
			}
			n->pos += step;
			n->played += fabs(rate) / c->rate;
		}
	}
	if (n->sched == 2 && n->stop <= t1) {
		end_source(c, n);
	}
}

/* band-limited wave tables (1.32.4): for each power of two of partials
 * up to 1024, one period of WT_N frames; an oscillator reads the one
 * with as many partials as fit under the Nyquist frequency */
#define WT_N 2048
#define WT_RANGES 11

struct wavetable {
	float t[WT_RANGES][WT_N];
};

static struct wavetable *std_wt[4];

static void fft(float *x, int n, bool inverse);

static struct wavetable *wt_build(const float *re, const float *im, int n,
				  bool normalize)
{
	struct wavetable *w = malloc(sizeof(*w));
	float *x = malloc(WT_N * 2 * sizeof(float));
	int r, k, i;
	double peak = 0;

	if (w == NULL || x == NULL) {
		free(w);
		free(x);
		return NULL;
	}
	for (r = WT_RANGES - 1; r >= 0; r--) {
		int m = 1 << r;

		if (m > WT_N / 2 - 1) {
			m = WT_N / 2 - 1;
		}
		memset(x, 0, WT_N * 2 * sizeof(float));
		for (k = 1; k <= m && k < n; k++) {
			x[2 * k] = re != NULL ? re[k] : 0;
			x[2 * k + 1] = -(im != NULL ? im[k] : 0);
		}
		fft(x, WT_N, true);
		for (i = 0; i < WT_N; i++) {
			w->t[r][i] = x[2 * i];
		}
		if (r == WT_RANGES - 1) {
			/* the scale the whole band gives, for every range */
			for (i = 0; i < WT_N; i++) {
				if (fabs(w->t[r][i]) > peak) {
					peak = fabs(w->t[r][i]);
				}
			}
		}
	}
	if (normalize && peak > 0) {
		for (r = 0; r < WT_RANGES; r++) {
			for (i = 0; i < WT_N; i++) {
				w->t[r][i] = (float)(w->t[r][i] / peak);
			}
		}
	}
	free(x);
	return w;
}

static const struct wavetable *std_table(int wave)
{
	float b[WT_N / 2];
	int k;

	if (wave < 0 || wave > 3) {
		return NULL;
	}
	if (std_wt[wave] != NULL) {
		return std_wt[wave];
	}
	b[0] = 0;
	for (k = 1; k < WT_N / 2; k++) {
		double pk = M_PI * k;

		switch (wave) {
		case 0: b[k] = k == 1 ? 1.0f : 0.0f; break;
		case 1: b[k] = (float)(2 / pk * (1 - ((k & 1) ? -1 : 1))); break;
		case 2: b[k] = (float)(((k & 1) ? 2 : -2) / pk); break;
		default: b[k] = (float)(8 * sin(pk / 2) / (pk * pk)); break;
		}
	}
	std_wt[wave] = wt_build(NULL, b, WT_N / 2, true);
	return std_wt[wave];
}

static void k_oscillator(struct wa_ctx *c, struct node *n)
{
	struct bus *o = &n->out[0];
	int from = 0, to = 0, i;
	double t1 = (double)(c->frame + Q) / c->rate;
	float *out;
	const struct wavetable *w = n->wt;

	bus_size(o, 1);
	bus_zero(o);
	out = bus_ch(o, 0);
	if (sched_frames(c, n, &from, &to) > 0 && w != NULL) {
		for (i = from; i < to; i++) {
			double f = n->p[0].buf[i] *
				(n->p[1].buf[i] == 0 ? 1.0 :
				 pow(2.0, n->p[1].buf[i] / 1200.0));
			double af = fabs(f), at, fr;
			int r = WT_RANGES - 1, x;
			const float *t;

			if (af > 0) {
				double fit = c->rate / 2 / af;

				for (r = 0; r < WT_RANGES - 1 &&
				     (double)(2 << r) <= fit; r++) {
				}
			}
			t = w->t[r];
			at = n->phase * WT_N;
			x = (int)at;
			fr = at - x;
			out[i] = (float)(t[x & (WT_N - 1)] +
					 (t[(x + 1) & (WT_N - 1)] -
					  t[x & (WT_N - 1)]) * fr);
			n->phase += f / c->rate;
			n->phase -= floor(n->phase);
		}
	}
	if (n->sched == 2 && n->stop <= t1) {
		end_source(c, n);
	}
}

static void k_constant(struct wa_ctx *c, struct node *n)
{
	struct bus *o = &n->out[0];
	int from = 0, to = 0, i;
	double t1 = (double)(c->frame + Q) / c->rate;

	bus_size(o, 1);
	bus_zero(o);
	if (sched_frames(c, n, &from, &to) > 0) {
		for (i = from; i < to; i++) {
			bus_ch(o, 0)[i] = n->p[0].buf[i];
		}
	}
	if (n->sched == 2 && n->stop <= t1) {
		end_source(c, n);
	}
}

static void k_gain(struct wa_ctx *c, struct node *n)
{
	struct bus *in = &n->inb[0], *o = &n->out[0];
	int ch, i;

	(void)c;
	bus_size(o, in->ch);
	for (ch = 0; ch < in->ch; ch++) {
		const float *a = bus_ch(in, ch);
		float *b = bus_ch(o, ch);

		for (i = 0; i < Q; i++) {
			b[i] = a[i] * n->p[0].buf[i];
		}
	}
}

/* the biquad's coefficients, as the specification's BiquadFilterNode
 * section has them (b0 b1 b2 a1 a2, normalised by a0) */
static void biquad_coef(int type, double rate, double freq, double detune,
			double qv, double gain, double *co)
{
	double nyq = rate / 2;
	double f0 = freq * pow(2.0, detune / 1200.0);
	double A = pow(10.0, gain / 40.0);
	double w0, cw, sw, aQ, aQdB, aS, b0, b1, b2, a0, a1, a2;

	if (f0 < 0) f0 = 0;
	if (f0 > nyq) f0 = nyq;
	w0 = 2 * M_PI * f0 / rate;
	cw = cos(w0);
	sw = sin(w0);
	aQ = sw / (2 * (qv != 0 ? qv : 1e-4));
	aQdB = sw / (2 * pow(10.0, qv / 20.0));
	aS = sw / 2 * sqrt((A + 1 / A) * (1 / 1.0 - 1) + 2);
	switch (type) {
	case 0: /* lowpass */
		b0 = (1 - cw) / 2; b1 = 1 - cw; b2 = (1 - cw) / 2;
		a0 = 1 + aQdB; a1 = -2 * cw; a2 = 1 - aQdB;
		break;
	case 1: /* highpass */
		b0 = (1 + cw) / 2; b1 = -(1 + cw); b2 = (1 + cw) / 2;
		a0 = 1 + aQdB; a1 = -2 * cw; a2 = 1 - aQdB;
		break;
	case 2: /* bandpass */
		b0 = aQ; b1 = 0; b2 = -aQ;
		a0 = 1 + aQ; a1 = -2 * cw; a2 = 1 - aQ;
		break;
	case 3: /* lowshelf */
		b0 = A * ((A + 1) - (A - 1) * cw + 2 * aS * sqrt(A));
		b1 = 2 * A * ((A - 1) - (A + 1) * cw);
		b2 = A * ((A + 1) - (A - 1) * cw - 2 * aS * sqrt(A));
		a0 = (A + 1) + (A - 1) * cw + 2 * aS * sqrt(A);
		a1 = -2 * ((A - 1) + (A + 1) * cw);
		a2 = (A + 1) + (A - 1) * cw - 2 * aS * sqrt(A);
		break;
	case 4: /* highshelf */
		b0 = A * ((A + 1) + (A - 1) * cw + 2 * aS * sqrt(A));
		b1 = -2 * A * ((A - 1) + (A + 1) * cw);
		b2 = A * ((A + 1) + (A - 1) * cw - 2 * aS * sqrt(A));
		a0 = (A + 1) - (A - 1) * cw + 2 * aS * sqrt(A);
		a1 = 2 * ((A - 1) - (A + 1) * cw);
		a2 = (A + 1) - (A - 1) * cw - 2 * aS * sqrt(A);
		break;
	case 5: /* peaking */
		b0 = 1 + aQ * A; b1 = -2 * cw; b2 = 1 - aQ * A;
		a0 = 1 + aQ / A; a1 = -2 * cw; a2 = 1 - aQ / A;
		break;
	case 6: /* notch */
		b0 = 1; b1 = -2 * cw; b2 = 1;
		a0 = 1 + aQ; a1 = -2 * cw; a2 = 1 - aQ;
		break;
	default: /* allpass */
		b0 = 1 - aQ; b1 = -2 * cw; b2 = 1 + aQ;
		a0 = 1 + aQ; a1 = -2 * cw; a2 = 1 - aQ;
		break;
	}
	if (type == 0 || type == 1) {
		/* at 0 and the Nyquist frequency, as the specification has
		 * them, rather than a pole on the unit circle */
		double fn = f0 / nyq;

		if (fn >= 1 || fn <= 0) {
			bool pass = (type == 0) == (fn >= 1);

			co[0] = pass ? 1 : 0;
			co[1] = co[2] = co[3] = co[4] = 0;
			return;
		}
	}
	co[0] = b0 / a0;
	co[1] = b1 / a0;
	co[2] = b2 / a0;
	co[3] = a1 / a0;
	co[4] = a2 / a0;
}

static void k_biquad(struct wa_ctx *c, struct node *n)
{
	struct bus *in = &n->inb[0], *o = &n->out[0];
	double co[5];
	int ch, i;
	bool per_frame = n->p[0].varies || n->p[1].varies || n->p[2].varies ||
		n->p[3].varies;

	bus_size(o, in->ch);
	biquad_coef(n->ftype, c->rate, n->p[0].buf[0], n->p[1].buf[0],
		    n->p[2].buf[0], n->p[3].buf[0], co);
	for (ch = 0; ch < in->ch && ch < WA_MAX_CHANNELS; ch++) {
		const float *x = bus_ch(in, ch);
		float *y = bus_ch(o, ch);
		double *s = n->fs[ch];

		for (i = 0; i < Q; i++) {
			double v;

			if (per_frame && i > 0) {
				biquad_coef(n->ftype, c->rate, n->p[0].buf[i],
					    n->p[1].buf[i], n->p[2].buf[i],
					    n->p[3].buf[i], co);
			}
			v = co[0] * x[i] + co[1] * s[0] + co[2] * s[1] -
				co[3] * s[2] - co[4] * s[3];
			s[1] = s[0];
			s[0] = x[i];
			s[3] = s[2];
			s[2] = v;
			y[i] = (float)v;
		}
		if (per_frame) {
			biquad_coef(n->ftype, c->rate, n->p[0].buf[0],
				    n->p[1].buf[0], n->p[2].buf[0],
				    n->p[3].buf[0], co);
		}
	}
}

static void k_iir(struct wa_ctx *c, struct node *n)
{
	struct bus *in = &n->inb[0], *o = &n->out[0];
	int ch, i, k, per = n->n_ff + n->n_fb;

	(void)c;
	bus_size(o, in->ch);
	if (n->hist_ch < in->ch) {
		double *h = realloc(n->hist, (size_t)in->ch * per * sizeof(double));

		if (h == NULL) {
			bus_zero(o);
			return;
		}
		memset(h + (size_t)n->hist_ch * per, 0,
		       (size_t)(in->ch - n->hist_ch) * per * sizeof(double));
		n->hist = h;
		n->hist_ch = in->ch;
	}
	for (ch = 0; ch < in->ch; ch++) {
		double *xh = n->hist + (size_t)ch * per, *yh = xh + n->n_ff;
		const float *x = bus_ch(in, ch);
		float *y = bus_ch(o, ch);

		for (i = 0; i < Q; i++) {
			double v = 0;

			memmove(xh + 1, xh, (size_t)(n->n_ff - 1) * sizeof(double));
			xh[0] = x[i];
			for (k = 0; k < n->n_ff; k++) {
				v += n->ff[k] * xh[k];
			}
			for (k = 1; k < n->n_fb; k++) {
				v -= n->fb[k] * yh[k - 1];
			}
			v /= n->fb[0];
			if (n->n_fb > 1) {
				memmove(yh + 1, yh,
					(size_t)(n->n_fb - 2) * sizeof(double));
				yh[0] = v;
			}
			y[i] = (float)v;
		}
	}
}

/* a delay's output for this quantum from its ring, as it stands */
static void delay_read(struct wa_ctx *c, struct node *n, int ch_n)
{
	struct bus *o = &n->out[0];
	int ch, i;

	bus_size(o, ch_n);
	if (n->ring == NULL) {
		bus_zero(o);
		return;
	}
	for (i = 0; i < Q; i++) {
		double d = n->p[0].buf[i] * c->rate;
		double rd;
		int r0, r1;
		double f;

		/* not a number too, which an input can make it */
		if (!(d >= 0)) d = 0;
		if (d > n->ring_len - Q - 2) d = n->ring_len - Q - 2;
		rd = n->ring_w + i - d;
		while (rd < 0) rd += n->ring_len;
		r0 = (int)rd % n->ring_len;
		f = rd - (int)rd;
		r1 = (r0 + 1) % n->ring_len;
		for (ch = 0; ch < ch_n; ch++) {
			const float *ring = n->ring + (size_t)ch * n->ring_len;

			bus_ch(o, ch)[i] = ch < n->ring_ch ?
				(float)(ring[r0] * (1 - f) + ring[r1] * f) : 0;
		}
	}
}

static bool delay_write(struct node *n)
{
	struct bus *in = &n->inb[0];
	int ch, i;

	if (n->ring == NULL || n->ring_ch < in->ch) {
		float *r = floats_new((size_t)in->ch, (size_t)n->ring_len);

		if (r == NULL) {
			return false;
		}
		if (n->ring != NULL) {
			memcpy(r, n->ring, (size_t)n->ring_ch * n->ring_len *
			       sizeof(float));
			free(n->ring);
		}
		n->ring = r;
		n->ring_ch = in->ch;
	}
	for (ch = 0; ch < n->ring_ch; ch++) {
		float *ring = n->ring + (size_t)ch * n->ring_len;

		for (i = 0; i < Q; i++) {
			ring[(n->ring_w + i) % n->ring_len] =
				ch < in->ch ? bus_ch(in, ch)[i] : 0;
		}
	}
	return true;
}

/* a delay of less than a quantum somewhere in it reads what this
 * quantum writes: written first, then read */
static void k_delay(struct wa_ctx *c, struct node *n)
{
	if (!delay_write(n)) {
		bus_size(&n->out[0], 1);
		bus_zero(&n->out[0]);
		return;
	}
	delay_read(c, n, n->inb[0].ch);
	n->ring_w = (n->ring_w + Q) % n->ring_len;
}

/* whether a delay's every frame this quantum is a quantum or more ago:
 * then, as the specification's DelayReader and DelayWriter, it gives its
 * output before it asks for its input, and a cycle through it hears
 * this quantum's */
static bool delay_reads_first(struct wa_ctx *c, struct node *n)
{
	int i;

	for (i = 0; i < Q; i++) {
		if (n->p[0].buf[i] * c->rate < Q) {
			return false;
		}
	}
	return true;
}

/* equal-power panning (1.19.3) of in into a stereo out */
static void equal_power(const struct bus *in, struct bus *o, int i,
			double x, bool left_side)
{
	double gl = cos(x * M_PI / 2), gr = sin(x * M_PI / 2);

	if (in->ch == 1) {
		float s = bus_ch((struct bus *)in, 0)[i];

		bus_ch(o, 0)[i] = (float)(s * gl);
		bus_ch(o, 1)[i] = (float)(s * gr);
	} else {
		float l = bus_ch((struct bus *)in, 0)[i];
		float r = bus_ch((struct bus *)in, 1)[i];

		if (left_side) {
			bus_ch(o, 0)[i] = (float)(l + r * gl);
			bus_ch(o, 1)[i] = (float)(r * gr);
		} else {
			bus_ch(o, 0)[i] = (float)(l * gl);
			bus_ch(o, 1)[i] = (float)(r + l * gr);
		}
	}
}

static void k_stereo_panner(struct wa_ctx *c, struct node *n)
{
	struct bus *in = &n->inb[0], *o = &n->out[0];
	int i;

	(void)c;
	bus_size(o, 2);
	for (i = 0; i < Q; i++) {
		double pan = clampf(n->p[0].buf[i], -1, 1);

		if (in->ch == 1) {
			equal_power(in, o, i, (pan + 1) / 2, false);
		} else if (pan <= 0) {
			equal_power(in, o, i, pan + 1, true);
		} else {
			equal_power(in, o, i, pan, false);
		}
	}
}

static double vlen(const double *v)
{
	return sqrt(v[0] * v[0] + v[1] * v[1] + v[2] * v[2]);
}

static void k_panner(struct wa_ctx *c, struct node *n)
{
	struct bus *in = &n->inb[0], *o = &n->out[0];
	struct node *L = c->listener;
	double src[3], lis[3], fwd[3], up[3], ori[3], d[3];
	double az, dist, dgain, cgain;
	int i;

	bus_size(o, 2);
	src[0] = n->p[0].buf[0]; src[1] = n->p[1].buf[0]; src[2] = n->p[2].buf[0];
	ori[0] = n->p[3].buf[0]; ori[1] = n->p[4].buf[0]; ori[2] = n->p[5].buf[0];
	lis[0] = L->p[0].buf[0]; lis[1] = L->p[1].buf[0]; lis[2] = L->p[2].buf[0];
	fwd[0] = L->p[3].buf[0]; fwd[1] = L->p[4].buf[0]; fwd[2] = L->p[5].buf[0];
	up[0] = L->p[6].buf[0]; up[1] = L->p[7].buf[0]; up[2] = L->p[8].buf[0];
	for (i = 0; i < 3; i++) d[i] = src[i] - lis[i];
	dist = vlen(d);
	/* the azimuth (1.19.2), as the specification works it out */
	az = 0;
	if (dist > 0) {
		double sv[3], right[3], fn[3], upv[3], pr[3];
		double rl, fl, proj, pl, fb;

		for (i = 0; i < 3; i++) sv[i] = d[i] / dist;
		right[0] = fwd[1] * up[2] - fwd[2] * up[1];
		right[1] = fwd[2] * up[0] - fwd[0] * up[2];
		right[2] = fwd[0] * up[1] - fwd[1] * up[0];
		rl = vlen(right);
		fl = vlen(fwd);
		if (rl > 0 && fl > 0) {
			for (i = 0; i < 3; i++) {
				right[i] /= rl;
				fn[i] = fwd[i] / fl;
			}
			upv[0] = right[1] * fn[2] - right[2] * fn[1];
			upv[1] = right[2] * fn[0] - right[0] * fn[2];
			upv[2] = right[0] * fn[1] - right[1] * fn[0];
			proj = sv[0] * upv[0] + sv[1] * upv[1] + sv[2] * upv[2];
			for (i = 0; i < 3; i++) pr[i] = sv[i] - proj * upv[i];
			pl = vlen(pr);
			if (pl > 0) {
				for (i = 0; i < 3; i++) pr[i] /= pl;
			}
			az = 180.0 / M_PI * acos(clampf((float)(pr[0] * right[0] +
				pr[1] * right[1] + pr[2] * right[2]), -1, 1));
			fb = pr[0] * fn[0] + pr[1] * fn[1] + pr[2] * fn[2];
			if (fb < 0) {
				az = 360 - az;
			}
			if (az >= 0 && az <= 270) {
				az = 90 - az;
			} else {
				az = 450 - az;
			}
		}
	}
	if (az < -90) {
		az = -180 - az;
	} else if (az > 90) {
		az = 180 - az;
	}
	/* the distance (1.19.4) */
	dgain = 1;
	if (n->dist_model == 0) {		/* linear */
		double dd = clampf((float)dist, (float)n->ref_dist,
				   (float)n->max_dist);
		double span = n->max_dist - n->ref_dist;

		dgain = span > 0 ? 1 - clampf((float)n->rolloff, 0, 1) *
			(dd - n->ref_dist) / span : 1;
	} else if (n->dist_model == 1) {	/* inverse */
		double dd = dist > n->ref_dist ? dist : n->ref_dist;

		dgain = n->ref_dist > 0 ? n->ref_dist / (n->ref_dist +
			n->rolloff * (dd - n->ref_dist)) : 1;
	} else {				/* exponential */
		double dd = dist > n->ref_dist ? dist : n->ref_dist;

		dgain = n->ref_dist > 0 ? pow(dd / n->ref_dist, -n->rolloff) : 1;
	}
	/* the cone (1.19.5) */
	cgain = 1;
	if (vlen(ori) > 0 && !(n->cone_in == 360 && n->cone_out == 360) &&
	    dist > 0) {
		double sv[3], on = vlen(ori), ang;

		for (i = 0; i < 3; i++) sv[i] = -d[i] / dist;
		ang = 180.0 / M_PI * acos(clampf((float)((sv[0] * ori[0] +
			sv[1] * ori[1] + sv[2] * ori[2]) / on), -1, 1));
		ang = fabs(ang);
		if (ang <= n->cone_in / 2) {
			cgain = 1;
		} else if (ang >= n->cone_out / 2) {
			cgain = n->cone_gain;
		} else {
			double x = (ang - n->cone_in / 2) /
				(n->cone_out / 2 - n->cone_in / 2);

			cgain = 1 + (n->cone_gain - 1) * x;
		}
	}
	for (i = 0; i < Q; i++) {
		if (in->ch == 1) {
			equal_power(in, o, i, (az + 90) / 180, false);
		} else if (az <= 0) {
			equal_power(in, o, i, (az + 90) / 90, true);
		} else {
			equal_power(in, o, i, az / 90, false);
		}
		bus_ch(o, 0)[i] *= (float)(dgain * cgain);
		bus_ch(o, 1)[i] *= (float)(dgain * cgain);
	}
}

static void k_waveshaper(struct wa_ctx *c, struct node *n)
{
	struct bus *in = &n->inb[0], *o = &n->out[0];
	int ch, i;

	(void)c;
	bus_size(o, in->ch);
	for (ch = 0; ch < in->ch; ch++) {
		const float *x = bus_ch(in, ch);
		float *y = bus_ch(o, ch);

		for (i = 0; i < Q; i++) {
			if (n->curve == NULL || n->curve_n < 1) {
				y[i] = x[i];
			} else if (n->curve_n == 1) {
				y[i] = n->curve[0];
			} else {
				double v = (n->curve_n - 1) * (x[i] + 1) / 2.0;
				int k = (int)floor(v);
				double f = v - k;

				if (k < 0) {
					y[i] = n->curve[0];
				} else if (k >= n->curve_n - 1) {
					y[i] = n->curve[n->curve_n - 1];
				} else {
					y[i] = (float)((1 - f) * n->curve[k] +
						       f * n->curve[k + 1]);
				}
			}
		}
	}
}

/* a compressor of the specification's shape: a soft knee, then the
 * ratio, attack and release on the level's envelope, and the makeup
 * gain (1.13) */
static void k_compressor(struct wa_ctx *c, struct node *n)
{
	struct bus *in = &n->inb[0], *o = &n->out[0];
	double thr = n->p[0].buf[0], knee = n->p[1].buf[0];
	double ratio = n->p[2].buf[0], atk = n->p[3].buf[0];
	double rel = n->p[4].buf[0];
	double ka = exp(-1.0 / ((atk > 0 ? atk : 0.0001) * c->rate));
	double kr = exp(-1.0 / ((rel > 0 ? rel : 0.0001) * c->rate));
	double full = thr + (0 - thr) / (ratio > 0 ? ratio : 1);
	double makeup = pow(pow(10.0, -full / 20.0), 0.6);
	int ch, i;

	bus_size(o, in->ch);
	for (i = 0; i < Q; i++) {
		double peak = 0, lvl, over, red, g;

		for (ch = 0; ch < in->ch; ch++) {
			double a = fabs(bus_ch(in, ch)[i]);

			if (a > peak) peak = a;
		}
		lvl = peak > 1e-9 ? 20 * log10(peak) : -180;
		over = lvl - thr;
		if (knee > 0 && over > -knee / 2 && over < knee / 2) {
			red = (1 / ratio - 1) * (over + knee / 2) *
				(over + knee / 2) / (2 * knee);
		} else if (over >= knee / 2) {
			red = (1 / ratio - 1) * over;
		} else {
			red = 0;
		}
		if (red < n->env) {
			n->env = ka * n->env + (1 - ka) * red;
		} else {
			n->env = kr * n->env + (1 - kr) * red;
		}
		g = pow(10.0, n->env / 20.0) * makeup;
		for (ch = 0; ch < in->ch; ch++) {
			bus_ch(o, ch)[i] = (float)(bus_ch(in, ch)[i] * g);
		}
	}
	n->reduction = n->env;
}

/* --- FFT ---------------------------------------------------------------- */

/* in place, re/im interleaved, n a power of two; inverse unscaled */
static void fft(float *x, int n, bool inverse)
{
	int i, j, k, len;

	for (i = 1, j = 0; i < n; i++) {
		int bit = n >> 1;

		for (; j & bit; bit >>= 1) {
			j ^= bit;
		}
		j ^= bit;
		if (i < j) {
			float tr = x[2 * i], ti = x[2 * i + 1];

			x[2 * i] = x[2 * j];
			x[2 * i + 1] = x[2 * j + 1];
			x[2 * j] = tr;
			x[2 * j + 1] = ti;
		}
	}
	for (len = 2; len <= n; len <<= 1) {
		double ang = 2 * M_PI / len * (inverse ? 1 : -1);
		float wr = (float)cos(ang), wi = (float)sin(ang);

		for (i = 0; i < n; i += len) {
			float cr = 1, ci = 0;

			for (k = 0; k < len / 2; k++) {
				float *a = x + 2 * (i + k);
				float *b = x + 2 * (i + k + len / 2);
				float br = b[0] * cr - b[1] * ci;
				float bi = b[0] * ci + b[1] * cr;
				float nr;

				b[0] = a[0] - br;
				b[1] = a[1] - bi;
				a[0] += br;
				a[1] += bi;
				nr = cr * wr - ci * wi;
				ci = cr * wi + ci * wr;
				cr = nr;
			}
		}
	}
}

/* --- the analyser ---------------------------------------------------- */

static void k_analyser(struct wa_ctx *c, struct node *n)
{
	struct bus *in = &n->inb[0], *o = &n->out[0];
	int ch, i;

	(void)c;
	bus_size(o, in->ch);
	memcpy(o->d, in->d, (size_t)in->ch * Q * sizeof(float));
	for (i = 0; i < Q; i++) {
		float s = 0;

		for (ch = 0; ch < in->ch; ch++) {
			s += bus_ch(in, ch)[i];
		}
		/* down-mixed as for a mono input */
		if (in->ch == 2) {
			s *= 0.5f;
		}
		n->aring[n->aring_w] = s;
		n->aring_w = (n->aring_w + 1) % n->aring_len;
	}
}

int wa_analyser(struct wa_ctx *c, int id, int what, void *out, int len)
{
	struct node *n;
	int N, i, bins, got = 0;
	float *x;

	media_lock(&c->lock);
	n = node_of(c, id);
	if (n == NULL || n->type != WA_ANALYSER) {
		media_unlock(&c->lock);
		return 0;
	}
	N = n->fft_size;
	if (what == 0 || what == 2) {
		int k = len < N ? len : N;

		for (i = 0; i < k; i++) {
			int at = (n->aring_w - N + i + n->aring_len * 2) %
				n->aring_len;
			float v = n->aring[at];

			if (what == 0) {
				((float *)out)[i] = v;
			} else {
				int b = (int)(128 * (v + 1));

				((uint8_t *)out)[i] = (uint8_t)(b < 0 ? 0 :
								(b > 255 ? 255 : b));
			}
		}
		media_unlock(&c->lock);
		return k;
	}
	bins = N / 2;
	if (n->fft_q == c->q && c->q != 0) {
		/* asked again in one quantum: the same, not smoothed twice */
		goto read_out;
	}
	n->fft_q = c->q;
	x = malloc((size_t)N * 2 * sizeof(float));
	if (x == NULL) {
		media_unlock(&c->lock);
		return 0;
	}
	/* the Blackman window, the FFT, the smoothing over time, dB */
	for (i = 0; i < N; i++) {
		int at = (n->aring_w - N + i + n->aring_len * 2) % n->aring_len;
		double a = 0.16, w = (1 - a) / 2 - 0.5 * cos(2 * M_PI * i / N) +
			a / 2 * cos(4 * M_PI * i / N);

		x[2 * i] = (float)(n->aring[at] * w);
		x[2 * i + 1] = 0;
	}
	fft(x, N, false);
	for (i = 0; i < bins; i++) {
		double mag = sqrt((double)x[2 * i] * x[2 * i] +
				  (double)x[2 * i + 1] * x[2 * i + 1]) / N;

		n->smooth[i] = (float)(n->smoothing * n->smooth[i] +
				       (1 - n->smoothing) * mag);
	}
	free(x);
read_out:
	got = len < bins ? len : bins;
	for (i = 0; i < got; i++) {
		double db = n->smooth[i] > 0 ? 20 * log10(n->smooth[i]) : -INFINITY;

		if (what == 1) {
			((float *)out)[i] = (float)db;
		} else {
			double b = 255.0 / (n->max_db - n->min_db) *
				(db - n->min_db);

			((uint8_t *)out)[i] = (uint8_t)(b < 0 ? 0 :
							(b > 255 ? 255 : b));
		}
	}
	media_unlock(&c->lock);
	return got;
}

/* --- the convolver: uniformly partitioned overlap-add ------------------ */

#define CN (2 * Q)	/* FFT size */

static void conv_prepare(struct wa_ctx *c, struct node *n)
{
	struct wa_buf *ir = n->ir;
	int ch, p, i;
	double scale = 1;

	free(n->irf);
	free(n->fdl);
	free(n->ola);
	n->irf = n->fdl = n->ola = NULL;
	n->parts = 0;
	if (ir == NULL || ir->len == 0) {
		return;
	}
	if (n->normalize) {
		/* the specification's normalisation */
		double power = 0;

		for (ch = 0; ch < ir->ch; ch++) {
			for (i = 0; i < (int)ir->len; i++) {
				power += (double)ir->d[ch][i] * ir->d[ch][i];
			}
		}
		power = sqrt(power / ((double)ir->ch * ir->len));
		if (!isfinite(power) || power < 0.000125) {
			power = 0.000125;
		}
		scale = 1 / power * 0.00125;
		if (ir->rate > 0) {
			scale *= 44100.0 / ir->rate;
		}
		if (ir->ch == 4) {
			scale *= 0.5;
		}
	}
	(void)c;
	n->conv_ch = ir->ch >= 2 ? 2 : 1;
	n->parts = (int)((ir->len + Q - 1) / Q);
	n->irf = floats_new((size_t)n->conv_ch * CN * 2, (size_t)n->parts);
	n->fdl = floats_new((size_t)2 * CN * 2, (size_t)n->parts);
	n->ola = floats_new(2, Q);
	if (n->irf == NULL || n->fdl == NULL || n->ola == NULL) {
		free(n->irf);
		free(n->fdl);
		free(n->ola);
		n->irf = n->fdl = n->ola = NULL;
		n->parts = 0;
		return;
	}
	for (ch = 0; ch < n->conv_ch; ch++) {
		for (p = 0; p < n->parts; p++) {
			float *x = n->irf + ((size_t)ch * n->parts + p) * CN * 2;

			for (i = 0; i < Q; i++) {
				uint32_t at = (uint32_t)p * Q + (uint32_t)i;

				x[2 * i] = at < ir->len ?
					(float)(ir->d[ch][at] * scale) : 0;
			}
			fft(x, CN, false);
		}
	}
	n->fdl_at = 0;
}

static void k_convolver(struct wa_ctx *c, struct node *n)
{
	struct bus *in = &n->inb[0], *o = &n->out[0];
	int out_ch, ch, p, i;
	float acc[CN * 2];

	(void)c;
	out_ch = (in->ch >= 2 || n->conv_ch == 2) ? 2 : 1;
	bus_size(o, out_ch);
	bus_zero(o);
	if (n->parts == 0) {
		return;
	}
	n->fdl_at = (n->fdl_at + n->parts - 1) % n->parts;
	for (ch = 0; ch < out_ch; ch++) {
		int src = ch < in->ch ? ch : 0;
		int irc = ch < n->conv_ch ? ch : 0;
		float *slot = n->fdl + ((size_t)ch * n->parts + n->fdl_at) * CN * 2;

		memset(slot, 0, CN * 2 * sizeof(float));
		for (i = 0; i < Q; i++) {
			slot[2 * i] = bus_ch(in, src)[i];
		}
		fft(slot, CN, false);
		memset(acc, 0, sizeof(acc));
		for (p = 0; p < n->parts; p++) {
			const float *X = n->fdl + ((size_t)ch * n->parts +
				(n->fdl_at + p) % n->parts) * CN * 2;
			const float *H = n->irf + ((size_t)irc * n->parts + p) *
				CN * 2;

			for (i = 0; i < CN; i++) {
				float xr = X[2 * i], xi = X[2 * i + 1];
				float hr = H[2 * i], hi = H[2 * i + 1];

				acc[2 * i] += xr * hr - xi * hi;
				acc[2 * i + 1] += xr * hi + xi * hr;
			}
		}
		fft(acc, CN, true);
		for (i = 0; i < Q; i++) {
			bus_ch(o, ch)[i] = acc[2 * i] / CN + n->ola[ch * Q + i];
			n->ola[ch * Q + i] = acc[2 * (i + Q)] / CN;
		}
	}
}

/* --- a script node and a media element source ------------------------ */

static void k_script(struct wa_ctx *c, struct node *n)
{
	struct bus *in = &n->inb[0], *o = &n->out[0];
	int ch, i;

	(void)c;
	bus_size(o, n->r_ch_out > 0 ? n->r_ch_out : 1);
	bus_zero(o);
	if (n->rin == NULL) {
		return;
	}
	/* what came in, for the page's handler; the oldest goes when it
	 * falls behind */
	if (n->in_w - n->in_r + Q > (uint32_t)n->r_len) {
		n->in_r = n->in_w + Q - (uint32_t)n->r_len;
	}
	for (i = 0; i < Q; i++) {
		uint32_t at = n->in_w % (uint32_t)n->r_len;

		for (ch = 0; ch < n->r_ch_in; ch++) {
			n->rin[(size_t)ch * n->r_len + at] =
				ch < in->ch ? bus_ch(in, ch)[i] : 0;
		}
		n->in_w++;
	}
	/* what its handler gave, a block behind */
	for (i = 0; i < Q && n->out_r < n->out_w; i++) {
		uint32_t at = n->out_r % (uint32_t)n->r_len;

		for (ch = 0; ch < n->r_ch_out; ch++) {
			bus_ch(o, ch)[i] = n->rout[(size_t)ch * n->r_len + at];
		}
		n->out_r++;
	}
}

static void k_media(struct wa_ctx *c, struct node *n)
{
	struct bus *o = &n->out[0];
	int ch, i;

	(void)c;
	bus_size(o, 2);
	bus_zero(o);
	if (n->rout == NULL) {
		return;
	}
	for (i = 0; i < Q && n->out_r < n->out_w; i++) {
		uint32_t at = n->out_r % (uint32_t)n->r_len;

		for (ch = 0; ch < 2; ch++) {
			bus_ch(o, ch)[i] = n->rout[(size_t)ch * n->r_len + at];
		}
		n->out_r++;
	}
}

/* --- an AudioWorkletNode ---------------------------------------------- */

/* its process() through the worklet scope's hooks, with each input as
 * mixed (none for an input nothing is connected to), each output zeroed
 * at its channel count, and each parameter's values for the quantum (one
 * value when they do not change in it, as AudioWorkletProcessor's
 * parameters have it) */
static void k_worklet(struct wa_ctx *c, struct node *n)
{
	int in_ch[WA_MAX_CHANNELS], out_ch[WA_MAX_CHANNELS];
	float *in[WA_MAX_CHANNELS * 4], *out[WA_MAX_CHANNELS * 4];
	int plen[64];
	float *pv[64];
	struct wa_worklet_io io;
	int i, k, ni = 0, no = 0;

	for (i = 0; i < n->n_out; i++) {
		int ch = n->out_ch != NULL ? n->out_ch[i] : 0;

		if (ch <= 0) {
			ch = n->n_in > 0 && n->in[0].n > 0 ? n->inb[0].ch : 1;
		}
		bus_size(&n->out[i], ch);
		bus_zero(&n->out[i]);
	}
	if (n->proc == NULL || n->proc_done || c->wk == NULL) {
		return;
	}
	for (i = 0; i < n->n_in && i < WA_MAX_CHANNELS; i++) {
		in_ch[i] = n->in[i].n > 0 ? n->inb[i].ch : 0;
		for (k = 0; k < in_ch[i] && ni < WA_MAX_CHANNELS * 4; k++) {
			in[ni++] = bus_ch(&n->inb[i], k);
		}
	}
	for (i = 0; i < n->n_out && i < WA_MAX_CHANNELS; i++) {
		out_ch[i] = n->out[i].ch;
		for (k = 0; k < out_ch[i] && no < WA_MAX_CHANNELS * 4; k++) {
			out[no++] = bus_ch(&n->out[i], k);
		}
	}
	for (i = 0; i < n->n_p && i < 64; i++) {
		plen[i] = n->p[i].varies ? Q : 1;
		pv[i] = n->p[i].buf;
	}
	io.n_in = n->n_in < WA_MAX_CHANNELS ? n->n_in : WA_MAX_CHANNELS;
	io.in_ch = in_ch;
	io.in = in;
	io.n_out = n->n_out < WA_MAX_CHANNELS ? n->n_out : WA_MAX_CHANNELS;
	io.out_ch = out_ch;
	io.out = out;
	io.n_params = n->n_p < 64 ? n->n_p : 64;
	io.param_len = plen;
	io.param = pv;
	if (!c->wk->process(c->wk_scope, n->proc, &io)) {
		/* no longer active: once nothing comes in, it is not called
		 * again */
		bool fed = false;

		for (i = 0; i < n->n_in; i++) {
			fed |= n->in[i].n > 0;
		}
		if (!fed) {
			n->proc_done = true;
		}
	}
}

/* --- processing ---------------------------------------------------- */

static void process(struct wa_ctx *c, struct node *n)
{
	int i;

	if (n->done_q == c->q || n->visiting) {
		/* done, or met again on a cycle: what it gave last time */
		return;
	}
	n->visiting = true;
	if (n->type == WA_DELAY) {
		param_compute(c, &n->p[0]);
		if (delay_reads_first(c, n)) {
			delay_read(c, n, n->ring_ch > 0 ? n->ring_ch : 1);
			n->done_q = c->q;
			n->visiting = false;
			mix_input(c, n, 0, 0, false);
			if (delay_write(n)) {
				n->ring_w = (n->ring_w + Q) % n->ring_len;
			}
			return;
		}
		mix_input(c, n, 0, 0, false);
		k_delay(c, n);
		n->visiting = false;
		n->done_q = c->q;
		return;
	}
	switch (n->type) {
	case WA_STEREO_PANNER:
	case WA_PANNER:
	case WA_CONVOLVER:
		mix_input(c, n, 0, 0, false);
		break;
	case WA_SPLITTER:
		mix_input(c, n, 0, n->n_out, true);
		break;
	case WA_MERGER:
		for (i = 0; i < n->n_in; i++) {
			mix_input(c, n, i, 1, true);
		}
		break;
	case WA_DESTINATION:
		mix_input(c, n, 0, c->channels, true);
		break;
	default:
		for (i = 0; i < n->n_in; i++) {
			mix_input(c, n, i, 0, false);
		}
		break;
	}
	for (i = 0; i < n->n_p; i++) {
		param_compute(c, &n->p[i]);
	}
	switch (n->type) {
	case WA_DESTINATION:
		bus_size(&n->out[0], n->inb[0].ch);
		memcpy(n->out[0].d, n->inb[0].d,
		       (size_t)n->inb[0].ch * Q * sizeof(float));
		break;
	case WA_GAIN: k_gain(c, n); break;
	case WA_BUFFER_SOURCE: k_buffer_source(c, n); break;
	case WA_OSCILLATOR: k_oscillator(c, n); break;
	case WA_CONSTANT_SOURCE: k_constant(c, n); break;
	case WA_BIQUAD: k_biquad(c, n); break;
	case WA_IIR: k_iir(c, n); break;
	case WA_STEREO_PANNER: k_stereo_panner(c, n); break;
	case WA_PANNER: k_panner(c, n); break;
	case WA_WAVESHAPER: k_waveshaper(c, n); break;
	case WA_COMPRESSOR: k_compressor(c, n); break;
	case WA_ANALYSER: k_analyser(c, n); break;
	case WA_CONVOLVER: k_convolver(c, n); break;
	case WA_SCRIPT: k_script(c, n); break;
	case WA_MEDIA_SOURCE: k_media(c, n); break;
	case WA_WORKLET: k_worklet(c, n); break;
	case WA_SPLITTER:
		for (i = 0; i < n->n_out; i++) {
			bus_size(&n->out[i], 1);
			if (i < n->inb[0].ch) {
				memcpy(n->out[i].d, bus_ch(&n->inb[0], i),
				       Q * sizeof(float));
			} else {
				bus_zero(&n->out[i]);
			}
		}
		break;
	case WA_MERGER:
		bus_size(&n->out[0], n->n_in);
		for (i = 0; i < n->n_in; i++) {
			memcpy(bus_ch(&n->out[0], i), n->inb[i].d,
			       Q * sizeof(float));
		}
		break;
	default:
		bus_size(&n->out[0], 1);
		bus_zero(&n->out[0]);
		break;
	}
	n->visiting = false;
	n->done_q = c->q;
}

static void render_quantum(struct wa_ctx *c, float *const *out)
{
	struct node *d = c->nodes[1];
	int i, ch;

	c->q++;
	if (c->wk != NULL) {
		c->wk->begin(c->wk_scope, c->frame, (double)c->frame / c->rate);
	}
	c->listener->done_q = 0;
	for (i = 0; i < c->listener->n_p; i++) {
		param_compute(c, &c->listener->p[i]);
	}
	process(c, d);
	/* nodes nothing pulls that must run: analysers and scripts, and
	 * scheduled sources, whose ended events must come */
	for (i = 2; i < c->n_nodes; i++) {
		struct node *n = c->nodes[i];

		if (n != NULL && n->done_q != c->q &&
		    (n->type == WA_ANALYSER || n->type == WA_SCRIPT ||
		     n->type == WA_WORKLET ||
		     ((n->type == WA_BUFFER_SOURCE ||
		       n->type == WA_OSCILLATOR ||
		       n->type == WA_CONSTANT_SOURCE) && n->sched == 2))) {
			process(c, n);
		}
	}
	for (ch = 0; ch < c->channels; ch++) {
		if (ch < d->out[0].ch) {
			memcpy(out[ch], bus_ch(&d->out[0], ch), Q * sizeof(float));
		} else {
			memset(out[ch], 0, Q * sizeof(float));
		}
	}
	c->frame += Q;
	if (c->wk != NULL) {
		c->wk->end(c->wk_scope);
	}
	/* nodes the page let go of that have nothing left to say */
	for (i = 2; i < c->n_nodes; i++) {
		struct node *n = c->nodes[i];

		if (n != NULL && n->released &&
		    (n->sched == 3 || n->sched == 0) &&
		    n->type != WA_SCRIPT && n->type != WA_MEDIA_SOURCE &&
		    n->type != WA_WORKLET) {
			bool sourcey = n->type == WA_BUFFER_SOURCE ||
				n->type == WA_OSCILLATOR ||
				n->type == WA_CONSTANT_SOURCE;

			if (sourcey || n->in == NULL || n->in[0].n == 0) {
				int j, k, m;

				/* take it out of every input and parameter */
				for (j = 1; j < c->n_nodes; j++) {
					struct node *x = c->nodes[j];

					if (x == NULL) continue;
					for (k = 0; k < x->n_in; k++) {
						for (m = 0; m < x->in[k].n; m++) {
							if (x->in[k].c[m].node == n->id) {
								x->in[k].c[m] =
									x->in[k].c[--x->in[k].n];
								m--;
							}
						}
					}
					for (k = 0; k < x->n_p; k++) {
						for (m = 0; m < x->p[k].n_in; m++) {
							if (x->p[k].in[m].node == n->id) {
								x->p[k].in[m] =
									x->p[k].in[--x->p[k].n_in];
								m--;
							}
						}
					}
				}
				c->nodes[i] = NULL;
				node_free(n);
			}
		}
	}
}

/* --- the render thread ---------------------------------------------- */

#define AHEAD_FRAMES 2048	/* rendered ahead of what is heard, 43 ms */

static bool render_some(struct wa_ctx *c)
{
	float l[Q], r[Q];
	float *out[2] = { l, r };
	int i;
	bool did = false;
	int guard;

	for (guard = 0; guard < 8; guard++) {
		int room;

		if (aout_voice_queued(c->voice) >= AHEAD_FRAMES) {
			break;
		}
		room = aout_voice_room(c->voice, (int)c->rate);
		if (room < Q) {
			break;
		}
		media_lock(&c->lock);
		if (!c->running) {
			media_unlock(&c->lock);
			break;
		}
		if (c->channels == 1) {
			out[1] = l;
		}
		render_quantum(c, out);
		media_unlock(&c->lock);
		for (i = 0; i < Q; i++) {
			float a = l[i] * 32767.0f, b = r[i] * 32767.0f;

			c->mix[2 * i] = (int16_t)(a > 32767 ? 32767 :
						  (a < -32768 ? -32768 : a));
			c->mix[2 * i + 1] = (int16_t)(b > 32767 ? 32767 :
						      (b < -32768 ? -32768 : b));
		}
		aout_voice_push(c->voice, c->mix, Q, (int)c->rate);
		did = true;
	}
	return did;
}

#ifdef __vita__
static int wa_thread(SceSize args, void *argp)
#else
static void *wa_thread(void *argp)
#endif
{
#ifdef __vita__
	(void)args;
#endif
	(void)argp;
	for (;;) {
		struct wa_ctx *c;
		bool any = false;

		media_lock(&live_lock);
		for (c = live; c != NULL; c = c->next) {
			if (c->voice != NULL) {
				any |= render_some(c);
			}
		}
		media_unlock(&live_lock);
		if (!any) {
#ifdef __vita__
			sceKernelDelayThread(3000);
#else
			usleep(3000);
#endif
		}
	}
#ifdef __vita__
	return 0;
#else
	return NULL;
#endif
}

static bool start_thread(void)
{
	if (thread_on) {
		return true;
	}
	media_mutex_init(&live_lock, "vitasurf_webaudio");
#ifdef __vita__
	{
		/* above the media thread: what it renders is heard at once;
		 * an AudioWorklet's processors run on it, in QuickJS */
		SceUID thid = sceKernelCreateThread("vitasurf_webaudio",
						    wa_thread, 0x10000100 - 5,
						    512 * 1024, 0,
						    SCE_KERNEL_CPU_MASK_USER_1 |
						    SCE_KERNEL_CPU_MASK_USER_2,
						    NULL);

		if (thid < 0 || sceKernelStartThread(thid, 0, NULL) < 0) {
			vita_log("webaudio: no render thread (0x%08x)",
				 (unsigned int)thid);
			return false;
		}
	}
#else
	{
		pthread_t t;
		pthread_attr_t attr;

		pthread_attr_init(&attr);
		pthread_attr_setstacksize(&attr, 1024 * 1024);
		pthread_attr_setdetachstate(&attr, PTHREAD_CREATE_DETACHED);
		if (pthread_create(&t, &attr, wa_thread, NULL) != 0) {
			pthread_attr_destroy(&attr);
			return false;
		}
		pthread_attr_destroy(&attr);
	}
#endif
	thread_on = true;
	return true;
}

/* --- the context's interface --------------------------------------------- */

static int add_node(struct wa_ctx *c, struct node *n)
{
	int i;

	for (i = 2; i < c->n_nodes; i++) {
		if (c->nodes[i] == NULL) {
			break;
		}
	}
	if (i >= c->n_nodes) {
		int nn = c->n_nodes * 2;
		struct node **g = realloc(c->nodes, (size_t)nn * sizeof(*g));

		if (g == NULL) {
			return 0;
		}
		memset(g + c->n_nodes, 0, (size_t)(nn - c->n_nodes) * sizeof(*g));
		c->nodes = g;
		i = c->n_nodes;
		c->n_nodes = nn;
	}
	c->nodes[i] = n;
	n->id = i;
	return i;
}

static struct node *make_node(enum wa_type type, int inputs, int outputs,
			      int channels)
{
	struct node *n = calloc(1, sizeof(*n));
	int i;

	if (n == NULL) {
		return NULL;
	}
	n->type = type;
	n->n_in = inputs;
	n->n_out = outputs;
	n->in = calloc((size_t)(inputs > 0 ? inputs : 1), sizeof(*n->in));
	n->inb = calloc((size_t)(inputs > 0 ? inputs : 1), sizeof(*n->inb));
	n->out = calloc((size_t)(outputs > 0 ? outputs : 1), sizeof(*n->out));
	if (n->in == NULL || n->inb == NULL || n->out == NULL) {
		node_free(n);
		return NULL;
	}
	for (i = 0; i < (inputs > 0 ? inputs : 1); i++) {
		bus_size(&n->inb[i], 1);
		bus_zero(&n->inb[i]);
	}
	for (i = 0; i < (outputs > 0 ? outputs : 1); i++) {
		bus_size(&n->out[i], 1);
		bus_zero(&n->out[i]);
	}
	n->ch_count = channels > 0 ? channels : 2;
	n->start = n->stop = 1e300;
	n->duration = -1;
	n->ref_dist = 1;
	n->max_dist = 10000;
	n->rolloff = 1;
	n->cone_in = n->cone_out = 360;
	n->dist_model = 1;
	n->fft_size = 2048;
	n->min_db = -100;
	n->max_db = -30;
	n->smoothing = 0.8;
	n->normalize = true;
	return n;
}

struct wa_ctx *wa_ctx_new(float rate, bool offline, int channels,
			  uint32_t length)
{
	struct wa_ctx *c = calloc(1, sizeof(*c));
	struct node *d, *l;
	int i;

	if (c == NULL) {
		return NULL;
	}
	media_mutex_init(&c->lock, "vitasurf_wactx");
	c->rate = rate > 0 ? rate : AOUT_RATE;
	c->offline = offline;
	c->channels = channels > 0 ? channels : 2;
	c->length = length;
	c->n_nodes = 64;
	c->nodes = calloc((size_t)c->n_nodes, sizeof(*c->nodes));
	d = make_node(WA_DESTINATION, 1, 1, c->channels);
	l = make_node(WA_DESTINATION, 0, 1, 1);
	if (c->nodes == NULL || d == NULL || l == NULL) {
		free(c->nodes);
		if (d) node_free(d);
		if (l) node_free(l);
		free(c);
		return NULL;
	}
	d->ch_mode = 2;
	d->id = 1;
	c->nodes[1] = d;
	/* the listener: position, forward, up */
	c->listener = l;
	l->p = calloc(9, sizeof(*l->p));
	if (l->p == NULL) {
		wa_ctx_free(c);
		return NULL;
	}
	l->n_p = 9;
	for (i = 0; i < 9; i++) {
		float def = (i == 5) ? -1.0f : (i == 7 ? 1.0f : 0.0f);

		param_init(&l->p[i], def, -3.4028235e38f, 3.4028235e38f, true);
	}
	c->listener = l;
	if (offline) {
		c->hold = malloc(sizeof(float[WA_MAX_CHANNELS][Q]));
		if (c->hold == NULL) {
			wa_ctx_free(c);
			return NULL;
		}
	} else {
		if (!start_thread()) {
			wa_ctx_free(c);
			return NULL;
		}
		c->voice = aout_voice_new();
		if (c->voice == NULL) {
			vita_log("webaudio: no voice free in the mixer");
		} else {
			aout_voice_pause(c->voice, false);
		}
		media_lock(&live_lock);
		c->next = live;
		live = c;
		media_unlock(&live_lock);
	}
	return c;
}

void wa_ctx_free(struct wa_ctx *c)
{
	struct wa_ctx **pp;
	int i;

	if (c == NULL) {
		return;
	}
	if (!c->offline && thread_on) {
		media_lock(&live_lock);
		for (pp = &live; *pp != NULL; pp = &(*pp)->next) {
			if (*pp == c) {
				*pp = c->next;
				break;
			}
		}
		media_unlock(&live_lock);
	}
	aout_voice_free(c->voice);
	for (i = 0; i < c->n_nodes; i++) {
		if (c->nodes[i] != NULL) {
			node_free(c->nodes[i]);
		}
	}
	if (c->listener != NULL) {
		node_free(c->listener);
	}
	free(c->nodes);
	free(c->hold);
	media_mutex_destroy(&c->lock);
	free(c);
}

void wa_ctx_run(struct wa_ctx *c, bool running)
{
	media_lock(&c->lock);
	c->running = running;
	media_unlock(&c->lock);
	if (c->voice != NULL) {
		aout_voice_pause(c->voice, !running);
	}
}

double wa_ctx_time(struct wa_ctx *c)
{
	double t;

	media_lock(&c->lock);
	t = (double)c->frame / c->rate;
	media_unlock(&c->lock);
	return t;
}

double wa_ctx_latency(struct wa_ctx *c)
{
	if (c->voice == NULL) {
		return 0;
	}
	return (double)aout_voice_queued(c->voice) / AOUT_RATE + 0.0213;
}

int wa_node_new(struct wa_ctx *c, enum wa_type type, int inputs, int outputs,
		int channels)
{
	struct node *n = make_node(type, inputs, outputs, channels);
	int id, i;

	if (n == NULL) {
		return 0;
	}
	/* the parameters each kind has, in the specification's order;
	 * their ranges and defaults come from the prelude */
	switch (type) {
	case WA_GAIN: n->n_p = 1; break;
	case WA_BUFFER_SOURCE: n->n_p = 2; break;	/* playbackRate detune */
	case WA_OSCILLATOR: n->n_p = 2; break;		/* frequency detune */
	case WA_CONSTANT_SOURCE: n->n_p = 1; break;	/* offset */
	case WA_BIQUAD: n->n_p = 4; break;		/* frequency detune Q gain */
	case WA_DELAY: n->n_p = 1; break;		/* delayTime */
	case WA_STEREO_PANNER: n->n_p = 1; break;	/* pan */
	case WA_PANNER: n->n_p = 6; break;		/* position, orientation */
	case WA_COMPRESSOR: n->n_p = 5; break;		/* threshold knee ratio attack release */
	default: n->n_p = 0; break;
	}
	if (n->n_p > 0) {
		n->p = calloc((size_t)n->n_p, sizeof(*n->p));
		if (n->p == NULL) {
			node_free(n);
			return 0;
		}
	}
	for (i = 0; i < n->n_p; i++) {
		param_init(&n->p[i], 0, -3.4028235e38f, 3.4028235e38f, true);
	}
	if (type == WA_DELAY) {
		n->max_delay = 1;
		n->ring_len = (int)c->rate + 2 * Q + 4;
	}
	if (type == WA_ANALYSER) {
		n->aring_len = 32768;
		n->aring = calloc((size_t)n->aring_len, sizeof(float));
		n->smooth = calloc(16384, sizeof(float));
		if (n->aring == NULL || n->smooth == NULL) {
			node_free(n);
			return 0;
		}
	}
	media_lock(&c->lock);
	id = add_node(c, n);
	media_unlock(&c->lock);
	if (id == 0) {
		node_free(n);
	}
	return id;
}

void wa_node_release(struct wa_ctx *c, int id)
{
	struct node *n;

	media_lock(&c->lock);
	n = node_of(c, id);
	if (n != NULL && id > 1) {
		n->released = true;
		if (c->offline || !c->running) {
			/* nothing renders to let it go: it goes when the
			 * context does */
		}
	}
	media_unlock(&c->lock);
}

static bool add_conn(struct conn **list, int *n, int *cap, int node,
		     int output)
{
	int i;

	for (i = 0; i < *n; i++) {
		if ((*list)[i].node == node && (*list)[i].output == output) {
			return true;
		}
	}
	if (*n >= *cap) {
		int nc = *cap ? *cap * 2 : 4;
		struct conn *g = realloc(*list, (size_t)nc * sizeof(*g));

		if (g == NULL) {
			return false;
		}
		*list = g;
		*cap = nc;
	}
	(*list)[*n].node = node;
	(*list)[*n].output = output;
	(*n)++;
	return true;
}

int wa_connect(struct wa_ctx *c, int from, int output, int to, int input)
{
	struct node *a, *b;
	int ok = 0;

	media_lock(&c->lock);
	a = node_of(c, from);
	b = node_of(c, to);
	if (a != NULL && b != NULL && output >= 0 && output < a->n_out &&
	    input >= 0 && input < b->n_in) {
		ok = add_conn(&b->in[input].c, &b->in[input].n,
			      &b->in[input].cap, from, output);
	}
	media_unlock(&c->lock);
	return ok;
}

int wa_connect_param(struct wa_ctx *c, int from, int output, int to,
		     int param)
{
	struct node *a, *b;
	int ok = 0;

	media_lock(&c->lock);
	a = node_of(c, from);
	b = to == -1 ? c->listener : node_of(c, to);
	if (a != NULL && b != NULL && output >= 0 && output < a->n_out &&
	    param >= 0 && param < b->n_p) {
		ok = add_conn(&b->p[param].in, &b->p[param].n_in,
			      &b->p[param].cap_in, from, output);
	}
	media_unlock(&c->lock);
	return ok;
}

static void drop_conns(struct conn *list, int *n, int from, int output)
{
	int i;

	for (i = 0; i < *n; i++) {
		if (list[i].node == from &&
		    (output < 0 || list[i].output == output)) {
			list[i] = list[--*n];
			i--;
		}
	}
}

void wa_disconnect(struct wa_ctx *c, int from, int output, int to,
		   int input, int param)
{
	int j, k;

	media_lock(&c->lock);
	for (j = 1; j < c->n_nodes; j++) {
		struct node *x = c->nodes[j];

		if (x == NULL || (to != 0 && j != to)) {
			continue;
		}
		if (param < 0) {
			for (k = 0; k < x->n_in; k++) {
				if (input < 0 || k == input) {
					drop_conns(x->in[k].c, &x->in[k].n, from,
						   output);
				}
			}
		}
		if (param >= 0 || to == 0) {
			for (k = 0; k < x->n_p; k++) {
				if (param < 0 || k == param) {
					drop_conns(x->p[k].in, &x->p[k].n_in,
						   from, output);
				}
			}
		}
	}
	if (to == 0 || to == -1) {
		for (k = 0; k < c->listener->n_p; k++) {
			if (param < 0 || to == -1) {
				drop_conns(c->listener->p[k].in,
					   &c->listener->p[k].n_in, from, output);
			}
		}
	}
	media_unlock(&c->lock);
}

void wa_node_channels(struct wa_ctx *c, int id, int count, int mode,
		      int interp)
{
	struct node *n;

	media_lock(&c->lock);
	n = node_of(c, id);
	if (n != NULL) {
		n->ch_count = count;
		n->ch_mode = mode;
		n->ch_interp = interp;
	}
	media_unlock(&c->lock);
}

static struct param *param_of(struct wa_ctx *c, int node, int param)
{
	struct node *n = node == -1 ? c->listener : node_of(c, node);

	if (n == NULL || param < 0 || param >= n->n_p) {
		return NULL;
	}
	return &n->p[param];
}

void wa_param_range(struct wa_ctx *c, int node, int param, float def,
		    float lo, float hi, bool arate)
{
	struct param *p;

	media_lock(&c->lock);
	p = param_of(c, node, param);
	if (p != NULL) {
		p->def = def;
		p->value = p->intrinsic = p->last = def;
		p->lo = lo;
		p->hi = hi;
		p->arate = arate;
	}
	media_unlock(&c->lock);
}

void wa_param_rate(struct wa_ctx *c, int node, int param, bool arate)
{
	struct param *p;

	media_lock(&c->lock);
	p = param_of(c, node, param);
	if (p != NULL) {
		p->arate = arate;
	}
	media_unlock(&c->lock);
}

/* the last event begun, worked out again after the list changed */
static void param_resync(struct wa_ctx *c, struct param *p)
{
	double now = (double)c->frame / c->rate;

	p->k = -1;
	while (p->k + 1 < p->n_ev && p->ev[p->k + 1].time < now) {
		p->k++;
	}
}

void wa_param_event(struct wa_ctx *c, int node, int param,
		    enum wa_event type, double time, float value,
		    double tau, const float *curve, int curve_n)
{
	struct param *p;
	struct event e;
	int i, at;

	media_lock(&c->lock);
	p = param_of(c, node, param);
	if (p == NULL) {
		media_unlock(&c->lock);
		return;
	}
	if (type == WA_EV_CANCEL || type == WA_EV_CANCEL_HOLD) {
		float hold = p->last;

		if (type == WA_EV_CANCEL_HOLD) {
			/* the value it would have had then, held */
			struct param copy = *p;

			copy.ev = p->ev;
			hold = timeline_at(&copy, time);
		}
		for (i = 0; i < p->n_ev; i++) {
			if (p->ev[i].time >= time ||
			    (type == WA_EV_CANCEL_HOLD &&
			     (p->ev[i].type == WA_EV_TARGET ||
			      p->ev[i].type == WA_EV_CURVE) &&
			     p->ev[i].time < time && i == p->n_ev - 1 &&
			     false)) {
				free(p->ev[i].curve);
				memmove(p->ev + i, p->ev + i + 1,
					(size_t)(p->n_ev - i - 1) * sizeof(e));
				p->n_ev--;
				i--;
			}
		}
		if (type == WA_EV_CANCEL_HOLD) {
			type = WA_EV_SET;
			value = hold;
		} else {
			param_resync(c, p);
			media_unlock(&c->lock);
			return;
		}
	}
	memset(&e, 0, sizeof(e));
	e.type = type;
	e.time = time;
	e.value = value;
	e.tau = tau;
	e.t0 = (double)c->frame / c->rate;
	e.v0 = p->last;
	if (type == WA_EV_SET && time <= e.t0) {
		/* the value attribute's setter: read back at once */
		p->value = clampf(value, p->lo, p->hi);
	}
	if (type == WA_EV_CURVE && curve_n > 0) {
		e.curve = floats_new(1, (size_t)curve_n);
		if (e.curve == NULL) {
			media_unlock(&c->lock);
			return;
		}
		memcpy(e.curve, curve, (size_t)curve_n * sizeof(float));
		e.curve_n = curve_n;
	}
	if (p->n_ev >= p->cap_ev) {
		int nc = p->cap_ev ? p->cap_ev * 2 : 8;
		struct event *g = realloc(p->ev, (size_t)nc * sizeof(*g));

		if (g == NULL) {
			free(e.curve);
			media_unlock(&c->lock);
			return;
		}
		p->ev = g;
		p->cap_ev = nc;
	}
	/* after the events at the same time, before those after */
	for (at = p->n_ev; at > 0 && p->ev[at - 1].time > time; at--) {
	}
	/* one of the same kind at the same time is replaced */
	if (at > 0 && p->ev[at - 1].time == time &&
	    p->ev[at - 1].type == (int)type && type != WA_EV_CURVE) {
		p->ev[at - 1] = e;
	} else {
		memmove(p->ev + at + 1, p->ev + at,
			(size_t)(p->n_ev - at) * sizeof(e));
		p->ev[at] = e;
		p->n_ev++;
	}
	param_resync(c, p);
	media_unlock(&c->lock);
}

float wa_param_value(struct wa_ctx *c, int node, int param)
{
	struct param *p;
	float v = 0;

	media_lock(&c->lock);
	p = param_of(c, node, param);
	if (p != NULL) {
		v = p->value;
	}
	media_unlock(&c->lock);
	return v;
}

void wa_node_set(struct wa_ctx *c, int id, int what, double v)
{
	struct node *n;

	media_lock(&c->lock);
	n = node_of(c, id);
	if (n == NULL) {
		media_unlock(&c->lock);
		return;
	}
	switch (what) {
	case 1: n->loop = v != 0; break;
	case 2: n->loop_start = v; break;
	case 3: n->loop_end = v; break;
	case 4:
		n->wave = (int)v;
		if (n->wave < 4) {
			n->wt = std_table(n->wave);
		}
		break;
	case 5:
		n->ftype = (int)v;
		break;
	case 6: /* the delay's maximum */
		n->max_delay = v;
		n->ring_len = (int)(v * c->rate) + 2 * Q + 4;
		free(n->ring);
		n->ring = NULL;
		n->ring_ch = 0;
		n->ring_w = 0;
		break;
	case 7: n->pan_model = (int)v; break;
	case 8: n->dist_model = (int)v; break;
	case 9: n->ref_dist = v; break;
	case 10: n->max_dist = v; break;
	case 11: n->rolloff = v; break;
	case 12: n->cone_in = v; break;
	case 13: n->cone_out = v; break;
	case 14: n->cone_gain = v; break;
	case 15:
		n->fft_size = (int)v;
		memset(n->smooth, 0, 16384 * sizeof(float));
		break;
	case 16: n->min_db = v; break;
	case 17: n->max_db = v; break;
	case 18: n->smoothing = v; break;
	case 19:
		n->normalize = v != 0;
		break;
	case 20: /* a script node's output channels, before it runs */
		if (n->rout == NULL) {
			n->r_ch_out = (int)v;
		}
		break;
	default:
		break;
	}
	media_unlock(&c->lock);
}

void wa_node_data(struct wa_ctx *c, int id, int what,
		  const float *const *chs, int n_ch, uint32_t len, float rate)
{
	struct node *n;
	struct wa_buf *b = NULL;

	if (what == 0 || what == 3) {
		b = n_ch > 0 ? buf_make(chs, n_ch, len, rate) : NULL;
	}
	media_lock(&c->lock);
	n = node_of(c, id);
	if (n == NULL) {
		media_unlock(&c->lock);
		buf_unref(b);
		return;
	}
	switch (what) {
	case 0: /* a buffer source's buffer */
		buf_unref(n->buf);
		n->buf = b;
		b = NULL;
		break;
	case 1: /* a wave shaper's curve */
		free(n->curve);
		n->curve = NULL;
		n->curve_n = 0;
		if (n_ch > 0 && len > 0) {
			n->curve = floats_new(1, len);
			if (n->curve != NULL) {
				memcpy(n->curve, chs[0], (size_t)len * sizeof(float));
				n->curve_n = (int)len;
			}
		}
		break;
	case 2: /* a periodic wave: real and imaginary parts; rate < 0
		 * for disableNormalization */
		if (n_ch >= 2) {
			struct wavetable *w = wt_build(chs[0], chs[1], (int)len,
						       rate >= 0);

			if (w != NULL) {
				free(n->own_wt);
				n->own_wt = w;
				n->wt = w;
				n->wave = 4;
			}
		}
		break;
	case 3: /* a convolver's impulse response */
		buf_unref(n->ir);
		n->ir = b;
		b = NULL;
		conv_prepare(c, n);
		break;
	case 4: { /* an IIR filter's feedforward (0) and feedback (1) */
		int i;

		n->n_ff = (int)rate;
		n->n_fb = (int)len - n->n_ff;
		if (n->n_ff > 20) n->n_ff = 20;
		if (n->n_fb > 20) n->n_fb = 20;
		for (i = 0; i < n->n_ff; i++) n->ff[i] = chs[0][i];
		for (i = 0; i < n->n_fb; i++) n->fb[i] = chs[1][i];
		break;
	}
	default:
		break;
	}
	media_unlock(&c->lock);
	buf_unref(b);
}

void wa_node_start(struct wa_ctx *c, int id, double when, double offset,
		   double duration)
{
	struct node *n;

	media_lock(&c->lock);
	n = node_of(c, id);
	if (n != NULL && n->sched == 0) {
		double now = (double)c->frame / c->rate;

		n->sched = 1;
		n->start = when > now ? when : now;
		n->offset = offset;
		n->duration = duration;
		if (n->buf != NULL) {
			double off = offset;

			if (n->loop && n->loop_end > n->loop_start && off >= n->loop_end) {
				off = n->loop_start;
			}
			n->pos = off * n->buf->rate;
		}
		if (n->stop < n->start) {
			n->stop = n->start;
		}
	}
	media_unlock(&c->lock);
}

void wa_node_stop(struct wa_ctx *c, int id, double when)
{
	struct node *n;

	media_lock(&c->lock);
	n = node_of(c, id);
	if (n != NULL && n->sched != 0 && n->sched != 3) {
		double now = (double)c->frame / c->rate;

		n->stop = when > now ? when : now;
	}
	media_unlock(&c->lock);
}

int wa_ended(struct wa_ctx *c, int *nodes, int max)
{
	int n;

	media_lock(&c->lock);
	n = c->n_ended < max ? c->n_ended : max;
	memcpy(nodes, c->ended, (size_t)n * sizeof(int));
	memmove(c->ended, c->ended + n, (size_t)(c->n_ended - n) * sizeof(int));
	c->n_ended -= n;
	media_unlock(&c->lock);
	return n;
}

void wa_frequency_response(struct wa_ctx *c, int id, const float *freq,
			   float *mag, float *phase, int count)
{
	struct node *n;
	int i, k;

	media_lock(&c->lock);
	n = node_of(c, id);
	if (n == NULL) {
		media_unlock(&c->lock);
		return;
	}
	for (i = 0; i < count; i++) {
		double w, br = 0, bi = 0, ar = 0, ai = 0;

		if (!(freq[i] >= 0 && freq[i] <= c->rate / 2)) {
			mag[i] = NAN;
			phase[i] = NAN;
			continue;
		}
		w = 2 * M_PI * freq[i] / c->rate;
		if (n->type == WA_BIQUAD) {
			double co[5];

			biquad_coef(n->ftype, c->rate, n->p[0].value,
				    n->p[1].value, n->p[2].value, n->p[3].value,
				    co);
			br = co[0] + co[1] * cos(-w) + co[2] * cos(-2 * w);
			bi = co[1] * sin(-w) + co[2] * sin(-2 * w);
			ar = 1 + co[3] * cos(-w) + co[4] * cos(-2 * w);
			ai = co[3] * sin(-w) + co[4] * sin(-2 * w);
		} else {
			for (k = 0; k < n->n_ff; k++) {
				br += n->ff[k] * cos(-k * w);
				bi += n->ff[k] * sin(-k * w);
			}
			for (k = 0; k < n->n_fb; k++) {
				ar += n->fb[k] * cos(-k * w);
				ai += n->fb[k] * sin(-k * w);
			}
		}
		{
			double den = ar * ar + ai * ai;
			double hr = (br * ar + bi * ai) / den;
			double hi = (bi * ar - br * ai) / den;

			mag[i] = (float)sqrt(hr * hr + hi * hi);
			phase[i] = (float)atan2(hi, hr);
		}
	}
	media_unlock(&c->lock);
}

float wa_compressor_reduction(struct wa_ctx *c, int id)
{
	struct node *n;
	float r = 0;

	media_lock(&c->lock);
	n = node_of(c, id);
	if (n != NULL) {
		r = (float)n->reduction;
	}
	media_unlock(&c->lock);
	return r;
}

bool wa_render_offline(struct wa_ctx *c, float **out, uint32_t frames)
{
	float *chans[WA_MAX_CHANNELS];
	float (*tmp)[Q] = malloc(sizeof(float[WA_MAX_CHANNELS][Q]));
	uint32_t at = 0;
	int ch;

	if (tmp == NULL) {
		return false;
	}
	media_lock(&c->lock);
	for (ch = 0; ch < c->channels; ch++) {
		chans[ch] = tmp[ch];
	}
	/* a quantum is rendered whole; one cut short keeps its rest for
	 * the next call */
	while (at < frames) {
		uint32_t n;

		if (c->held == 0) {
			render_quantum(c, chans);
			for (ch = 0; ch < c->channels; ch++) {
				memcpy(c->hold[ch], tmp[ch], Q * sizeof(float));
			}
			c->held = Q;
		}
		n = frames - at < c->held ? frames - at : c->held;
		for (ch = 0; ch < c->channels; ch++) {
			memcpy(out[ch] + at, c->hold[ch] + (Q - c->held),
			       n * sizeof(float));
		}
		c->held -= n;
		at += n;
	}
	media_unlock(&c->lock);
	free(tmp);
	return true;
}

/* --- a script node's rings ------------------------------------------- */

int wa_script_take(struct wa_ctx *c, int id, float **in, int in_ch,
		   int frames)
{
	struct node *n;
	int ch, i, got = 0;

	media_lock(&c->lock);
	n = node_of(c, id);
	if (n == NULL) {
		media_unlock(&c->lock);
		return 0;
	}
	if (n->rin == NULL) {
		/* rings of eight blocks: what came in, what goes out */
		n->r_len = frames * 8;
		n->r_ch_in = in_ch > 0 ? in_ch : 1;
		if (n->r_ch_out <= 0) {
			n->r_ch_out = n->ch_count > 0 ? n->ch_count : 2;
		}
		n->block = frames;
		n->rin = floats_new((size_t)n->r_ch_in, (size_t)n->r_len);
		n->rout = floats_new((size_t)n->r_ch_out, (size_t)n->r_len);
		/* two blocks of silence go out first, the handler's latency:
		 * the page's thread hands blocks over at its tick */
		n->out_w = 2u * (uint32_t)frames;
	}
	if (n->rin != NULL && n->in_w - n->in_r >= (uint32_t)frames) {
		for (i = 0; i < frames; i++) {
			uint32_t at = (n->in_r + (uint32_t)i) % (uint32_t)n->r_len;

			for (ch = 0; ch < in_ch && ch < n->r_ch_in; ch++) {
				in[ch][i] = n->rin[(size_t)ch * n->r_len + at];
			}
		}
		n->in_r += (uint32_t)frames;
		got = frames;
	}
	media_unlock(&c->lock);
	return got;
}

void wa_script_give(struct wa_ctx *c, int id, const float *const *out,
		    int out_ch, int frames)
{
	struct node *n;
	int ch, i;

	media_lock(&c->lock);
	n = node_of(c, id);
	if (n != NULL && n->rout != NULL &&
	    n->out_w - n->out_r + (uint32_t)frames <= (uint32_t)n->r_len) {
		for (i = 0; i < frames; i++) {
			uint32_t at = (n->out_w + (uint32_t)i) % (uint32_t)n->r_len;

			for (ch = 0; ch < n->r_ch_out; ch++) {
				n->rout[(size_t)ch * n->r_len + at] =
					ch < out_ch ? out[ch][i] : 0;
			}
		}
		n->out_w += (uint32_t)frames;
	}
	media_unlock(&c->lock);
}

/* --- a media element's sound ------------------------------------------- */

void wa_media_push(struct wa_ctx *c, int id, const int16_t *pcm, int frames,
		   int rate, float gain)
{
	struct node *n;
	double step = (double)rate / c->rate;
	int i;

	media_lock(&c->lock);
	n = node_of(c, id);
	if (n == NULL) {
		media_unlock(&c->lock);
		return;
	}
	if (n->rout == NULL) {
		n->r_len = (int)c->rate;	/* a second */
		n->r_ch_out = 2;
		n->rout = floats_new(2, (size_t)n->r_len);
		if (n->rout == NULL) {
			media_unlock(&c->lock);
			return;
		}
	}
	/* resampled, nearest by the step: the player's rate to the
	 * context's */
	for (;;) {
		int x = (int)n->mfrac;
		uint32_t at;

		if (x >= frames ||
		    n->out_w - n->out_r >= (uint32_t)n->r_len) {
			break;
		}
		at = n->out_w % (uint32_t)n->r_len;
		n->rout[at] = pcm[2 * x] * gain / 32768.0f;
		n->rout[(size_t)n->r_len + at] = pcm[2 * x + 1] * gain / 32768.0f;
		n->out_w++;
		n->mfrac += step;
	}
	n->mfrac -= frames;
	if (n->mfrac < 0) {
		n->mfrac = 0;
	}
	(void)i;
	media_unlock(&c->lock);
}

int wa_media_room(struct wa_ctx *c, int id, int rate)
{
	struct node *n;
	int room = 0;

	media_lock(&c->lock);
	n = node_of(c, id);
	if (n != NULL) {
		if (n->rout == NULL) {
			room = (int)c->rate / 2;
		} else {
			room = n->r_len - (int)(n->out_w - n->out_r);
		}
		room = (int)((double)room * rate / c->rate);
	}
	media_unlock(&c->lock);
	return room;
}

/* --- AudioWorklet ------------------------------------------------------- */

void wa_ctx_lock(struct wa_ctx *c)
{
	media_lock(&c->lock);
}

void wa_ctx_unlock(struct wa_ctx *c)
{
	media_unlock(&c->lock);
}

void wa_set_worklet(struct wa_ctx *c, const struct wa_worklet_hooks *h,
		    void *scope)
{
	media_lock(&c->lock);
	c->wk = h;
	c->wk_scope = scope;
	media_unlock(&c->lock);
}

bool wa_node_worklet(struct wa_ctx *c, int id, int params,
		     const int *out_ch, int n_out)
{
	struct node *n;
	struct param *p = NULL;
	int *oc = NULL, i;

	if (params > 0) {
		p = calloc((size_t)params, sizeof(*p));
		if (p == NULL) {
			return false;
		}
		for (i = 0; i < params; i++) {
			param_init(&p[i], 0, -3.4028235e38f, 3.4028235e38f, true);
		}
	}
	if (n_out > 0) {
		oc = malloc((size_t)n_out * sizeof(int));
		if (oc == NULL) {
			free(p);
			return false;
		}
		memcpy(oc, out_ch, (size_t)n_out * sizeof(int));
	}
	media_lock(&c->lock);
	n = node_of(c, id);
	if (n == NULL || n->type != WA_WORKLET || n->n_p != 0) {
		media_unlock(&c->lock);
		free(p);
		free(oc);
		return false;
	}
	n->p = p;
	n->n_p = params;
	n->out_ch = oc;
	media_unlock(&c->lock);
	return true;
}

void wa_node_processor(struct wa_ctx *c, int id, void *proc)
{
	struct node *n;

	media_lock(&c->lock);
	n = node_of(c, id);
	if (n != NULL && n->type == WA_WORKLET) {
		n->proc = proc;
		n->proc_done = false;
	}
	media_unlock(&c->lock);
}

/* --- decodeAudioData --------------------------------------------------- */

struct mem {
	const uint8_t *d;
	uint32_t len;
};

static int mem_read(void *ctx, int64_t off, void *buf, uint32_t len)
{
	struct mem *m = ctx;

	if (off < 0 || (uint64_t)off + len > m->len) {
		return MR_END;
	}
	memcpy(buf, m->d + off, len);
	return MR_OK;
}

/* what a file may come to, decoded and at the context's rate, a channel:
 * three minutes at 48 kHz, some 33 MB. A 1 MB MP3 of silence or of a low
 * bit rate decodes to hundreds, and the sound was decoded until malloc
 * failed. */
#define DECODE_MAX_FRAMES (180u * 48000)

/* the rates an AudioContext takes (Chrome's), and so what is resampled
 * from: a WAV file may say 1, and the sound at the context's rate is
 * then more than a 32-bit count of frames */
#define DECODE_RATE_MIN 3000
#define DECODE_RATE_MAX 768000

int wa_decode(const uint8_t *data, uint32_t len, float rate, float ***out,
	      uint32_t *frames, char *why, size_t why_len)
{
	struct mem m = { data, len };
	struct media_reader r = { mem_read, &m, (int64_t)len };
	struct demux *d;
	int track = -1, i, n_tr, src_rate = 0;
	const struct media_track_info *info = NULL;
	struct adec *a;
	int16_t *pcm;
	float *l = NULL, *rr = NULL;
	uint32_t got = 0, cap = 0;
	struct media_packet pkt;
	bool mono = false, big = false;

	d = demux_open(demux_sniff(data, len < DEMUX_SNIFF_BYTES ? len :
				   DEMUX_SNIFF_BYTES));
	if (d == NULL || demux_parse_header(d, &r) != MR_OK) {
		demux_close(d);
		snprintf(why, why_len, "Unable to decode audio data");
		return 0;
	}
	n_tr = demux_track_count(d);
	for (i = 0; i < n_tr; i++) {
		const struct media_track_info *t = demux_track(d, i);

		if (t != NULL && t->kind == MK_AUDIO) {
			track = i;
			info = t;
			break;
		}
	}
	if (info == NULL) {
		demux_close(d);
		snprintf(why, why_len, "Unable to decode audio data");
		return 0;
	}
	a = adec_open(info, demux_is_adts(d), why, why_len);
	pcm = malloc((size_t)ADEC_MAX_FRAMES * 4);
	if (a == NULL || pcm == NULL) {
		adec_close(a);
		free(pcm);
		demux_close(d);
		return 0;
	}
	mono = info->channels == 1;
	while (demux_next(d, track, &r, &pkt) == MR_OK) {
		int k, fr = 0;

		if (pkt.offset < 0 || (pkt.data == NULL &&
				       (uint64_t)pkt.offset + pkt.size > len)) {
			break;
		}
		if (demux_changed(d)) {
			/* a chain's next stream is not joined on */
			break;
		}
		k = adec_decode(a, pkt.data != NULL ? pkt.data :
				data + pkt.offset, pkt.size, pcm, &fr);
		k -= (int)pkt.end_trim;
		if (k <= 0) {
			continue;
		}
		/* what comes before the start is only for the decoder to
		 * settle in */
		if (pkt.pts_us < 0 && (info->codec == MC_OPUS ||
				       info->codec == MC_VORBIS)) {
			int64_t cut = (-pkt.pts_us * fr + 500000) / 1000000;

			if (cut >= k) {
				continue;
			}
			k -= (int)cut;
			memmove(pcm, pcm + 2 * cut, (size_t)k * 4);
		}
		src_rate = fr;
		if (fr < DECODE_RATE_MIN || fr > DECODE_RATE_MAX) {
			break;
		}
		if (got + (uint32_t)k > DECODE_MAX_FRAMES ||
		    ((double)got + k) * rate / fr > DECODE_MAX_FRAMES) {
			big = true;
			break;
		}
		if (got + (uint32_t)k > cap) {
			uint32_t nc = cap ? cap + cap / 2 : 65536;
			float *nl, *nr = NULL;

			while (nc < got + (uint32_t)k) nc *= 2;
			if (nc > DECODE_MAX_FRAMES) nc = DECODE_MAX_FRAMES;
			nl = realloc(l, nc * sizeof(float));
			if (nl != NULL) l = nl;
			if (nl != NULL && !mono)
				nr = realloc(rr, nc * sizeof(float));
			if (nr != NULL) rr = nr;
			if (nl == NULL || (!mono && nr == NULL)) {
				/* all of it or none, as decodeAudioData
				 * has it */
				big = true;
				break;
			}
			cap = nc;
		}
		for (i = 0; i < k; i++) {
			l[got + (uint32_t)i] = pcm[2 * i] / 32768.0f;
			if (!mono)
				rr[got + (uint32_t)i] =
					pcm[2 * i + 1] / 32768.0f;
		}
		got += (uint32_t)k;
	}
	adec_close(a);
	free(pcm);
	demux_close(d);
	if (big || got == 0 || src_rate < DECODE_RATE_MIN ||
	    src_rate > DECODE_RATE_MAX) {
		free(l);
		free(rr);
		snprintf(why, why_len, big ? "Unable to decode audio data: "
			 "too long for this device's memory" :
			 "Unable to decode audio data");
		return 0;
	}
	/* to the context's rate, through a table of a windowed sinc of eight
	 * taps at 256 phases, its cut-off below the lower Nyquist frequency */
	{
		int nch = mono ? 1 : 2, ch;
		uint32_t on = (uint32_t)((double)got * rate / src_rate + 0.5);
		float **res = calloc((size_t)nch, sizeof(float *));
		double ratio = (double)src_rate / rate;
		double cut = ratio > 1 ? 1 / ratio : 1;
		float *kern = NULL;

		if (res != NULL && src_rate != (int)rate) {
			kern = malloc(257 * 8 * sizeof(float));
			if (kern != NULL) {
				int ph, t;

				for (ph = 0; ph <= 256; ph++) {
					double fsum = 0;

					for (t = 0; t < 8; t++) {
						double dx = (t - 3) - ph / 256.0;
						double sn = dx == 0 ? 1 :
							sin(M_PI * dx * cut) /
							(M_PI * dx * cut);
						double win = 0.5 + 0.5 * cos(M_PI * dx / 4.5);

						kern[ph * 8 + t] = (float)(sn * win);
						fsum += sn * win;
					}
					for (t = 0; t < 8; t++) {
						kern[ph * 8 + t] = (float)(kern[ph * 8 + t] / fsum);
					}
				}
			}
		}
		if (res == NULL || (src_rate != (int)rate && kern == NULL)) {
			free(res);
			free(kern);
			free(l);
			free(rr);
			return 0;
		}
		for (ch = 0; ch < nch; ch++) {
			const float *src = ch == 0 ? l : rr;
			uint32_t o;

			res[ch] = floats_new(1, on > 0 ? on : 1);
			if (res[ch] == NULL) {
				for (i = 0; i < ch; i++) free(res[i]);
				free(res);
				free(kern);
				free(l);
				free(rr);
				return 0;
			}
			if (src_rate == (int)rate) {
				memcpy(res[ch], src, on * sizeof(float));
				continue;
			}
			for (o = 0; o < on; o++) {
				double x = o * ratio;
				int c0 = (int)x, t, base = c0 - 3;
				const float *kk = kern + (int)((x - c0) * 256 + 0.5) * 8;
				float s = 0;

				if (base >= 0 && (uint32_t)base + 8 <= got) {
					const float *sp = src + base;

					for (t = 0; t < 8; t++) s += sp[t] * kk[t];
				} else {
					for (t = 0; t < 8; t++) {
						int at = base + t;

						if (at >= 0 && (uint32_t)at < got)
							s += src[at] * kk[t];
					}
				}
				res[ch][o] = s;
			}
			/* its memory for the next channel's */
			if (ch == 0) {
				free(l);
				l = NULL;
			}
		}
		free(kern);
		free(l);
		free(rr);
		*out = res;
		*frames = on;
		return nch;
	}
}

/* --- decoding on a thread ----------------------------------------------- */

struct wa_decode_job {
	media_mutex lock;
	uint8_t *data;
	uint32_t len;
	float rate;
	bool done, abandoned;
	int channels;
	float **out;
	uint32_t frames;
	char why[128];
};

static void job_free(struct wa_decode_job *j)
{
	int i;

	if (j->out != NULL) {
		for (i = 0; i < j->channels; i++) {
			free(j->out[i]);
		}
		free(j->out);
	}
	free(j->data);
	media_mutex_destroy(&j->lock);
	free(j);
}

static void job_run(struct wa_decode_job *j)
{
	bool gone;

	j->channels = wa_decode(j->data, j->len, j->rate, &j->out, &j->frames,
				j->why, sizeof(j->why));
	free(j->data);
	j->data = NULL;
	media_lock(&j->lock);
	j->done = true;
	gone = j->abandoned;
	media_unlock(&j->lock);
	if (gone) {
		job_free(j);
	}
}

#ifdef __vita__
static int job_thread(SceSize args, void *argp)
{
	job_run(*(struct wa_decode_job **)argp);
	(void)args;
	return sceKernelExitDeleteThread(0);
}
#else
static void *job_thread(void *argp)
{
	job_run(argp);
	return NULL;
}
#endif

struct wa_decode_job *wa_decode_start(const uint8_t *data, uint32_t len,
				      float rate)
{
	struct wa_decode_job *j = calloc(1, sizeof(*j));

	if (j == NULL) {
		return NULL;
	}
	j->data = malloc(len > 0 ? len : 1);
	if (j->data == NULL) {
		free(j);
		return NULL;
	}
	memcpy(j->data, data, len);
	j->len = len;
	j->rate = rate;
	media_mutex_init(&j->lock, "vitasurf_wadecode");
#ifdef __vita__
	{
		/* below the page's thread: a long file decodes as it runs */
		SceUID thid = sceKernelCreateThread("vitasurf_wadecode",
						    job_thread, 0x10000100 + 20,
						    256 * 1024, 0,
						    SCE_KERNEL_CPU_MASK_USER_1 |
						    SCE_KERNEL_CPU_MASK_USER_2,
						    NULL);

		if (thid >= 0 && sceKernelStartThread(thid, sizeof(j), &j) >= 0) {
			return j;
		}
	}
#else
	{
		pthread_t t;
		pthread_attr_t attr;
		int ok;

		pthread_attr_init(&attr);
		pthread_attr_setstacksize(&attr, 256 * 1024);
		pthread_attr_setdetachstate(&attr, PTHREAD_CREATE_DETACHED);
		ok = pthread_create(&t, &attr, job_thread, j) == 0;
		pthread_attr_destroy(&attr);
		if (ok) {
			return j;
		}
	}
#endif
	/* no thread: here and now */
	job_run(j);
	return j;
}

int wa_decode_poll(struct wa_decode_job *j, float ***out, uint32_t *frames,
		   char *why, size_t why_len)
{
	bool done;
	int n;

	media_lock(&j->lock);
	done = j->done;
	media_unlock(&j->lock);
	if (!done) {
		return -1;
	}
	n = j->channels;
	if (n > 0) {
		*out = j->out;
		*frames = j->frames;
		j->out = NULL;
	} else {
		snprintf(why, why_len, "%s", j->why[0] ? j->why :
			 "Unable to decode audio data");
	}
	job_free(j);
	return n;
}

void wa_decode_abandon(struct wa_decode_job *j)
{
	bool done;

	media_lock(&j->lock);
	j->abandoned = true;
	done = j->done;
	media_unlock(&j->lock);
	if (done) {
		job_free(j);
	}
}
