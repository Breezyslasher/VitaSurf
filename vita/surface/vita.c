/*
 * libnsfb surface for the PlayStation Vita.
 *
 * NetSurf plots into a cached shadow buffer in main memory. Each damaged
 * rectangle reported through nsfb_update() is copied into a GPU texture
 * that covers the screen, and the texture is drawn through libvita2d
 * whenever something changed. A scroll moves the picture by drawing the
 * view from an offset into the texture (see ring in vita_surface), so
 * only the uncovered strip is copied. The shadow buffer is laid out the
 * same way, so a scroll copies nothing at all there either; the page is
 * drawn into it in pieces that do not wrap (vita_surface_aim()). The GPU is involved only so that system
 * dialogs (the IME keyboard) can composite over the page: they refuse to
 * start unless GXM is initialised, and they render through the common
 * dialog update each frame.
 *
 * Input is polled from the controller and the front touch panel. Buttons
 * become libnsfb key events (see vita_surface.h for the codes), the right
 * stick moves the pointer, a touch tap clicks, and the sticks and touch
 * drags are exposed through vita_surface_read_input() for the input layer
 * in vita/input/ to turn into smooth scrolling. The input layer also asks
 * for a focus rectangle to be drawn over the display.
 *
 * This file is compiled by CMake against libnsfb's internal headers; it is
 * not part of the libnsfb build. It registers itself with libnsfb through
 * NSFB_SURFACE_DEF, which runs as a constructor before main().
 *
 * This file is part of VitaSurf, a PS Vita port of NetSurf.
 * Licensed under the GNU General Public License version 2.
 */

#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <psp2/ctrl.h>
#include <psp2/gxm.h>
#include <psp2/kernel/cpu.h>
#include <psp2/kernel/processmgr.h>
#include <psp2/kernel/sysmem.h>
#include <psp2/kernel/threadmgr.h>
#include <psp2/touch.h>

#include <vita2d.h>
#ifdef __ARM_NEON
#include <arm_neon.h>
#endif

#include "libnsfb.h"
#include "libnsfb_event.h"
#include "libnsfb_plot.h"
#include "libnsfb_plot_util.h"

#include "nsfb.h"
#include "surface.h"
#include "plot.h"
#include "cursor.h"

#include "vita_platform.h"
#include "vita_surface.h"

#define SCREEN_WIDTH   VITASURF_SCREEN_WIDTH
#define SCREEN_HEIGHT  VITASURF_SCREEN_HEIGHT
#define SCREEN_BPP     32

/* During a long redraw, show progress at least this often (microseconds). */
#define PRESENT_INTERVAL_US 100000

/* Input polling period while waiting for events, in microseconds. */
#define POLL_INTERVAL_US 8000

/*
 * How long must have passed before the screen is put up again.
 *
 * The screen goes up this often whether or not the page changed, the
 * way the machine's own browser does, rather than only when something
 * moved. Presenting on change alone is less work and less power, but
 * it makes every frame land wherever the change happened to fall
 * against the refresh, which reads as motion that will not settle.
 *
 * It is one refresh less one poll, not one refresh. The loop can only
 * present when it wakes, and it wakes every POLL_INTERVAL_US: asking
 * for a full 16.6 ms meant the poll at 16 ms was turned away and the
 * one at 24 ms let through, so a still page sat at 42 frames a second
 * instead of 60. Allowing a poll that lands just short of the refresh
 * puts it back on the 16 ms one. Going up is not a risk: the swap
 * waits for the vertical blank, so 60 is the ceiling either way.
 */
#define FRAME_INTERVAL_US (16600 - POLL_INTERVAL_US)

/* Held D-pad buttons repeat after this delay, then at this rate (ms). */
#define REPEAT_DELAY_MS  400
#define REPEAT_RATE_MS   60

/* Analogue sticks: dead zone out of 0..255 around 128. */
#define STICK_DEADZONE   40

/* Right stick pointer speed at full deflection, pixels per second. */
#define POINTER_SPEED    700

/* A touch that moves further than this (pixels) is a drag, not a tap.
 * The screen is about 220 pixels an inch, so this is under 3 mm: at 12 a
 * finger's ordinary roll made taps into scrolls. */
#define DRAG_THRESHOLD   24

/* The touch sampler: how often it looks, how many changes it can hold for
 * the main thread, and how old a tap may be and still be clicked. A tap
 * older than that was made on a page that has likely changed since. */
#define TOUCH_SAMPLE_US  8000
#define TOUCH_RING       512
#define TOUCH_STALE_MS   3000
/* A finger held still this long is a long press. */
#define LONG_PRESS_MS    500
#define TOUCH_STACK_SIZE (16 * 1024)

/* Focus rectangle overlay: outline thickness and colour (A8B8G8R8). */
#define FOCUS_THICKNESS  3
#define FOCUS_COLOUR     0xFFFF862Eu

#define EVENT_QUEUE_LEN  64

/*
 * The busy overlay. When the main thread has not come back to the input
 * loop for BUSY_AFTER_US -- a script, a layout or a style pass running
 * long -- a thread on another core puts the last picture of the page
 * back up every BUSY_FRAME_US with a spinner over it, and reads Circle
 * as a request to stop the running script.
 */
#define BUSY_AFTER_US    400000
#define BUSY_FRAME_US    50000
#define BUSY_STACK_SIZE  (32 * 1024)
/* a little ahead of the main thread (0x10000100), should they share */
#define BUSY_PRIORITY    (0x10000100 - 10)

/* Claims and updates logged when verbose, before going quiet. */
#define DIAG_BOXES       200

struct vita_surface {
	vita2d_texture *tex;      /**< screen-sized texture the page is copied into */
	uint32_t *display;        /**< texture pixels */
	int stride;               /**< texture row length in pixels */
	bool dirty;               /**< texture changed since the last present */
	unsigned int presents;    /**< screens put up since last counted */
	unsigned int blits;       /**< boxes copied since last counted */
	unsigned long long blit_px; /**< pixels in them */
	unsigned long long wait_us; /**< time spent letting the GPU go */
	unsigned long long copy_us; /**< time copying boxes into the texture */
	unsigned long long present_us; /**< time putting screens up from update */
	bool gpu_reading;         /**< the GPU has not finished with the texture */
	SceUInt64 last_present_us;
	bool dialog;              /**< a system dialog is on screen */
	bool hold_progress;       /**< do not present part way through a redraw */
	bool resync_buttons;      /**< forget button state after a dialog */

	/* event queue, filled by polling and drained by vita_input() */
	nsfb_event_t queue[EVENT_QUEUE_LEN];
	int qhead;
	int qtail;

	/* controller state */
	unsigned int buttons;     /**< buttons held at the last poll */
	unsigned int repeat_mask; /**< D-pad button currently repeating */
	SceUInt64 repeat_due_us;  /**< when the next repeat fires */
	SceUInt64 last_poll_us;   /**< time of the previous poll */
	int lx, ly, rx, ry;       /**< sticks after the dead zone, -127..127 */
	int pointer_acc_x;        /**< right stick sub-pixel movement, 16.16 */
	int pointer_acc_y;

	/*
	 * What the panel did, recorded by the sampler thread so that a tap
	 * made while the main thread is in a page's script is not lost.
	 * The sampler alone writes the ring and touch_head, the main
	 * thread alone touch_tail.
	 */
	SceUID touch_thread;      /**< negative: sampled from the main loop */
	volatile bool touch_quit;
	struct touch_sample {
		uint32_t ms;
		uint16_t x, y;    /**< screen pixels */
		uint16_t down;
	} touch_ring[TOUCH_RING];
	volatile unsigned int touch_head;
	volatile unsigned int touch_tail;
	struct touch_sample touch_last; /**< the sampler's last record */

	/* touch state */
	bool touch_down;
	bool touch_dragging;
	int touch_start_x;        /**< where the touch began */
	int touch_start_y;
	int touch_x;              /**< last reported position */
	int touch_y;
	uint32_t touch_start_ms;
	enum long_press {
		LP_NONE,          /**< not held long enough */
		LP_PENDING,       /**< for the input layer to look at */
		LP_TAKEN,         /**< it did something with it */
		LP_DECLINED       /**< nothing there: an ordinary touch */
	} long_press;
	bool long_released;       /**< the finger has left again */
	int drag_dx;              /**< drag movement since the last read */
	int drag_dy;

	/* last pointer position handed to NetSurf */
	int pointer_x;
	int pointer_y;

	SceUInt64 last_tap_us;    /**< when the last tap was queued */

	/* focus rectangle overlay, screen coordinates, valid when set */
	bool focus_valid;
	nsfb_bbox_t focus;

	/*
	 * The scrolling view as a ring (VitaSurf). Scrolling used to copy
	 * all that stayed on screen into the texture again, a screen's
	 * worth of writes at about 12 ms each step. Inside ring the
	 * texture is read from an offset instead: screen point (x, y) is
	 * held at texture point
	 *
	 *   (ring.x0 + (x - ring.x0 + ring_ox) % width,
	 *    ring.y0 + (y - ring.y0 + ring_oy) % height)
	 *
	 * so a scroll changes the offsets, the GPU draws the view in up
	 * to four parts, and only the strip the scroll uncovered is
	 * written. Outside ring (the toolbar) the texture is the screen.
	 */
	bool ring_valid;
	nsfb_bbox_t ring;
	int ring_ox;
	int ring_oy;

	/*
	 * The shadow buffer holds the view the same way (VitaSurf): what
	 * the texture holds at a point, the shadow holds at that point.
	 * A scroll used to copy all of the view that stayed on screen
	 * inside the shadow, two megabytes a step, which was 160 to 300
	 * ms of each second of scrolling Yamtrack. Now the page draws
	 * into it through vita_surface_aim(), each piece where the ring
	 * holds it, and anything else that would draw over the view
	 * (a menu, a dialog) has the ring put back in order first, in
	 * vita_claim(). shadow is the buffer's own start; nsfb->ptr is
	 * moved off it while a piece is drawn.
	 */
	uint8_t *shadow;
	bool page_drawing;        /**< inside page_begin/page_end */

