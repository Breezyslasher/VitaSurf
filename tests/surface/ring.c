/* Native simulation of the Vita surface's ring texture scrolling. */
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <psp2/ctrl.h>
#include <psp2/touch.h>
#include <psp2/kernel/processmgr.h>
#include <psp2/kernel/threadmgr.h>
#include <vita2d.h>
#include <stdint.h>
#include <stdbool.h>

struct vita2d_texture { int w, h, stride; uint32_t *data; SceGxmTextureFilter f; int opaque; };
static int clip_on, clip_x0, clip_y0, clip_x1, clip_y1;
static int textures_live;
/* what the GPU does with a source pixel over a screen pixel: vita2d blends by the source's alpha */
static uint32_t gpu_px(uint32_t s, uint32_t d) { unsigned a = s >> 24, r, g, b; if (a == 255) return s; if (a == 0) return d; r = ((s & 255) * a + (d & 255) * (255 - a)) / 255; g = (((s >> 8) & 255) * a + ((d >> 8) & 255) * (255 - a)) / 255; b = (((s >> 16) & 255) * a + ((d >> 16) & 255) * (255 - a)) / 255; return 0xFF000000u | (b << 16) | (g << 8) | r; }
static int in_clip(int x, int y) { return !clip_on || (x >= clip_x0 && x < clip_x1 && y >= clip_y0 && y < clip_y1); }
static uint32_t fake_screen[544][960];
static int parts_drawn, frames;
static unsigned long long fake_time;

/* ---- SDK stubs ---- */
int sceCtrlPeekBufferPositive(int p, SceCtrlData *d, int c) { (void)p;(void)c; memset(d,0,sizeof(*d)); d->lx=d->ly=d->rx=d->ry=128; return 1; }
int sceCtrlSetSamplingMode(int m) { (void)m; return 0; }
static SceTouchData panel; /* what the fingers do, screen pixels doubled */
int sceTouchPeek(SceUInt32 p, SceTouchData *d, SceUInt32 n) { (void)p;(void)n; *d = panel; return 1; }
int sceTouchSetSamplingState(SceUInt32 p, int s) { (void)p;(void)s; return 0; }
SceUInt64 sceKernelGetProcessTimeWide(void) { return fake_time += 1000; }
int sceKernelPowerTick(int t) { (void)t; return 0; }
SceUID sceKernelAllocMemBlock(const char *n, SceKernelMemBlockType t, SceSize s, void *o) { (void)n;(void)t;(void)s;(void)o; return -1; }
int sceKernelFreeMemBlock(SceUID u) { (void)u; return 0; }
int sceKernelGetMemBlockBase(SceUID u, void **b) { (void)u; *b = NULL; return -1; }
SceUID sceKernelCreateMutex(const char *n, SceUInt a, int i, void *o) { (void)n;(void)a;(void)i;(void)o; return 1; }
int sceKernelDeleteMutex(SceUID id) { (void)id; return 0; }
int sceKernelLockMutex(SceUID id, int c, unsigned int *t) { (void)id;(void)c;(void)t; return 0; }
int sceKernelTryLockMutex(SceUID id, int c) { (void)id;(void)c; return 0; }
int sceKernelUnlockMutex(SceUID id, int c) { (void)id;(void)c; return 0; }
SceUID sceKernelCreateThread(const char *n, SceKernelThreadEntry e, int p, SceSize s, SceUInt a, int m, const void *o) { (void)n;(void)e;(void)p;(void)s;(void)a;(void)m;(void)o; return -1; }
int sceKernelStartThread(SceUID t, SceSize l, void *a) { (void)t;(void)l;(void)a; return -1; }
int sceKernelDeleteThread(SceUID t) { (void)t; return 0; }
int sceKernelExitDeleteThread(int s) { (void)s; return 0; }
int sceKernelWaitThreadEnd(SceUID t, int *s, SceUInt *to) { (void)t;(void)s;(void)to; return 0; }
int sceKernelDelayThread(SceUInt d) { (void)d; return 0; }
int sceKernelGetThreadInfo(SceUID t, SceKernelThreadInfo *i) { (void)t;(void)i; return -1; }
int sceKernelGetThreadId(void) { return 1; }

