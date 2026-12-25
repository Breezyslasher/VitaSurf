/*
 * Start menu: bookmarks, history, settings, quit.
 *
 * The menu is a small fbtk window drawn over the page. Bookmarks and
 * history are shown as generated HTML pages under ux0:data/VitaSurf so the
 * normal page controls (touch, D-pad focus, Cross) work on them.
 *
 * This file is part of VitaSurf, a PS Vita port of NetSurf.
 * Licensed under the GNU General Public License version 2.
 */

#ifndef VITASURF_MENU_H
#define VITASURF_MENU_H

#include <stdbool.h>

#include "libnsfb_event.h"

/** Open the menu if closed, close it if open. */
void vita_menu_toggle(void);

/** Close the menu if it is open. */
void vita_menu_close(void);

/** Write the user's Choices file, after a setting has changed. */
void vita_menu_save_choices(void);

/** Let go of the menu's widgets, closed, to be made in new colours. */
void vita_menu_restyle(void);

/** Open the menu with its Settings row chosen, coming back from there. */
void vita_menu_open_at_settings(void);

/** Show the files vita_picker.c lists, for the user to choose from. */
bool vita_menu_open_files(void);

/** The most values a field may offer. */
#define VITA_SUGGEST_MAX 200

/**
 * Show what a field's list offers, with the keyboard first (VitaSurf). The
 * strings are the menu's from here on; vita_input_field_give hears which was
 * chosen. false when the menu cannot open.
 */
bool vita_menu_suggest(char **values, char **labels, int n);

/** Ask what to do with the link or the image, or both, a long press chose. */
void vita_menu_hold_prompt(bool link, bool image);

/** Ask whether to keep the login just made at a site (vita_autofill_answer). */
void vita_menu_login_prompt(const char *host);

/** Ask what to do with the text a finger has selected. */
void vita_menu_text_prompt(void);

/** A Cloudflare check is not passing: ask to retry or go back. */
void vita_menu_check_prompt(void);

/** Take that prompt away, the check page having gone. */
void vita_menu_check_dismiss(void);

/**
 * A progress bar at the bottom left: a label and how far, in percent.
 * A negative percent takes it away.
 */
void vita_menu_progress(const char *label, int percent);

/** True while the menu, or its settings screen, is on screen. */
bool vita_menu_is_open(void);

/**
 * Redraw the menu. The page underneath repaints on its own schedule and
 * fbtk does not repaint overlapping siblings, so the input timer calls
 * this while the menu is open.
 */
void vita_menu_refresh(void);

/**
 * Handle a button while the menu is open: D-pad moves the selection,
 * Cross activates it, Circle and Start close the menu. Returns true if
 * the key was consumed.
 */
bool vita_menu_key(enum nsfb_key_code_e key, bool down);

/**
 * Save what must survive a LiveArea kill: cookies and the URL database.
 * Cheap enough to call after every page load; it rate-limits itself.
 */
void vita_menu_autosave(bool force);

#endif