	/*
	 * The pointer, drawn by the GPU over the page at present time as
	 * the focus outline is (VitaSurf): plotted into the shadow, it
	 * would have to be in screen order. Each image the pointer takes
	 * is made a texture once and kept.
	 */
	bool cursor_shown;
	int cursor_x;             /**< where the image's top left goes */
	int cursor_y;
	vita2d_texture *cursor_tex; /**< the image in use, or NULL */
	struct {
		const void *pixel;
		int w, h;
		vita2d_texture *tex;
	} cursor_cache[8];
	bool moving;              /**< between scroll and scroll_done */
	int move_dx;
	int move_dy;
	unsigned int gpu_moves;   /**< scrolls moved by offset, since asked */
	unsigned int ring_resets; /**< times the texture was put in order */
	unsigned long long moved_px; /**< pixels those did not copy */

	/*
	 * The busy overlay (see BUSY_AFTER_US). gpu_lock is held by
	 * whichever thread is using the GPU or writing the texture; the
	 * overlay thread only ever tries for it, so it never holds the
	 * page up. beat_us is when the main thread last came round the
	 * input loop.
	 */
	SceUID gpu_lock;
	SceUID busy_thread;
	volatile uint32_t beat_ms;    /**< 32 bits: read whole on ARMv7 */
	volatile bool busy_quit;
	volatile bool busy_shown;     /**< the overlay is on screen */
	volatile bool swallow_circle; /**< Circle was the overlay's */
	volatile unsigned int busy_frames;
	volatile unsigned int busy_cancels;
	uint32_t busy_seen_frames;    /**< main thread: frames already told */
	vita2d_texture *busy_label;

	/* diagnostics: claim and update boxes are logged only when the
	 * verbose flag file exists, and only the first DIAG_BOXES of each */
	bool verbose;
	unsigned int updates;
	unsigned int claims;
};

/* Set by the overlay thread when Circle asks for the script to stop. */
static volatile int busy_cancel;

/* documented in vita_platform.h */
const char *volatile vita_c_where;

/*
 * What the main thread was found in while it held the screen, sampled
 * by the overlay thread each frame: the binding named in vita_c_where,
 * or NULL for script or NetSurf's own work. Kept by the name's address,
 * which is a constant string.
 */
#define BUSY_WHERE_SLOTS 20
static struct {
	const char *where;
	unsigned int frames;
} busy_where[BUSY_WHERE_SLOTS];
static volatile unsigned int busy_where_other;

static void busy_note_where(void)
{
	const char *w = vita_c_where;
	int i;

	/* no binding: the phase NetSurf or the script runner is in, which
	 * was one bucket, "script or NetSurf", and the largest in every
	 * long stall (VitaSurf) */
	if (w == NULL && &vitasurf_phase != NULL) {
		w = vitasurf_phase;
	}

	for (i = 0; i < BUSY_WHERE_SLOTS; i++) {
		if (busy_where[i].frames != 0 && busy_where[i].where == w) {
			busy_where[i].frames++;
			return;
		}
	}
	for (i = 0; i < BUSY_WHERE_SLOTS; i++) {
		if (busy_where[i].frames == 0) {
			busy_where[i].where = w;
			busy_where[i].frames = 1;
			return;
		}
	}
	busy_where_other++;
}

/* exported interface documented in vita_platform.h */
bool vita_busy_take_cancel(void)
{
	if (busy_cancel == 0) {
		return false;
	}
	busy_cancel = 0;
	return true;
}

static uint32_t now_ms32(void)
{
	return (uint32_t)(sceKernelGetProcessTimeWide() / 1000);
}

/* ------------------------------------------------------------------------ */
/* Event queue                                                              */

static void queue_event(struct vita_surface *vs, const nsfb_event_t *event)
{
	int next = (vs->qtail + 1) % EVENT_QUEUE_LEN;

	if (next == vs->qhead) {
		return; /* full: drop, NetSurf will catch up on the next poll */
	}
	vs->queue[vs->qtail] = *event;
	vs->qtail = next;
}

static bool dequeue_event(struct vita_surface *vs, nsfb_event_t *event)
{
	if (vs->qhead == vs->qtail) {
		return false;
	}
	*event = vs->queue[vs->qhead];
	vs->qhead = (vs->qhead + 1) % EVENT_QUEUE_LEN;
	return true;
}

static void queue_key(struct vita_surface *vs, enum nsfb_event_type_e type,
		      enum nsfb_key_code_e key)
{
	nsfb_event_t event;

	memset(&event, 0, sizeof(event));
	event.type = type;
	event.value.keycode = key;
	queue_event(vs, &event);
}

static void queue_move(struct vita_surface *vs, int x, int y)
{
	nsfb_event_t event;

	if (x < 0) x = 0;
	if (y < 0) y = 0;
	if (x >= SCREEN_WIDTH) x = SCREEN_WIDTH - 1;
	if (y >= SCREEN_HEIGHT) y = SCREEN_HEIGHT - 1;

	vs->pointer_x = x;
	vs->pointer_y = y;

	memset(&event, 0, sizeof(event));
	event.type = NSFB_EVENT_MOVE_ABSOLUTE;
	event.value.vector.x = x;
	event.value.vector.y = y;
	event.value.vector.z = 0;
	queue_event(vs, &event);
}

static void queue_control(struct vita_surface *vs, enum nsfb_control_e code)
{
	nsfb_event_t event;

	memset(&event, 0, sizeof(event));
	event.type = NSFB_EVENT_CONTROL;
	event.value.controlcode = code;
	queue_event(vs, &event);
}

/* ------------------------------------------------------------------------ */
/* Input                                                                    */

/*
 * Buttons become key events. D-pad buttons and the triggers repeat while
 * held. What each key does is decided in vita/input/vita_input.c.
 */
static const struct {
	unsigned int button;
	enum nsfb_key_code_e key;
	bool repeats;
} button_map[] = {
	{ SCE_CTRL_UP,       VITA_KEY_UP,       true  },
	{ SCE_CTRL_DOWN,     VITA_KEY_DOWN,     true  },
	{ SCE_CTRL_LEFT,     VITA_KEY_LEFT,     true  },
	{ SCE_CTRL_RIGHT,    VITA_KEY_RIGHT,    true  },
	{ SCE_CTRL_CROSS,    VITA_KEY_CONFIRM,    false },
	{ SCE_CTRL_CIRCLE,   VITA_KEY_CANCEL,   false },
	{ SCE_CTRL_TRIANGLE, VITA_KEY_TRIANGLE, false },
	{ SCE_CTRL_SQUARE,   VITA_KEY_SQUARE,   false },
	{ SCE_CTRL_LTRIGGER, VITA_KEY_L,        false },
	{ SCE_CTRL_RTRIGGER, VITA_KEY_R,        false },
	{ SCE_CTRL_SELECT,   VITA_KEY_SELECT,   false },
	{ SCE_CTRL_START,    VITA_KEY_START,    false },
};

/** The physical button that cancels, and stops a running script. */
static unsigned int cancel_button(void)
{
	return vita_confirm_is_circle() ? SCE_CTRL_CROSS : SCE_CTRL_CIRCLE;
}

/** Map a raw 0..255 stick axis to -127..127 with a dead zone. */
static int stick_axis(unsigned int raw)
{
	int v = (int)raw - 128;

	if (v > -STICK_DEADZONE && v < STICK_DEADZONE) {
		return 0;
	}
	/* rescale so the edge of the dead zone is 0 and full deflection 127 */
	if (v < 0) {
		v = (v + STICK_DEADZONE) * 127 / (128 - STICK_DEADZONE);
		return v < -127 ? -127 : v;
	}
	v = (v - STICK_DEADZONE) * 127 / (127 - STICK_DEADZONE);
	return v > 127 ? 127 : v;
}

static void poll_buttons(struct vita_surface *vs, SceUInt64 now_us)
{
	SceCtrlData pad;
	unsigned int pressed;
	unsigned int released;
	unsigned int i;
	int elapsed_us;

	memset(&pad, 0, sizeof(pad));
	if (sceCtrlPeekBufferPositive(0, &pad, 1) < 0) {
		return;
	}
	/* from here Cross is confirm and Circle cancel, whichever way the
	 * console has them */
	if (vita_confirm_is_circle()) {
		unsigned int both = pad.buttons &
				(SCE_CTRL_CROSS | SCE_CTRL_CIRCLE);

		if (both == SCE_CTRL_CROSS || both == SCE_CTRL_CIRCLE) {
			pad.buttons ^= SCE_CTRL_CROSS | SCE_CTRL_CIRCLE;
		}
	}
	/* a Circle press that stopped a script is not also a keypress */
	if (vs->swallow_circle) {
		if ((pad.buttons & SCE_CTRL_CIRCLE) == 0) {
			vs->swallow_circle = false;
		}
		pad.buttons &= ~(unsigned int)SCE_CTRL_CIRCLE;
	}

	elapsed_us = (int)(now_us - vs->last_poll_us);
	if (vs->last_poll_us == 0 || elapsed_us < 0 || elapsed_us > 100000) {
		elapsed_us = POLL_INTERVAL_US;
	}
	vs->last_poll_us = now_us;

	if (vs->resync_buttons) {
		/* the button that closed a dialog must not act on the page */
		vs->resync_buttons = false;
		vs->buttons = pad.buttons;
		vs->repeat_mask = 0;
		vs->touch_tail = vs->touch_head;	/* the dialog's touches */
		vs->touch_down = false;
		vs->touch_dragging = false;
		vs->long_press = LP_NONE;
		return;
	}

	pressed = pad.buttons & ~vs->buttons;
	released = vs->buttons & ~pad.buttons;
	vs->buttons = pad.buttons;

	/* Select and Start together quit. */
	if ((pad.buttons & (SCE_CTRL_SELECT | SCE_CTRL_START)) ==
	    (SCE_CTRL_SELECT | SCE_CTRL_START)) {
		queue_control(vs, NSFB_CONTROL_QUIT);
		return;
	}

	for (i = 0; i < sizeof(button_map) / sizeof(button_map[0]); i++) {
		if (pressed & button_map[i].button) {
			queue_key(vs, NSFB_EVENT_KEY_DOWN, button_map[i].key);
			if (button_map[i].repeats) {
				vs->repeat_mask = button_map[i].button;
				vs->repeat_due_us = now_us + REPEAT_DELAY_MS * 1000;
			}
		}
		if (released & button_map[i].button) {
			queue_key(vs, NSFB_EVENT_KEY_UP, button_map[i].key);
			if (vs->repeat_mask == button_map[i].button) {
				vs->repeat_mask = 0;
			}
		}
	}

	/* key repeat for the held D-pad button */
	if (vs->repeat_mask != 0 && (pad.buttons & vs->repeat_mask) &&
	    now_us >= vs->repeat_due_us) {
		for (i = 0; i < sizeof(button_map) / sizeof(button_map[0]); i++) {
			if (button_map[i].button == vs->repeat_mask) {
				queue_key(vs, NSFB_EVENT_KEY_DOWN, button_map[i].key);
				queue_key(vs, NSFB_EVENT_KEY_UP, button_map[i].key);
			}
		}
		vs->repeat_due_us = now_us + REPEAT_RATE_MS * 1000;
	}

	/* sticks: the left one is read by the input layer for scrolling */
	vs->lx = stick_axis(pad.lx);
	vs->ly = stick_axis(pad.ly);
	vs->rx = stick_axis(pad.rx);
	vs->ry = stick_axis(pad.ry);

	/* the right stick moves the pointer, with sub-pixel accumulation */
	if (vs->rx != 0 || vs->ry != 0) {
		int dx, dy;

		/* 16.16 fixed point pixels: speed * deflection * seconds */
		vs->pointer_acc_x += (int)((int64_t)vs->rx * POINTER_SPEED *
					   65536 / 127 * elapsed_us / 1000000);
		vs->pointer_acc_y += (int)((int64_t)vs->ry * POINTER_SPEED *
					   65536 / 127 * elapsed_us / 1000000);
		dx = vs->pointer_acc_x / 65536;
		dy = vs->pointer_acc_y / 65536;
		if (dx != 0 || dy != 0) {
			vs->pointer_acc_x -= dx * 65536;
			vs->pointer_acc_y -= dy * 65536;
			queue_move(vs, vs->pointer_x + dx, vs->pointer_y + dy);
		}
	} else {
		vs->pointer_acc_x = 0;
		vs->pointer_acc_y = 0;
	}
}