int vita2d_init(void) { return 0; }
int vita2d_fini(void) { return 0; }
void vita2d_set_clear_color(unsigned int c) { (void)c; }
void vita2d_start_drawing(void) { memset(fake_screen, 0x11, sizeof(fake_screen)); }
void vita2d_end_drawing(void) { frames++; }
void vita2d_swap_buffers(void) {}
void vita2d_wait_rendering_done(void) {}
int vita2d_common_dialog_update(void) { return 0; }
void vita2d_draw_texture_part_scale(const vita2d_texture *t, float x, float y, float tx, float ty, float tw, float th, float sx, float sy)
{ /* nearest sampling of the scaled part, as a check of where it lands */
	int i, j, W = (int)(tw * sx + 0.5f), H = (int)(th * sy + 0.5f);
	for (j = 0; j < H; j++) for (i = 0; i < W; i++) {
		int X = (int)x + i, Y = (int)y + j, u = (int)tx + (int)(i / sx), v = (int)ty + (int)(j / sy);
		uint32_t s;
		if (X < 0 || X >= 960 || Y < 0 || Y >= 544 || !in_clip(X, Y) || u >= t->w || v >= t->h) continue;
		s = t->data[v * t->stride + u]; if (t->opaque) s |= 0xFF000000u;
		fake_screen[Y][X] = gpu_px(s, fake_screen[Y][X]);
	}
}
void vita2d_enable_clipping(void) { clip_on = 1; }
void vita2d_disable_clipping(void) { clip_on = 0; }
void vita2d_set_clip_rectangle(int a, int b, int c, int d) { clip_x0 = a; clip_y0 = b; clip_x1 = c; clip_y1 = d; }
void vita2d_texture_set_alloc_memblock_type(SceKernelMemBlockType t) { (void)t; }
vita2d_texture *vita2d_create_empty_texture_format(unsigned int w, unsigned int h, SceGxmTextureFormat f)
{ vita2d_texture *t = calloc(1, sizeof(*t)); t->opaque = f == SCE_GXM_TEXTURE_FORMAT_X8U8U8U8_1BGR; textures_live++; t->w = (int)w; t->h = (int)h; t->stride = (int)((w + 7) & ~7u) + 8; t->data = calloc((size_t)t->stride * h, 4); t->f = SCE_GXM_TEXTURE_FILTER_LINEAR; return t; }
void vita2d_free_texture(vita2d_texture *t) { textures_live--; free(t->data); free(t); }
void *vita2d_texture_get_datap(const vita2d_texture *t) { return t->data; }
unsigned int vita2d_texture_get_stride(const vita2d_texture *t) { return (unsigned)t->stride * 4; }
void vita2d_texture_set_filters(vita2d_texture *t, SceGxmTextureFilter a, SceGxmTextureFilter b) { (void)b; t->f = a; }
void vita2d_draw_texture_part(const vita2d_texture *t, float x, float y, float tx, float ty, float tw, float th)
{
	int X = (int)x, Y = (int)y, TX = (int)tx, TY = (int)ty, W = (int)tw, H = (int)th, i, j;
	if ((float)X != x || (float)TX != tx || W <= 0 || H <= 0 || TX < 0 || TY < 0 || TX + W > t->w || TY + H > t->h) {
		printf("BAD PART %g,%g from %g,%g %gx%g\n", x, y, tx, ty, tw, th); exit(1);
	}
	parts_drawn++;
	for (j = 0; j < H; j++) for (i = 0; i < W; i++)
		if (Y + j >= 0 && Y + j < 544 && X + i >= 0 && X + i < 960)
			if (in_clip(X + i, Y + j)) fake_screen[Y + j][X + i] = gpu_px(t->data[(TY + j) * t->stride + TX + i] | (t->opaque ? 0xFF000000u : 0), fake_screen[Y + j][X + i]);
}
void vita2d_draw_texture(const vita2d_texture *t, float x, float y) { vita2d_draw_texture_part(t, x, y, 0, 0, (float)t->w, (float)t->h); }
void vita2d_draw_rectangle(float x, float y, float w, float h, unsigned int c)
{ int i, j; for (j = (int)y; j < (int)(y + h); j++) for (i = (int)x; i < (int)(x + w); i++) if (j >= 0 && j < 544 && i >= 0 && i < 960) fake_screen[j][i] = c; }
void vita2d_draw_fill_circle(float x, float y, float r, unsigned int c) { (void)x;(void)y;(void)r;(void)c; }
void vita2d_draw_line(float a, float b, float c, float d, unsigned int e) { (void)a;(void)b;(void)c;(void)d;(void)e; }

