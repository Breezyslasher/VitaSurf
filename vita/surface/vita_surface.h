/*
 * Interface between the libnsfb Vita surface (vita/surface/vita.c), which
 * polls the controller and touch panel, and the input layer
 * (vita/input/vita_input.c), which turns that into browser actions.
 *
 * Buttons are delivered to NetSurf as ordinary libnsfb key events using
 * the codes below, so the framebuffer frontend sees a keyboard. Analogue
 * sticks and touch drags are not key-shaped: the input layer reads them
 * from vita_surface_read_input() on a timer.
 *
 * This file is part of VitaSurf, a PS Vita port of NetSurf.
 * Licensed under the GNU General Public License version 2.
 */

#ifndef VITASURF_SURFACE_H
#define VITASURF_SURFACE_H

#include <stdbool.h>
#include <stdint.h>

#include "libnsfb.h"
#include "libnsfb_event.h"

/* Button to key code mapping shared by the surface and the input layer. */
#define VITA_KEY_UP        NSFB_KEY_UP
#define VITA_KEY_DOWN      NSFB_KEY_DOWN
#define VITA_KEY_LEFT      NSFB_KEY_LEFT
#define VITA_KEY_RIGHT     NSFB_KEY_RIGHT
/* Confirm is Cross and cancel Circle, or the other way round on a
 * console set up so, as Japanese ones are: the surface swaps them. */
#define VITA_KEY_CONFIRM   NSFB_KEY_RETURN
#define VITA_KEY_CANCEL    NSFB_KEY_ESCAPE
#define VITA_KEY_TRIANGLE  NSFB_KEY_F1
#define VITA_KEY_SQUARE    NSFB_KEY_F2
#define VITA_KEY_L         NSFB_KEY_F3
#define VITA_KEY_R         NSFB_KEY_F4
#define VITA_KEY_SELECT    NSFB_KEY_F5
#define VITA_KEY_START     NSFB_KEY_F6

struct vita_input_state {
	int lx;          /**< left stick, -127..127, 0 inside the dead zone */
	int ly;
	int rx;          /**< right stick */
	int ry;
	int drag_dx;     /**< touch drag movement since the last read, pixels */
	int drag_dy;
	bool dragging;   /**< a touch drag is in progress */
	uint64_t last_tap_us; /**< process time of the last touch tap, 0 if none */
	/* the finger itself, for a page that takes the drag (VitaSurf) */
	bool touching;   /**< a finger is on the screen */
	unsigned touch_id; /**< counts the touches, one more each time down */
	int touch_x;     /**< where the finger is, screen pixels */
	int touch_y;
	int touch_start_x; /**< where it went down */
	int touch_start_y;
	uint64_t touch_down_us; /**< when it went down */
	uint64_t touch_now_us; /**< the time all this is as of: earlier than
				* now while what the finger did as the main
				* thread was busy is still being given */
	bool touch2;     /**< a second finger is down, for a pinch */
	int touch2_x;
	int touch2_y;
	/* the last tap, which the input layer acts on: the surface only
	 * notes it (VitaSurf) */
	unsigned tap_seq; /**< one more for each tap */
	unsigned tap_touch_id; /**< the touch it was */
	int tap_x;
	int tap_y;
};

/**
 * Read the analogue and touch state. Drag deltas are reset to zero by the
 * read. Fills zeros if the surface is not initialised.
 */
void vita_surface_read_input(struct vita_input_state *out);

/**
 * Give the buttons and sticks to the page, or take them back: while it has
 * them only Start is the browser's, and the sticks neither scroll nor point.
 */
void vita_surface_give_buttons(bool given);

/**
 * What is held now, in the Gamepad API's standard order, a bit a button from
 * bit 0 for the lowest of the four on the right; Start is left out. The axes
 * are the left stick's across and down and the right's, -127 to 127.
 */
void vita_surface_gamepad(unsigned int *buttons, int axes[4]);

/**
 * Put a finger on the screen, as the panel would report it, from x0,y0 to
 * x1,y1 over ms and lift it there: a tap when they are the same place. For
 * vita/input/vita_remote.c, on the main thread (VitaSurf).
 */
void vita_surface_inject_touch(int x0, int y0, int x1, int y1, int ms);

/**
 * Whether to crash, from now on, when the main thread has been away from
 * the input loop for a minute and a half, for the dump that leaves
 * (VitaSurf).
 */
void vita_surface_crash_on_hang(bool on);

/**
 * How long the main thread has been away from the input loop, in ms, while
 * the browser is tested from a PC; 0 when it is not.
 */