/* Put what the panel reads now into the ring, if it changed. */
static void touch_record(struct vita_surface *vs)
{
	SceTouchData touch;
	struct touch_sample now;
	unsigned int head = vs->touch_head;
	unsigned int used = head - vs->touch_tail;
	bool turned;

	memset(&touch, 0, sizeof(touch));
	if (sceTouchPeek(SCE_TOUCH_PORT_FRONT, &touch, 1) < 0) {
		return;
	}

	now = vs->touch_last;
	now.down = touch.reportNum > 0;
	if (now.down) {
		/* the front panel reports at twice the screen resolution */
		now.x = touch.report[0].x / 2;
		now.y = touch.report[0].y / 2;
	}
	turned = now.down != vs->touch_last.down;
	if (!turned && now.x == vs->touch_last.x &&
	    now.y == vs->touch_last.y) {
		return;
	}
	/* keep room for presses and releases when movement fills it */
	if (used >= TOUCH_RING || (!turned && used >= TOUCH_RING - 32)) {
		return;
	}
	now.ms = (uint32_t)(sceKernelGetProcessTimeWide() / 1000);
	vs->touch_ring[head % TOUCH_RING] = now;
	vs->touch_last = now;
	__sync_synchronize();
	vs->touch_head = head + 1;
}

static int touch_thread_main(SceSize args, void *argp)
{
	struct vita_surface *vs = *(struct vita_surface **)argp;

	(void)args;
	while (!vs->touch_quit) {
		touch_record(vs);
		sceKernelDelayThread(TOUCH_SAMPLE_US);
	}
	return sceKernelExitDeleteThread(0);
}

static void touch_start(struct vita_surface *vs)
{
	static struct vita_surface *arg;

	arg = vs;
	vs->touch_thread = sceKernelCreateThread("vitasurf_touch",
		touch_thread_main, BUSY_PRIORITY, TOUCH_STACK_SIZE,
		0, 0, NULL);
	if (vs->touch_thread >= 0 &&
	    sceKernelStartThread(vs->touch_thread, sizeof(arg), &arg) < 0) {
		sceKernelDeleteThread(vs->touch_thread);
		vs->touch_thread = -1;
	}
	if (vs->touch_thread < 0) {
		vita_log("surface: no touch thread (0x%08x), so taps made "
			 "while a page is busy are lost",
			 (unsigned int)vs->touch_thread);
	}
}

static void touch_stop(struct vita_surface *vs)
{
	if (vs->touch_thread >= 0) {
		SceUInt timeout = 500000;

		vs->touch_quit = true;
		sceKernelWaitThreadEnd(vs->touch_thread, NULL, &timeout);
		vs->touch_thread = -1;
	}
}

/* A tap: move the pointer there and click. */
static void queue_tap(struct vita_surface *vs, int x, int y)
{
	vs->last_tap_us = sceKernelGetProcessTimeWide();
	queue_move(vs, x, y);
	queue_key(vs, NSFB_EVENT_KEY_DOWN, NSFB_KEY_MOUSE_1);
	queue_key(vs, NSFB_EVENT_KEY_UP, NSFB_KEY_MOUSE_1);
}

/*
 * Touch: a tap (press and release without moving) is a click at the
 * touch point; moving the finger is a drag that scrolls the page, which
 * the input layer reads as deltas. Drags never reach NetSurf as mouse
 * movement, so they do not start text selections.
 *
 * A finger held still is offered to the input layer as a long press,
 * which it takes (an image) or declines, leaving an ordinary tap.
 *
 * The record is replayed in order: nothing more is taken while events
 * are still queued, and a tap waits for a scroll made before it to be
 * read, so that it lands where the finger saw it.
 */
static void poll_touch(struct vita_surface *vs)
{
	if (vs->touch_thread < 0) {
		touch_record(vs);
	}

	while (vs->touch_tail != vs->touch_head && vs->qhead == vs->qtail) {
		struct touch_sample t;
		uint32_t age;
		int x, y;

		__sync_synchronize();
		t = vs->touch_ring[vs->touch_tail % TOUCH_RING];
		x = t.x;
		y = t.y;

		if (t.down) {
			if (!vs->touch_down) {
				vs->touch_down = true;
				vs->touch_dragging = false;
				vs->touch_start_x = x;
				vs->touch_start_y = y;
				vs->touch_start_ms = t.ms;
				vs->long_press = LP_NONE;
				vs->long_released = false;
			} else if (vs->long_press == LP_PENDING ||
				   vs->long_press == LP_TAKEN) {
				/* a long press does not also scroll */
			} else if (!vs->touch_dragging &&
			    (abs(x - vs->touch_start_x) > DRAG_THRESHOLD ||
			     abs(y - vs->touch_start_y) > DRAG_THRESHOLD)) {
				vs->touch_dragging = true;
				/* include the movement that crossed the threshold */
				vs->drag_dx += x - vs->touch_start_x;
				vs->drag_dy += y - vs->touch_start_y;
			} else if (vs->touch_dragging) {
				vs->drag_dx += x - vs->touch_x;
				vs->drag_dy += y - vs->touch_y;
			}
			vs->touch_x = x;
			vs->touch_y = y;
		} else if (vs->touch_down) {
			if (!vs->touch_dragging &&
			    (vs->long_press == LP_NONE ||
			     vs->long_press == LP_DECLINED)) {
				if (vs->drag_dx != 0 || vs->drag_dy != 0) {
					return;
				}
				age = (uint32_t)(sceKernelGetProcessTimeWide() /
						 1000) - t.ms;
				if (age > TOUCH_STALE_MS) {
					vita_log("surface: tap at %d,%d dropped, "
						 "%u ms old",
						 vs->touch_start_x,
						 vs->touch_start_y,
						 (unsigned int)age);
				} else if (vs->long_press == LP_NONE &&
					   t.ms - vs->touch_start_ms >=
					   LONG_PRESS_MS) {
					/* held, and lifted before the main
					 * thread saw it */
					vs->long_press = LP_PENDING;
				} else {
					queue_tap(vs, vs->touch_start_x,
						  vs->touch_start_y);
				}
			}
			vs->long_released = true;
			vs->touch_down = false;
			vs->touch_dragging = false;
		}
		vs->touch_tail++;
	}

	if (vs->touch_down && !vs->touch_dragging &&
	    vs->long_press == LP_NONE && vs->touch_tail == vs->touch_head &&
	    (uint32_t)(sceKernelGetProcessTimeWide() / 1000) -
	    vs->touch_start_ms >= LONG_PRESS_MS) {
		vs->long_press = LP_PENDING;
	}
}

static void poll_input(struct vita_surface *vs)
{
	SceUInt64 now_us = sceKernelGetProcessTimeWide();

	/* the dialog owns the controls while it is up */
	if (vs->dialog) {
		vs->resync_buttons = true;
		return;
	}
	poll_buttons(vs, now_us);
	poll_touch(vs);
}

/* ------------------------------------------------------------------------ */
/* Display                                                                  */

/* The one surface instance, for the vita_surface_* entry points. */
static nsfb_t *the_nsfb;

/**
 * Draw the focus rectangle outline over the page, on the GPU.
 *
 * It used to be written into the texture over whatever was copied
 * under it; with the view held as a ring (see vita_surface), what is
 * in the texture moves with a scroll and the outline would move with
 * it, so it is drawn on top at present time instead.
 */
static void draw_focus(const struct vita_surface *vs)
{
	const float t = (float)FOCUS_THICKNESS;
	float x0, y0, w, h;

	if (!vs->focus_valid) {
		return;
	}
	x0 = (float)vs->focus.x0;
	y0 = (float)vs->focus.y0;
	w = (float)(vs->focus.x1 - vs->focus.x0);
	h = (float)(vs->focus.y1 - vs->focus.y0);
	if (w <= 0.0f || h <= 0.0f) {
		return;
	}
	if (w <= 2.0f * t || h <= 2.0f * t) {
		vita2d_draw_rectangle(x0, y0, w, h, FOCUS_COLOUR);
		return;
	}
	vita2d_draw_rectangle(x0, y0, w, t, FOCUS_COLOUR);
	vita2d_draw_rectangle(x0, y0 + h - t, w, t, FOCUS_COLOUR);
	vita2d_draw_rectangle(x0, y0 + t, t, h - 2.0f * t, FOCUS_COLOUR);
	vita2d_draw_rectangle(x0 + w - t, y0 + t, t, h - 2.0f * t,
			      FOCUS_COLOUR);
}

/** Draw the pointer over the page, on the GPU (see cursor_shown). */
static void draw_cursor(const struct vita_surface *vs)
{
	if (!vs->cursor_shown || vs->cursor_tex == NULL) {
		return;
	}
	vita2d_draw_texture(vs->cursor_tex, (float)vs->cursor_x,
			    (float)vs->cursor_y);
}

