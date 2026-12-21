/*
 * The second compile thread's own pools (VitaSurf).
 *
 * This file is part of VitaSurf, and licensed under the GNU General
 * Public License, version 2.
 *
 * qjs_alloc.c a third time, its five functions renamed, as
 * precompile_alloc.c is for the first compile thread: every piece of its
 * state is static, so this copy has pools, pages and a page table of its
 * own, which only the second compile thread (precompile.c) touches, and
 * no copy needs a lock.
 */
#define qjs_pool_create precompile2_pool_create
#define qjs_pool_functions precompile2_pool_functions
#define qjs_pool_destroy precompile2_pool_destroy
#define qjs_pool_stats precompile2_pool_stats
#define qjs_pool_stats_reset precompile2_pool_stats_reset

#include "qjs_alloc.c"