unsigned int vita_surface_watched_away(void);

/**
 * While a pinch is under way, draw the area x0,y0 to x1,y1 (the page)
 * scaled by zoom about cx, cy, from the picture already on screen, so
 * the page follows the fingers before it is laid out again (VitaSurf).
 * A zoom of 1 draws it as it is.
 */
void vita_surface_preview_zoom(float zoom, int cx, int cy,
			       int x0, int y0, int x1, int y1);

/**
 * The pinch is over: at once, or once the page area has been drawn
 * again whole, at its new scale (at most 5 s on).
 */
void vita_surface_preview_zoom_end(bool at_once);

/**
 * Tell the surface a system dialog is on screen. While it is, the surface
 * presents every frame (dialogs composite through the GPU) and ignores
 * the controls, which the dialog owns.
 */
void vita_surface_set_dialog(bool active);

/**
 * Put up one frame of the page as it was last drawn with a system dialog
 * over it, for a dialog the main thread waits on (vita_dialog.c).
 */
void vita_surface_dialog_frame(void);

/**
 * While held, the surface presents only between event polls, never part
 * way through a redraw. Overlays that repaint themselves (the menu) hold
 * it so a half-drawn window is never shown.
 */
void vita_surface_hold_progress(bool hold);

/** Ask NetSurf to quit, as Select+Start does. */
void vita_surface_request_quit(void);

/**
 * How many times the screen has been put up since this was last asked.
 *
 * The frame loop reports its own rounds, but a round that draws
 * nothing changes nothing on screen: this is the number the eye sees,
 * and reading it resets the count.
 */
unsigned int vita_surface_take_presents(void);

/**
 * How much copying the surface has done since this was last asked.
 *
 * \param boxes    Updated with the number of boxes copied.
 * \param kpixels  Updated with the pixels in them, in thousands.
 * \param wait_ms  Updated with the time spent waiting for the GPU to
 *                 let go of the texture before writing to it.
 */
void vita_surface_take_blits(unsigned int *boxes, unsigned int *kpixels,
			     unsigned int *wait_ms);

/**
 * Time spent since the last call, within redraws, copying changed boxes
 * into the screen texture and putting screens up (VitaSurf): the part
 * of a frame's drawing that is not NetSurf's.
 */
void vita_surface_take_copy_times(unsigned int *copy_ms,
				  unsigned int *present_ms);

/**
 * Draw a focus rectangle over the display at screen coordinates, or clear
 * it with NULL. The rectangle is drawn by the GPU over the page each time
 * the screen is put up: NetSurf's own rendering is never touched.
 */
void vita_surface_set_focus_rect(const nsfb_bbox_t *rect);

/**
 * Set where the page's scroll thumb is drawn over the page, in screen
 * coordinates, or NULL for none (VitaSurf).
 */
void vita_surface_set_page_thumb(const nsfb_bbox_t *rect);

/**
 * Move the part of the screen in view by (dx, dy) (VitaSurf). The
 * surface moves its picture by reading the view's part of the screen
 * texture, and of the shadow buffer NetSurf draws into, from an offset:
 * nothing is copied, and the caller must not copy the shadow buffer
 * itself. Only what is drawn afterwards, through vita_surface_pieces()
 * and vita_surface_aim(), is written. Call vita_surface_scroll_done()
 * after.
 *
 * \return false when the move cannot be done that way: the shadow
 *         buffer is then in screen order, the caller copies it with
 *         nsfb_plot_copy() as usual, and scroll_done need not be
 *         called.
 */
bool vita_surface_scroll(const nsfb_bbox_t *view, int dx, int dy);

/** End a move vita_surface_scroll() started. */
void vita_surface_scroll_done(void);

/**
 * Split a screen area into the pieces the shadow buffer holds whole,
 * where the scrolled view wraps (VitaSurf): at most eight, one while
 * the view is in order.
 *
 * \return the number of pieces written.
 */
int vita_surface_pieces(const nsfb_bbox_t *area, nsfb_bbox_t *pieces,
			int max);

/**
 * Point the shadow buffer so that drawing at screen coordinates inside
 * piece, one from vita_surface_pieces(), lands where the surface holds
 * it; NULL points it back at screen order. Drawing must be clipped to
 * the piece while it is aimed.
 */
void vita_surface_aim(const nsfb_bbox_t *piece);

/**
 * Around a redraw of the page that draws through vita_surface_aim()
 * (VitaSurf). Anything else that claims part of the view has the view
 * put back in screen order first, since it draws in screen order.
 */