/* The GPU and the texture, between the main thread and the overlay. */
static void gpu_lock(struct vita_surface *vs)
{
	if (vs->gpu_lock >= 0) {
		sceKernelLockMutex(vs->gpu_lock, 1, NULL);
	}
}

static void gpu_unlock(struct vita_surface *vs)
{
	if (vs->gpu_lock >= 0) {
		sceKernelUnlockMutex(vs->gpu_lock, 1);
	}
}

/**
 * Wait for the GPU to finish with the texture, if it has not already.
 *
 * Presenting used to wait here and then return, which parked the CPU for
 * whatever was left of the frame -- and on this machine that time is
 * wanted for laying out the page, running its scripts and reading the
 * network. The wait belongs where the texture is next written instead,
 * so the two run side by side and the wait is usually over before
 * anything asks for it.
 */
static void gpu_release_texture(struct vita_surface *vs)
{
	if (vs->gpu_reading) {
		/*
		 * Timed, because presenting every refresh means the GPU
		 * has more often only just started reading when the next
		 * blit wants to write, and this is where that would show.
		 */
		SceUInt64 t0 = sceKernelGetProcessTimeWide();

		vita2d_wait_rendering_done();
		vs->wait_us += sceKernelGetProcessTimeWide() - t0;
		vs->gpu_reading = false;
	}
}

/**
 * Copy one row, forcing every pixel opaque.
 *
 * libnsfb leaves the top byte of every pixel zero and vita2d draws with
 * source-alpha blending, so the alpha has to be put back or the page
 * never reaches the screen. A full screen is half a million pixels, so
 * this goes four at a time where the hardware allows it.
 */
static inline void blit_row(uint32_t *restrict d,
			    const uint32_t *restrict s, int n)
{
	int x = 0;

#ifdef __ARM_NEON
	{
		const uint32x4_t opaque = vdupq_n_u32(0xFF000000u);

		for (; x + 4 <= n; x += 4) {
			vst1q_u32(d + x, vorrq_u32(vld1q_u32(s + x), opaque));
		}
	}
#endif
	for (; x < n; x++) {
		d[x] = s[x] | 0xFF000000u;
	}
}

/*
 * Where the screen texture lives (VitaSurf). Copying changed boxes into
 * it took 280-400 ms of each second of scrolling on build 435, a screen
 * a frame into CDRAM, where vita2d puts textures by default. The CPU
 * writes some kinds of memory much faster than others, and only the
 * device can say by how much, so a screen's worth of rows is written
 * into a block of each kind at startup and the log says what each took.
 * The texture then goes in the faster of the two the GPU reads without
 * any cache upkeep from us: CDRAM and uncached main memory. Cached main
 * memory is timed for comparison only, since the GPU would not see
 * writes still sitting in the CPU's cache.
 */
static unsigned int time_screen_write(SceKernelMemBlockType type,
				      SceSize size, const uint32_t *src)
{
	SceUID uid;
	void *base = NULL;
	uint32_t *dst;
	SceUInt64 t0, best = ~(SceUInt64)0;
	int y, pass;

	uid = sceKernelAllocMemBlock("vitasurf_probe", type, size, NULL);
	if (uid < 0) {
		return 0;
	}
	if (sceKernelGetMemBlockBase(uid, &base) < 0 || base == NULL) {
		sceKernelFreeMemBlock(uid);
		return 0;
	}
	dst = base;
	/* the best of three, so a stray interrupt does not decide it */
	for (pass = 0; pass < 3; pass++) {
		t0 = sceKernelGetProcessTimeWide();
		for (y = 0; y < SCREEN_HEIGHT; y++) {
			blit_row(dst + y * SCREEN_WIDTH, src + y * SCREEN_WIDTH,
				 SCREEN_WIDTH);
		}
		t0 = sceKernelGetProcessTimeWide() - t0;
		if (t0 < best) {
			best = t0;
		}
	}
	sceKernelFreeMemBlock(uid);
	return (unsigned int)best;
}

static SceKernelMemBlockType pick_texture_memory(void)
{
	/* CDRAM blocks come in 256 KB, main memory in 4 KB */
	SceSize cdram = (SCREEN_WIDTH * SCREEN_HEIGHT * 4 + 0x3FFFF) &
			~(SceSize)0x3FFFF;
	SceSize mainsz = (SCREEN_WIDTH * SCREEN_HEIGHT * 4 + 0xFFF) &
			 ~(SceSize)0xFFF;
	uint32_t *src = malloc((size_t)SCREEN_WIDTH * SCREEN_HEIGHT * 4);
	unsigned int t_cdram, t_nc, t_cached;
	SceKernelMemBlockType pick;

	if (src == NULL) {
		return SCE_KERNEL_MEMBLOCK_TYPE_USER_CDRAM_RW;
	}
	memset(src, 0x5a, (size_t)SCREEN_WIDTH * SCREEN_HEIGHT * 4);
	t_cdram = time_screen_write(SCE_KERNEL_MEMBLOCK_TYPE_USER_CDRAM_RW,
				    cdram, src);
	t_nc = time_screen_write(SCE_KERNEL_MEMBLOCK_TYPE_USER_MAIN_NC_RW,
				 mainsz, src);
	t_cached = time_screen_write(SCE_KERNEL_MEMBLOCK_TYPE_USER_MAIN_RW,
				     mainsz, src);
	free(src);
	pick = (t_nc > 0 && (t_cdram == 0 || t_nc < t_cdram)) ?
		SCE_KERNEL_MEMBLOCK_TYPE_USER_MAIN_NC_RW :
		SCE_KERNEL_MEMBLOCK_TYPE_USER_CDRAM_RW;
	vita_log("surface: writing a screen took %u us into CDRAM, %u us into "
		 "uncached main memory and %u us into cached main memory (0: "
		 "could not allocate); the texture goes in %s",
		 t_cdram, t_nc, t_cached,
		 pick == SCE_KERNEL_MEMBLOCK_TYPE_USER_CDRAM_RW ?
		 "CDRAM" : "uncached main memory");
	return pick;
}

/**
 * Called with each piece of a screen area and where the texture holds
 * it: screen rectangle part is at texture point (tx, ty).
 */
typedef void part_fn(struct vita_surface *vs, const nsfb_bbox_t *part,
		     int tx, int ty, void *pw);

/** Split area, inside the ring, where the ring wraps. */
static void ring_parts(struct vita_surface *vs, const nsfb_bbox_t *area,
		       part_fn *fn, void *pw)
{
	int w = vs->ring.x1 - vs->ring.x0;
	int h = vs->ring.y1 - vs->ring.y0;
	int x, y;

	for (y = area->y0; y < area->y1; ) {
		int ry = (y - vs->ring.y0 + vs->ring_oy) % h;
		int yn = y + (h - ry);

		if (yn > area->y1) {
			yn = area->y1;
		}
		for (x = area->x0; x < area->x1; ) {
			int rx = (x - vs->ring.x0 + vs->ring_ox) % w;
			int xn = x + (w - rx);
			nsfb_bbox_t part;

			if (xn > area->x1) {
				xn = area->x1;
			}
			part.x0 = x;
			part.y0 = y;
			part.x1 = xn;
			part.y1 = yn;
			fn(vs, &part, vs->ring.x0 + rx, vs->ring.y0 + ry, pw);
			x = xn;
		}
		y = yn;
	}
}

/**
 * Hand fn each piece of area, which is already on the screen, with
 * where the texture holds it: one piece while the ring is in order,
 * otherwise the bands round the ring as they are and the part inside
 * split where it wraps.
 */
static void screen_parts(struct vita_surface *vs, const nsfb_bbox_t *area,
			 part_fn *fn, void *pw)
{
	nsfb_bbox_t in = *area;
	nsfb_bbox_t band;

	if (!vs->ring_valid || (vs->ring_ox == 0 && vs->ring_oy == 0) ||
	    !nsfb_plot_clip(&vs->ring, &in)) {
		fn(vs, area, area->x0, area->y0, pw);
		return;
	}
	if (area->y0 < in.y0) {
		band = *area;
		band.y1 = in.y0;
		fn(vs, &band, band.x0, band.y0, pw);
	}
	if (area->y1 > in.y1) {
		band = *area;
		band.y0 = in.y1;
		fn(vs, &band, band.x0, band.y0, pw);
	}
	band.y0 = in.y0;
	band.y1 = in.y1;
	if (area->x0 < in.x0) {
		band.x0 = area->x0;
		band.x1 = in.x0;
		fn(vs, &band, band.x0, band.y0, pw);
	}
	if (area->x1 > in.x1) {
		band.x0 = in.x1;
		band.x1 = area->x1;
		fn(vs, &band, band.x0, band.y0, pw);
	}
	ring_parts(vs, &in, fn, pw);
}

/** part_fn: copy a piece of the shadow buffer (pw) into the texture. */
static void copy_part(struct vita_surface *vs, const nsfb_bbox_t *part,
		      int tx, int ty, void *pw)
{
	nsfb_t *nsfb = pw;
	int width = part->x1 - part->x0;
	int y;
	/* the shadow holds the piece where the texture does */
	const uint8_t *src = vs->shadow + ty * nsfb->linelen + tx * 4;
	uint32_t *dst = vs->display + ty * vs->stride + tx;

	for (y = part->y0; y < part->y1; y++) {
		blit_row(dst, (const uint32_t *)(const void *)src, width);
		src += nsfb->linelen;
		dst += vs->stride;
	}
}

/** part_fn: draw a piece of the texture where it goes on screen. */
static void draw_part(struct vita_surface *vs, const nsfb_bbox_t *part,
		      int tx, int ty, void *pw)
{
	(void)pw;
	vita2d_draw_texture_part(vs->tex, (float)part->x0, (float)part->y0,
				 (float)tx, (float)ty,
				 (float)(part->x1 - part->x0),
				 (float)(part->y1 - part->y0));
}

/**
 * Draw the page and the focus outline. Between vita2d_start_drawing()
 * and vita2d_end_drawing(), with the GPU lock held.
 */
static void draw_page(struct vita_surface *vs)
{
	nsfb_bbox_t all;

	all.x0 = 0;
	all.y0 = 0;
	all.x1 = SCREEN_WIDTH;
	all.y1 = SCREEN_HEIGHT;
	screen_parts(vs, &all, draw_part, NULL);
	draw_focus(vs);
	draw_cursor(vs);
}

