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
 * The Web Audio API's rendering, as the W3C specification has it: a
 * graph of nodes rendered 128 frames at a time, pulled from the
 * destination, with each AudioParam's automation timeline worked out
 * for every frame. The page's script holds the nodes by number; an
 * AudioContext renders on a thread of its own into a voice of the
 * mixer, an OfflineAudioContext all at once when asked.
 */

#ifndef VITASURF_MEDIA_WEBAUDIO_H
#define VITASURF_MEDIA_WEBAUDIO_H

#include <stdbool.h>
#include <stdint.h>

#define WA_QUANTUM 128
#define WA_MAX_CHANNELS 32

/** The kinds of node, as the prelude names them by number. */
enum wa_type {
	WA_DESTINATION = 0,
	WA_GAIN,
	WA_BUFFER_SOURCE,
	WA_OSCILLATOR,
	WA_CONSTANT_SOURCE,
	WA_BIQUAD,
	WA_DELAY,
	WA_STEREO_PANNER,
	WA_PANNER,
	WA_SPLITTER,
	WA_MERGER,
	WA_ANALYSER,
	WA_WAVESHAPER,
	WA_COMPRESSOR,
	WA_IIR,
	WA_CONVOLVER,
	WA_SCRIPT,		/* ScriptProcessorNode and AudioWorkletNode */
	WA_MEDIA_SOURCE,	/* MediaElementAudioSourceNode */
	WA_WORKLET,		/* AudioWorkletNode */
	WA_TYPES
};

/** The automation events of an AudioParam. */
enum wa_event {
	WA_EV_SET = 0,
	WA_EV_LINEAR,
	WA_EV_EXP,
	WA_EV_TARGET,
	WA_EV_CURVE,
	WA_EV_CANCEL,		/* cancelScheduledValues */
	WA_EV_CANCEL_HOLD	/* cancelAndHoldAtTime */
};

struct wa_ctx;
struct wa_decode_job;

/**
 * A context: offline renders length frames of channels into memory
 * when asked; otherwise it plays through the mixer.
 */
struct wa_ctx *wa_ctx_new(float rate, bool offline, int channels,
			  uint32_t length);

void wa_ctx_free(struct wa_ctx *c);

/** Rendering runs (resume) or not (suspend). */
void wa_ctx_run(struct wa_ctx *c, bool running);

/** The time of the next frame to render, in seconds. */
double wa_ctx_time(struct wa_ctx *c);

/** The seconds between rendering and hearing, the output's latency. */
double wa_ctx_latency(struct wa_ctx *c);

/**
 * A node; returns its number, or 0. Its parameters are numbered in the
 * order the specification lists them for its interface.
 */
int wa_node_new(struct wa_ctx *c, enum wa_type type, int inputs,
		int outputs, int channels);

/** The page let go of the node: it goes once it is silent. */
void wa_node_release(struct wa_ctx *c, int node);

int wa_connect(struct wa_ctx *c, int from, int output, int to, int input);
int wa_connect_param(struct wa_ctx *c, int from, int output, int to,
		     int param);

/**
 * Disconnect: from's output (or every output when -1) from to (every
 * node when 0), its input (every input when -1), or its parameter
 * (param >= 0).
 */
void wa_disconnect(struct wa_ctx *c, int from, int output, int to,
		   int input, int param);

/** channelCount, channelCountMode (0 max, 1 clamped-max, 2 explicit)
 * and channelInterpretation (0 speakers, 1 discrete). */
void wa_node_channels(struct wa_ctx *c, int node, int count, int mode,
		      int interp);

/** An automation event on a parameter. */
void wa_param_event(struct wa_ctx *c, int node, int param,
		    enum wa_event type, double time, float value,
		    double tau_or_duration, const float *curve, int curve_n);

/** A parameter's current value, as last rendered. */
float wa_param_value(struct wa_ctx *c, int node, int param);

/** Its range, and whether it changes every frame (a-rate). */
void wa_param_range(struct wa_ctx *c, int node, int param, float def,
		    float lo, float hi, bool arate);

void wa_param_rate(struct wa_ctx *c, int node, int param, bool arate);

/** A node's settings that are not parameters, by number. */
void wa_node_set(struct wa_ctx *c, int node, int what, double value);

/** Audio data for a node: a buffer source's or convolver's buffer, a
 * wave shaper's curve (one channel), a periodic wave (real, imag). */
