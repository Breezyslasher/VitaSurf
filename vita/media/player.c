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
 * The player. The media thread finds the container, opens the decoders
 * and keeps each player a few pictures and a quarter of a second of
 * sound ahead; the main thread keeps the clock, chooses the picture,
 * pauses and resumes the sound and says when the player is waiting or
 * has ended. What both read is under the player's lock.
 */

#include <math.h>
#include <inttypes.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifdef __vita__
#include <psp2/kernel/threadmgr.h>
#else
#include <pthread.h>
#include <unistd.h>
#endif

#include "player.h"
#include "demux.h"
#include "h264.h"
#include "codec.h"
#include "audio_out.h"
#include "media_sys.h"
#include "vita_platform.h"
#include "mse.h"

/* six, where four had been: the GPU may still read the two pictures
 * shown before the one it shows (mplayer_take_handle), which the media
 * thread may not write (VitaSurf); ordinary memory uses the first four,
 * slots being taken lowest first */
/* two more than the two decoded ahead, one shown, held ones and one free,
 * for pictures waiting their turn (VitaSurf); their memory is taken only
 * once used */
#define FRAME_SLOTS 8
#define REORDER_MAX 3
#define ORDER_SEEN 8
/* sound decoded ahead of what is heard */
#define AUDIO_AHEAD_US 300000
/* a packet larger than this is a broken file */
#define PACKET_MAX (8u * 1024 * 1024)

struct slot {
	uint8_t *rgba;
	size_t cap;
	int w, h, stride;
	int64_t pts;
	bool full;
	/* GPU memory (VitaSurf): the frontend's handle, the size it was
	 * made for, and whether the GPU may still read it */
	void *handle;
	uint8_t *rgba_gpu;
	int hw, hh, hstride;
	bool held;
	bool in_gpu;	/* the picture now in it is in handle's memory */
};

/* the frontend's memory for pictures of players made from now on, or NULL
 * (VitaSurf); each keeps what it was made with */
static const struct mplayer_frame_mem *frame_mem;

void mplayer_set_frame_mem(const struct mplayer_frame_mem *mem)
{
	frame_mem = mem;
}

enum pstate { PS_SNIFF, PS_HEADER, PS_READY, PS_FAILED };

struct pend {
	struct media_packet pkt;
	bool have;
};

struct mplayer {
	const struct mplayer_frame_mem *frame_mem;
	struct mplayer *next;
	struct mse_source *mse;	/* a MediaSource's, instead of a store */
	struct mse_cursor vcur, acur;
	bool busy;		/* the media thread is working on it */
	bool dying;		/* freed while busy: the thread frees it */
	media_mutex lock;
	struct bytestore *store;
	struct media_reader rd;

	/* asked for by the main thread */
	bool playing;
	uint32_t seek_gen;
	int64_t seek_us;
	double volume;
	bool muted;
	double rate;

	/* the media thread's */
	enum pstate st;
	enum demux_format fmt;
	struct demux *dmx;
	int vtrack, atrack;
	struct vdec *vdec;
	struct adec *adec;
	bool adts;
	uint32_t done_seek_gen;
	int64_t drop_before;	/* pictures and sound before this go */
	bool need_key;
	bool v_eof, a_eof;
	bool vdec_cdm;		/* the video decoder is the CDM's */
	struct pend vp, ap;
	uint8_t *pkt_buf;
	uint32_t pkt_cap;
	int16_t *pcm;
	int pcm_n, pcm_off, pcm_rate;
	int64_t pcm_pts;
	int64_t last_read;
	int64_t wanted;

	/* shared, under the lock */
	struct aout_voice *voice;
	mplayer_sink_fn sink;	/* a Web Audio graph its sound goes to */
	void *sink_ctx;
	bool audio_base_set;
	int64_t audio_base_us;
	int audio_rate;
	struct slot slots[FRAME_SLOTS];
	int cur;		/* the slot shown, or -1 */
	bool cur_new;
	int64_t frame_dur;
	int ready_data;		/* the thread's: has something decoded */
	bool seek_done;		/* the thread finished the seek asked */
	int vw, vh;
	/* the track's coded size, with the size its shape makes it */
	int track_w, track_h, shape_w, shape_h;
	bool has_video, has_audio;
	int64_t duration_us;
	bool duration_exact;
	int64_t end_seen;	/* the end of the last packet read */
	int error;
	char msg[96];
	uint32_t events;

	/* the main thread's clock */
	bool running;
	int64_t base_t, base_now;
	int64_t now_us;		/* currentTime */
	bool quiet_seek;	/* a seek of the player's own: no seeked */
	bool waiting, ended, seeking;
	bool audio_done;
	bool want_show;		/* show the next picture even if not due */
	int64_t seek_target;

	/*
	 * The Vita's decoder gives pictures as they are stored, which with
	 * B pictures is not the order they are shown in (VitaSurf): how
	 * far out of order this stream's come, learnt from the times of
	 * the latest ones, and the last one shown, which nothing earlier
	 * may follow.
	 */
	int reorder;
	int64_t seen[ORDER_SEEN];
	unsigned n_seen;
	bool shown_any;
	int64_t shown_pts;

	/* what became of the pictures, for the log (VitaSurf) */
	unsigned n_given, n_early, n_noroom, n_shown;
	/* of n_shown, those another thread put up (mplayer_take_due_handle) */
	unsigned n_presented;

	/* catching up (VitaSurf): the H.264 length size, or 0 for a
	 * codec whose pictures are not looked into; how many pictures
	 * nothing refers to were left out, and how many times the
	 * decoder skipped to a key frame; the time copying pictures out */
	int v_len_size;
	unsigned n_disposed, n_keyskip;
	int64_t copy_us, copy_max_us;
};

/* --- the media thread ------------------------------------------------ */

static void reconfigure(struct mplayer *p, bool video,
			const struct media_track_info *cfg);

static struct mplayer *players;
static media_mutex list_lock;
static bool thread_started;

static void fail(struct mplayer *p, int code, const char *msg)
{
	media_lock(&p->lock);
	p->st = PS_FAILED;
	if (p->error == 0) {
		p->error = code;
		snprintf(p->msg, sizeof(p->msg), "%s", msg);
		p->events |= MPE_ERROR;
	}
	media_unlock(&p->lock);
	vita_log("media: %s", msg);
}

/* the bytes of a packet, read through the store */
static int packet_bytes(struct mplayer *p, const struct media_packet *pkt)
{
	int ret;

	if (pkt->size > PACKET_MAX) {
		return MR_ERROR;
	}
	if (pkt->size + 16 > p->pkt_cap) {
		uint8_t *n = realloc(p->pkt_buf, pkt->size + 16);

		if (n == NULL) {
			return MR_ERROR;
		}
		p->pkt_buf = n;
		p->pkt_cap = pkt->size + 16;
	}
	if (pkt->data != NULL) {
		/* the demuxer put it together from where it lies */
		memcpy(p->pkt_buf, pkt->data, pkt->size);
		ret = MR_OK;
	} else {
		ret = p->rd.read(p->rd.ctx, pkt->offset, p->pkt_buf,
				 pkt->size);
	}
	if (ret == MR_WAIT) {
		p->wanted = pkt->offset;
	} else if (ret == MR_OK) {
		media_lock(&p->lock);
		p->last_read = pkt->offset + pkt->size;
		media_unlock(&p->lock);
		bytestore_reading_at(p->store, pkt->offset);
	}
	return ret;
}

