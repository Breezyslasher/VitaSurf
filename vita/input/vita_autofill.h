/*
 * When a login or an entry is kept, and when one is offered (VitaSurf); what
 * is kept is vita_logins.c's.
 */

#ifndef VITASURF_AUTOFILL_H
#define VITASURF_AUTOFILL_H

#include <stdbool.h>
#include <stdint.h>

struct browser_window;

/** Text was put in a field, by the keyboard or from a list. */
void vita_autofill_entered(struct browser_window *bw, void *field,
			   const char *text);

/** Show what is kept for a field, in the menu's list, if anything is. */
bool vita_autofill_offer(struct browser_window *bw, void *field);

/** What was chosen of a list, NULL for the keyboard: true if it was a login,
 * whose fields are then filled. */
bool vita_autofill_choose(const char *value);

/** Once a tick, with the window shown: whether a login just made is to be
 * asked about. busy: the page is loading, or a menu or the keyboard is up. */
void vita_autofill_tick(struct browser_window *bw, bool busy, uint64_t now_us);

/** The prompt's answer: 0 save it, 1 not now, 2 never for this site. */
void vita_autofill_answer(int row);

/* what the input layer and the bindings give it */
void vita_input_field_hold(void *field);
void vita_input_field_drop(void *field);
int vita_js_field(void *field, char **out);
void vita_js_fill(void *field, const char *user, const char *password);
bool vita_js_asks_login(struct browser_window *bw, const char *origin);

#endif
