/*
 * Scripts compiled on another core as they arrive (VitaSurf).
 *
 * This file is part of VitaSurf, and licensed under the GNU General
 * Public License, version 2.
 */

#ifndef VITASURF_PRECOMPILE_H
#define VITASURF_PRECOMPILE_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "quickjs.h"

/* the hash a script's text is known by, here and in the cache */
uint64_t precompile_hash(const void *p, size_t len);

/*
 * A script's text has been fetched (the main thread, from the low-level
 * cache): it is copied and compiled as a classic script on the worker.
 */
void precompile_offer(const char *url, const uint8_t *data, size_t len);

/*
 * The script url, of len bytes hashing to hash, is about to be compiled
 * as a classic script in ctx: its function read from the worker's
 * bytecode, waiting for the worker if it is compiling it now, or
 * undefined if the worker has not got it or could not compile it.
 */
struct precompile_took {
	unsigned int waited_ms;	/* for the worker to finish it */
	unsigned int worker_ms;	/* its compile there */
	unsigned int read_ms;	/* reading its bytecode here */
	bool queued;		/* undefined: the worker had not begun it */
	bool raced;		/* undefined: sooner compiled here than waited */
	bool failed;		/* undefined: the worker could not compile it */
	unsigned int deep_funcs;	/* of its functions compiled there too */
	bool deep_early;	/* taken before the worker had compiled them */
	unsigned int queued_ms;	/* from its fetch's end to its compile's start */
	int worker;		/* the compile thread that compiled it, from 1 */
};
/* module: a module the worker compiled as one, as its text would not
   compile as a classic script; a job of the other kind is left where it
   is, and undefined given */
JSValue precompile_take(JSContext *ctx, const char *url, size_t len,
			uint64_t hash, struct precompile_took *took,
			bool module);

/* a compile thread is compiling the script url of len bytes now, so the
   page may wait for it from its scheduler rather than in precompile_take */
bool precompile_busy(const char *url, size_t len);

/* a classic script of len bytes compiled here in ms, for the rate
   precompile_take weighs waiting against */
void precompile_note_local(size_t len, unsigned int ms);

/* a module a compile thread compiled: what its import and export-from
   statements name, one  import "<spec>";  a line in out as
   bc_scan_imports writes them, and how many; -2 while it is still to be
   compiled there, -1 when there is none or they do not fit */
int precompile_module_imports(const char *url, size_t len, uint64_t hash,
			      char *out, size_t outsz);

/* a module precompile_take gave was resolved: count it and let its job
   go, which a take of a module leaves for a retry until then */
void precompile_module_resolved(const char *url, size_t len, uint64_t hash);

/* the script will not be compiled from its text: let it go */
void precompile_forget(const char *url, size_t len, uint64_t hash);

/*
 * Write a file whole on a compile thread: a header and data, beside path and
 * then renamed over it. Before it the files named in drop go, one a line, and
 * once it is there the index is written to index_path, so that the page's
 * thread asks the card for nothing. With no path only those two are done, and
 * drop or index may be NULL. Data, drop and index are the thread's from here
 * on, and are freed there. One of each kind at a time; false if one is being
 * written, or no thread is to be had, and then nothing is taken.
 */
enum pc_write_kind {
	PC_WRITE_SCRIPT,	/**< a compiled script and their index */
	PC_WRITE_STORE,		/**< a site's storage and its index */
	PC_WRITE_KINDS
};
bool precompile_write_file(enum pc_write_kind kind, const char *path,
			   const void *head, size_t head_len,
			   uint8_t *data, size_t len, char *drop,
			   const char *index_path, char *index);
/* 0 while it is being written, 1 once it is there, -1 if it could not be, and
   how long that took; its answer is given once, and 1 with no write is 1 */
int precompile_write_result(enum pc_write_kind kind, unsigned int *ms);
/* until none of a kind is being written */
void precompile_write_wait(enum pc_write_kind kind);

/* what a page's report says, and its start */
void precompile_stats_reset(void);
void precompile_stats_log(void);

#endif