/* ---- platform stubs ---- */
void vita_log(const char *fmt, ...) { va_list ap; va_start(ap, fmt); vprintf(fmt, ap); va_end(ap); putchar('\n'); }
int vita_verbose_requested(void) { return 0; }
void vita_log_flush(void) {}
bool vita_gpu_video_wanted(void) { return true; }
_Bool vita_confirm_is_circle(void) { return 0; }

#include "../../vita/surface/vita.c"

/* ---- the simulation ---- */
static uint32_t page(int px, int py) { return ((uint32_t)(px * 2654435761u) ^ (uint32_t)(py * 40503u) ^ (uint32_t)(px * py)) & 0x00FFFFFFu; }
static uint32_t toolbar_gen = 1;
static uint32_t toolbar(int x, int y) { return ((uint32_t)(x * 7 + y * 13) * toolbar_gen) & 0x00FFFFFFu; }
static nsfb_t *fbp;
#define fb (*fbp)
static uint32_t cur_px[12 * 12];
static nsfb_bbox_t view;
static int sx, sy; /* page point at view origin */

static void paint(const nsfb_bbox_t *b) /* draw expected content into the shadow and update it */
{
	int x, y;
	nsfb_bbox_t c = *b;
	bool in_page = b->x0 >= view.x0 && b->x1 <= view.x1 && b->y0 >= view.y0 && b->y1 <= view.y1;
	if (in_page) vita_surface_page_begin(); /* anything else over the view puts it in order first */
	vita_claim(&fb, &c);
	/* through the shadow buffer's ring, a piece at a time, as gui.c does */
	nsfb_bbox_t piece[8];
	int n = vita_surface_pieces(b, piece, 8), i;
	for (i = 0; i < n; i++) {
		vita_surface_aim(&piece[i]);
		for (y = piece[i].y0; y < piece[i].y1; y++) for (x = piece[i].x0; x < piece[i].x1; x++) {
			uint32_t v;
			if (x >= view.x0 && x < view.x1 && y >= view.y0 && y < view.y1)
				v = page(sx + x - view.x0, sy + y - view.y0);
			else
				v = toolbar(x, y);
			((uint32_t *)(void *)fb.ptr)[y * 960 + x] = v;
		}
	}
	vita_surface_aim(NULL);
	vita_update(&fb, &c);
	if (in_page) vita_surface_page_end();
}

static int over_copied;
static void pan_copy(nsfb_bbox_t *src, nsfb_bbox_t *dst) /* fb_pan_copy: nothing is copied but a screen put back in order */
{
	struct vita_surface *vs = fb.surface_priv;
	unsigned long long px0 = vs->blit_px;
	unsigned resets = vs->ring_resets;
	if (!vita_surface_scroll(&view, dst->x0 - src->x0, dst->y0 - src->y0)) return; /* a whole view: the strip drawn is all of it */
	vita_surface_scroll_done();
	if (vs->ring_resets == resets && vs->blit_px != px0) { over_copied++; printf("copied %u px\n", (unsigned)(vs->blit_px - px0)); }
}

