/*
 * VitaSurf input layer: turns Vita buttons, sticks and touch into
 * NetSurf actions. Called from small hooks in the framebuffer frontend
 * (patches/0005-netsurf-vita-input-hooks.patch).
 *
 * This file is part of VitaSurf, a PS Vita port of NetSurf.
 * Licensed under the GNU General Public License version 2.
 */

#ifndef VITASURF_INPUT_H
#define VITASURF_INPUT_H

#include <stdbool.h>

struct gui_window;
struct nsfb_event_s;

/**
 * Attach the input layer to the browser window once the frontend has
 * created it. Starts the timer that applies stick and touch scrolling.
 */
void vita_input_attach(struct gui_window *gw);

/** A window is going: if it is the one shown, another is. */
void vita_input_detach(struct gui_window *gw);

/** Show a window, the others behind it. */
void vita_window_front(struct gui_window *gw);

/** Close a window, soon; not the last one. */
void vita_window_close(struct gui_window *gw);

/** Open a window on an address: false if there is no room for one. */
bool vita_window_new(const char *address);

/* the page a window of its own begins with */
#define GUIDE_URL        "file:///resources/vitasurf.html"

/** The windows there are of the kind now browsed with, private or not, from
 * 0; NULL past the last. */
struct browser_window *vita_window_nth(int i);

/** Begin or end private browsing (browser_windows_set_private): a window of
 * its own, and back to the one it was begun from. false if there is no room. */
bool vita_private_set(bool on);

/**
 * Handle a key event that reached the browser widget: D-pad link focus
 * and Cross activation. Returns true if the event was consumed.
 */
bool vita_input_key(struct gui_window *gw, const struct nsfb_event_s *event);

/**
 * Handle a key event before the toolkit dispatches it to the focused
 * widget: the buttons that act on the whole browser (back, forward,
 * reload, URL entry, pointer mode, menu, Circle). Returns true if the
 * event was consumed.
 */
bool vita_input_global_key(const struct nsfb_event_s *event);

/**
 * NetSurf placed the text caret in the page (a form field has focus).
 * x, y are content coordinates. If this follows a tap or an activation,
 * the system keyboard is opened for that field.
 */
void vita_input_caret(struct gui_window *gw, int x, int y, int height);

/** NetSurf removed the caret from the page. */
void vita_input_caret_removed(struct gui_window *gw);

struct form_control;
/** A control asked for a value: a colour input opens the keyboard. */
void vita_input_gadget_open(struct gui_window *gw, struct form_control *g);

/** A field's value, chosen from its list, or NULL for the keyboard. */
void vita_input_field_give(const char *text);

/** Ask what to find in the page, and go to it (VitaSurf). */
void vita_input_find(void);

/** The browser window the input layer is attached to, or NULL. */
struct gui_window *vita_input_window(void);

/** Open the keyboard for a web address, as Triangle does. */
void vita_input_url_entry(void);

/**
 * Remember the image at a screen point, or the page itself when it is an
 * image (the only kind found at -1, -1). False if there is none.
 */
bool vita_input_choose_image(int x, int y);

/** Whether the page has the buttons (the Gamepad API), and give them to it
 * or take them back. Start stays the browser's. */
bool vita_input_page_buttons(void);
void vita_input_give_buttons(bool given);

/** Whether an image was found by the last choose. */
bool vita_input_image_chosen(void);

/** Save the chosen image, if it is still where it was. */
void vita_input_save_image(void);

/** The link a long press was on, in a window of its own, or on the
 * clipboard. */
void vita_input_open_link(void);
void vita_input_copy_link(void);

/** The text a finger selected: copied, and no longer selected; all of the
 * document's instead, false if there is none; or none. */
void vita_input_copy_text(void);
bool vita_input_select_all(void);
void vita_input_select_none(void);

/** The window started loading (throbber on). */
void vita_input_load_started(struct gui_window *gw);

/** When the page being loaded, or last loaded, had its load event, in
 * milliseconds from the start of the load, or 0 if it has not. */
unsigned int vita_input_load_event_ms(void);

/** The window finished loading: logs the URL, elapsed time and heap. */
void vita_input_load_finished(struct gui_window *gw);

/**
 * Write the page's figures. Called when it finishes loading, and again
 * if it keeps working afterwards, which a page that renders itself does.
 */
void vita_input_report_page(struct gui_window *gw, unsigned int ms);

/**
 * How busy the scheduler was over the last span, once a second from the
 * frame loop, so a page that builds itself after it has loaded is
 * reported once it settles.
 */
void vita_input_settled(unsigned int sched_ms, unsigned int span_ms);

/**
 * Write the boxes of the page on screen to the log (VitaSurf).
 *
 * Does nothing unless the dumplayout flag file is there. The scripts
 * on an application page build most of it after the load, so the
 * boxes worth reading are the ones a rebuild leaves behind.
 */
void vita_input_dump_layout(void);

/**
 * Write the boxes of the page on screen to the log, flag or not (VitaSurf).
 *
 * What the Start menu's entry calls, so a page that comes out wrong can
 * be reported without creating a file on the memory card first.
 */
void vita_input_dump_layout_now(void);

/**
 * The answer to the failed-check prompt: load the page again, or go back.
 * False when going back has nowhere to go.
 */
bool vita_input_check_answer(bool retry);

#endif