void vita_surface_page_begin(void);
void vita_surface_page_end(void);

/** Put the view back in screen order, in the shadow and the texture. */
void vita_surface_unring(void);

/**
 * Scrolls moved on the GPU since the last call, the pixels those did not
 * have to copy, in thousands, and how often the texture had to be put
 * back in order because the view changed.
 */
void vita_surface_take_moves(unsigned int *moves, unsigned int *kpixels,
			     unsigned int *resets);

/*
 * Video drawn by the GPU over the page (VitaSurf). The player's pictures
 * are textures (vita_surface_video_alloc, given to the player as its
 * picture memory); the page's redraw places each video where its picture
 * goes and gives what it paints over the picture as an overlay; the
 * surface draws the picture, then the overlay, over the page at present
 * time. A video is known by an id above 0 its element chooses.
 */

/** Whether video can be drawn so: the surface is up. */
bool vita_surface_video_on(void);

/**
 * A picture w by h the GPU can draw: its first byte and row stride in
 * bytes, and the handle it is known by, or NULL. Any thread.
 */
void *vita_surface_video_alloc(int w, int h, uint8_t **pixels, int *stride);

/** Let a picture go, freed once no frame in flight reads it. Any thread. */
void vita_surface_video_release(void *handle);

/**
 * Copy a decoded picture into memory vita_surface_video_alloc() gave, by the
 * console's DMA controller: both are mapped uncached, which the processor
 * reads slowly. False when it cannot, and nothing is to be relied on there.
 */
bool vita_surface_video_copy(void *to, const void *from, size_t len);

/**
 * Show handle, the player's slot slot, a picture w by h, for video id.
 * The picture shown before it is given back (vita_surface_video_take_
 * released) once no frame in flight reads it.
 */
void vita_surface_video_show(int id, void *handle, int slot, int w, int h);

/**
 * Where video id's next picture comes from while it plays (VitaSurf): a
 * thread of the surface's own asks take() as each picture falls due and
 * puts it up over the page as it last was, without waiting for the
 * main thread's next screen, and gives each slot the GPU has done with
 * straight back with back(), not through vita_surface_video_take_
 * released(). Both are called with the surface's GPU lock held, from
 * any thread; take() gives a picture as mplayer_take_due_handle() does,
 * or false. A NULL take stops it. vita_surface_video_close() forgets
 * them, so ctx may go once that returns.
 */
void vita_surface_video_source(int id,
		bool (*take)(void *ctx, void **handle, int *w, int *h,
			     int *slot),
		void (*back)(void *ctx, int slot),
		void *ctx);

/** The slots of video id the GPU has done with, at most max of them. */
int vita_surface_video_take_released(int id, int *slots, int max);

/** Video id has gone: its placing, overlay and slots are forgotten. */
void vita_surface_video_close(int id);

/** Keep videos off a part of the screen, where a menu lies over the page;
 * NULL for none. */
void vita_surface_video_cover(const nsfb_bbox_t *area);

/**
 * Where video id's picture goes, pic, and what of it shows, clip, in
 * screen coordinates, from the page's redraw.
 */
void vita_surface_video_place(int id, const nsfb_bbox_t *pic,
			      const nsfb_bbox_t *clip);

/** Whether video id is placed, and where, and what of it shows. */
bool vita_surface_video_placed(int id, nsfb_bbox_t *pic, nsfb_bbox_t *clip);

/**
 * What the page paints over video id's picture in area (screen
 * coordinates): px rows of straight alpha pixels, R, G, B, A in memory,
 * stride_px pixels apart, or NULL for nothing.
 */
void vita_surface_video_overlay(int id, const nsfb_bbox_t *area,
				const uint32_t *px, int stride_px);

/**
 * Around a redraw of area: a video placed over it that the redraw does
 * not place again is no longer drawn.
 */
void vita_surface_video_redraw_begin(const nsfb_bbox_t *area);
void vita_surface_video_redraw_end(void);

/**
 * Video i of those the surface knows, described for the log: where it is
 * placed and cut, its picture's size and the colour at its centre, and
 * the overlay's colour there; false past the last (VitaSurf).
 */
bool vita_surface_video_probe(int i, char *buf, size_t len);

/**
 * Pictures drawn and overlay areas written since this was last asked,
 * and the screens the surface's own thread put up for new pictures.
 */
void vita_surface_take_video_counts(unsigned int *draws,
				    unsigned int *overlays,
				    unsigned int *presents);

#endif