/** Copy a rectangle of the shadow buffer to the display buffer. */
static void blit_box(nsfb_t *nsfb, const nsfb_bbox_t *box)
{
	struct vita_surface *vs = nsfb->surface_priv;
	nsfb_bbox_t area = *box;
	nsfb_bbox_t screen;
	int width;

	if (vs == NULL || vs->display == NULL || vs->shadow == NULL) {
		return;
	}

	screen.x0 = 0;
	screen.y0 = 0;
	screen.x1 = SCREEN_WIDTH;
	screen.y1 = SCREEN_HEIGHT;
	if (!nsfb_plot_clip(&screen, &area)) {
		return;
	}

	width = area.x1 - area.x0;
	if (width <= 0) {
		return;
	}

	vs->updates++;
	vs->blits++;
	vs->blit_px += (unsigned long long) width *
			(unsigned long long) (area.y1 - area.y0);
	if (vs->verbose && vs->updates <= DIAG_BOXES) {
		vita_log("surface: update %u box %d,%d-%d,%d (clipped %d,%d-%d,%d) pixel %08x",
			 vs->updates, box->x0, box->y0, box->x1, box->y1,
			 area.x0, area.y0, area.x1, area.y1,
			 (unsigned int)*(const uint32_t *)(const void *)
				(vs->shadow + area.y0 * nsfb->linelen + area.x0 * 4));
	} else if (vs->verbose && vs->updates == DIAG_BOXES + 1) {
		vita_log("surface: further updates not logged");
	}

	gpu_lock(vs);
	/* the GPU may still be reading what is about to be overwritten */
	gpu_release_texture(vs);

	screen_parts(vs, &area, copy_part, nsfb);
	vs->dirty = true;
	gpu_unlock(vs);
}

/* One row of the view, for putting the shadow back in order. */
static uint32_t ring_row[SCREEN_WIDTH];

/** Start of row i of the ring, in the shadow buffer. */
static uint8_t *ring_shadow_row(const struct vita_surface *vs,
				const nsfb_t *nsfb, int i)
{
	return vs->shadow + (vs->ring.y0 + i) * nsfb->linelen +
	       vs->ring.x0 * 4;
}

static int ring_gcd(int a, int b)
{
	while (b != 0) {
		int t = a % b;

		a = b;
		b = t;
	}
	return a;
}

/**
 * Put the view back in screen order, in the shadow buffer and in the
 * texture (VitaSurf), for something about to draw over it that does not
 * know the ring, or a ring about to be laid out again. The rows go
 * round their cycles first, each moved once, then each row is turned
 * along itself: about one copy of the view, where every step of a
 * scroll used to cost that.
 */
static void unring(struct vita_surface *vs)
{
	nsfb_t *nsfb = the_nsfb;
	nsfb_bbox_t all;
	size_t rowbytes;
	int w, h, k;

	if (nsfb == NULL || vs->shadow == NULL || !vs->ring_valid ||
	    (vs->ring_ox == 0 && vs->ring_oy == 0)) {
		return;
	}
	gpu_lock(vs);
	w = vs->ring.x1 - vs->ring.x0;
	h = vs->ring.y1 - vs->ring.y0;
	rowbytes = (size_t)w * 4;

	/* screen row i of the view is held at row (i + oy) % h */
	k = vs->ring_oy;
	if (k != 0) {
		int g = ring_gcd(h, k);
		int start;

		for (start = 0; start < g; start++) {
			int i = start;

			memcpy(ring_row, ring_shadow_row(vs, nsfb, start),
			       rowbytes);
			for (;;) {
				int j = (i + k) % h;

				if (j == start) {
					break;
				}
				memcpy(ring_shadow_row(vs, nsfb, i),
				       ring_shadow_row(vs, nsfb, j), rowbytes);
				i = j;
			}
			memcpy(ring_shadow_row(vs, nsfb, i), ring_row,
			       rowbytes);
		}
	}
	/* and screen column x at (x + ox) % w */
	k = vs->ring_ox;
	if (k != 0) {
		int y;

		for (y = 0; y < h; y++) {
			uint32_t *row = (uint32_t *)(void *)
					ring_shadow_row(vs, nsfb, y);

			memcpy(ring_row, row + k, (size_t)(w - k) * 4);
			memcpy(ring_row + (w - k), row, (size_t)k * 4);
			memcpy(row, ring_row, rowbytes);
		}
	}
	vs->ring_ox = 0;
	vs->ring_oy = 0;

	/* and the texture, from it */
	all.x0 = 0;
	all.y0 = 0;
	all.x1 = SCREEN_WIDTH;
	all.y1 = SCREEN_HEIGHT;
	blit_box(nsfb, &all);
	vs->ring_resets++;
	gpu_unlock(vs);
}

/**
 * Put the texture on screen.
 *
 * At once when the page changed, so a keypress is not held back, and
 * otherwise once a refresh so the picture is paced by the screen
 * rather than by whatever last happened to move. Swapping waits for
 * the vertical blank, so this is only called from the input loop and,
 * during long redraws, from vita_update() at a limited rate.
 *
 * \return true if the screen was put up.
 */
static bool present(struct vita_surface *vs)
{
	SceUInt64 now;

	if (vs->tex == NULL) {
		return false;
	}
	now = sceKernelGetProcessTimeWide();
	vs->beat_ms = (uint32_t)(now / 1000);
	if (!vs->dirty && !vs->dialog &&
	    now - vs->last_present_us < FRAME_INTERVAL_US) {
		return false;
	}
	gpu_lock(vs);
	vita2d_start_drawing();
	draw_page(vs);
	vita2d_end_drawing();
	if (vs->dialog) {
		vita2d_common_dialog_update();
	}
	vita2d_swap_buffers();
	/* the GPU now reads the texture; the next write waits, not this */
	vs->gpu_reading = true;
	vs->dirty = false;
	vs->busy_shown = false;
	vs->presents++;
	vs->last_present_us = sceKernelGetProcessTimeWide();
	gpu_unlock(vs);

	return true;
}


/* ------------------------------------------------------------------------ */
/* Busy overlay                                                             */

/*
 * A page that runs a script for twenty seconds used to leave the screen
 * exactly as it was, with nothing moving and nothing to press: the main
 * thread runs NetSurf, its scripts and its input in turn, and was in the
 * script. This thread sits on another core and watches for the main
 * thread not coming back round the input loop. When it has been away
 * BUSY_AFTER_US, the thread puts the page's last picture up again with a
 * spinner and a label over it, drawn by the GPU on top of the texture so
 * nothing needs cleaning up afterwards: the main thread's next present
 * draws the texture alone. Circle then asks the running script to stop,
 * through the same interrupt check that enforces the time budget.
 *
 * The overlay only ever tries for the GPU lock, so the page never waits
 * on it, and it touches nothing of NetSurf's. It does not log: the log
 * is the main thread's, which says what happened once it is back.
 */

/* 5x7 glyphs for the label, a bit per pixel, top row first, MSB left */
static const struct {
	char c;
	uint8_t rows[7];
} busy_glyphs[] = {
	{ 'W', { 0x11, 0x11, 0x11, 0x15, 0x15, 0x15, 0x0A } },
	{ 'O', { 0x0E, 0x11, 0x11, 0x11, 0x11, 0x11, 0x0E } },
	{ 'R', { 0x1E, 0x11, 0x11, 0x1E, 0x14, 0x12, 0x11 } },
	{ 'K', { 0x11, 0x12, 0x14, 0x18, 0x14, 0x12, 0x11 } },
	{ 'I', { 0x0E, 0x04, 0x04, 0x04, 0x04, 0x04, 0x0E } },
	{ 'N', { 0x11, 0x19, 0x15, 0x13, 0x11, 0x11, 0x11 } },
	{ 'G', { 0x0E, 0x11, 0x10, 0x17, 0x11, 0x11, 0x0F } },
	{ 'S', { 0x0F, 0x10, 0x10, 0x0E, 0x01, 0x01, 0x1E } },
	{ 'T', { 0x1F, 0x04, 0x04, 0x04, 0x04, 0x04, 0x04 } },
	{ 'P', { 0x1E, 0x11, 0x11, 0x1E, 0x10, 0x10, 0x10 } },
	{ 'C', { 0x0E, 0x11, 0x10, 0x10, 0x10, 0x11, 0x0E } },
	{ '.', { 0x00, 0x00, 0x00, 0x00, 0x00, 0x0C, 0x0C } },
};

/* The label, and where the circle symbol goes in it (glyph cells). */
static const char busy_text[] = "WORKING.   STOP SCRIPT";
#define BUSY_CIRCLE_CELL 10
#define BUSY_SCALE       2
#define BUSY_CELL        (6 * BUSY_SCALE)
#define BUSY_LABEL_W     ((int)(sizeof(busy_text) - 1) * BUSY_CELL)
#define BUSY_LABEL_H     (7 * BUSY_SCALE)

/** Render the label into a texture once, white on clear. */
static vita2d_texture *busy_make_label(void)
{
	vita2d_texture *t = vita2d_create_empty_texture_format(
		BUSY_LABEL_W, BUSY_LABEL_H, SCE_GXM_TEXTURE_FORMAT_A8B8G8R8);
	uint32_t *px;
	int stride, i;

	if (t == NULL) {
		return NULL;
	}
	px = vita2d_texture_get_datap(t);
	stride = (int)vita2d_texture_get_stride(t) / 4;
	memset(px, 0, (size_t)stride * BUSY_LABEL_H * 4);
	for (i = 0; busy_text[i] != '\0'; i++) {
		unsigned int g;

		for (g = 0; g < sizeof(busy_glyphs) / sizeof(busy_glyphs[0]);
		     g++) {
			int row, col;

			if (busy_glyphs[g].c != busy_text[i]) {
				continue;
			}
			for (row = 0; row < 7 * BUSY_SCALE; row++) {
				uint8_t bits = busy_glyphs[g].rows[row /
								   BUSY_SCALE];

				for (col = 0; col < 5 * BUSY_SCALE; col++) {
					if (bits & (0x10 >> (col / BUSY_SCALE))) {
						px[row * stride + i * BUSY_CELL +
						   col] = 0xFFFFFFFFu;
					}
				}
			}
			break;
		}
	}
	return t;
}