/* fb_pan, as gui.c does it */
static void pan(int panx, int pany)
{
	int x = view.x0, y = view.y0, width = view.x1 - view.x0, height = view.y1 - view.y0;
	nsfb_bbox_t s, d, strip;
	if (pany < 0) {
		s.x0 = x; s.y0 = y; s.x1 = x + width; s.y1 = y + height + pany;
		d.x0 = x; d.y0 = y - pany; d.x1 = x + width; d.y1 = d.y0 + height + pany;
		pan_copy(&s, &d); sy += pany;
		strip.x0 = x; strip.y0 = y; strip.x1 = x + width; strip.y1 = y - pany; paint(&strip);
	} else if (pany > 0) {
		s.x0 = x; s.y0 = y + pany; s.x1 = x + width; s.y1 = s.y0 + height - pany;
		d.x0 = x; d.y0 = y; d.x1 = x + width; d.y1 = y + height - pany;
		pan_copy(&s, &d); sy += pany;
		strip.x0 = x; strip.y0 = y + height - pany; strip.x1 = x + width; strip.y1 = y + height; paint(&strip);
	}
	if (panx < 0) {
		s.x0 = x; s.y0 = y; s.x1 = x + width + panx; s.y1 = y + height;
		d.x0 = x - panx; d.y0 = y; d.x1 = d.x0 + width + panx; d.y1 = y + height;
		pan_copy(&s, &d); sx += panx;
		strip.x0 = x; strip.y0 = y; strip.x1 = x - panx; strip.y1 = y + height; paint(&strip);
	} else if (panx > 0) {
		s.x0 = x + panx; s.y0 = y; s.x1 = s.x0 + width - panx; s.y1 = y + height;
		d.x0 = x; d.y0 = y; d.x1 = x + width - panx; d.y1 = y + height;
		pan_copy(&s, &d); sx += panx;
		strip.x0 = x + width - panx; strip.y0 = y; strip.x1 = x + width; strip.y1 = y + height; paint(&strip);
	}
}

static uint32_t shadow_at(int x, int y) /* what the shadow holds for a screen point */
{
	static nsfb_bbox_t in; static int n, k; static nsfb_bbox_t p[8];
	if (y == 0 && x == 0) { nsfb_bbox_t all = { 0, 0, 960, 544 }; n = vita_surface_pieces(&all, p, 8); in.x1 = in.x0 = 0; }
	if (x < in.x0 || x >= in.x1 || y < in.y0 || y >= in.y1) {
		for (k = 0; k < n; k++) if (x >= p[k].x0 && x < p[k].x1 && y >= p[k].y0 && y < p[k].y1) break;
		if (k == n) { puts("no piece"); exit(1); }
		in = p[k];
		vita_surface_aim(&in);
	}
	if (y == 543 && x == 959) { uint32_t v = ((uint32_t *)(void *)fb.ptr)[y * 960 + x]; vita_surface_aim(NULL); return v; }
	return ((uint32_t *)(void *)fb.ptr)[y * 960 + x];
}

