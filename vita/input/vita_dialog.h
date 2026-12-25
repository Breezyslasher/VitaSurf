/*
 * VitaSurf modal dialogs: a page's alert, confirm and prompt.
 *
 * This file is part of VitaSurf, a PS Vita port of NetSurf.
 * Licensed under the GNU General Public License version 2.
 */

#ifndef VITASURF_DIALOG_H
#define VITASURF_DIALOG_H

#include <stdbool.h>
#include <stddef.h>

enum vita_dialog_kind {
	VITA_DIALOG_ALERT,	/**< a message, and OK */
	VITA_DIALOG_CONFIRM,	/**< a message, OK and Cancel */
	VITA_DIALOG_PROMPT	/**< a message and a line of text to fill in */
};

/**
 * Put a dialog up and wait for the answer. The page behind it stays as it
 * was, and nothing else of the browser runs meanwhile, but transfers.
 *
 * \param kind     what is asked
 * \param text     the message, in UTF-8; what does not fit is cut
 * \param initial  a prompt's text to begin with, or NULL
 * \param out      a prompt's answer
 * \param outlen   the size of out
 * \return true for OK; false for Cancel, and where no dialog can be shown
 */
bool vita_dialog_ask(enum vita_dialog_kind kind, const char *text,
		     const char *initial, char *out, size_t outlen);

#endif