/** One frame of the overlay: the page as it was, and the panel. */
static void busy_draw(struct vita_surface *vs, uint32_t t_ms)
{
	const float pw = (float)(BUSY_LABEL_W + 64), ph = 44.0f;
	const float px = (float)SCREEN_WIDTH - pw - 12.0f;
	const float py = (float)SCREEN_HEIGHT - ph - 30.0f;
	int i, lit = (int)((t_ms / 100u) % 8u);

	vita2d_start_drawing();
	draw_page(vs);
	vita2d_draw_rectangle(px, py, pw, ph, 0xD0202020u);
	/* spinner: eight dots, one bright, going round */
	for (i = 0; i < 8; i++) {
		static const float dx[8] = { 0, 7, 10, 7, 0, -7, -10, -7 };
		static const float dy[8] = { -10, -7, 0, 7, 10, 7, 0, -7 };
		int age = (lit - i + 8) % 8;
		unsigned int a = age == 0 ? 0xFF : age < 3 ? 0xA0 : 0x50;

		vita2d_draw_fill_circle(px + 24.0f + dx[i], py + ph / 2 + dy[i],
					2.5f, (a << 24) | 0x00FFFFFFu);
	}
	if (vs->busy_label != NULL) {
		float lx = px + 46.0f, ly = py + (ph - BUSY_LABEL_H) / 2;
		float cx = lx + (float)(BUSY_CIRCLE_CELL * BUSY_CELL) + 5.0f;

		vita2d_draw_texture(vs->busy_label, lx, ly);
		/* the cancel button's symbol, in its colour */
		if (vita_confirm_is_circle()) {
			float cy = ly + BUSY_LABEL_H / 2;
			int t;

			for (t = -1; t <= 1; t++) {
				vita2d_draw_line(cx - 7.0f, cy - 7.0f + t,
						 cx + 7.0f, cy + 7.0f + t,
						 0xFFE8B090u);
				vita2d_draw_line(cx - 7.0f, cy + 7.0f + t,
						 cx + 7.0f, cy - 7.0f + t,
						 0xFFE8B090u);
			}
		} else {
			vita2d_draw_fill_circle(cx, ly + BUSY_LABEL_H / 2, 8.0f,
						0xFF4040E0u);
			vita2d_draw_fill_circle(cx, ly + BUSY_LABEL_H / 2, 5.5f,
						0xFF202020u);
		}
	}
	vita2d_end_drawing();
	vita2d_swap_buffers();
}

static int busy_thread_main(SceSize args, void *argp)
{
	struct vita_surface *vs = *(struct vita_surface **)argp;
	bool circle_was = true;	/* a press must start while we watch */

	(void)args;
	while (!vs->busy_quit) {
		uint32_t now = now_ms32();
		uint32_t away = now - vs->beat_ms;

		if (away < BUSY_AFTER_US / 1000 || vs->dialog ||
		    vs->hold_progress || vs->tex == NULL) {
			circle_was = true;
			sceKernelDelayThread(BUSY_FRAME_US);
			continue;
		}
		{
			SceCtrlData pad;
			bool circle;

			memset(&pad, 0, sizeof(pad));
			sceCtrlPeekBufferPositive(0, &pad, 1);
			circle = (pad.buttons & cancel_button()) != 0;
			if (circle && !circle_was) {
				busy_cancel = 1;
				vs->swallow_circle = true;
				vs->busy_cancels++;
			}
			circle_was = circle;
		}
		if (sceKernelTryLockMutex(vs->gpu_lock, 1) >= 0) {
			/* the main thread may have come back meanwhile */
			if (now_ms32() - vs->beat_ms >= BUSY_AFTER_US / 1000) {
				busy_draw(vs, now);
				vs->gpu_reading = true;
				vs->busy_shown = true;
				busy_note_where();
				vs->busy_frames++;
			}
			sceKernelUnlockMutex(vs->gpu_lock, 1);
		}
		sceKernelDelayThread(BUSY_FRAME_US);
	}
	return sceKernelExitDeleteThread(0);
}

/**
 * On the main thread, back in the input loop: forget a stale stop
 * request, have the page redrawn over the overlay, and say what the
 * overlay did while it was away.
 */
static void busy_resumed(struct vita_surface *vs)
{
	unsigned int frames = vs->busy_frames;

	busy_cancel = 0;
	if (vs->busy_shown) {
		vs->dirty = true;	/* the next present covers the panel */
	}
	if (frames != vs->busy_seen_frames) {
		char line[900];
		size_t at = 0;
		unsigned int told = frames - vs->busy_seen_frames;
		int i;

		vita_log("surface: the page held the screen; the busy overlay "
			 "put up %u frames and Circle stopped %u scripts so far",
			 told, (unsigned int)vs->busy_cancels);
		vs->busy_seen_frames = frames;
		/* and what it was doing, when that took a second or more:
		 * the overlay thread's samples, cleared as they are told */
		line[0] = '\0';
		for (i = 0; i < BUSY_WHERE_SLOTS; i++) {
			int n;

			if (busy_where[i].frames == 0) continue;
			n = snprintf(line + at, sizeof(line) - at, "%s%s %u",
				     at == 0 ? "" : ", ",
				     busy_where[i].where != NULL ?
				     busy_where[i].where :
				     "NetSurf, unmarked", busy_where[i].frames);
			busy_where[i].frames = 0;
			if (n > 0 && (size_t)n < sizeof(line) - at) {
				at += (size_t)n;
			}
		}
		if (told >= 20 && line[0] != '\0') {
			vita_log("surface: frames by what it was in: %s%s",
				 line, busy_where_other > 0 ?
				 " (and more)" : "");
		}
		busy_where_other = 0;
	}
}

static void busy_start(struct vita_surface *vs)
{
	static struct vita_surface *arg;
	int ret;

	vs->gpu_lock = sceKernelCreateMutex("vitasurf_gpu",
					    SCE_KERNEL_MUTEX_ATTR_RECURSIVE, 0,
					    NULL);
	if (vs->gpu_lock < 0) {
		vita_log("surface: no GPU lock (0x%08x), so no busy overlay",
			 (unsigned int)vs->gpu_lock);
		return;
	}
	vs->busy_label = busy_make_label();
	vs->beat_ms = now_ms32();
	arg = vs;
	/* its own core, and ahead of the main thread if they ever share */
	vs->busy_thread = sceKernelCreateThread("vitasurf_busy",
		busy_thread_main, BUSY_PRIORITY,
		BUSY_STACK_SIZE, 0, SCE_KERNEL_CPU_MASK_USER_2, NULL);
	if (vs->busy_thread < 0) {
		vita_log("surface: busy overlay thread not created (0x%08x)",
			 (unsigned int)vs->busy_thread);
		return;
	}
	ret = sceKernelStartThread(vs->busy_thread, sizeof(arg), &arg);
	if (ret < 0) {
		vita_log("surface: busy overlay thread not started (0x%08x)",
			 (unsigned int)ret);
		sceKernelDeleteThread(vs->busy_thread);
		vs->busy_thread = -1;
		return;
	}
	vita_log("surface: busy overlay after %u ms away, on core 2, "
		 "%u KB stack", (unsigned int)(BUSY_AFTER_US / 1000),
		 (unsigned int)(BUSY_STACK_SIZE / 1024));
}

static void busy_stop(struct vita_surface *vs)
{
	if (vs->busy_thread >= 0) {
		SceUInt timeout = 500000;

		vs->busy_quit = true;
		sceKernelWaitThreadEnd(vs->busy_thread, NULL, &timeout);
		vs->busy_thread = -1;
	}
	if (vs->busy_label != NULL) {
		vita2d_free_texture(vs->busy_label);
		vs->busy_label = NULL;
	}
	if (vs->gpu_lock >= 0) {
		sceKernelDeleteMutex(vs->gpu_lock);
		vs->gpu_lock = -1;
	}
}

/* exported interface documented in vita_surface.h */
unsigned int vita_surface_take_presents(void)
{
	struct vita_surface *vs = the_nsfb != NULL ?
			the_nsfb->surface_priv : NULL;
	unsigned int n;

	if (vs == NULL) {
		return 0;
	}
	n = vs->presents;
	vs->presents = 0;
	return n;
}

/* exported interface documented in vita_surface.h */
void vita_surface_take_copy_times(unsigned int *copy_ms,
				  unsigned int *present_ms)
{
	struct vita_surface *vs = the_nsfb != NULL ?
			the_nsfb->surface_priv : NULL;

	*copy_ms = *present_ms = 0;
	if (vs == NULL) {
		return;
	}
	*copy_ms = (unsigned int) (vs->copy_us / 1000);
	*present_ms = (unsigned int) (vs->present_us / 1000);
	vs->copy_us = 0;
	vs->present_us = 0;
}

void vita_surface_take_blits(unsigned int *boxes, unsigned int *kpixels,
			     unsigned int *wait_ms)
{
	struct vita_surface *vs = the_nsfb != NULL ?
			the_nsfb->surface_priv : NULL;

	if (vs == NULL) {
		*boxes = 0;
		*kpixels = 0;
		*wait_ms = 0;
		return;
	}
	*boxes = vs->blits;
	*kpixels = (unsigned int) (vs->blit_px / 1000);
	*wait_ms = (unsigned int) (vs->wait_us / 1000);
	vs->blits = 0;
	vs->blit_px = 0;
	vs->wait_us = 0;
}

/* ------------------------------------------------------------------------ */
/* Surface routines                                                         */

static int vita_defaults(nsfb_t *nsfb)
{
	nsfb->width = SCREEN_WIDTH;
	nsfb->height = SCREEN_HEIGHT;
	/* SceDisplay A8B8G8R8: red in the low byte, matching XBGR8888 */
	nsfb->format = NSFB_FMT_XBGR8888;

	select_plotters(nsfb);

	return 0;
}

static int vita_set_geometry(nsfb_t *nsfb, int width, int height,
			     enum nsfb_format_e format)
{
	/*
	 * The screen is fixed and the display is always XBGR (red in the low
	 * byte, which is also how NetSurf packs its colours). NetSurf asks
	 * for XRGB because it maps 32 bpp to that; the substitution only
	 * changes which software plotters libnsfb selects.
	 */
	(void)format;
	if (width != SCREEN_WIDTH || height != SCREEN_HEIGHT) {
		vita_log("surface: ignoring geometry %dx%d, screen is fixed",
			 width, height);
	}