/* the next packet of a track, held over a wait for its bytes */
static int next_packet(struct mplayer *p, int track, struct pend *pd)
{
	int ret;

	if (p->mse != NULL) {
		bool changed = false;
		bool video = track == p->vtrack;
		struct mse_cursor *cur = video ? &p->vcur : &p->acur;

		ret = mse_next(p->mse, video ? MK_VIDEO : MK_AUDIO,
			       cur, &pd->pkt, &p->pkt_buf, &p->pkt_cap,
			       &changed);
		if (ret == MR_OK) {
			int64_t end = pd->pkt.pts_us + pd->pkt.dur_us;

			if (changed) {
				reconfigure(p, video, cur->cfg);
			}
			media_lock(&p->lock);
			if (end > p->end_seen) {
				p->end_seen = end;
			}
			media_unlock(&p->lock);
		}
		return ret;
	}

	if (!pd->have) {
		ret = demux_next(p->dmx, track, &p->rd, &pd->pkt);
		if (ret == MR_WAIT) {
			p->wanted = demux_wanted_offset(p->dmx);
			return MR_WAIT;
		}
		if (ret != MR_OK) {
			return ret;
		}
		pd->have = true;
	}
	ret = packet_bytes(p, &pd->pkt);
	if (ret == MR_OK) {
		int64_t end = pd->pkt.pts_us + pd->pkt.dur_us;

		pd->have = false;
		media_lock(&p->lock);
		if (end > p->end_seen) {
			p->end_seen = end;
		}
		media_unlock(&p->lock);
	}
	return ret;
}

static void frame_out(void *ctx, const struct media_frame *f)
{
	struct mplayer *p = ctx;
	int i, best = -1;
	size_t need = (size_t)f->width * f->height * 4;

	int64_t t0;

	p->n_given++;
	media_lock(&p->lock);
	{
		int later = 0, n;

		n = p->n_seen < ORDER_SEEN ? (int)p->n_seen : ORDER_SEEN;
		for (i = 0; i < n; i++) {
			later += p->seen[i] > f->pts_us;
		}
		p->seen[p->n_seen++ % ORDER_SEEN] = f->pts_us;
		if (later > REORDER_MAX) {
			later = REORDER_MAX;
		}
		if (later > p->reorder) {
			p->reorder = later;
			vita_log("media: pictures come out of the order they "
				 "are shown in, up to %d; they wait their turn",
				 later);
		}
	}
	media_unlock(&p->lock);
	if (f->pts_us < p->drop_before - 1000) {
		p->n_early++;
		return;
	}
	t0 = media_now_us();
	media_lock(&p->lock);
	for (i = 0; i < FRAME_SLOTS; i++) {
		if (!p->slots[i].full && i != p->cur && !p->slots[i].held) {
			best = i;
			break;
		}
	}
	media_unlock(&p->lock);
	if (best < 0) {
		/* the queue is full: a decoder gave out more at once than
		 * there is room for */
		p->n_noroom++;
		return;
	}
	{
		struct slot *s = &p->slots[best];
		uint8_t *dst = NULL;
		int dstride = f->width * 4;
		int y;

		/* into memory the GPU draws from, where the frontend has it
		 * (VitaSurf): the copy out of the decoder is made anyway,
		 * and the main thread then copies nothing */
		if (p->frame_mem != NULL) {
			if (s->handle != NULL &&
			    (s->hw != f->width || s->hh != f->height)) {
				p->frame_mem->release(s->handle);
				s->handle = NULL;
			}
			if (s->handle == NULL) {
				uint8_t *px = NULL;
				int st = 0;

				s->handle = p->frame_mem->alloc(f->width,
						f->height, &px, &st);
				if (s->handle != NULL) {
					s->rgba_gpu = px;
					s->hw = f->width;
					s->hh = f->height;
					s->hstride = st;
				}
			}
			if (s->handle != NULL) {
				dst = s->rgba_gpu;
				dstride = s->hstride;
			}
		}
		if (dst == NULL && s->cap < need) {
			free(s->rgba);
			s->rgba = malloc(need);
			s->cap = s->rgba ? need : 0;
			if (s->rgba == NULL) {
				return;
			}
		}
		if (dst == NULL) {
			dst = s->rgba;
			dstride = f->width * 4;
		}
		if (f->rgba == NULL) {
			yuv420_to_rgba(f->yuv[0], f->stride, f->yuv[1],
				       f->yuv[2], f->uv_stride, f->width,
				       f->height, f->colour, dst, dstride);
		}
		for (y = 0; f->rgba != NULL && y < f->height; y++) {
			memcpy(dst + (size_t)y * dstride,
			       f->rgba + (size_t)y * f->stride,
			       (size_t)f->width * 4);
		}
		media_lock(&p->lock);
		s->in_gpu = dst != s->rgba;
		s->w = f->width;
		s->h = f->height;
		s->stride = dstride;
		s->pts = f->pts_us;
		s->full = true;
		p->ready_data = 1;
		t0 = media_now_us() - t0;
		p->copy_us += t0;
		if (t0 > p->copy_max_us) {
			p->copy_max_us = t0;
		}
		{
			/* one whose pixels are not square is the size they
			 * make it, as its header says */
			bool own = f->width == p->track_w &&
				f->height == p->track_h;
			int w = own ? p->shape_w : f->width;
			int h = own ? p->shape_h : f->height;

			if (w != p->vw || h != p->vh) {
				if (p->vw != 0) {
					p->events |= MPE_RESIZE;
				}
				p->vw = w;
				p->vh = h;
			}
		}
		media_unlock(&p->lock);
	}
}

/* slots the media thread may write into: not full, not shown and not
 * held for the GPU (VitaSurf) */
static int free_slots_locked(struct mplayer *p)
{
	int i, n = 0;

	for (i = 0; i < FRAME_SLOTS; i++) {
		if (!p->slots[i].full && i != p->cur && !p->slots[i].held) {
			n++;
		}
	}
	return n;
}

static int full_slots_locked(struct mplayer *p)
{
	int i, n = 0;

	for (i = 0; i < FRAME_SLOTS; i++) {
		if (p->slots[i].full && i != p->cur) {
			n++;
		}
	}
	return n;
}

/* with the lock held */
static void set_shape(struct mplayer *p, const struct media_track_info *t)
{
	bool said = t->display_width > 0 && t->display_height > 0;

	p->track_w = t->width;
	p->track_h = t->height;
	p->shape_w = said ? t->display_width : t->width;
	p->shape_h = said ? t->display_height : t->height;
}

static struct vdec *open_video_decoder(struct mplayer *p,
				      const struct media_track_info *t,
				      char *why, size_t why_len)
{
	if (p->mse != NULL) {
		int mk = mse_cdm_handle(p->mse);

		if (mk > 0) {
			struct vdec *v = vdec_open_cdm(t, mk, why, why_len);

			if (v != NULL) {
				p->vdec_cdm = true;
				vita_log("media: video is decrypted and "
					 "decoded inside Widevine");
				return v;
			}
			p->vdec_cdm = false;
			vita_log("media: Widevine's video decoder could not "
				 "open (%s); decoding outside it", why);
			mse_set_cdm_decoder(p->mse, 0);
		}
	}
	p->vdec_cdm = false;
	return vdec_open(t, why, why_len);
}