static int check(const char *what, int step)
{
	struct vita_surface *vs = fb.surface_priv;
	int x, y, bad = 0;
	vs->dirty = true;
	present(vs);
	for (y = 0; y < 544; y++) for (x = 0; x < 960; x++) {
		uint32_t want;
		/* the pointer, drawn by the GPU over the page at present time */
		if (vs->cursor_shown && x >= vs->cursor_x && x < vs->cursor_x + 12 && y >= vs->cursor_y && y < vs->cursor_y + 12) continue;
		if (vs->focus_valid && x >= vs->focus.x0 && x < vs->focus.x1 && y >= vs->focus.y0 && y < vs->focus.y1 &&
		    (x < vs->focus.x0 + 3 || x >= vs->focus.x1 - 3 || y < vs->focus.y0 + 3 || y >= vs->focus.y1 - 3))
			want = FOCUS_COLOUR;
		else if (x >= view.x0 && x < view.x1 && y >= view.y0 && y < view.y1)
			want = page(sx + x - view.x0, sy + y - view.y0) | 0xFF000000u;
		else
			want = toolbar(x, y) | 0xFF000000u;
		{
			struct nsfb_cursor_s *c = fb.cursor;
			bool in_focus = vs->focus_valid && x >= vs->focus.x0 && x < vs->focus.x1 && y >= vs->focus.y0 && y < vs->focus.y1;
			uint32_t sh = shadow_at(x, y) | 0xFF000000u;
			if (!in_focus && fake_screen[y][x] != sh) {
				if (bad < 3) printf("%s step %d: screen %d,%d is %08x, shadow %08x\n", what, step, x, y, fake_screen[y][x], sh);
				bad++;
			}
			if (c != NULL && c->plotted && x >= c->loc.x0 - c->hotspot_x && x < c->loc.x1 - c->hotspot_x &&
			    y >= c->loc.y0 - c->hotspot_y && y < c->loc.y1 - c->hotspot_y)
				continue;
		}
		if (fake_screen[y][x] != want) {
			if (bad < 3) printf("%s step %d: screen %d,%d is %08x, want %08x (ring %d,%d)\n", what, step, x, y, fake_screen[y][x], want, vs->ring_ox, vs->ring_oy);
			bad++;
		}
	}
	return bad;
}

/* the picture a video shows at screen point x,y, or 0 for none, with
 * the overlay over it */
#ifndef NO_VIDEO_TEST
static int vt_bad;
static void vt_expect(const char *what, const nsfb_bbox_t *clip, uint32_t pic, const nsfb_bbox_t *ov, uint32_t ovpx)
{
	struct vita_surface *vs = fb.surface_priv;
	int x, y, bad = 0;
	vs->dirty = true;
	present(vs);
	for (y = view.y0; y < view.y1; y++) for (x = view.x0; x < view.x1; x++) {
		uint32_t want = page(sx + x - view.x0, sy + y - view.y0) | 0xFF000000u;
		if (vs->focus_valid && x >= vs->focus.x0 && x < vs->focus.x1 && y >= vs->focus.y0 && y < vs->focus.y1) continue;
		if (vs->cursor_shown && x >= vs->cursor_x && x < vs->cursor_x + 12 && y >= vs->cursor_y && y < vs->cursor_y + 12) continue;
		if (fb.cursor != NULL && fb.cursor->plotted && x >= fb.cursor->loc.x0 - 20 && x < fb.cursor->loc.x1 + 20 && y >= fb.cursor->loc.y0 - 20 && y < fb.cursor->loc.y1 + 20) continue;
		if (clip != NULL && x >= clip->x0 && x < clip->x1 && y >= clip->y0 && y < clip->y1) {
			want = pic | 0xFF000000u;
			if (ov != NULL && x >= ov->x0 && x < ov->x1 && y >= ov->y0 && y < ov->y1) want = gpu_px(ovpx, want);
		}
		if (fake_screen[y][x] != want) { if (bad < 3) printf("video %s: %d,%d is %08x, want %08x\n", what, x, y, fake_screen[y][x], want); bad++; }
	}
	if (bad) vt_bad++;
}

static vita2d_texture *vt_pic(uint32_t c)
{
	uint8_t *px; int st, i, j;
	vita2d_texture *t = vita_surface_video_alloc(64, 36, &px, &st);
	/* the decoder's fourth byte is no alpha: 0 here, drawn opaque */
	for (j = 0; j < 36; j++) for (i = 0; i < 64; i++) ((uint32_t *)(void *)(px + j * st))[i] = c & 0x00FFFFFFu;
	return t;
}

