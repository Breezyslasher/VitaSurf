/*
 * The compile thread's own pools (VitaSurf).
 *
 * This file is part of VitaSurf, and licensed under the GNU General
 * Public License, version 2.
 *
 * qjs_alloc.c a second time, its five functions renamed: every piece of
 * its state is static, so this copy has pools, pages and a page table of
 * its own, which only the compile thread (precompile.c) touches, and
 * neither copy needs a lock. The thread had used malloc, whose lock
 * newlib takes on every call: in build 890's site test it compiled a
 * kilobyte in some 1170 us where the main thread, on its pools, took
 * 760, and the page waited 21 s for compiles it had begun.
 */

#define qjs_pool_create precompile_pool_create
#define qjs_pool_functions precompile_pool_functions
#define qjs_pool_destroy precompile_pool_destroy
#define qjs_pool_stats precompile_pool_stats
#define qjs_pool_stats_reset precompile_pool_stats_reset

#include "qjs_alloc.c"