static bool open_with(struct mplayer *p, const struct media_track_info **list,
		      int n)
{
	int i;
	char why[96] = "";
	const struct media_track_info *vt = NULL, *at = NULL;

	p->vtrack = p->atrack = -1;
	for (i = 0; i < n; i++) {
		const struct media_track_info *t = list[i];

		if (t == NULL) {
			continue;
		}
		if (t->crypt.scheme != 0 && t->crypt.is_protected &&
		    p->mse == NULL) {
			/* a file's encrypted track: Encrypted Media
			 * Extensions decrypt only what a Media Source
			 * is given here, and the decoder would be handed
			 * noise */
			vita_log("media: a track of codec %d is encrypted, "
				 "outside a Media Source, and is not played",
				 t->codec);
			continue;
		}
		if (t->kind == MK_VIDEO && p->vtrack < 0) {
			p->vdec = open_video_decoder(p, t, why,
						     sizeof(why));
			if (p->vdec != NULL) {
				p->vtrack = i;
				vt = t;
				p->v_len_size = t->codec == MC_H264 ?
					h264_avcc_length_size(t->config,
							      t->config_len) : 0;
			} else {
				vita_log("media: a video track of codec %d, "
					 "%dx%d, cannot be played: %s",
					 t->codec, t->width, t->height, why);
			}
		} else if (t->kind == MK_AUDIO && p->atrack < 0) {
			p->adec = adec_open(t, p->adts, why, sizeof(why));
			if (p->adec != NULL) {
				p->atrack = i;
				at = t;
			} else {
				vita_log("media: an audio track of codec %d "
					 "cannot be played: %s", t->codec, why);
			}
		}
	}
	if (vt == NULL && at == NULL) {
		fail(p, MP_ERR_SRC_NOT_SUPPORTED,
		     "no track of this resource can be played here");
		return false;
	}
	media_lock(&p->lock);
	p->has_video = vt != NULL;
	p->has_audio = at != NULL;
	if (vt != NULL) {
		set_shape(p, vt);
		p->vw = p->shape_w;
		p->vh = p->shape_h;
	}
	if (p->mse != NULL) {
		int64_t d = mse_duration(p->mse);

		p->duration_us = d == INT64_MAX ? -1 : d;
		p->duration_exact = d >= 0 && d != INT64_MAX;
	} else {
		p->duration_us = demux_duration_us(p->dmx);
		p->duration_exact = demux_duration_exact(p->dmx) &&
			p->duration_us > 0;
	}
	p->events |= MPE_METADATA | MPE_DURATION;
	media_unlock(&p->lock);
	if (at != NULL) {
		p->pcm = malloc((size_t)ADEC_MAX_FRAMES * 4);
		p->voice = aout_voice_new();
		if (p->voice != NULL) {
			aout_voice_volume(p->voice, (float)p->volume,
					  p->muted || p->sink != NULL);
			aout_voice_speed(p->voice, p->rate);
		}
	}
	p->need_key = true;
	vita_log("media: %s, %s%s%s, %d ms", p->mse ? "Media Source" :
		 demux_format_name(p->fmt),
		 vt ? "video" : "", vt && at ? " and " : "", at ? "audio" : "",
		 (int)(p->duration_us / 1000));
	return true;
}

static bool open_tracks(struct mplayer *p)
{
	const struct media_track_info *list[16];
	int i, n = demux_track_count(p->dmx);

	if (n > 16) {
		n = 16;
	}
	for (i = 0; i < n; i++) {
		list[i] = demux_track(p->dmx, i);
	}
	return open_with(p, list, n);
}

/* a Media Source's tracks, once every buffer has its first
 * initialization segment */
static bool open_mse_tracks(struct mplayer *p)
{
	const struct media_track_info *v = NULL, *a = NULL;
	const struct media_track_info *list[2];
	int n = 0;

	if (!mse_tracks(p->mse, &v, &a)) {
		return false;
	}
	if (v != NULL) list[n++] = v;
	if (a != NULL) list[n++] = a;
	/* the cursors hold what the decoders are opened with */
	mse_cfg_unref(p->vcur.cfg);
	mse_cfg_unref(p->acur.cfg);
	p->vcur.cfg = v;
	p->acur.cfg = a;
	if (n == 0 || !open_with(p, list, n)) {
		if (n == 0) {
			fail(p, MP_ERR_SRC_NOT_SUPPORTED,
			     "the Media Source has no tracks");
		}
		return false;
	}
	return true;
}

/* a new initialization segment's configuration: the decoder is made
 * again for it (a Media Source switching quality) */
static void reconfigure(struct mplayer *p, bool video,
			const struct media_track_info *cfg)
{
	char why[96] = "";

	if (video) {
		if (p->vdec != NULL) {
			vdec_drain(p->vdec, frame_out, p);
			vdec_close(p->vdec);
		}
		p->vdec = open_video_decoder(p, cfg, why, sizeof(why));
		media_lock(&p->lock);
		set_shape(p, cfg);
		media_unlock(&p->lock);
		p->need_key = true;
		p->v_len_size = cfg->codec == MC_H264 ?
			h264_avcc_length_size(cfg->config, cfg->config_len) : 0;
		if (p->vdec == NULL) {
			fail(p, MP_ERR_DECODE, "the new video configuration "
			     "cannot be played");
		}
	} else {
		adec_close(p->adec);
		p->adec = adec_open(cfg, false, why, sizeof(why));
		if (p->adec == NULL) {
			fail(p, MP_ERR_DECODE, "the new audio configuration "
			     "cannot be played");
		}
	}
}

static void do_seek(struct mplayer *p, int64_t t)
{
	int64_t v = -1;
	int i;

	if (p->vdec != NULL) {
		vdec_flush(p->vdec);
	}
	if (p->adec != NULL) {
		adec_flush(p->adec);
	}
	if (p->mse != NULL) {
		mse_seek(p->mse, &p->vcur, t);
		mse_seek(p->mse, &p->acur, t);
	} else if (p->vtrack >= 0) {
		v = demux_seek(p->dmx, p->vtrack, t, &p->rd);
	}
	if (p->atrack >= 0 && p->mse == NULL) {
		/* for a format with one place for every track, the audio
		 * goes from where the video does */
		demux_seek(p->dmx, p->atrack, v >= 0 &&
			   !demux_track_places(p->dmx) ? v : t, &p->rd);
	}
	p->vp.have = p->ap.have = false;
	p->v_eof = p->a_eof = false;
	p->pcm_n = p->pcm_off = 0;
	p->drop_before = t;
	p->need_key = true;
	media_lock(&p->lock);
	for (i = 0; i < FRAME_SLOTS; i++) {
		if (i != p->cur) {
			p->slots[i].full = false;
		}
	}
	p->audio_base_set = false;
	if (p->voice != NULL) {
		aout_voice_flush(p->voice);
	}
	p->ready_data = 0;
	p->n_seen = 0;
	p->shown_any = false;
	p->end_seen = t;
	media_unlock(&p->lock);
}

