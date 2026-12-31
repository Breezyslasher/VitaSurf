/*
 * The Log screen: what the last page load spent its time on, and the end of
 * the log, as widgets inside the Start menu's window (VIEW_LOG in
 * vita_menu.c).
 *
 * This file is part of VitaSurf, a PS Vita port of NetSurf.
 * Licensed under the GNU General Public License version 2.
 */

#ifndef VITASURF_LOGVIEW_H
#define VITASURF_LOGVIEW_H

#include <stdbool.h>
#include <stddef.h>

struct fbtk_widget_s;

enum vita_logview {
	VITA_LOGVIEW_LOAD,	/**< the requests of the last page load */
	VITA_LOGVIEW_TEXT	/**< the end of log.txt */
};

/**
 * Make its widgets, hidden, in a part of a window. They go with the window.
 *
 * \return false when there is no memory for them
 */
bool vita_logview_build(struct fbtk_widget_s *window, int x, int y, int w,
		int h);

/** Read the end of the log, and choose which of the two is shown. */
void vita_logview_open(enum vita_logview which);

/** The one that is shown. */
enum vita_logview vita_logview_which(void);

/** How many pages it has, at least one. */
int vita_logview_pages(void);

/** Put a page on the screen, the first being 0. */
void vita_logview_show(int page);

/** What it is, for a heading. */
void vita_logview_heading(int page, char *buf, size_t len);

/** Take it off the screen, and let go of the log's text. */
void vita_logview_hide(void);

#endif