void wa_node_data(struct wa_ctx *c, int node, int what,
		  const float *const *channels, int n_channels,
		  uint32_t length, float rate);

/** start(when, offset, duration) and stop(when) of a scheduled source. */
void wa_node_start(struct wa_ctx *c, int node, double when, double offset,
		   double duration);
void wa_node_stop(struct wa_ctx *c, int node, double when);

/** The sources that have ended since the last call, up to max. */
int wa_ended(struct wa_ctx *c, int *nodes, int max);

/**
 * An analyser's data: what 0 time-domain floats, 1 frequency floats
 * in dB, 2 time-domain bytes, 3 frequency bytes.
 */
int wa_analyser(struct wa_ctx *c, int node, int what, void *out, int n);

/** A biquad's or IIR filter's response at the given frequencies. */
void wa_frequency_response(struct wa_ctx *c, int node, const float *freq,
			   float *mag, float *phase, int n);

/** A compressor's reduction, in dB. */
float wa_compressor_reduction(struct wa_ctx *c, int node);

/** Render an offline context's next frames into out, a pointer for each
 * of its channels. */
bool wa_render_offline(struct wa_ctx *c, float **out, uint32_t frames);

/* --- a script's node (ScriptProcessorNode, AudioWorkletNode) ---------- */

/**
 * What a script node's input has had since the last call, and room for
 * its output: the page's handler is run on the main thread, a block
 * behind, as a browser's main-thread processor runs.
 *
 * \return frames in, or 0 when a block is not ready yet
 */
int wa_script_take(struct wa_ctx *c, int node, float **in, int in_ch,
		   int frames);
void wa_script_give(struct wa_ctx *c, int node, const float *const *out,
		    int out_ch, int frames);

/* --- a media element's sound into the graph ---------------------------- */

/** PCM from an element's player, stereo 16-bit at rate, scaled by gain. */
void wa_media_push(struct wa_ctx *c, int node, const int16_t *pcm,
		   int frames, int rate, float gain);

/** Room in a media source node's queue, in frames at rate. */
int wa_media_room(struct wa_ctx *c, int node, int rate);

/* --- AudioWorklet ------------------------------------------------------ */

/** What an AudioWorkletProcessor's process() is given for a quantum. */
struct wa_worklet_io {
	int n_in;
	const int *in_ch;	/**< each input's channels, 0 unconnected */
	float *const *in;	/**< every input's channels in turn */
	int n_out;
	const int *out_ch;
	float *const *out;	/**< every output's channels, zeroed */
	int n_params;
	const int *param_len;	/**< WA_QUANTUM, or 1 when constant */
	float *const *param;
};

/**
 * A context's AudioWorkletGlobalScope, called with the context's lock
 * held, on whatever thread renders it: begin and end around each
 * quantum, process for each AudioWorkletNode with a processor, false
 * when it is no longer active.
 */
struct wa_worklet_hooks {
	void (*begin)(void *scope, uint64_t frame, double time);
	bool (*process)(void *scope, void *proc,
			const struct wa_worklet_io *io);
	void (*end)(void *scope);
};

void wa_set_worklet(struct wa_ctx *c, const struct wa_worklet_hooks *h,
		    void *scope);

/** A WA_WORKLET node's parameters and its outputs' channels (0: as its
 * first input's). */
bool wa_node_worklet(struct wa_ctx *c, int node, int params,
		     const int *out_ch, int n_out);

void wa_node_processor(struct wa_ctx *c, int node, void *proc);

/** The context's lock, for using its worklet scope from another thread. */
void wa_ctx_lock(struct wa_ctx *c);
void wa_ctx_unlock(struct wa_ctx *c);

/* --- decoding --------------------------------------------------------- */

/**
 * decodeAudioData: a whole file's sound as planar floats at rate.
 *
 * \return the channels, or 0 when it would not decode
 */
int wa_decode(const uint8_t *data, uint32_t len, float rate, float ***out,
	      uint32_t *frames, char *why, size_t why_len);

/** The same on a thread of its own, from a copy of the data. */
struct wa_decode_job *wa_decode_start(const uint8_t *data, uint32_t len,
				      float rate);

/**
 * Whether it is done: -1 not yet; else wa_decode's answer, and the job
 * is gone.
 */
int wa_decode_poll(struct wa_decode_job *j, float ***out, uint32_t *frames,
		   char *why, size_t why_len);

/** No longer wanted: the thread lets it go when it ends. */
void wa_decode_abandon(struct wa_decode_job *j);

#endif