static int video_test(void)
{
	nsfb_bbox_t all = { 0, 0, 960, 544 };
	nsfb_bbox_t pic = { 200, 100, 520, 280 }, clip = { 200, 140, 520, 280 }, ov = { 300, 200, 400, 240 };
	vita2d_texture *a, *b, *c;
	uint32_t ovbuf[100 * 40];
	int slots[8], n, i, live0;
	struct vita_surface *vs = fb.surface_priv;

	vita_surface_set_focus_rect(NULL);
	view.x0 = 0; view.y0 = 40; view.x1 = 944; view.y1 = 530;
	paint(&all);
	live0 = textures_live;
	a = vt_pic(0x0000FF); b = vt_pic(0x00FF00); c = vt_pic(0xFF0000);
	/* shown before it is placed: the page alone */
	vita_surface_video_show(1, a, 0, 64, 36);
	vt_expect("unplaced", NULL, 0, NULL, 0);
	vita_surface_video_redraw_begin(&pic);
	vita_surface_video_place(1, &pic, &clip);
	vita_surface_video_redraw_end();
	vt_expect("placed", &clip, 0x0000FF, NULL, 0);
	/* a half transparent overlay over part of it */
	for (i = 0; i < 100 * 40; i++) ovbuf[i] = 0x80FFFFFFu;
	vita_surface_video_overlay(1, &ov, ovbuf, 100);
	vt_expect("overlay", &clip, 0x0000FF, &ov, 0x80FFFFFFu);
	/* the next picture; the first comes back once a frame after it has rendered */
	vita_surface_video_show(1, b, 1, 64, 36);
	vt_expect("second", &clip, 0x00FF00, &ov, 0x80FFFFFFu);
	vita_surface_video_show(1, c, 2, 64, 36);
	vt_expect("third", &clip, 0xFF0000, &ov, 0x80FFFFFFu);
	vs->dirty = true; present(vs);
	n = vita_surface_video_take_released(1, slots, 8);
	if (n != 2 || slots[0] != 0 || slots[1] != 1) { printf("video: released %d slots (%d, %d)\n", n, n > 0 ? slots[0] : -1, n > 1 ? slots[1] : -1); vt_bad++; }
	/* the overlay cleared where nothing is painted over it */
	vita_surface_video_overlay(1, &ov, NULL, 0);
	vt_expect("cleared", &clip, 0xFF0000, NULL, 0);
	/* the page scrolls: the video goes with it */
	pan(0, 30);
	clip.y0 -= 30; clip.y1 -= 30;
	vt_expect("scrolled", &clip, 0xFF0000, NULL, 0);
	/* a redraw over it that draws no video takes it away */
	vita_surface_video_redraw_begin(&all);
	vita_surface_video_redraw_end();
	vt_expect("gone", NULL, 0, NULL, 0);
	/* placed again, then closed: its pictures freed once nothing reads them */
	vita_surface_video_place(1, &pic, &pic);
	vt_expect("again", &pic, 0xFF0000, NULL, 0);
	vita_surface_video_close(1);
	vita_surface_video_release(a); vita_surface_video_release(b); vita_surface_video_release(c);
	vt_expect("closed", NULL, 0, NULL, 0);
	vs->dirty = true; present(vs);
	if (textures_live != live0) { printf("video: %d textures still live\n", textures_live - live0); vt_bad++; }
	printf("video: %s\n", vt_bad ? "FAIL" : "PASS");
	return vt_bad != 0;
}
#endif

/*
 * The touch record: what a finger did while the main thread was away is
 * given to the input layer in order, a step at each read. Each step is
 * written as its letter: d down, m dragging (with the movement), h held
 * long enough to be a long press, u lifted, t a tap with it.
 */
