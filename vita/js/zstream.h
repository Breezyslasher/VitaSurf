/*
 * Copyright 2026 VitaSurf contributors
 *
 * This file is part of VitaSurf, a PS Vita port of NetSurf.
 * Licensed under the GNU General Public License version 2.
 */

#ifndef VITASURF_ZSTREAM_H
#define VITASURF_ZSTREAM_H

#include <quickjs.h>

/** Make the class of a zlib stream; once a runtime. */
void vita_zstream_class(JSRuntime *rt);

/**
 * Put __vitaZNew and __vitaZRun on the global object, for vita/js/streams.js
 * to build CompressionStream and DecompressionStream on.
 */
void vita_zstream_register(JSContext *ctx, JSValueConst global);

#endif