	nsfb->width = SCREEN_WIDTH;
	nsfb->height = SCREEN_HEIGHT;
	nsfb->format = NSFB_FMT_XBGR8888;

	select_plotters(nsfb);

	return 0;
}

static int vita_initialise(nsfb_t *nsfb)
{
	struct vita_surface *vs;
	SceSize size;
	int ret;

	if (nsfb->surface_priv != NULL) {
		return -1;
	}

	vs = calloc(1, sizeof(*vs));
	if (vs == NULL) {
		return -1;
	}
	vs->gpu_lock = -1;
	vs->busy_thread = -1;

	/* GPU: libvita2d owns the display, the page lives in a texture */
	ret = vita2d_init();
	if (ret < 0) {
		vita_log("surface: vita2d_init failed: 0x%08x", (unsigned int)ret);
		free(vs);
		return -1;
	}
	vita2d_set_clear_color(0xFF000000u);
	vita2d_texture_set_alloc_memblock_type(pick_texture_memory());
	vs->tex = vita2d_create_empty_texture_format(SCREEN_WIDTH, SCREEN_HEIGHT,
						     SCE_GXM_TEXTURE_FORMAT_A8B8G8R8);
	/* every other texture keeps vita2d's default */
	vita2d_texture_set_alloc_memblock_type(0);
	if (vs->tex == NULL) {
		vita_log("surface: cannot create the %dx%d screen texture",
			 SCREEN_WIDTH, SCREEN_HEIGHT);
		vita2d_fini();
		free(vs);
		return -1;
	}
	/* drawn one to one, in pieces when scrolled: no blending */
	vita2d_texture_set_filters(vs->tex, SCE_GXM_TEXTURE_FILTER_POINT,
				   SCE_GXM_TEXTURE_FILTER_POINT);
	vs->display = vita2d_texture_get_datap(vs->tex);
	vs->stride = (int)vita2d_texture_get_stride(vs->tex) / 4;
	size = (SceSize)vs->stride * SCREEN_HEIGHT * (SCREEN_BPP / 8);
	memset(vs->display, 0, size);

	/* shadow buffer NetSurf plots into */
	nsfb->linelen = SCREEN_WIDTH * (SCREEN_BPP / 8);
	nsfb->ptr = calloc((size_t)SCREEN_HEIGHT, (size_t)nsfb->linelen);
	vs->shadow = nsfb->ptr;
	if (nsfb->ptr == NULL) {
		vita2d_free_texture(vs->tex);
		vita2d_fini();
		free(vs);
		return -1;
	}

	/* input */
	sceCtrlSetSamplingMode(SCE_CTRL_MODE_ANALOG);
	sceTouchSetSamplingState(SCE_TOUCH_PORT_FRONT,
				 SCE_TOUCH_SAMPLING_STATE_START);
	touch_start(vs);

	nsfb->surface_priv = vs;
	the_nsfb = nsfb;
	vs->verbose = vita_verbose_requested() != 0;

	/* start with the pointer over the page rather than the toolbar */
	queue_move(vs, SCREEN_WIDTH / 2, SCREEN_HEIGHT / 2);

	/* show the cleared screen before NetSurf draws anything */
	vs->dirty = true;
	present(vs);

	busy_start(vs);

	vita_log("surface: %dx%d, screen texture %u KB, stride %d px",
		 SCREEN_WIDTH, SCREEN_HEIGHT, (unsigned int)size / 1024, vs->stride);

	return 0;
}

static int vita_finalise(nsfb_t *nsfb)
{
	struct vita_surface *vs = nsfb->surface_priv;

	if (vs == NULL) {
		return 0;
	}

	touch_stop(vs);
	sceTouchSetSamplingState(SCE_TOUCH_PORT_FRONT,
				 SCE_TOUCH_SAMPLING_STATE_STOP);
	busy_stop(vs);

	free(vs->shadow);
	vs->shadow = NULL;
	nsfb->ptr = NULL;

	gpu_release_texture(vs);
	{
		int i;

		for (i = 0; i < (int)(sizeof(vs->cursor_cache) /
				      sizeof(vs->cursor_cache[0])); i++) {
			if (vs->cursor_cache[i].tex != NULL) {
				vita2d_free_texture(vs->cursor_cache[i].tex);
			}
		}
	}
	vita2d_free_texture(vs->tex);
	vita2d_fini();
	free(vs);
	nsfb->surface_priv = NULL;
	the_nsfb = NULL;

	return 0;
}

/* ------------------------------------------------------------------------ */
/* Entry points for the input layer                                         */

void vita_surface_read_input(struct vita_input_state *out)
{
	struct vita_surface *vs;

	memset(out, 0, sizeof(*out));
	if (the_nsfb == NULL || the_nsfb->surface_priv == NULL) {
		return;
	}
	vs = the_nsfb->surface_priv;

	out->lx = vs->lx;
	out->ly = vs->ly;
	out->rx = vs->rx;
	out->ry = vs->ry;
	out->drag_dx = vs->drag_dx;
	out->drag_dy = vs->drag_dy;
	out->dragging = vs->touch_dragging;
	out->last_tap_us = vs->last_tap_us;
	vs->drag_dx = 0;
	vs->drag_dy = 0;
}

void vita_surface_hold_progress(bool hold)
{
	if (the_nsfb != NULL && the_nsfb->surface_priv != NULL) {
		((struct vita_surface *)the_nsfb->surface_priv)->hold_progress = hold;
	}
}

void vita_surface_request_quit(void)
{
	if (the_nsfb != NULL && the_nsfb->surface_priv != NULL) {
		queue_control(the_nsfb->surface_priv, NSFB_CONTROL_QUIT);
	}
}

bool vita_surface_take_long_press(int *x, int *y)
{
	struct vita_surface *vs = the_nsfb != NULL ?
			the_nsfb->surface_priv : NULL;

	if (vs == NULL || vs->long_press != LP_PENDING) {
		return false;
	}
	vs->long_press = LP_TAKEN;
	*x = vs->touch_start_x;
	*y = vs->touch_start_y;
	return true;
}

void vita_surface_decline_long_press(void)
{
	struct vita_surface *vs = the_nsfb != NULL ?
			the_nsfb->surface_priv : NULL;

	if (vs == NULL || vs->long_press != LP_TAKEN) {
		return;
	}
	if (vs->long_released) {
		queue_tap(vs, vs->touch_start_x, vs->touch_start_y);
		vs->long_press = LP_NONE;
	} else {
		vs->long_press = LP_DECLINED;
	}
}

void vita_surface_set_dialog(bool active)
{
	struct vita_surface *vs;

	if (the_nsfb == NULL || the_nsfb->surface_priv == NULL) {
		return;
	}
	vs = the_nsfb->surface_priv;
	if (vs->dialog != active) {
		vs->dialog = active;
		vs->dirty = true;
	}
}

void vita_surface_set_focus_rect(const nsfb_bbox_t *rect)
{
	struct vita_surface *vs;

	if (the_nsfb == NULL || the_nsfb->surface_priv == NULL) {
		return;
	}
	vs = the_nsfb->surface_priv;

	/* drawn over the page at present time: nothing to restore */
	gpu_lock(vs);
	if (rect == NULL) {
		vs->focus_valid = false;
	} else {
		vs->focus = *rect;
		vs->focus_valid = true;
	}
	vs->dirty = true;
	gpu_unlock(vs);
}

/* exported interface documented in vita_surface.h */
bool vita_surface_scroll(const nsfb_bbox_t *view, int dx, int dy)
{
	struct vita_surface *vs;
	int w, h;

	if (the_nsfb == NULL || the_nsfb->surface_priv == NULL) {
		return false;
	}
	vs = the_nsfb->surface_priv;
	w = view->x1 - view->x0;
	h = view->y1 - view->y0;
	if (vs->tex == NULL || view->x0 < 0 || view->y0 < 0 ||
	    view->x1 > SCREEN_WIDTH || view->y1 > SCREEN_HEIGHT ||
	    w <= 0 || h <= 0 || dx <= -w || dx >= w || dy <= -h || dy >= h) {
		/* the caller copies the shadow buffer in screen order */
		unring(vs);
		return false;
	}
	/* held across the reorder too, so the busy overlay never draws
	 * the texture half put back (the lock is recursive) */
	gpu_lock(vs);
	if (!vs->ring_valid || vs->ring.x0 != view->x0 ||
	    vs->ring.y0 != view->y0 || vs->ring.x1 != view->x1 ||
	    vs->ring.y1 != view->y1) {
		/* the view moved or changed size: a ring laid out at
		 * an offset is put back in order first, in the shadow
		 * buffer and the texture */
		unring(vs);
		vs->ring = *view;
		vs->ring_valid = true;
		vs->ring_ox = 0;
		vs->ring_oy = 0;
	}
	/* the picture moved by (dx, dy): screen point p now shows what
	 * was at p - d, so the ring is read from d further back, in the
	 * texture and the shadow alike: neither is copied */
	vs->ring_ox = ((vs->ring_ox - dx) % w + w) % w;
	vs->ring_oy = ((vs->ring_oy - dy) % h + h) % h;
	vs->moving = true;
	vs->move_dx = dx;
	vs->move_dy = dy;
	vs->gpu_moves++;
	vs->moved_px += (unsigned long long)(w - abs(dx)) *
			(unsigned long long)(h - abs(dy));
	vs->dirty = true;
	gpu_unlock(vs);
	return true;
}

/* exported interface documented in vita_surface.h */
void vita_surface_scroll_done(void)
{
	struct vita_surface *vs;

	if (the_nsfb == NULL || the_nsfb->surface_priv == NULL) {
		return;
	}
	vs = the_nsfb->surface_priv;
	/* the pointer is drawn over the page by the GPU, so nothing of
	 * it moved with the picture */
	vs->moving = false;
}

/** Each piece of area, with where the shadow holds it (part_fn). */
struct ring_pieces {
	nsfb_bbox_t *out;
	int max;
	int n;
};

static void collect_piece(struct vita_surface *vs, const nsfb_bbox_t *part,
			  int tx, int ty, void *pw)
{
	struct ring_pieces *rp = pw;

	(void)vs;
	(void)tx;
	(void)ty;
	if (rp->n < rp->max) {
		rp->out[rp->n++] = *part;
	}
}

