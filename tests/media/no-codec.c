/* A codec backend that decodes nothing, for the tests of the media code
 * that need no pictures or compressed sound, on machines with no
 * libavcodec (run.sh builds them for 32-bit ARM with it). */
#include <stdio.h>
#include "cenc.h"
#include "codec_soft.h"

struct backend_vdec { int x; };
struct backend_adec { int x; };

bool backend_video_supported(enum media_codec c, int profile, int level,
			     int width, int height)
{
	(void)c; (void)profile; (void)level; (void)width; (void)height;
	return false;
}

bool backend_audio_supported(enum media_codec c)
{
	(void)c;
	return false;
}

struct backend_vdec *backend_vdec_open(const struct media_track_info *info,
				       char *why, size_t why_len)
{
	(void)info;
	snprintf(why, why_len, "no codec");
	return NULL;
}

int backend_vdec_decode(struct backend_vdec *v, const uint8_t *data,
			uint32_t len, int64_t pts_us, bool key,
			vdec_out_fn out, void *ctx)
{
	(void)v; (void)data; (void)len; (void)pts_us; (void)key; (void)out;
	(void)ctx;
	return -1;
}

void backend_vdec_drain(struct backend_vdec *v, vdec_out_fn out, void *ctx)
{
	(void)v; (void)out; (void)ctx;
}

void backend_vdec_flush(struct backend_vdec *v) { (void)v; }
void backend_vdec_close(struct backend_vdec *v) { (void)v; }

struct backend_adec *backend_adec_open(const struct media_track_info *info,
				       bool adts, char *why, size_t why_len)
{
	(void)info; (void)adts;
	snprintf(why, why_len, "no codec");
	return NULL;
}

int backend_adec_decode(struct backend_adec *a, const uint8_t *data,
			uint32_t len, int16_t *out, int max_frames,
			int *rate, int *channels)
{
	(void)a; (void)data; (void)len; (void)out; (void)max_frames;
	(void)rate; (void)channels;
	return -1;
}

void backend_adec_flush(struct backend_adec *a) { (void)a; }
void backend_adec_close(struct backend_adec *a) { (void)a; }

bool soft_audio_supported(enum media_codec c) { (void)c; return false; }

bool soft_video_supported(enum media_codec c, int width, int height)
{
	(void)c; (void)width; (void)height;
	return false;
}

struct soft_adec *soft_adec_open(const struct media_track_info *info,
				 char *why, size_t why_len)
{
	(void)info;
	snprintf(why, why_len, "no codec");
	return NULL;
}

int soft_adec_decode(struct soft_adec *a, const uint8_t *data, uint32_t len,
		     int16_t *out, int max_frames, int *rate, int *channels)
{
	(void)a; (void)data; (void)len; (void)out; (void)max_frames;
	(void)rate; (void)channels;
	return -1;
}

void soft_adec_flush(struct soft_adec *a) { (void)a; }
void soft_adec_close(struct soft_adec *a) { (void)a; }

struct soft_vdec *soft_vdec_open(const struct media_track_info *info,
				 char *why, size_t why_len)
{
	(void)info;
	snprintf(why, why_len, "no codec");
	return NULL;
}

int soft_vdec_decode(struct soft_vdec *v, const uint8_t *data, uint32_t len,
		     int64_t pts_us, vdec_out_fn out, void *ctx)
{
	(void)v; (void)data; (void)len; (void)pts_us; (void)out; (void)ctx;
	return -1;
}

void soft_vdec_flush(struct soft_vdec *v) { (void)v; }
void soft_vdec_close(struct soft_vdec *v) { (void)v; }

/* nor does it decrypt anything */
bool cenc_scheme_supported(uint32_t scheme)
{
	(void)scheme;
	return false;
}

bool cenc_decrypt(uint32_t scheme, const uint8_t key[16], const uint8_t *iv,
		  unsigned int iv_size, unsigned int crypt, unsigned int skip,
		  uint8_t *data, uint32_t len, const uint8_t *subs,
		  unsigned int n_subs)
{
	(void)scheme; (void)key; (void)iv; (void)iv_size; (void)crypt;
	(void)skip; (void)data; (void)len; (void)subs; (void)n_subs;
	return false;
}