/* decode sound until a quarter second or so is queued */
static bool work_audio(struct mplayer *p)
{
	bool did = false;
	int guard;

	for (guard = 0; guard < 16; guard++) {
		int ret, rate = 0, n;

		if (p->pcm_off < p->pcm_n && p->voice != NULL) {
			int room = aout_voice_room(p->voice, p->pcm_rate);
			int want = p->pcm_n - p->pcm_off, took;

			if (room <= 0) {
				break;
			}
			if (want > room) {
				want = room;
			}
			media_lock(&p->lock);
			if (!p->audio_base_set) {
				p->audio_base_us = p->pcm_pts +
					media_rescale(p->pcm_off, 1000000,
						      p->pcm_rate);
				p->audio_rate = p->pcm_rate;
				p->audio_base_set = true;
			}
			media_unlock(&p->lock);
			media_lock(&p->lock);
			if (p->sink != NULL) {
				/* the graph hears it, the voice only keeps
				 * time, muted */
				int sroom = p->sink(p->sink_ctx, NULL, 0,
						    p->pcm_rate, p->volume,
						    p->muted);

				if (sroom < want) {
					want = sroom;
				}
				if (want > 0) {
					p->sink(p->sink_ctx,
						p->pcm + 2 * p->pcm_off, want,
						p->pcm_rate, p->volume, p->muted);
				}
			}
			media_unlock(&p->lock);
			if (want <= 0) {
				break;
			}
			took = aout_voice_push(p->voice, p->pcm + 2 * p->pcm_off,
					       want, p->pcm_rate);
			p->pcm_off += took;
			did = true;
			if (took < want) {
				break;
			}
			continue;
		}
		if (p->a_eof) {
			break;
		}
		if (p->voice != NULL &&
		    (int64_t)aout_voice_queued(p->voice) * 1000000 / AOUT_RATE >
		    AUDIO_AHEAD_US) {
			break;
		}
		ret = next_packet(p, p->atrack, &p->ap);
		if (ret == MR_WAIT) {
			break;
		}
		if (ret == MR_END) {
			p->a_eof = true;
			did = true;
			break;
		}
		if (ret != MR_OK) {
			fail(p, MP_ERR_NETWORK, "the sound's data failed");
			return true;
		}
		did = true;
		if (p->pcm == NULL) {
			continue;
		}
		if (p->adec == NULL) {
			/* its new configuration could not be opened, which
			 * reconfigure() has the player fail for */
			return true;
		}
		if (p->dmx != NULL && demux_changed(p->dmx)) {
			reconfigure(p, false, demux_track(p->dmx, p->atrack));
			if (p->adec == NULL) {
				return true;
			}
		}
		n = adec_decode(p->adec, p->pkt_buf, p->ap.pkt.size, p->pcm,
				&rate);
		n -= (int)p->ap.pkt.end_trim;
		if (n <= 0 || rate <= 0) {
			continue;
		}
		p->pcm_n = n;
		p->pcm_off = 0;
		p->pcm_rate = rate;
		p->pcm_pts = p->ap.pkt.pts_us;
		/* after a seek: what is before the place asked for goes */
		if (p->pcm_pts < p->drop_before) {
			int64_t skip = media_rescale(p->drop_before - p->pcm_pts,
						     rate, 1000000);

			p->pcm_off = skip >= n ? n : (int)skip;
		}
		if (p->voice == NULL) {
			/* no sound to be had: the player keeps time by the
			 * clock */
			p->pcm_off = p->pcm_n;
			media_lock(&p->lock);
			p->ready_data = 1;
			media_unlock(&p->lock);
		}
	}
	if (did && p->voice != NULL && aout_voice_queued(p->voice) > 0) {
		media_lock(&p->lock);
		p->ready_data = 1;
		media_unlock(&p->lock);
	}
	return did;
}

/*
 * How far behind the clock the decoder may fall before it leaves out
 * pictures nothing refers to, and before it skips to the next key
 * frame (VitaSurf), as ExoPlayer drops to a key frame half a second
 * late: build 984's log had YouTube's picture 4.6 s behind its sound
 * after a minute, the lag of each stretch the page's script held the
 * main thread never made up.
 */
#define BEHIND_DISPOSE_US 100000
#define BEHIND_KEY_US 500000

static bool work_video(struct mplayer *p)
{
	bool did = false;
	int guard;

	for (guard = 0; guard < 8; guard++) {
		int full, ret;
		int64_t clock;
		bool run;

		media_lock(&p->lock);
		full = full_slots_locked(p);
		/* two decoded ahead and one free for the decoder, as with
		 * four slots; held ones are no room (VitaSurf) */
		if (free_slots_locked(p) < 2)
			full = 2 + p->reorder;
		clock = p->now_us;
		run = p->running && !p->seeking;
		if (full >= 2 + p->reorder || p->v_eof) {
			media_unlock(&p->lock);
			break;
		}
		media_unlock(&p->lock);
		ret = next_packet(p, p->vtrack, &p->vp);
		if (ret == MR_WAIT) {
			break;
		}
		if (ret == MR_END) {
			vdec_drain(p->vdec, frame_out, p);
			p->v_eof = true;
			did = true;
			break;
		}
		if (ret != MR_OK) {
			fail(p, MP_ERR_NETWORK, "the video's data failed");
			return true;
		}
		did = true;
		if (p->vdec == NULL) {
			return true;	/* as in work_audio() */
		}
		if (run && !p->vp.pkt.key && !p->need_key) {
			int64_t behind = clock - p->vp.pkt.pts_us;

			if (behind > BEHIND_KEY_US) {
				vdec_flush(p->vdec);
				p->need_key = true;
				p->n_keyskip++;
			} else if (behind > BEHIND_DISPOSE_US &&
				   p->v_len_size > 0 &&
				   h264_au_disposable(p->pkt_buf,
						      p->vp.pkt.size,
						      p->v_len_size)) {
				p->n_disposed++;
				continue;
			}
		}
		if (p->need_key && !p->vp.pkt.key) {
			continue;
		}
		p->need_key = false;
		if (p->vp.pkt.dur_us > 0) {
			p->frame_dur = p->vp.pkt.dur_us;
		}
		if ((p->vdec_cdm ?
		     vdec_decode_cdm(p->vdec, p->pkt_buf, p->vp.pkt.size,
				     p->vp.pkt.pts_us, p->vp.pkt.key,
				     frame_out, p,
				     /* a protected track may begin clear */
				     p->vcur.cdm_encrypted ?
				     &p->vcur.cdm_crypt : NULL,
				     p->vcur.cdm_iv, p->vcur.cdm_iv_size,
				     p->vcur.cdm_subs, p->vcur.cdm_n_subs) :
		     vdec_decode(p->vdec, p->pkt_buf, p->vp.pkt.size,
				 p->vp.pkt.pts_us, p->vp.pkt.key, frame_out,
				 p)) < 0) {
			/* one broken picture: the next key frame mends it */
			p->need_key = true;
		}
	}
	return did;
}

