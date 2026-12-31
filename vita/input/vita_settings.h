/*
 * Settings: the browser's switches, by category, on a screen of their
 * own opened from the Start menu.
 *
 * This file is part of VitaSurf, a PS Vita port of NetSurf.
 * Licensed under the GNU General Public License version 2.
 */

#ifndef VITASURF_SETTINGS_H
#define VITASURF_SETTINGS_H

#include <stdbool.h>

#include "libnsfb_event.h"

/** Show the settings screen (the Start menu closes itself first). */
void vita_settings_open(void);

/** Take the settings screen away, if it is up. */
void vita_settings_close(void);

/** True while the settings screen is on screen. */
bool vita_settings_is_open(void);

/** Draw the screen again over the page; see vita_menu_refresh. */
void vita_settings_refresh(void);

/**
 * A button while the screen is up: Up and Down choose a setting, on the
 * next page past the last of one, and then the buttons under them, which
 * Left and Right go along; Left, Right, L and R choose a category, Cross
 * changes the setting, Circle goes back to the menu and Start closes both.
 * Every button is taken.
 */
bool vita_settings_key(enum nsfb_key_code_e key, bool down);

#endif