static void finger(int n, int x, int y, int x2, int y2)
{
	struct vita_surface *vs = fb.surface_priv;
	panel.reportNum = (unsigned)n;
	panel.report[0].x = (unsigned short)(2 * x); panel.report[0].y = (unsigned short)(2 * y);
	panel.report[1].x = (unsigned short)(2 * x2); panel.report[1].y = (unsigned short)(2 * y2);
	touch_record(vs);
}
static int touch_expect(const char *what, const char *want)
{
	struct vita_surface *vs = fb.surface_priv;
	static unsigned id, tap; static bool was;
	char got[400] = ""; int k, quiet = 0; bool held = false;
	SceUID keep = vs->touch_thread;
	vs->touch_thread = 1; /* only what is recorded */
	for (k = 0; k < 60 && quiet < 3; k++) {
		struct vita_input_state st; char one[40] = ""; size_t len = strlen(got);
		poll_input(vs);
		vita_surface_read_input(&st);
		if (st.touching && st.touch_id != id) { id = st.touch_id; sprintf(one, "d%d,%d ", st.touch_start_x, st.touch_start_y); held = false; was = true; }
		if (st.drag_dx != 0 || st.drag_dy != 0) sprintf(one + strlen(one), "m%d,%d ", st.drag_dx, st.drag_dy);
		if (st.touching && !st.dragging && !held && st.touch_now_us - st.touch_down_us > 500000) { held = true; strcat(one, "h "); }
		if (st.touch2 && st.touching) sprintf(one + strlen(one), "2:%d,%d ", st.touch2_x, st.touch2_y);
		if (!st.touching && was) { was = false; strcat(one, "u "); }
		if (st.tap_seq != tap) { tap = st.tap_seq; sprintf(one + strlen(one), "t%d,%d ", st.tap_x, st.tap_y); }
		quiet = one[0] == 0 ? quiet + 1 : 0;
		if (len + strlen(one) < sizeof(got)) strcat(got, one);
	}
	vs->touch_thread = keep;
	if (strcmp(got, want) != 0) { printf("touch %s: got \"%s\" want \"%s\"\n", what, got, want); return 1; }
	return 0;
}
static int touch_test(void)
{
	int f = 0, i;
	finger(1, 100, 200, 0, 0); finger(1, 104, 203, 0, 0); fake_time += 80000; finger(0, 0, 0, 0, 0);
	f += touch_expect("tap", "d100,200 u t100,200 ");
	/* two taps and a flick, all while the page was busy */
	finger(1, 10, 20, 0, 0); finger(0, 0, 0, 0, 0); finger(1, 300, 400, 0, 0); finger(0, 0, 0, 0, 0);
	finger(1, 500, 300, 0, 0); finger(1, 500, 270, 0, 0); finger(1, 505, 200, 0, 0); finger(1, 505, 150, 0, 0); finger(0, 0, 0, 0, 0);
	fake_time += 1500000;
	f += touch_expect("queued", "d10,20 u t10,20 d300,400 u t300,400 d500,300 m0,-30 m5,-120 u ");
	finger(1, 50, 60, 0, 0); finger(0, 0, 0, 0, 0); fake_time += 4000000;
	f += touch_expect("stale", "d50,60 u ");
	finger(1, 70, 80, 0, 0); fake_time += 700000; finger(0, 0, 0, 0, 0);
	f += touch_expect("held and lifted", "d70,80 h u t70,80 ");
	finger(1, 70, 80, 0, 0); fake_time += 700000;
	f += touch_expect("held", "d70,80 h ");
	finger(0, 0, 0, 0, 0);
	f += touch_expect("then lifted", "u t70,80 ");
	finger(1, 200, 200, 0, 0); finger(2, 200, 200, 300, 300);
	{
		struct vita_input_state st; int k;
		for (k = 0; k < 4; k++) { poll_input(fb.surface_priv); vita_surface_read_input(&st); }
		if (!st.touch2 || st.touch2_x != 300 || st.touch_x != 200) { puts("touch: no second finger"); f++; }
		finger(1, 200, 200, 0, 0);
		poll_input(fb.surface_priv); vita_surface_read_input(&st);
		if (st.touch2 || !st.touching) { puts("touch: the second finger stayed"); f++; }
		vita_surface_set_dialog(true); poll_input(fb.surface_priv); finger(0, 0, 0, 0, 0);
		finger(1, 9, 9, 0, 0); finger(0, 0, 0, 0, 0); /* the dialog's own */
		vita_surface_set_dialog(false); poll_input(fb.surface_priv);
	}
	/* a drag longer than the record: its release is still there */
	finger(1, 0, 100, 0, 0);
	for (i = 1; i < 900; i++) finger(1, i, 100, 0, 0);
	finger(0, 0, 0, 0, 0); finger(1, 640, 320, 0, 0); finger(0, 0, 0, 0, 0);
	f += touch_expect("long drag", "d0,100 m25,0 m454,0 u d640,320 u t640,320 ");
	/* the remote's finger goes the same way */
	vita_surface_inject_touch(400, 300, 400, 300, 20);
	for (i = 0; i < 60; i++) { panel.reportNum = 0; touch_record(fb.surface_priv); }
	f += touch_expect("injected", "d400,300 u t400,300 ");
	memset(&panel, 0, sizeof(panel));
	return f;
}

