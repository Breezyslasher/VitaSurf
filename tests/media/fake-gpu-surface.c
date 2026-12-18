/*
 * A stand-in for the Vita surface's GPU video (vita/surface/vita.c), for
 * the native harness (VitaSurf). Built into nsmonkey with qjs.c compiled
 * with -DVITASURF_GPU_VIDEO, it gives the players their pictures in
 * memory of its own, hands each slot back a tick after the next picture
 * is shown, as the GPU does once a frame drawn after it has rendered,
 * and plays the frontend's part in the page's redraw: a video the page
 * draws is placed, and the page paints its picture black. Each step is
 * logged:
 *
 *   GPUVIDEO SHOW id slot WxH
 *   GPUVIDEO PLACE id x0 y0 x1 y1 clip x0 y0 x1 y1
 *   GPUVIDEO REACHED id
 *   GPUVIDEO RELEASE id slot
 *   GPUVIDEO CLOSE id
 *
 * and at exit how many pictures were made and let go, which must agree.
 */
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "libnsfb.h"
#include "vita_surface.h"
#include "netsurf/types.h"

#define FG_MAX 8

static struct {
	int id, slot, prev_slot;
	bool placed;
	nsfb_bbox_t pic, clip;
} fg[FG_MAX];
static int fg_made, fg_freed;
static bool fg_exit_set;

static void fg_report(void)
{
	printf("GPUVIDEO PICTURES made %d let go %d\n", fg_made, fg_freed);
	fflush(stdout);
}

static int fg_find(int id, bool make)
{
	int i;

	for (i = 0; i < FG_MAX; i++)
		if (fg[i].id == id)
			return i;
	if (!make)
		return -1;
	for (i = 0; i < FG_MAX; i++)
		if (fg[i].id == 0) {
			memset(&fg[i], 0, sizeof(fg[i]));
			fg[i].id = id;
			fg[i].slot = fg[i].prev_slot = -1;
			return i;
		}
	return -1;
}

bool vita_surface_video_on(void)
{
	if (!fg_exit_set) {
		fg_exit_set = true;
		atexit(fg_report);
	}
	return getenv("VITASURF_NO_FAKE_GPU") == NULL;
}

void *vita_surface_video_alloc(int w, int h, uint8_t **pixels, int *stride)
{
	int st = ((w + 7) & ~7) * 4;
	uint8_t *p = malloc((size_t)st * (size_t)h);

	if (p == NULL)
		return NULL;
	*pixels = p;
	*stride = st;
	__atomic_add_fetch(&fg_made, 1, __ATOMIC_SEQ_CST);
	return p;
}

void vita_surface_video_release(void *handle)
{
	__atomic_add_fetch(&fg_freed, 1, __ATOMIC_SEQ_CST);
	free(handle);
}

void vita_surface_video_show(int id, void *handle, int slot, int w, int h)
{
	int i = fg_find(id, true);

	(void)handle;
	if (i < 0)
		return;
	/* the slot shown before goes back at the next take */
	if (fg[i].slot >= 0 && fg[i].slot != slot)
		fg[i].prev_slot = fg[i].slot;
	fg[i].slot = slot;
	printf("GPUVIDEO SHOW %d %d %dx%d\n", id, slot, w, h);
	fflush(stdout);
}

int vita_surface_video_take_released(int id, int *slots, int max)
{
	int i = fg_find(id, false);

	if (i < 0 || max < 1 || fg[i].prev_slot < 0)
		return 0;
	slots[0] = fg[i].prev_slot;
	fg[i].prev_slot = -1;
	printf("GPUVIDEO RELEASE %d %d\n", id, slots[0]);
	fflush(stdout);
	return 1;
}

void vita_surface_video_close(int id)
{
	int i = fg_find(id, false);

	if (i >= 0)
		fg[i].id = 0;
	printf("GPUVIDEO CLOSE %d\n", id);
	fflush(stdout);
}

void vita_surface_video_place(int id, const nsfb_bbox_t *pic,
			      const nsfb_bbox_t *clip)
{
	int i = fg_find(id, true);

	if (i < 0)
		return;
	fg[i].placed = true;
	fg[i].pic = *pic;
	fg[i].clip = *clip;
}

bool vita_surface_video_placed(int id, nsfb_bbox_t *pic, nsfb_bbox_t *clip)
{
	int i = fg_find(id, false);

	if (i < 0 || !fg[i].placed)
		return false;
	if (pic != NULL)
		*pic = fg[i].pic;
	if (clip != NULL)
		*clip = fg[i].clip;
	return true;
}

/* the frontend's side of the page's redraw (desktop/bitmap.h) */
bool vitasurf_video_place(int id, const struct rect *pic,
		const struct rect *clip);
void vitasurf_video_reached(int id);

bool vitasurf_video_place(int id, const struct rect *pic,
		const struct rect *clip)
{
	nsfb_bbox_t p = { pic->x0, pic->y0, pic->x1, pic->y1 };
	nsfb_bbox_t c = { clip->x0, clip->y0, clip->x1, clip->y1 };

	if (getenv("VITASURF_NO_FAKE_GPU") != NULL)
		return false;
	vita_surface_video_place(id, &p, &c);
	printf("GPUVIDEO PLACE %d %d %d %d %d clip %d %d %d %d\n", id,
	       p.x0, p.y0, p.x1, p.y1, c.x0, c.y0, c.x1, c.y1);
	return true;
}

void vitasurf_video_reached(int id)
{
	printf("GPUVIDEO REACHED %d\n", id);
	fflush(stdout);
}