static bool work(struct mplayer *p)
{
	bool did = false;
	uint32_t gen;
	int64_t seek_us;

	media_lock(&p->lock);
	gen = p->seek_gen;
	seek_us = p->seek_us;
	media_unlock(&p->lock);

	p->wanted = -1;
	if (p->mse != NULL && p->st == PS_SNIFF) {
		if (!open_mse_tracks(p)) {
			return false;
		}
		p->st = PS_READY;
		p->done_seek_gen = gen;
		if (seek_us > 0) {
			do_seek(p, seek_us);
		}
		did = true;
	}
	switch (p->st) {
	case PS_SNIFF: {
		uint8_t head[DEMUX_SNIFF_BYTES];
		int64_t size = bytestore_size(p->store);
		uint32_t n = DEMUX_SNIFF_BYTES;
		int ret;

		if (size >= 0 && size < n) {
			n = (uint32_t)size;
		}
		if (n == 0) {
			if (size == 0) {
				fail(p, MP_ERR_SRC_NOT_SUPPORTED,
				     "the resource is empty");
			}
			return false;
		}
		ret = p->rd.read(p->rd.ctx, 0, head, n);
		if (ret == MR_WAIT) {
			p->wanted = 0;
			return false;
		}
		if (ret != MR_OK) {
			fail(p, MP_ERR_NETWORK, "the resource could not be read");
			return true;
		}
		p->fmt = demux_sniff(head, n);
		p->adts = p->fmt == DF_ADTS;
		p->dmx = demux_open(p->fmt);
		if (p->dmx == NULL) {
			char m[96];

			snprintf(m, sizeof(m), "%s is not a format played here",
				 demux_format_name(p->fmt));
			fail(p, MP_ERR_SRC_NOT_SUPPORTED, m);
			return true;
		}
		p->st = PS_HEADER;
		did = true;
	}
		/* fall through */
	case PS_HEADER: {
		int ret;

		p->rd.size = bytestore_size(p->store);
		ret = demux_parse_header(p->dmx, &p->rd);
		if (ret == MR_WAIT) {
			p->wanted = demux_wanted_offset(p->dmx);
			return did;
		}
		if (ret != MR_OK) {
			fail(p, MP_ERR_SRC_NOT_SUPPORTED,
			     "the resource's header could not be read");
			return true;
		}
		if (!open_tracks(p)) {
			return true;
		}
		p->st = PS_READY;
		p->done_seek_gen = gen;
		if (seek_us > 0) {
			do_seek(p, seek_us);
		}
		did = true;
		break;
	}
	case PS_READY:
		break;
	case PS_FAILED:
		return false;
	}
	if (p->store != NULL) {
		p->rd.size = bytestore_size(p->store);
	}
	if (gen != p->done_seek_gen) {
		p->done_seek_gen = gen;
		do_seek(p, seek_us);
		did = true;
	}
	if (p->atrack >= 0) {
		did |= work_audio(p);
	}
	if (p->vtrack >= 0 && p->st == PS_READY) {
		did |= work_video(p);
	}
	media_lock(&p->lock);
	if ((p->vtrack < 0 || p->v_eof) && (p->atrack < 0 || p->a_eof) &&
	    !p->duration_exact && p->end_seen > 0 &&
	    p->end_seen > p->duration_us) {
		/* the end came later than the guess: the HTML standard
		 * has the duration follow, with a durationchange */
		p->duration_us = p->end_seen;
		p->events |= MPE_DURATION;
	} else if (!p->duration_exact && p->dmx != NULL &&
		   p->st == PS_READY) {
		int64_t d = demux_duration_us(p->dmx);

		if (d > 0 && llabs(d - p->duration_us) > 500000 &&
		    !(p->v_eof || p->a_eof)) {
			p->duration_us = d;
			p->events |= MPE_DURATION;
		}
	}
	if (gen == p->seek_gen && !p->seek_done) {
		bool v_ok = p->vtrack < 0 || p->v_eof || full_slots_locked(p) > 0;
		bool a_ok = p->atrack < 0 || p->a_eof || p->audio_base_set ||
			p->voice == NULL;

		if (v_ok && a_ok) {
			p->seek_done = true;
		}
	}
	media_unlock(&p->lock);
	return did;
}

