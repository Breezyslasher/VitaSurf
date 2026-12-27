/*
 * Commands from a file (VitaSurf), so that a PC which can write to the
 * memory card can test the browser without anyone at the screen.
 *
 * With Settings' "Take commands from a file" on (the "remote" flag file),
 * ux0:data/VitaSurf/remote.cmd is looked for about once a second, taken
 * away and done, a command a line:
 *
 *   open URL                go to an address
 *   sitetest                start the site test, or carry one on
 *   stop                    stop the site test
 *   tap X Y                 a finger's tap, in screen pixels
 *   drag X0 Y0 X1 Y1 MS     a finger's drag
 *   flush                   write the log out
 *   quit                    leave the browser
 *   end                     the last line
 *
 * A file without its "end" is still being written, and is left until it
 * has it. The log says what was done.
 *
 * This file is part of VitaSurf, a PS Vita port of NetSurf.
 * Licensed under the GNU General Public License version 2.
 */

#include <stdbool.h>
#include <stdio.h>
#include <string.h>

#include <libnsfb.h>
#include <libnsfb_event.h>

#include "utils/errors.h"
#include "utils/nsurl.h"
#include "netsurf/types.h"
#include "netsurf/browser_window.h"
#include "framebuffer/gui.h"
#include "framebuffer/fbtk.h"

#include "vita_platform.h"
#include "vita_input.h"
#include "vita_remote.h"
#include "vita_sitetest.h"
#include "vita_surface.h"

static void remote_open(const char *text)
{
	struct gui_window *gw = vita_input_window();
	nsurl *url;

	if (gw == NULL || nsurl_create(text, &url) != NSERROR_OK) {
		vita_log("remote: cannot open %s", text);
		return;
	}
	browser_window_navigate(gw->bw, url, NULL, BW_NAVIGATE_HISTORY,
				NULL, NULL, NULL);
	nsurl_unref(url);
}

static void remote_do(const char *line)
{
	int x0, y0, x1, y1, ms;

	vita_log("remote: %s", line);
	if (strncmp(line, "open ", 5) == 0) {
		remote_open(line + 5);
	} else if (strcmp(line, "sitetest") == 0) {
		vita_sitetest_start();
	} else if (strcmp(line, "stop") == 0) {
		vita_sitetest_stop();
	} else if (sscanf(line, "tap %d %d", &x0, &y0) == 2) {
		vita_surface_inject_touch(x0, y0, x0, y0, 80);
	} else if (sscanf(line, "drag %d %d %d %d %d", &x0, &y0, &x1, &y1,
			  &ms) == 5) {
		vita_surface_inject_touch(x0, y0, x1, y1, ms);
	} else if (strcmp(line, "flush") == 0) {
		vita_log_flush();
	} else if (strcmp(line, "sync") == 0) {
		/* every line on the card as it is said, for what stops the
		 * browser with no crash dump */
		vita_log_sync(true);
	} else if (strcmp(line, "unhook") == 0) {
		vita_crash_leave();
	} else if (strcmp(line, "fault") == 0) {
		/* does a crash write itself down (vita_crash.c)? */
		vita_log_flush();
		*(volatile unsigned int *)0xFFFFFFF0 = 0;
	} else if (strcmp(line, "quit") == 0) {
		vita_surface_request_quit();
	} else {
		vita_log("remote: no such command");
	}
}

/* exported interface documented in vita_remote.h */
void vita_remote_tick(void)
{
	static char text[4096];
	static bool said;
	char *line, *next, *end;
	FILE *f;
	size_t n;

	if (!vita_flag_saved(VITA_FLAG_REMOTE)) {
		if (said) {
			said = false;
			vita_log("remote: taking no more commands");
			vita_surface_crash_on_hang(false);
		}
		return;
	}
	if (!said) {
		said = true;
		vita_log("remote: taking commands from %s; a freeze of a minute "
			 "and a half ends in a crash dump", VITASURF_REMOTE_CMD);
		vita_surface_crash_on_hang(true);
	}
	f = fopen(VITASURF_REMOTE_CMD, "rb");
	if (f == NULL)
		return;
	n = fread(text, 1, sizeof(text) - 1, f);
	fclose(f);
	text[n] = '\0';
	end = strstr(text, "\nend\n");
	if (end == NULL) {
		if (n == sizeof(text) - 1) {
			vita_log("remote: %s is too long", VITASURF_REMOTE_CMD);
			remove(VITASURF_REMOTE_CMD);
		}
		return;
	}
	*end = '\0';
	/* away first: a command that crashes the browser is not done again */
	remove(VITASURF_REMOTE_CMD);
	for (line = text; line != NULL; line = next) {
		next = strchr(line, '\n');
		if (next != NULL)
			*next++ = '\0';
		if (*line != '\0')
			remote_do(line);
	}
}
