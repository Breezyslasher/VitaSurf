/*
 * Choosing files for a page: <input type=file>.
 *
 * The folders and what is chosen are kept here; the Start menu's list shows
 * them (VIEW_FILES in vita_menu.c). A page is given only what was chosen.
 *
 * This file is part of VitaSurf, a PS Vita port of NetSurf.
 * Licensed under the GNU General Public License version 2.
 */

#ifndef VITASURF_PICKER_H
#define VITASURF_PICKER_H

#include <stdbool.h>
#include <stddef.h>

/**
 * Told what was chosen, once.
 *
 * \param paths  the files, or NULL
 * \param n      how many, 0 if the user gave up
 */
typedef void (*vita_picker_done)(void *pw, char *const *paths, int n);

/**
 * Ask the user for files, on the menu's screen.
 *
 * \param accept    what the page takes, as the accept attribute has it:
 *                  ".pdf,image/png,audio/ *"; other files are left out
 * \param multiple  whether more than one may be chosen
 * \param done      called when they have been, not before this returns
 * \return false if it cannot be asked now; done is then not called
 */
bool vita_picker_open(const char *accept, bool multiple,
		      vita_picker_done done, void *pw);

/**
 * List the console's folders for the user to look through, from the one last
 * looked at or, the first time, the top. vita_picker_choose then gives
 * VITA_PICKER_DONE for a file, which vita_picker_file names.
 */
void vita_picker_browse(void);

/** The file just chosen, whole; false when there is none. */
bool vita_picker_file(char *buf, size_t len);

/** A file's content type by its name's end, or "" for one not known. */
const char *vita_picker_type(const char *name);

/* ---- for the list that shows them ---- */

/** How many rows the folder shown has. */
int vita_picker_length(void);

/** What a row says. */
void vita_picker_label(int i, char *buf, size_t len);

/** The folder shown. */
void vita_picker_heading(char *buf, size_t len);

/** Whether several may be chosen, and how many have been. */
bool vita_picker_several(int *chosen);

/** What choosing a row came to. */
enum vita_picker_result {
	VITA_PICKER_NOTHING,
	VITA_PICKER_FOLDER,	/**< another folder is shown */
	VITA_PICKER_MARKED,	/**< a file is one of several, or no more */
	VITA_PICKER_DONE	/**< the one file asked for */
};

enum vita_picker_result vita_picker_choose(int i);

/** Go to the folder this one is in; false at the top. */
bool vita_picker_up(void);

/** The list has been taken away: tell whoever asked, if anyone did. */
void vita_picker_finish(bool ok);

#endif
