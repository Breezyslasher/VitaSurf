/*
 * Saving a page's image to the Vita's picture folder.
 *
 * This file is part of VitaSurf, a PS Vita port of NetSurf.
 * Licensed under the GNU General Public License version 2.
 */

#ifndef VITASURF_PICTURE_H
#define VITASURF_PICTURE_H

struct hlcache_handle;
struct gui_window;

/**
 * Save an image content's file, to the Photos app or else to
 * ux0:data/VitaSurf/pictures/, and say in the window's
 * status bar how that went.
 */
void vita_picture_save(struct hlcache_handle *image, struct gui_window *gw);

#endif