#ifdef __vita__
static int media_thread(SceSize args, void *argp)
#else
static void *media_thread(void *argp)
#endif
{
#ifdef __vita__
	(void)args;
#endif
	(void)argp;
	for (;;) {
		struct mplayer *p;
		bool any = false;

		media_lock(&list_lock);
		p = players;
		while (p != NULL) {
			struct mplayer *next;
			bool did;

			if (p->dying) {
				p = p->next;
				continue;
			}
			p->busy = true;
			media_unlock(&list_lock);
			did = work(p);
			media_lock(&list_lock);
			p->busy = false;
			next = p->next;
			any |= did;
			p = next;
		}
		media_unlock(&list_lock);
		if (!any) {
#ifdef __vita__
			sceKernelDelayThread(5000);
#else
			usleep(5000);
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
	if (thread_started) {
		return true;
	}
	media_mutex_init(&list_lock, "vitasurf_media");
#ifdef __vita__
	{
		/* on the second and third cores, above the compile threads:
		 * a late picture is seen */
		SceUID thid = sceKernelCreateThread("vitasurf_media",
						    media_thread,
						    0x10000100 + 2, 256 * 1024,
						    0,
						    SCE_KERNEL_CPU_MASK_USER_1 |
						    SCE_KERNEL_CPU_MASK_USER_2,
						    NULL);

		if (thid < 0 || sceKernelStartThread(thid, 0, NULL) < 0) {
			vita_log("media: no media thread (0x%08x)",
				 (unsigned int)thid);
			return false;
		}
	}
#else
	{
		pthread_t t;
		pthread_attr_t attr;

		pthread_attr_init(&attr);
		pthread_attr_setstacksize(&attr, 512 * 1024);
		pthread_attr_setdetachstate(&attr, PTHREAD_CREATE_DETACHED);
		if (pthread_create(&t, &attr, media_thread, NULL) != 0) {
			pthread_attr_destroy(&attr);
			return false;
		}
		pthread_attr_destroy(&attr);
	}
#endif
	thread_started = true;
	return true;
}

/* --- the main thread's side ------------------------------------------- */

struct mplayer *mplayer_new(struct bytestore *store)
{
	struct mplayer *p;

	if (!start_thread()) {
		return NULL;
	}
	p = calloc(1, sizeof(*p));
	if (p == NULL) {
		return NULL;
	}
	p->frame_mem = frame_mem;
	media_mutex_init(&p->lock, "vitasurf_player");
	p->store = store;
	p->rd.read = bytestore_read;
	p->rd.ctx = store;
	p->rd.size = -1;
	p->volume = 1.0;
	p->rate = 1.0;
	p->cur = -1;
	p->vtrack = p->atrack = -1;
	p->duration_us = -1;
	p->wanted = -1;
	p->seek_done = true;
	media_lock(&list_lock);
	p->next = players;
	players = p;
	media_unlock(&list_lock);
	return p;
}

struct mplayer *mplayer_new_mse(struct mse_source *src)
{
	struct mplayer *p;

	if (!start_thread()) {
		return NULL;
	}
	p = calloc(1, sizeof(*p));
	if (p == NULL) {
		return NULL;
	}
	p->frame_mem = frame_mem;
	media_mutex_init(&p->lock, "vitasurf_player");
	mse_source_ref(src);
	p->mse = src;
	p->rd.size = -1;
	p->volume = 1.0;
	p->rate = 1.0;
	p->cur = -1;
	p->vtrack = p->atrack = -1;
	p->duration_us = -1;
	p->wanted = -1;
	p->seek_done = true;
	media_lock(&list_lock);
	p->next = players;
	players = p;
	media_unlock(&list_lock);
	return p;
}

static void player_destroy(struct mplayer *p)
{
	int i;

	vdec_close(p->vdec);
	adec_close(p->adec);
	aout_voice_free(p->voice);
	demux_close(p->dmx);
	mse_cfg_unref(p->vcur.cfg);
	mse_cfg_unref(p->acur.cfg);
	mse_cursor_clear(&p->vcur);
	mse_cursor_clear(&p->acur);
	mse_source_unref(p->mse);
	for (i = 0; i < FRAME_SLOTS; i++) {
		free(p->slots[i].rgba);
		/* the frontend frees it once the GPU has done with it */
		if (p->slots[i].handle != NULL)
			p->frame_mem->release(p->slots[i].handle);
	}
	free(p->pkt_buf);
	free(p->pcm);
	media_mutex_destroy(&p->lock);
	free(p);
}

void mplayer_free(struct mplayer *p)
{
	struct mplayer **pp;

	if (p == NULL) {
		return;
	}
	if (p->has_video) {
		/* where its pictures went (VitaSurf): build 975's log had
		 * YouTube's player playing with nothing to say whether any
		 * picture was decoded or shown */
		media_lock(&p->lock);
		vita_log("media: the player was given %u pictures and showed "
			 "%u (%u of them put up by the surface's own thread, "
			 "%u before the place it played from, %u with no "
			 "room); its clock at %d ms, the picture shown at %d ms",
			 p->n_given, p->n_shown, p->n_presented, p->n_early,
			 p->n_noroom,
			 (int)(p->now_us / 1000), p->cur >= 0 ?
			 (int)(p->slots[p->cur].pts / 1000) : -1);
		vita_log("media: behind its clock it left out %u pictures "
			 "nothing refers to and skipped to a key frame %u "
			 "times; copying a picture out took %u us on average, "
			 "%u us at most",
			 p->n_disposed, p->n_keyskip,
			 (unsigned int)(p->n_given > p->n_early ?
				p->copy_us / (p->n_given - p->n_early) : 0),
			 (unsigned int)p->copy_max_us);
		media_unlock(&p->lock);
	}
	if (p->voice != NULL) {
		aout_voice_pause(p->voice, true);
	}
	for (;;) {
		bool busy;

		media_lock(&list_lock);
		busy = p->busy;
		if (!busy) {
			for (pp = &players; *pp != NULL; pp = &(*pp)->next) {
				if (*pp == p) {
					*pp = p->next;
					break;
				}
			}
		} else {
			p->dying = true;
		}
		media_unlock(&list_lock);
		if (!busy) {
			break;
		}
		/* the thread is in the middle of a decode: wait it out */
#ifdef __vita__
		sceKernelDelayThread(1000);
#else
		usleep(1000);
#endif
	}
	player_destroy(p);
}

static void clock_rebase(struct mplayer *p)
{
	p->base_t = p->now_us;
	p->base_now = media_now_us();
}

void mplayer_play(struct mplayer *p)
{
	media_lock(&p->lock);
	if (p->ended) {
		/* play() after the end starts again, as the HTML standard
		 * seeks to the start */
		p->ended = false;
		p->now_us = 0;
		p->seek_us = 0;
		p->seek_gen++;
		p->seek_done = false;
		p->seeking = true;
		p->seek_target = 0;
	}
	p->playing = true;
	clock_rebase(p);
	media_unlock(&p->lock);
}

void mplayer_pause(struct mplayer *p)
{
	media_lock(&p->lock);
	p->playing = false;
	p->running = false;
	if (p->voice != NULL) {
		aout_voice_pause(p->voice, true);
	}
	media_unlock(&p->lock);
}

void mplayer_seek(struct mplayer *p, double t)
{
	int64_t us = (int64_t)(t * 1000000.0);

	if (us < 0) {
		us = 0;
	}
	media_lock(&p->lock);
	if (p->duration_us > 0 && us > p->duration_us) {
		us = p->duration_us;
	}
	p->seek_us = us;
	p->seek_gen++;
	p->seek_done = false;
	p->seeking = true;
	p->seek_target = us;
	p->now_us = us;
	p->ended = false;
	p->audio_done = false;
	p->running = false;
	if (p->voice != NULL) {
		aout_voice_pause(p->voice, true);
	}
	media_unlock(&p->lock);
}

void mplayer_volume(struct mplayer *p, double volume, bool muted)
{
	media_lock(&p->lock);
	p->volume = volume;
	p->muted = muted;
	if (p->voice != NULL) {
		aout_voice_volume(p->voice, (float)volume,
				  muted || p->sink != NULL);
	}
	media_unlock(&p->lock);
}

void mplayer_set_sink(struct mplayer *p, mplayer_sink_fn fn, void *ctx)
{
	bool again;

	media_lock(&p->lock);
	p->sink = fn;
	p->sink_ctx = ctx;
	if (p->voice != NULL) {
		aout_voice_volume(p->voice, (float)p->volume,
				  fn != NULL || p->muted);
	}
	/* the sound already queued in the voice went the other way: it is
	 * decoded again from where the player is, for where it goes now,
	 * and the page hears no seek */
	again = p->voice != NULL && aout_voice_queued(p->voice) > 0 &&
		!p->seeking && !p->ended;
	media_unlock(&p->lock);
	if (again) {
		int64_t at;

		media_lock(&p->lock);
		at = p->now_us;
		media_unlock(&p->lock);
		mplayer_seek(p, (double)at / 1000000.0);
		media_lock(&p->lock);
		p->quiet_seek = true;
		media_unlock(&p->lock);
	}
}

void mplayer_rate(struct mplayer *p, double rate)
{
	media_lock(&p->lock);
	if (rate > 0) {
		p->rate = rate;
		clock_rebase(p);
		if (p->voice != NULL) {
			aout_voice_speed(p->voice, rate);
		}
	}
	media_unlock(&p->lock);
}

/* seconds of the resource in hand ahead of the clock: what is read and
 * not yet played, and the bytes after it at the resource's bit rate,
 * known from its size and length or else from what has been read */
static double ahead_seconds_locked(struct mplayer *p)
{
	int64_t size;

	if (p->mse != NULL) {
		return mse_ahead(p->mse, p->now_us);
	}
	size = bytestore_size(p->store);
	int64_t from = p->last_read;
	int64_t until;
	double read_ahead = (double)(p->end_seen - p->now_us) / 1e6;
	double bps = 0;

	if (read_ahead < 0) {
		read_ahead = 0;
	}
	until = bytestore_have_until(p->store, from);
	if (size >= 0 && until >= size) {
		return INFINITY;
	}
	if (size > 0 && p->duration_us > 0) {
		bps = (double)size * 1e6 / (double)p->duration_us;
	} else if (p->end_seen > 100000 && from > 0) {
		bps = (double)from * 1e6 / (double)p->end_seen;
	}
	if (bps <= 0) {
		return (until - from) > 1024 * 1024 ? INFINITY : read_ahead;
	}
	return read_ahead + (double)(until - from) / bps;
}

/* the clock moved on to now: by the sound heard, else by the time */
static void clock_advance_locked(struct mplayer *p, int64_t now)
{
	int64_t t;

	if (!p->running) {
		return;
	}
	if (p->voice != NULL && p->audio_base_set && !p->audio_done &&
	    p->audio_rate > 0) {
		t = p->audio_base_us + (int64_t)(aout_voice_heard(p->voice) *
			1e6 / p->audio_rate);
	} else {
		t = p->base_t + (int64_t)((double)(now - p->base_now) *
					  p->rate);
	}
	if (t > p->now_us) {
		p->now_us = t;
	}
	if (p->duration_exact && p->now_us > p->duration_us) {
		p->now_us = p->duration_us;
	}
}

/* the slot of the latest picture due by the clock, or -1; *ahead says
 * whether one waits beyond it */
static int due_slot_locked(struct mplayer *p, bool *ahead)
{
	int i, j, best = -1;
	/* nothing to wait for at the end, or with no room to decode into */
	bool all = p->v_eof || free_slots_locked(p) < 2;

	*ahead = false;
	for (i = 0; i < FRAME_SLOTS; i++) {
		struct slot *s = &p->slots[i];

		if (!s->full || i == p->cur) {
			continue;
		}
		/* too late: a later one has been shown */
		if (p->shown_any && s->pts < p->shown_pts && !s->held) {
			s->full = false;
			continue;
		}
		if (s->pts <= p->now_us + 5000) {
			int later = 0;

			for (j = 0; j < FRAME_SLOTS; j++) {
				later += j != p->cur && p->slots[j].full &&
					p->slots[j].pts > s->pts;
			}
			if (!all && later < p->reorder) {
				continue; /* an earlier one may yet come */
			}
			if (best < 0 || s->pts > p->slots[best].pts) {
				best = i;
			}
		} else {
			*ahead = true;
		}
	}
	return best;
}

/* slot best is the picture shown now; the ones before it go */
static void show_slot_locked(struct mplayer *p, int best)
{
	int i;

	p->want_show = false;
	for (i = 0; i < FRAME_SLOTS; i++) {
		if (i != best && p->slots[i].full &&
		    p->slots[i].pts <= p->slots[best].pts) {
			p->slots[i].full = false;
		}
	}
	if (p->cur >= 0 && p->cur != best) {
		p->slots[p->cur].full = false;
	}
	p->cur = best;
	p->shown_any = true;
	p->shown_pts = p->slots[best].pts;
	p->cur_new = true;
	p->events |= MPE_FRAME;
	p->n_shown++;
}

void mplayer_status(struct mplayer *p, struct mplayer_status *st)
{
	int64_t now = media_now_us();
	double ahead;
	bool have_frame_ahead;
	int i, best;

	memset(st, 0, sizeof(*st));
	media_lock(&p->lock);
	ahead = ahead_seconds_locked(p);

	if (p->mse != NULL && p->st == PS_READY) {
		int64_t d = mse_duration(p->mse);

		d = d == INT64_MAX ? -1 : d;
		if (d != p->duration_us) {
			p->duration_us = d;
			p->duration_exact = d >= 0;
			p->events |= MPE_DURATION;
		}
	}
	if (p->seeking && p->seek_done) {
		p->seeking = false;
		p->now_us = p->seek_target;
		if (!p->quiet_seek) {
			p->events |= MPE_SEEKED;
		}
		p->quiet_seek = false;
		p->want_show = true;
		clock_rebase(p);
	}

	/* the clock */
	clock_advance_locked(p, now);

	/* the picture: the latest due */
	best = due_slot_locked(p, &have_frame_ahead);
	if (best < 0 && !p->seeking && (p->cur < 0 || p->want_show) &&
	    !p->running) {
		/* paused, or not yet started: the first picture there is,
		 * at or after the place */
		for (i = 0; i < FRAME_SLOTS; i++) {
			if (p->slots[i].full && i != p->cur &&
			    (best < 0 || p->slots[i].pts < p->slots[best].pts)) {
				best = i;
			}
		}
	}
	if (best >= 0 && !p->seeking) {
		show_slot_locked(p, best);
	}

	/* the end, and waiting */
	if (p->st == PS_READY && !p->seeking) {
		bool v_done = p->vtrack < 0 ||
			(p->v_eof && full_slots_locked(p) == 0);
		bool a_drained = p->voice == NULL ||
			(aout_voice_drained(p->voice) && p->pcm_off >= p->pcm_n);
		bool a_done = p->atrack < 0 || (p->a_eof && a_drained);

		if (p->atrack >= 0 && p->a_eof && a_drained && !p->audio_done) {
			/* the sound ended first: time goes on by the clock */
			p->audio_done = true;
			clock_rebase(p);
		}
		if (p->playing && v_done && a_done && !p->ended) {
			p->ended = true;
			p->running = false;
			p->events |= MPE_ENDED;
			if (p->duration_exact) {
				p->now_us = p->duration_us;
			} else if (p->now_us > p->duration_us) {
				p->duration_us = p->now_us;
				p->events |= MPE_DURATION;
			}
		} else if (p->playing && !p->ended) {
			bool starved_v = p->vtrack >= 0 && !p->v_eof &&
				!have_frame_ahead && best < 0 &&
				p->cur >= 0 &&
				p->now_us > p->slots[p->cur].pts +
				(p->frame_dur > 0 ? p->frame_dur : 40000) * 3;
			bool starved_a = p->voice != NULL && !p->audio_done &&
				!p->a_eof && p->audio_base_set &&
				aout_voice_drained(p->voice);
			bool fed = (p->vtrack < 0 || p->v_eof ||
				    full_slots_locked(p) >= 1) &&
				(p->voice == NULL || p->audio_done || p->a_eof ||
				 aout_voice_queued(p->voice) > AOUT_RATE / 10);

			if (p->running && (starved_v || starved_a)) {
				p->waiting = true;
				p->running = false;
				p->events |= MPE_WAITING;
			} else if (!p->running && p->ready_data && fed &&
				   (ahead >= (p->waiting ? 2.0 : 0.5) ||
				    ((p->v_eof || p->vtrack < 0) &&
				     (p->a_eof || p->atrack < 0)))) {
				if (p->waiting) {
					p->events |= MPE_PLAYING;
				}
				p->waiting = false;
				p->running = true;
				clock_rebase(p);
			}
		}
	}
	if (p->voice != NULL) {
		aout_voice_pause(p->voice, !p->running);
	}

	st->ended = p->ended;
	st->waiting = p->waiting;
	st->seeking = p->seeking;
	st->has_video = p->has_video;
	st->has_audio = p->has_audio;
	st->video_width = p->vw;
	st->video_height = p->vh;
	st->duration = p->duration_us >= 0 ? p->duration_us / 1e6 : NAN;
	st->current_time = p->now_us / 1e6;
	st->error = p->error;
	memcpy(st->error_msg, p->msg, sizeof(st->error_msg));
	st->events = p->events;
	p->events = 0;
	st->format = demux_format_name(p->fmt);
	if (p->error != 0 || p->st < PS_READY) {
		st->ready_state = MP_HAVE_NOTHING;
	} else if (!p->ready_data || p->seeking) {
		st->ready_state = MP_HAVE_METADATA;
	} else if (ahead >= 3.0 || p->ended || (p->v_eof && p->a_eof)) {
		st->ready_state = MP_HAVE_ENOUGH_DATA;
	} else if (ahead >= 0.5) {
		st->ready_state = MP_HAVE_FUTURE_DATA;
	} else {
		st->ready_state = MP_HAVE_CURRENT_DATA;
	}
	st->buffered_end = st->current_time + (isinf(ahead) ?
		(p->duration_us > 0 ? 1e9 : 0) : ahead);
	if (p->duration_us > 0 && st->buffered_end > p->duration_us / 1e6) {
		st->buffered_end = p->duration_us / 1e6;
	}
	media_unlock(&p->lock);
}

double mplayer_time(struct mplayer *p)
{
	int64_t t;

	media_lock(&p->lock);
	if (!p->seeking && p->st == PS_READY) {
		clock_advance_locked(p, media_now_us());
	}
	t = p->now_us;
	media_unlock(&p->lock);
	return t / 1e6;
}

bool mplayer_frame_waiting(struct mplayer *p)
{
	bool r;

	media_lock(&p->lock);
	r = p->cur >= 0 && p->cur_new;
	media_unlock(&p->lock);
	return r;
}

bool mplayer_take_frame(struct mplayer *p, uint8_t *dst, int dst_stride,
			int w, int h, bool bgra)
{
	struct slot *s;
	int x, y;

	media_lock(&p->lock);
	if (p->cur < 0 || !p->cur_new || w <= 0 || h <= 0) {
		media_unlock(&p->lock);
		return false;
	}
	s = &p->slots[p->cur];
	p->cur_new = false;
	/* the slot stays full while it is cur: the thread leaves it be */
	media_unlock(&p->lock);
	/* on the main thread, every picture: no division a pixel, which
	 * the Cortex-A9 does in software, two of them for each of 230,400
	 * pixels a 640x360 picture (VitaSurf); the source is stepped
	 * through in 16.16 fixed point, and a picture at its own width
	 * has its red and blue swapped a word at a time */
	{
		uint32_t sx = (uint32_t)(((uint64_t)s->w << 16) / (uint32_t)w);
		uint32_t sy = (uint32_t)(((uint64_t)s->h << 16) / (uint32_t)h);
		uint32_t fy = 0;

		for (y = 0; y < h; y++, fy += sy) {
			const uint8_t *src = (s->in_gpu ? s->rgba_gpu :
					s->rgba) + (size_t)(fy >> 16) *
					s->stride;
			uint8_t *o = dst + (size_t)y * dst_stride;

			if (w == s->w && !bgra) {
				memcpy(o, src, (size_t)w * 4);
				continue;
			}
			if (w == s->w) {
				for (x = 0; x < w; x++) {
					uint32_t v;

					memcpy(&v, src + 4 * x, 4);
					/* bytes r g b a in memory, little
					 * endian: swap the low and third */
					v = (v & 0x0000ff00u) |
						((v & 0x000000ffu) << 16) |
						((v >> 16) & 0x000000ffu) |
						0xff000000u;
					memcpy(o + 4 * x, &v, 4);
				}
				continue;
			}
			{
				uint32_t fx = 0;

				/* a word a pixel, as at the picture's own
				 * width, where it was a byte at a time */
				for (x = 0; x < w; x++, fx += sx) {
					uint32_t v;

					memcpy(&v, src + (size_t)(fx >> 16) * 4,
							4);
					if (bgra)
						v = (v & 0x0000ff00u) |
							((v & 0x000000ffu) <<
							 16) |
							((v >> 16) &
							 0x000000ffu);
					v |= 0xff000000u;
					memcpy(o + 4 * x, &v, 4);
				}
			}
		}
	}
	return true;
}

bool mplayer_take_handle(struct mplayer *p, void **handle, int *w, int *h,
			 int *slot)
{
	struct slot *s;

	media_lock(&p->lock);
	if (p->cur < 0 || !p->cur_new || !p->slots[p->cur].in_gpu ||
	    p->slots[p->cur].handle == NULL) {
		media_unlock(&p->lock);
		return false;
	}
	s = &p->slots[p->cur];
	p->cur_new = false;
	s->held = true;
	*handle = s->handle;
	*w = s->w;
	*h = s->h;
	*slot = p->cur;
	media_unlock(&p->lock);
	return true;
}

bool mplayer_take_due_handle(struct mplayer *p, void **handle, int *w,
			     int *h, int *slot)
{
	struct slot *s;
	bool ahead;
	int best;

	media_lock(&p->lock);
	/* only while it plays: a seek, a pause and the first picture are
	 * the main thread's, with their events */
	if (!p->running || p->seeking || p->st != PS_READY) {
		media_unlock(&p->lock);
		return false;
	}
	clock_advance_locked(p, media_now_us());
	best = due_slot_locked(p, &ahead);
	if (best < 0 || !p->slots[best].in_gpu ||
	    p->slots[best].handle == NULL) {
		media_unlock(&p->lock);
		return false;
	}
	show_slot_locked(p, best);
	s = &p->slots[best];
	p->cur_new = false;
	p->n_presented++;
	s->held = true;
	*handle = s->handle;
	*w = s->w;
	*h = s->h;
	*slot = best;
	media_unlock(&p->lock);
	return true;
}

void mplayer_describe(struct mplayer *p, char *buf, size_t len)
{
	int i, full = 0, held = 0, freeslots;
	double ahead;
	char hand[32];

	media_lock(&p->lock);
	for (i = 0; i < FRAME_SLOTS; i++) {
		if (p->slots[i].full) full++;
		if (p->slots[i].held) held++;
	}
	freeslots = free_slots_locked(p);
	ahead = ahead_seconds_locked(p);
	/* the whole of what is left in hand (an ended stream, a file all
	 * come) reads as that, not as a huge figure (VitaSurf) */
	if (ahead > 1e6)
		snprintf(hand, sizeof(hand), "the rest of it");
	else
		snprintf(hand, sizeof(hand), "%.1f s", ahead);
	snprintf(buf, len, "its clock at %d ms (%s%s), the picture shown at "
		 "%d ms, %s in hand; slots %d full, %d held for the GPU, "
		 "%d free; %u pictures given, %u shown, %u of them by the "
		 "surface's thread",
		 (int)(p->now_us / 1000),
		 p->running ? "running" : p->playing ? "waiting" : "paused",
		 p->seeking ? ", seeking" : "",
		 p->cur >= 0 ? (int)(p->slots[p->cur].pts / 1000) : -1,
		 hand, full, held, freeslots, p->n_given, p->n_shown,
		 p->n_presented);
	media_unlock(&p->lock);
}

void mplayer_release_slot(struct mplayer *p, int slot)
{
	if (slot < 0 || slot >= FRAME_SLOTS) {
		return;
	}
	media_lock(&p->lock);
	p->slots[slot].held = false;
	media_unlock(&p->lock);
}

int64_t mplayer_read_offset(struct mplayer *p)
{
	int64_t v;

	media_lock(&p->lock);
	v = p->last_read;
	media_unlock(&p->lock);
	return v;
}

int64_t mplayer_wanted_offset(struct mplayer *p)
{
	int64_t w = p->wanted;

	if (w < 0 && p->store != NULL) {
		w = bytestore_missed(p->store);
	}
	return w;
}

bool mplayer_wants_data(struct mplayer *p)
{
	bool v;

	media_lock(&p->lock);
	v = p->playing || p->st < PS_READY || !p->ready_data || p->seeking;
	media_unlock(&p->lock);
	return v;
}

uint32_t mplayer_bytes(struct mplayer *p)
{
	uint32_t n = 0;
	int i;

	media_lock(&p->lock);
	for (i = 0; i < FRAME_SLOTS; i++) {
		n += (uint32_t)p->slots[i].cap;
	}
	media_unlock(&p->lock);
	return n + p->pkt_cap + (p->dmx ? demux_bytes(p->dmx) : 0);
}