/* exported interface documented in vita_surface.h */
int vita_surface_pieces(const nsfb_bbox_t *area, nsfb_bbox_t *pieces,
			int max)
{
	struct vita_surface *vs;
	struct ring_pieces rp;

	if (max < 1) {
		return 0;
	}
	if (the_nsfb == NULL || the_nsfb->surface_priv == NULL) {
		pieces[0] = *area;
		return 1;
	}
	vs = the_nsfb->surface_priv;
	rp.out = pieces;
	rp.max = max;
	rp.n = 0;
	gpu_lock(vs);
	screen_parts(vs, area, collect_piece, &rp);
	gpu_unlock(vs);
	if (rp.n == 0) {
		pieces[0] = *area;
		rp.n = 1;
	}
	return rp.n;
}

/** part_fn: point the shadow buffer so the piece lands at (tx, ty). */
static void aim_piece(struct vita_surface *vs, const nsfb_bbox_t *part,
		      int tx, int ty, void *pw)
{
	nsfb_t *nsfb = pw;
	long off = (long)(ty - part->y0) * nsfb->linelen +
		   (long)(tx - part->x0) * 4;

	/* unsigned arithmetic: the start can lie before the buffer, and
	 * only points inside the piece are written through it */
	nsfb->ptr = (uint8_t *)((uintptr_t)vs->shadow + (uintptr_t)off);
}

/* exported interface documented in vita_surface.h */
void vita_surface_aim(const nsfb_bbox_t *piece)
{
	struct vita_surface *vs;

	if (the_nsfb == NULL || the_nsfb->surface_priv == NULL) {
		return;
	}
	vs = the_nsfb->surface_priv;
	the_nsfb->ptr = vs->shadow;
	if (piece == NULL || piece->x1 <= piece->x0 ||
	    piece->y1 <= piece->y0) {
		return;
	}
	/* a piece from vita_surface_pieces() is one part: its top left
	 * says where it all is */
	{
		nsfb_bbox_t corner = *piece;

		corner.x1 = corner.x0 + 1;
		corner.y1 = corner.y0 + 1;
		screen_parts(vs, &corner, aim_piece, the_nsfb);
	}
}

/* exported interface documented in vita_surface.h */
void vita_surface_page_begin(void)
{
	if (the_nsfb != NULL && the_nsfb->surface_priv != NULL) {
		struct vita_surface *vs = the_nsfb->surface_priv;

		vs->page_drawing = true;
	}
}

/* exported interface documented in vita_surface.h */
void vita_surface_page_end(void)
{
	if (the_nsfb != NULL && the_nsfb->surface_priv != NULL) {
		struct vita_surface *vs = the_nsfb->surface_priv;

		the_nsfb->ptr = vs->shadow;
		vs->page_drawing = false;
	}
}

/* exported interface documented in vita_surface.h */
void vita_surface_unring(void)
{
	if (the_nsfb != NULL && the_nsfb->surface_priv != NULL) {
		unring(the_nsfb->surface_priv);
	}
}

/* exported interface documented in vita_surface.h */
void vita_surface_take_moves(unsigned int *moves, unsigned int *kpixels,
			     unsigned int *resets)
{
	struct vita_surface *vs = the_nsfb != NULL ?
			the_nsfb->surface_priv : NULL;

	*moves = *kpixels = *resets = 0;
	if (vs == NULL) {
		return;
	}
	*moves = vs->gpu_moves;
	*kpixels = (unsigned int)(vs->moved_px / 1000);
	*resets = vs->ring_resets;
	vs->gpu_moves = 0;
	vs->moved_px = 0;
	vs->ring_resets = 0;
}

static bool vita_input(nsfb_t *nsfb, nsfb_event_t *event, int timeout)
{
	struct vita_surface *vs = nsfb->surface_priv;
	SceUInt64 deadline_us = 0;

	if (vs == NULL) {
		return false;
	}

	if (timeout > 0) {
		deadline_us = sceKernelGetProcessTimeWide() +
			(SceUInt64)timeout * 1000;
	}

	busy_resumed(vs);
	for (;;) {
		SceUInt64 now_us;
		SceUInt delay_us = POLL_INTERVAL_US;

		vs->beat_ms = now_ms32();
		poll_input(vs);
		present(vs);

		if (dequeue_event(vs, event)) {
			return true;
		}

		if (timeout == 0) {
			return false;
		}

		if (timeout > 0) {
			now_us = sceKernelGetProcessTimeWide();
			if (now_us >= deadline_us) {
				memset(event, 0, sizeof(*event));
				event->type = NSFB_EVENT_CONTROL;
				event->value.controlcode = NSFB_CONTROL_TIMEOUT;
				return true;
			}
			if (deadline_us - now_us < delay_us) {
				delay_us = (SceUInt)(deadline_us - now_us);
			}
		}

		/* keep the system from sleeping while pages are on screen */
		sceKernelPowerTick(SCE_KERNEL_POWER_TICK_DEFAULT);
		sceKernelDelayThread(delay_us);
	}
}

static int vita_claim(nsfb_t *nsfb, nsfb_bbox_t *box)
{
	struct vita_surface *vs = nsfb->surface_priv;

	if (vs != NULL) {
		vs->claims++;
		if (vs->verbose && vs->claims <= DIAG_BOXES) {
			vita_log("surface: claim %u box %d,%d-%d,%d",
				 vs->claims, box->x0, box->y0, box->x1, box->y1);
		}
		/* something other than the page about to draw over the
		 * view, which it takes to be in screen order. Overlapping,
		 * not touching: libnsfb's test counts a shared edge, and
		 * the scrollbar beside the view, drawn every step of a
		 * scroll, put the view in order every step, 200 to 550 ms
		 * of each second of scrolling Yamtrack on build 596 */
		if (!vs->page_drawing && vs->ring_valid &&
		    (vs->ring_ox != 0 || vs->ring_oy != 0) &&
		    box->x0 < vs->ring.x1 && box->x1 > vs->ring.x0 &&
		    box->y0 < vs->ring.y1 && box->y1 > vs->ring.y0) {
			unring(vs);
		}
	}
	return 0;
}

/** Where the pointer's image goes, and that image as a texture. */
static void cursor_place(struct vita_surface *vs,
			 const struct nsfb_cursor_s *cursor)
{
	int i, free_slot = -1;
	vita2d_texture *tex = NULL;
	int n = (int)(sizeof(vs->cursor_cache) / sizeof(vs->cursor_cache[0]));

	vs->cursor_x = cursor->loc.x0 - cursor->hotspot_x;
	vs->cursor_y = cursor->loc.y0 - cursor->hotspot_y;
	if (cursor->pixel == NULL || cursor->bmp_width <= 0 ||
	    cursor->bmp_height <= 0) {
		vs->cursor_tex = NULL;
		return;
	}
	for (i = 0; i < n; i++) {
		if (vs->cursor_cache[i].tex == NULL) {
			if (free_slot < 0) {
				free_slot = i;
			}
		} else if (vs->cursor_cache[i].pixel == cursor->pixel &&
			   vs->cursor_cache[i].w == cursor->bmp_width &&
			   vs->cursor_cache[i].h == cursor->bmp_height) {
			tex = vs->cursor_cache[i].tex;
			break;
		}
	}
	if (tex == NULL && free_slot >= 0) {
		tex = vita2d_create_empty_texture_format(
			(unsigned int)cursor->bmp_width,
			(unsigned int)cursor->bmp_height,
			SCE_GXM_TEXTURE_FORMAT_A8B8G8R8);
		if (tex != NULL) {
			uint32_t *d = vita2d_texture_get_datap(tex);
			int stride = (int)vita2d_texture_get_stride(tex) / 4;
			int y;

			for (y = 0; y < cursor->bmp_height; y++) {
				memcpy(d + y * stride,
				       cursor->pixel + y * cursor->bmp_stride,
				       (size_t)cursor->bmp_width * 4);
			}
			vita2d_texture_set_filters(tex,
				SCE_GXM_TEXTURE_FILTER_POINT,
				SCE_GXM_TEXTURE_FILTER_POINT);
			vs->cursor_cache[free_slot].pixel = cursor->pixel;
			vs->cursor_cache[free_slot].w = cursor->bmp_width;
			vs->cursor_cache[free_slot].h = cursor->bmp_height;
			vs->cursor_cache[free_slot].tex = tex;
		}
	}
	vs->cursor_tex = tex;
}

static int vita_update(nsfb_t *nsfb, nsfb_bbox_t *box)
{
	struct nsfb_cursor_s *cursor = nsfb->cursor;
	struct vita_surface *vs = nsfb->surface_priv;

	/* the pointer shows from the first update on, as it did when it
	 * was plotted into the page then */
	if (vs != NULL && cursor != NULL && !vs->cursor_shown) {
		gpu_lock(vs);
		cursor_place(vs, cursor);
		vs->cursor_shown = true;
		vs->dirty = true;
		gpu_unlock(vs);
	}
	/* a redraw puts up its own progress: not a stall */
	if (vs != NULL) {
		vs->beat_ms = now_ms32();
	}
	/* a scroll's copy: the GPU already moved the picture */
	if (vs != NULL && vs->moving) {
		return 0;
	}

	{
		SceUInt64 t0 = sceKernelGetProcessTimeWide(), t1;

		blit_box(nsfb, box);
		t1 = sceKernelGetProcessTimeWide();
		if (vs != NULL) {
			vs->copy_us += t1 - t0;
		}
		if (vs != NULL && !vs->dialog && !vs->hold_progress &&
		    t1 - vs->last_present_us > PRESENT_INTERVAL_US) {
			present(vs);
			vs->present_us += sceKernelGetProcessTimeWide() - t1;
		}
	}

	return 0;
}

static int vita_cursor(nsfb_t *nsfb, struct nsfb_cursor_s *cursor)
{
	struct vita_surface *vs = nsfb->surface_priv;

	if (vs != NULL && cursor != NULL && vs->cursor_shown) {
		gpu_lock(vs);
		/* a texture the GPU may be drawing is never written:
		 * each image gets its own */
		cursor_place(vs, cursor);
		vs->dirty = true;
		gpu_unlock(vs);
	}
	return true;
}

const nsfb_surface_rtns_t vita_rtns = {
	.defaults = vita_defaults,
	.initialise = vita_initialise,
	.finalise = vita_finalise,
	.input = vita_input,
	.claim = vita_claim,
	.update = vita_update,
	.cursor = vita_cursor,
	.geometry = vita_set_geometry,
};

NSFB_SURFACE_DEF(vita, NSFB_SURFACE_VITA, &vita_rtns)