int main(void)
{
	nsfb_bbox_t all = { 0, 0, 960, 544 };
	int step, fails = 0;
	unsigned int m, k, r;
	fbp = nsfb_new(NSFB_SURFACE_VITA);
	if (fbp == NULL || nsfb_set_geometry(fbp, 960, 544, NSFB_FMT_XBGR8888) != 0 || nsfb_init(fbp) != 0) { puts("init failed"); return 1; }
	for (step = 0; step < 144; step++) cur_px[step] = (step % 5) ? 0xFF0000FFu : 0x00000000u;
	nsfb_cursor_init(fbp);
	nsfb_cursor_set(fbp, cur_px, 12, 12, 12, 3, 2);
	if (((struct vita_surface *)fb.surface_priv)->tex->f != SCE_GXM_TEXTURE_FILTER_POINT) { puts("filter not point"); fails++; }
	srand(7);
	view.x0 = 0; view.y0 = 40; view.x1 = 944; view.y1 = 530;
	sx = 100; sy = 1000;
	paint(&all);
	fails += check("first", 0) != 0;
	for (step = 1; step <= 600; step++) {
		int r = rand() % 100;
		if (r < 55) pan(0, rand() % 401 - 200);
		else if (r < 70) pan(rand() % 301 - 150, rand() % 61 - 30);
		else if (r < 80) { /* a redraw somewhere */
			nsfb_bbox_t b; b.x0 = rand() % 900; b.y0 = rand() % 500; b.x1 = b.x0 + 1 + rand() % 60; b.y1 = b.y0 + 1 + rand() % 44;
			if (r < 75) toolbar_gen++; /* toolbar changed: repaint it all */
			if (r < 75) { nsfb_bbox_t t = { 0, 0, 960, 40 }; paint(&t); t.y0 = 530; t.y1 = 544; paint(&t); t.x0 = 944; t.y0 = 40; t.y1 = 530; paint(&t); }
			paint(&b);
		} else if (r < 85) { /* focus moves */
			nsfb_bbox_t f; f.x0 = rand() % 900; f.y0 = rand() % 500; f.x1 = f.x0 + 2 + rand() % 60; f.y1 = f.y0 + 2 + rand() % 40;
			vita_surface_set_focus_rect(rand() % 4 ? &f : NULL);
		} else if (r < 88) { /* the view changes shape: the frontend redraws everything */
			view.y0 = view.y0 == 40 ? 0 : 40; view.x1 = view.x1 == 944 ? 960 : 944;
			paint(&all);
		} else if (r < 90) pan(0, rand() % 2 ? 490 : -490); /* a whole view: gui.c redraws, no move */
		else if (r < 95) { nsfb_bbox_t l; l.x0 = rand() % 970 - 5; l.y0 = rand() % 554 - 5; l.x1 = l.x0 + 1; l.y1 = l.y0 + 1; nsfb_cursor_loc_set(fbp, &l); }
		else pan(0, rand() % 21 - 10);
		if (check("run", step) != 0 || over_copied) { fails++; printf("over copied %d\n", over_copied); break; }
	}
#ifndef NO_VIDEO_TEST
	fails += video_test();
#endif
	fails += touch_test();
	vita_surface_take_moves(&m, &k, &r);
	printf("%d frames, %d parts, %u GPU moves, %u kpx not copied, %u resets; %s\n", frames, parts_drawn, m, k, r, fails ? "FAIL" : "PASS");
	nsfb_free(fbp);
	return fails != 0;
}
