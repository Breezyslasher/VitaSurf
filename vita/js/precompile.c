/*
 * Scripts compiled on another core as they arrive (VitaSurf).
 *
 * This file is part of VitaSurf, and licensed under the GNU General
 * Public License, version 2.
 *
 * Why: script is compiled on the main thread when its element runs it,
 * and on a first visit a heavy site compiles several megabytes of it,
 * seconds on the Vita, while the page waits. The Vita has three cores
 * an app may use, and the main thread is on one of them. A script's text
 * is known as soon as its fetch ends, often well before its element runs
 * it: the preload scanner fetches scripts ahead of the parser, and an
 * async or deferred script waits for its turn.
 *
 * How: the low-level cache offers each script whose fetch ends with a
 * 2xx answer (precompile_offer). The text is copied and compiled as a
 * classic script, with lazy functions as the page's own compile does, in
 * a runtime of the worker's own on another core; the function is written
 * as bytecode and the runtime let go once nothing is waiting. When the
 * element runs the script, js_exec asks for it (precompile_take): the
 * bytecode is read in the page's realm, some 45 times quicker than
 * compiling it natively, or, if the worker is compiling it at that
 * moment, waited for. One not yet begun is taken off the queue and
 * compiled as before, and so is one the worker could not compile: a
 * module, or a script with an error, whose error the page's own compile
 * reports. The bytecode carries the skip memo of the script's lazy
 * functions (patch 0612), so they compile on first call as quickly as
 * they would have.
 *
 * Nothing the page can see changes: the bytecode is what the page's own
 * compile would have made, its realm is the page's from the moment it
 * is read, and it runs when it would have run.
 *
 * The worker's runtime has pools of its own (precompile_alloc.c, a
 * second copy of qjs_alloc.c), as the page's pools belong to the main
 * thread; on malloc, whose lock newlib takes on every call, it compiled
 * at two thirds of the main thread's speed in build 890's site test.
 */

#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifdef __vita__
#include <psp2/kernel/processmgr.h>
#include <psp2/kernel/threadmgr.h>
#else
#include <pthread.h>
#include <semaphore.h>
#include <time.h>
#include <unistd.h>
#endif

#include "quickjs.h"
#include "vita_platform.h"
#include "precompile.h"

void fetch_pump(void);

/* smaller scripts compile in about as long as handing them over takes */
#define PC_MIN_BYTES (8u * 1024)
#define PC_MAX_BYTES (16u * 1024 * 1024)
/* text and bytecode held at once, waiting or done */
#define PC_MAX_HELD (24u * 1024 * 1024)
#define PC_MAX_JOBS 96
/* the most a module's import specifiers may come to, kept for the page */
#define PC_IMPORTS_MAX (16u * 1024)
/* bytecode no element has asked for in this long is let go */
#define PC_KEEP_MS (120u * 1000)
/* what the newlib heap must keep beside what the worker takes */
#define PC_HEAP_FLOOR_KB (64u * 1024)
#define PC_STACK (1024 * 1024)
#define PC_JS_STACK (768 * 1024)

/*
 * PC_DEEPENING: compiled, its bytecode there to be taken, while the
 * worker compiles the script's own functions too and may put a fuller
 * bytecode in its place (see deep_step)
 */
enum pc_state { PC_QUEUED, PC_RUNNING, PC_DEEPENING, PC_DONE, PC_FAILED };

struct pc_job {
	struct pc_job *next;
	char *url;
	char *src;		/* until compiled, with a NUL after it */
	size_t len;
	uint64_t hash;
	uint8_t *bc;		/* when done */
	size_t bc_len;
	enum pc_state state;
	bool abandoned;		/* forgotten while running: the worker frees it */
	bool module;		/* bc is a module's, its imports not resolved */
	/* a module's: the specifiers its import and export-from statements
	 * name, each followed by a NUL, as its compile read them */
	char *imports;
	int n_imports;
	uint32_t offered_ms;
	uint32_t started_ms;	/* the worker's compile began */
	uint32_t took_ms;	/* the worker's compile */
	int worker;		/* which thread compiled it, from 1 */
	unsigned int deep_funcs;	/* functions its second pass compiled */
	unsigned int deep_written;	/* of those, in bc */
	int deep_inner;		/* the levels under the top one it is on */
	bool deep_inner_written;	/* bc has some of those levels */
	/* the worker's own, while its second pass is not over: the script
	 * compiled in the worker's runtime, its place in deep_list, and
	 * what that pass has taken so far */
	JSValue deep_fn;
	struct pc_job *deep_next;
	uint32_t deep_ms;
};

static struct pc_job *pc_jobs;	/* oldest first */
static size_t pc_held;		/* bytes of text and bytecode in pc_jobs */
static int pc_count;
static bool pc_started, pc_broken;
static int pc_threads;		/* compile threads that started */

/* a page's figures */
static unsigned int st_offered, st_offered_kb, st_taken, st_taken_kb;
static unsigned int st_worker_ms, st_read_ms, st_wait_ms, st_waits;
static unsigned int st_failed, st_refused, st_unused, st_queued_own;
static unsigned int st_modules, st_modules_taken;
static unsigned int st_saved_ms, st_raced;
static unsigned int st_deepened, st_deep_funcs, st_deep_ms, st_deep_late;
static unsigned int st_deep_no_room, st_deep_inner;

/*
 * Microseconds of compiling a kilobyte, on the worker and here, each a
 * running average over scripts of RATE_MIN_BYTES or more: the worker's
 * malloc takes a lock that the page's pools do not, so it may compile
 * slower than the main thread would, and a compile it began a moment
 * ago is then sooner done here.
 */
#define RATE_MIN_BYTES (64u * 1024)
static uint32_t rate_worker, rate_local;
#ifndef __vita__
static int pc_delay_ms;	/* VITASURF_PRECOMPILE_DELAY_MS, the harness's */
#endif

static void rate_note(uint32_t *rate, size_t len, uint32_t ms)
{
	uint32_t r;

	if (len < RATE_MIN_BYTES)
		return;
	r = (uint32_t)(((uint64_t)ms * 1000u * 1024u) / len);
	*rate = *rate == 0 ? r : (*rate * 3 + r) / 4;
}

void precompile_note_local(size_t len, unsigned int ms)
{
	rate_note(&rate_local, len, ms);
}

#ifdef __vita__
static SceKernelLwMutexWork pc_mutex;
static SceUID pc_sema = -1;

static void pc_lock(void) { sceKernelLockLwMutex(&pc_mutex, 1, NULL); }
static void pc_unlock(void) { sceKernelUnlockLwMutex(&pc_mutex, 1); }
static void pc_signal(void) { sceKernelSignalSema(pc_sema, 1); }
static void pc_wait(void) { sceKernelWaitSema(pc_sema, 1, NULL); }
static void pc_nap(void) { sceKernelDelayThread(1000); }
static uint32_t pc_now(void)
{
	return (uint32_t)(sceKernelGetProcessTimeWide() / 1000);
}
#else
static pthread_mutex_t pc_mutex = PTHREAD_MUTEX_INITIALIZER;
static sem_t pc_sema;

static void pc_lock(void) { pthread_mutex_lock(&pc_mutex); }
static void pc_unlock(void) { pthread_mutex_unlock(&pc_mutex); }
static void pc_signal(void) { sem_post(&pc_sema); }
static void pc_wait(void)
{
	while (sem_wait(&pc_sema) != 0)
		;
}
static void pc_nap(void) { usleep(1000); }
static uint32_t pc_now(void)
{
	struct timespec t;

	clock_gettime(CLOCK_MONOTONIC, &t);
	return (uint32_t)(t.tv_sec * 1000 + t.tv_nsec / 1000000);
}
#endif

uint64_t precompile_hash(const void *p, size_t len)
{
	const uint8_t *b = p;
	uint64_t h = 1469598103934665603ull ^ len, w;
	size_t i;

	/* eight bytes at a time, the high half folded down so that every
	 * bit reaches the next step: a byte at a time, a script of 3 MB was
	 * some 70 ms on the Vita each of the five times its load asks */
	for (i = 0; i + sizeof(w) <= len; i += sizeof(w)) {
		memcpy(&w, b + i, sizeof(w));
		h = (h ^ w) * 0x9e3779b97f4a7c15ull;
		h ^= h >> 32;
	}
	for (; i < len; i++) {
		h ^= b[i];
		h *= 1099511628211ull;
	}
	return h ^ h >> 29;
}

/* with the lock held; the job is out of the list */
static void job_free(struct pc_job *j)
{
	if (j != NULL)
		free(j->imports);
	free(j->url);
	free(j->src);
	free(j->bc);
	free(j);
}

/* take j out of the list, with the lock held */
static void job_unlink(struct pc_job *j)
{
	struct pc_job **pp;

	for (pp = &pc_jobs; *pp != NULL; pp = &(*pp)->next) {
		if (*pp == j) {
			*pp = j->next;
			break;
		}
	}
	pc_held -= (j->src != NULL ? j->len + 1 : 0) + j->bc_len;
	pc_count--;
}

/*
 * Whether the heap has room for a compile of len bytes beside the floor
 * the page keeps: a lazy compile peaked at about four times its text
 * natively (plotly's 4.4 MB at 16 MB). Asked at the offer, and again
 * by the worker as it begins, since the page may have grown since.
 */
static bool heap_has_room(size_t len)
{
	return vita_heap_free_kb() >=
		PC_HEAP_FLOOR_KB + (unsigned int)(len / 256);
}

/*
 * The compile threads (VitaSurf): two of them, one for each of the cores
 * the page's thread is not on, as scripts often come in together and the
 * page waited for ones a single thread had not got to. Each has its own
 * runtime, made in its thread so its stack is its own, its own pools (a
 * copy of qjs_alloc.c each: precompile_alloc.c, precompile2_alloc.c) and
 * its own scripts whose second pass is not over; the jobs are shared,
 * each taken by whichever thread is free.
 */
#define PC_WORKERS 2

struct qjs_pool;
struct qjs_pool *precompile_pool_create(void);
const JSMallocFunctions *precompile_pool_functions(void);
void precompile_pool_destroy(struct qjs_pool *pool);
struct qjs_pool *precompile2_pool_create(void);
const JSMallocFunctions *precompile2_pool_functions(void);
void precompile2_pool_destroy(struct qjs_pool *pool);

struct pc_worker {
	int index;
	JSRuntime *rt;
	JSContext *ctx;
	struct qjs_pool *pool;
	struct qjs_pool *(*pool_create)(void);
	const JSMallocFunctions *(*pool_functions)(void);
	void (*pool_destroy)(struct qjs_pool *pool);
	struct pc_job *deep_list;	/* oldest first */
	int deep_count;
	size_t deep_bytes;
	/* what the heap had free when this thread last asked, and when */
	unsigned int room_kb;
	uint32_t room_ms;
	bool room_known;
};

static struct pc_worker pc_workers[PC_WORKERS] = {
	{ 0, NULL, NULL, NULL, precompile_pool_create,
	  precompile_pool_functions, precompile_pool_destroy, NULL, 0, 0,
	  0, 0, false },
	{ 1, NULL, NULL, NULL, precompile2_pool_create,
	  precompile2_pool_functions, precompile2_pool_destroy, NULL, 0, 0,
	  0, 0, false },
};

static bool worker_runtime(struct pc_worker *w)
{
	if (w->ctx != NULL)
		return true;
	w->pool = w->pool_create();
	w->rt = JS_NewRuntime2(w->pool_functions(), w->pool);
	if (w->rt == NULL) {
		w->pool_destroy(w->pool);
		w->pool = NULL;
		return false;
	}
	JS_SetMaxStackSize(w->rt, PC_JS_STACK);
	w->ctx = JS_NewContext(w->rt);
	if (w->ctx == NULL) {
		JS_FreeRuntime(w->rt);
		w->rt = NULL;
		w->pool_destroy(w->pool);
		w->pool = NULL;
		return false;
	}
	return true;
}

static void worker_runtime_free(struct pc_worker *w)
{
	if (w->ctx != NULL)
		JS_FreeContext(w->ctx);
	if (w->rt != NULL)
		JS_FreeRuntime(w->rt);
	/* the last runtime on them: every batch goes back to malloc */
	if (w->pool != NULL)
		w->pool_destroy(w->pool);
	w->ctx = NULL;
	w->rt = NULL;
	w->pool = NULL;
}

/* whether a script is waiting to be compiled, which the second pass of
 * the one before it gives way to; with the lock held by no one */
static bool jobs_queued(void *opaque)
{
	struct pc_job *j;
	bool any = false;

	(void)opaque;
	pc_lock();
	for (j = pc_jobs; j != NULL; j = j->next) {
		if (j->state == PC_QUEUED) {
			any = true;
			break;
		}
	}
	pc_unlock();
	return any;
}

static uint8_t *worker_write(struct pc_worker *w, JSValueConst fn,
			     size_t *plen)
{
	size_t n;
	uint8_t *out = JS_WriteObject(w->ctx, &n, fn, JS_WRITE_OBJ_BYTECODE);
	uint8_t *bc = NULL;

	if (out == NULL) {
		JS_FreeValue(w->ctx, JS_GetException(w->ctx));
		return NULL;
	}
	bc = malloc(n);
	if (bc != NULL) {
		memcpy(bc, out, n);
		*plen = n;
	}
	js_free(w->ctx, out);
	return bc;
}

/*
 * The second pass (VitaSurf): the script's lazy compile is handed over
 * already, and now the functions it declares at its top level are
 * compiled too, nearly all of which a page calls as it loads, and those
 * of a function holding most of the script, a bundle's wrapper (see
 * JS_CompileLazyChildren), and the bytecode written again with them.
 * The page takes whichever bytecode is there when its element runs, and
 * never waits for this pass: a script it took meanwhile keeps the first
 * one. A script that comes in to be compiled comes first; the pass gives
 * way to it and carries on once nothing is waiting. The scripts whose
 * pass is not over are the worker's alone, in its w->deep_list, each held
 * compiled in the worker's runtime: at most DEEP_MAX of them and
 * DEEP_MAX_BYTES of their text, the oldest finished as it is first.
 */
#define DEEP_MAX 8
#define DEEP_MAX_BYTES (4u * 1024 * 1024)

/*
 * How often a pass asks the heap what it has free (VitaSurf). The stop
 * is asked before every function, and newlib's mallinfo() holds the
 * malloc lock while it walks every free chunk, so each function the
 * pass compiled held up every allocation on the page's thread for that
 * long: some 8400 chunks after CNN in build 913's log.
 */
#define DEEP_ROOM_EVERY_MS 100

/*
 * The levels a pass goes under a script's top level, once that is
 * written (VitaSurf): the functions declared in its top-level functions,
 * a bundle's modules' own. Natively, of the functions still compiled at
 * their first call once the top level was, those a level down were the
 * most (CNN's 1865 of 5307, BBC's 1455 of 4215, reddit's 1409 of 3143)
 * and from a quarter to a half of that level was called (CNN 27%,
 * reddit 31%, BBC 43%). It is only taken with room to spare: compiled,
 * CNN's seven bundles hold 6.5 MB more in the page's runtime than with
 * the top level alone (28 MB to 35 MB natively), and their bytecode
 * reads back in 66 ms where 44 ms.
 */
#define DEEP_INNER 1
#define DEEP_INNER_FLOOR_KB (128u * 1024)

struct deep_halt {
	struct pc_worker *w;
	unsigned int floor_kb;	/* stop with less of the heap free */
	bool stopped;		/* the pass gave way */
	bool no_room;		/* for want of memory, not another script */
};

static unsigned int deep_room_kb(struct pc_worker *w)
{
	uint32_t now = pc_now();

	if (!w->room_known || now - w->room_ms >= DEEP_ROOM_EVERY_MS) {
		w->room_kb = vita_heap_free_kb();
		w->room_ms = now;
		w->room_known = true;
	}
	return w->room_kb;
}

/* JS_CompileLazyChildren's stop: a script waits to be compiled, or the
 * heap is short */
static bool deep_stop(void *opaque)
{
	struct deep_halt *h = opaque;

	if (jobs_queued(NULL)) {
		h->stopped = true;
		return true;
	}
	if (deep_room_kb(h->w) < h->floor_kb) {
		h->stopped = true;
		h->no_room = true;
		return true;
	}
	return false;
}

static void deep_unlist(struct pc_worker *w, struct pc_job *j)
{
	struct pc_job **pp;

	for (pp = &w->deep_list; *pp != NULL; pp = &(*pp)->deep_next) {
		if (*pp == j) {
			*pp = j->deep_next;
			w->deep_count--;
			w->deep_bytes -= j->len;
			break;
		}
	}
	j->deep_next = NULL;
}

/* the pass is over for j, with fullness or not: write what it compiled
   since the bytecode was last written, if anything, in place of it,
   unless the page has taken j meanwhile */
static void deep_finish(struct pc_worker *w, struct pc_job *j,
			bool write)
{
	uint8_t *bc = NULL;
	size_t bc_len = 0;

	deep_unlist(w, j);
	if (write && j->deep_funcs > j->deep_written)
		bc = worker_write(w, j->deep_fn, &bc_len);
	JS_FreeValue(w->ctx, j->deep_fn);
	j->deep_fn = JS_UNDEFINED;
	pc_lock();
	if (j->abandoned) {
		/* taken or forgotten meanwhile: out of the list and out of
		 * pc_held, the bytecode written before already the page's
		 * (and counted as it was taken) or freed with it */
		if (bc != NULL && j->deep_written == 0)
			st_deep_late++;
		free(bc);
		job_free(j);
		pc_unlock();
		return;
	}
	if (bc != NULL) {
		pc_held += bc_len;
		pc_held -= j->bc_len;
		free(j->bc);
		j->bc = bc;
		j->bc_len = bc_len;
		j->deep_written = j->deep_funcs;
		if (j->deep_inner > 0)
			j->deep_inner_written = true;
	}
	if (j->deep_written > 0) {
		st_deepened++;
		st_deep_funcs += j->deep_written;
		st_deep_ms += j->deep_ms;
		if (j->deep_inner_written)
			st_deep_inner++;
	}
	j->deep_funcs = j->deep_written;
	j->state = PC_DONE;
	pc_unlock();
}

/* a level of j's pass is over and another follows: put what it has
   compiled in the bytecode the page takes, so a page that takes j
   before the next level is done still has this one. False when j
   turned out to be the page's already, and is gone. */
static bool deep_publish(struct pc_worker *w, struct pc_job *j)
{
	uint8_t *bc;
	size_t bc_len = 0;

	if (j->deep_funcs <= j->deep_written)
		return true;
	bc = worker_write(w, j->deep_fn, &bc_len);
	if (bc == NULL)
		return true;
	pc_lock();
	if (j->abandoned) {
		if (j->deep_written == 0)
			st_deep_late++;
		pc_unlock();
		free(bc);
		deep_finish(w, j, false);
		return false;
	}
	pc_held += bc_len;
	pc_held -= j->bc_len;
	free(j->bc);
	j->bc = bc;
	j->bc_len = bc_len;
	j->deep_written = j->deep_funcs;
	if (j->deep_inner > 0)
		j->deep_inner_written = true;
	pc_unlock();
	return true;
}

/* carry j's pass on until it ends or gives way */
static void deep_step(struct pc_worker *w, struct pc_job *j)
{
	uint32_t t0 = pc_now();
	struct deep_halt halt = { w, 0, false, false };
	bool gone;
	int n;

	pc_lock();
	gone = j->abandoned;
	pc_unlock();
	if (gone) {
		deep_finish(w, j, false);
		return;
	}
	halt.floor_kb = j->deep_inner > 0 ? DEEP_INNER_FLOOR_KB :
		PC_HEAP_FLOOR_KB + (unsigned int)(PC_MIN_BYTES * 64 / 256);
	JS_UpdateStackTop(w->rt);
	n = JS_CompileLazyLevels(w->ctx, j->deep_fn, j->deep_inner,
				 deep_stop, &halt);
	j->deep_funcs += (unsigned int)n;
	j->deep_ms += pc_now() - t0;
	if (!halt.stopped) {
		if (j->deep_inner < DEEP_INNER &&
		    deep_room_kb(w) >= DEEP_INNER_FLOOR_KB) {
			/* the next level, after writing this one */
			if (deep_publish(w, j))
				j->deep_inner++;
		} else {
			deep_finish(w, j, true);
		}
	} else if (halt.no_room) {
		/*
		 * The pass ends here, its first bytecode kept (VitaSurf).
		 * It gave way and the worker, which waits for nothing
		 * while a pass is on its list, asked again at once: with
		 * the heap short after CNN, in build 913's log, both
		 * threads went round so, each time through mallinfo()
		 * and the malloc lock, and the Guardian's parse, which
		 * allocates for every node, held the browser 33 s.
		 */
		pc_lock();
		st_deep_no_room++;
		pc_unlock();
		deep_finish(w, j, false);
	}
}

/* put j's pass on the list, letting the oldest go if it is full */
static void deep_add(struct pc_worker *w, struct pc_job *j, JSValue fn)
{
	struct pc_job **pp = &w->deep_list;

	while (w->deep_list != NULL && (w->deep_count >= DEEP_MAX ||
				     w->deep_bytes + j->len > DEEP_MAX_BYTES))
		deep_finish(w, w->deep_list, true);
	j->deep_fn = fn;
	j->deep_funcs = 0;
	j->deep_written = 0;
	j->deep_inner = 0;
	j->deep_inner_written = false;
	j->deep_ms = 0;
	j->deep_next = NULL;
	while (*pp != NULL)
		pp = &(*pp)->deep_next;
	*pp = j;
	w->deep_count++;
	w->deep_bytes += j->len;
}

/* compile j's text; it is RUNNING, so nothing else touches its text */
static void worker_compile(struct pc_worker *w, struct pc_job *j)
{
	uint32_t t0 = pc_now();
	uint8_t *bc = NULL;
	size_t bc_len = 0;
	bool ok = false, module = false;
	JSValue fn = JS_UNDEFINED;
	char *imp = NULL;
	int n_imp = -1;

	if (heap_has_room(j->len) && worker_runtime(w)) {
		JS_UpdateStackTop(w->rt);
		fn = JS_Eval(w->ctx, j->src, j->len, j->url,
			     JS_EVAL_TYPE_GLOBAL | JS_EVAL_FLAG_COMPILE_ONLY |
			     JS_EVAL_FLAG_LAZY_FUNCTIONS);
		if (JS_IsException(fn)) {
			JS_FreeValue(w->ctx, JS_GetException(w->ctx));
			/*
			 * A module, most likely: compiled as one, with what
			 * it imports left for the page's JS_ResolveModule
			 * to load as it reads the bytecode back (VitaSurf).
			 * The modules it leaves in the worker's runtime are
			 * let go at once; there is no deep pass for it.
			 */
			fn = JS_Eval(w->ctx, j->src, j->len, j->url,
				     JS_EVAL_TYPE_MODULE |
				     JS_EVAL_FLAG_COMPILE_ONLY |
				     JS_EVAL_FLAG_LAZY_FUNCTIONS |
				     JS_EVAL_FLAG_NO_RESOLVE);
			if (JS_IsException(fn)) {
				JS_FreeValue(w->ctx, JS_GetException(w->ctx));
			} else {
				bc = worker_write(w, fn, &bc_len);
				module = bc != NULL;
				/* what it imports, for the page's walk of its
				 * graph, which reading the text for import
				 * statements gets wrong: a string such as
				 * Medium's  from "react-router"  in an error
				 * message read as an import nothing has */
				if (module) {
					imp = malloc(PC_IMPORTS_MAX);
					n_imp = imp != NULL ?
						JS_GetModuleRequests(w->ctx,
							fn, imp,
							PC_IMPORTS_MAX) : -1;
				}
			}
			JS_FreeUnresolvedModules(w->ctx);
			fn = JS_UNDEFINED;
		} else {
			bc = worker_write(w, fn, &bc_len);
			ok = bc != NULL;
		}
	}

	pc_lock();
	if (j->abandoned) {
		/* already out of the list, and out of pc_held */
		free(bc);
		free(imp);
		job_free(j);
		pc_unlock();
		JS_FreeValue(w->ctx, fn);
		return;
	}
	if (n_imp >= 0) {
		j->imports = imp;
		j->n_imports = n_imp;
	} else {
		free(imp);
	}
	j->took_ms = pc_now() - t0;
	if (ok)
		rate_note(&rate_worker, j->len, j->took_ms);
	pc_held -= j->len + 1;
	free(j->src);
	j->src = NULL;
	j->bc = bc;
	j->bc_len = bc_len;
	pc_held += bc_len;
	j->module = module;
	j->state = ok ? PC_DEEPENING : module ? PC_DONE : PC_FAILED;
	if (module)
		st_modules++;
	pc_unlock();
	if (ok)
		deep_add(w, j, fn);
	else if (w->ctx != NULL)
		JS_FreeValue(w->ctx, fn);
}

/* the files being written (precompile_write_file), one of each kind */
#define PC_WRITE_PATH 256
#define PC_WRITE_HEAD 64
#define PC_WRITE_STEP (256u * 1024)
static struct pc_write {
	enum { PW_NONE, PW_QUEUED, PW_RUNNING, PW_DONE, PW_FAILED } state;
	char path[PC_WRITE_PATH];
	uint8_t head[PC_WRITE_HEAD];
	size_t head_len;
	uint8_t *data;
	size_t len;
	char *drop;		/* files to remove first, one a line */
	char index_path[PC_WRITE_PATH];
	char *index;
	uint32_t ms;
} pc_writes[PC_WRITE_KINDS];

/* the entry itself, beside its place and renamed over it when whole */
static bool worker_write_entry(const struct pc_write *w)
{
	char tmp[PC_WRITE_PATH + 8];
	size_t at = 0;
	bool ok;
	FILE *f;

	snprintf(tmp, sizeof(tmp), "%s.new", w->path);
	f = fopen(tmp, "wb");
	if (f == NULL)
		return false;
	/* the pieces are large, so no buffer between */
	setvbuf(f, NULL, _IONBF, 0);
	ok = fwrite(w->head, 1, w->head_len, f) ==
		w->head_len;
	while (ok && at < w->len) {
		size_t n = w->len - at;

		if (n > PC_WRITE_STEP)
			n = PC_WRITE_STEP;
		ok = fwrite(w->data + at, 1, n, f) == n;
		at += n;
	}
	if (fclose(f) != 0)
		ok = false;
	if (ok) {
		remove(w->path);
		ok = rename(tmp, w->path) == 0;
	}
	if (!ok)
		remove(tmp);
	return ok;
}

/* on a worker, which has set the state to PW_RUNNING */
static void worker_write_file(struct pc_write *w)
{
	uint32_t t0 = pc_now();
	bool ok = true;
	char *at, *end;
	FILE *f;

	for (at = w->drop; at != NULL && *at != '\0'; at = end) {
		end = strchr(at, '\n');
		if (end != NULL)
			*end++ = '\0';
		remove(at);
	}
	if (w->path[0] != '\0')
		ok = worker_write_entry(w);
	if (ok && w->index != NULL) {
		size_t n = strlen(w->index);

		f = fopen(w->index_path, "wb");
		if (f != NULL) {
			setvbuf(f, NULL, _IONBF, 0);
			/* one cut short ends where it was cut */
			fwrite(w->index, 1, n, f);
			fclose(f);
		}
	}
	free(w->data);
	free(w->drop);
	free(w->index);
	pc_lock();
	w->data = NULL;
	w->drop = NULL;
	w->index = NULL;
	w->ms = pc_now() - t0;
	w->state = ok ? PW_DONE : PW_FAILED;
	pc_unlock();
}

#ifdef __vita__
static int worker_main(SceSize args, void *argp)
#else
static void *worker_main(void *argp)
#endif
{
#ifdef __vita__
	struct pc_worker *w = &pc_workers[*(const int *)argp];

	(void)args;
#else
	struct pc_worker *w = argp;
#endif
	for (;;) {
		struct pc_job *j, *next = NULL;
		struct pc_write *write = NULL;
		bool more = false;
		int k;

		/* a second pass waiting goes on without a new offer */
		if (w->deep_list == NULL)
			pc_wait();
		pc_lock();
		for (j = pc_jobs; j != NULL; j = j->next) {
			if (j->state == PC_QUEUED) {
				if (next == NULL)
					next = j;
				else
					more = true;
			}
		}
		if (next != NULL) {
			next->state = PC_RUNNING;
			next->started_ms = pc_now();
			next->worker = w->index + 1;
		} else {
			for (k = 0; k < PC_WRITE_KINDS && write == NULL; k++) {
				if (pc_writes[k].state == PW_QUEUED)
					write = &pc_writes[k];
			}
			if (write != NULL)
				write->state = PW_RUNNING;
		}
		pc_unlock();
		if (write != NULL) {
			/* and round again for what came meanwhile */
			worker_write_file(write);
			if (w->deep_list == NULL)
				pc_signal();
			continue;
		}
#ifndef __vita__
		/* the harness's compile threads made as slow as the Vita's
		 * against its network, for the tests of the page waiting */
		if (next != NULL && pc_delay_ms > 0) {
			int n;

			for (n = 0; n < pc_delay_ms; n++)
				pc_nap();
		}
#endif
		if (next != NULL)
			worker_compile(w, next);
		else if (w->deep_list != NULL)
			deep_step(w, w->deep_list);
		/* nothing waiting: give back what the runtime holds, its
		 * atoms and the memory of the compiles */
		if (!more && next == NULL && w->deep_list == NULL)
			worker_runtime_free(w);
	}
#ifdef __vita__
	return 0;
#else
	return NULL;
#endif
}

static bool worker_start(void)
{
	if (pc_started)
		return true;
	if (pc_broken)
		return false;
	pc_broken = true;
	/* the tables a compile builds once a process, made here before
	 * another thread can reach them */
	if (JS_PrepareCompileThreads() != 0)
		return false;
#ifdef __vita__
	{
		SceUID thid;

		if (sceKernelCreateLwMutex(&pc_mutex, "vitasurf_compile",
					   0, 0, NULL) < 0)
			return false;
		pc_sema = sceKernelCreateSema("vitasurf_compile", 0, 0,
					      0x7fffffff, NULL);
		if (pc_sema < 0) {
			vita_log("qjs: no semaphore for the compile thread "
				 "(0x%08x)", (unsigned int)pc_sema);
			return false;
		}
		int i, started = 0;

		/* the second and third cores, below the main thread, as the
		 * image decoders are; a thread that will not start leaves
		 * the other to do it all */
		for (i = 0; i < PC_WORKERS; i++) {
			thid = sceKernelCreateThread(i == 0 ? "vitasurf_compile" :
						     "vitasurf_compile2",
						     worker_main,
						     0x10000100 + 10, PC_STACK, 0,
						     SCE_KERNEL_CPU_MASK_USER_1 |
						     SCE_KERNEL_CPU_MASK_USER_2,
						     NULL);
			if (thid < 0) {
				vita_log("qjs: no compile thread %d (0x%08x)",
					 i + 1, (unsigned int)thid);
				continue;
			}
			if (sceKernelStartThread(thid, sizeof(int),
						 &pc_workers[i].index) < 0) {
				sceKernelDeleteThread(thid);
				vita_log("qjs: compile thread %d did not start",
					 i + 1);
				continue;
			}
			started++;
		}
		if (started == 0)
			return false;
		pc_threads = started;
	}
#else
	{
		pthread_t t;
		pthread_attr_t attr;
		int ret;

		if (sem_init(&pc_sema, 0, 0) != 0)
			return false;
		int i, started = 0;

		pthread_attr_init(&attr);
		pthread_attr_setdetachstate(&attr, PTHREAD_CREATE_DETACHED);
		pthread_attr_setstacksize(&attr, PC_STACK);
		for (i = 0; i < PC_WORKERS; i++) {
			ret = pthread_create(&t, &attr, worker_main,
					     &pc_workers[i]);
			if (ret == 0)
				started++;
		}
		pthread_attr_destroy(&attr);
		if (started == 0)
			return false;
		pc_threads = started;
	}
#endif
	pc_started = true;
	pc_broken = false;
	vita_log("qjs: scripts are compiled on other cores as they arrive, "
		 "by %d threads", pc_threads);
	return true;
}

/* exported interface documented in precompile.h */
bool precompile_write_file(enum pc_write_kind kind, const char *path,
			   const void *head, size_t head_len,
			   uint8_t *data, size_t len, char *drop,
			   const char *index_path, char *index)
{
	struct pc_write *w = &pc_writes[kind];
	bool taken = false;

	if (path == NULL)
		path = "";
	if (strlen(path) >= PC_WRITE_PATH || head_len > PC_WRITE_HEAD ||
	    (index != NULL && strlen(index_path) >= PC_WRITE_PATH) ||
	    getenv("VITASURF_NO_PRECOMPILE") != NULL || !worker_start())
		return false;
	pc_lock();
	if (w->state == PW_NONE) {
		strcpy(w->path, path);
		if (head_len > 0)
			memcpy(w->head, head, head_len);
		w->head_len = head_len;
		w->data = data;
		w->len = len;
		w->drop = drop;
		w->index = index;
		if (index != NULL)
			strcpy(w->index_path, index_path);
		w->state = PW_QUEUED;
		taken = true;
	}
	pc_unlock();
	if (taken)
		pc_signal();
	return taken;
}

/* exported interface documented in precompile.h */
int precompile_write_result(enum pc_write_kind kind, unsigned int *ms)
{
	struct pc_write *w = &pc_writes[kind];
	int r = 1;

	if (!pc_started)
		return 1;
	pc_lock();
	if (w->state == PW_QUEUED || w->state == PW_RUNNING) {
		r = 0;
	} else if (w->state != PW_NONE) {
		r = w->state == PW_DONE ? 1 : -1;
		*ms = w->ms;
		w->state = PW_NONE;
	}
	pc_unlock();
	return r;
}

/* exported interface documented in precompile.h */
void precompile_write_wait(enum pc_write_kind kind)
{
	bool busy = pc_started;

	while (busy) {
		pc_lock();
		busy = pc_writes[kind].state == PW_QUEUED ||
			pc_writes[kind].state == PW_RUNNING;
		pc_unlock();
		if (busy)
			pc_nap();
	}
}

/* with the lock held: let go of what has waited too long, and of the
 * oldest finished jobs until need more bytes fit */
static void jobs_trim(size_t need)
{
	uint32_t now = pc_now();
	struct pc_job *j, *next;

	for (j = pc_jobs; j != NULL; j = next) {
		next = j->next;
		if ((j->state == PC_DONE || j->state == PC_FAILED) &&
		    (now - j->offered_ms > PC_KEEP_MS ||
		     pc_held + need > PC_MAX_HELD ||
		     pc_count >= PC_MAX_JOBS)) {
			if (j->state == PC_DONE)
				st_unused++;
			job_unlink(j);
			job_free(j);
		}
	}
}

void precompile_offer(const char *url, const uint8_t *data, size_t len)
{
	struct pc_job *j;

	if (url == NULL || data == NULL)
		return;
	/* as js_exec reads it: a NUL at the end is no part of it */
	while (len > 0 && data[len - 1] == '\0')
		len--;
	if (len < PC_MIN_BYTES || len > PC_MAX_BYTES)
		return;
	if (getenv("VITASURF_NO_PRECOMPILE") != NULL)
		return;
#ifndef __vita__
	if (getenv("VITASURF_PRECOMPILE_DELAY_MS") != NULL)
		pc_delay_ms = atoi(getenv("VITASURF_PRECOMPILE_DELAY_MS"));
#endif
	if (!worker_start())
		return;
	if (!heap_has_room(len)) {
		st_refused++;
		return;
	}
	j = calloc(1, sizeof(*j));
	if (j == NULL)
		return;
	j->url = strdup(url);
	j->src = malloc(len + 1);
	if (j->url == NULL || j->src == NULL) {
		free(j->url);
		free(j->src);
		free(j);
		return;
	}
	memcpy(j->src, data, len);
	j->src[len] = '\0';
	j->len = len;
	j->hash = precompile_hash(j->src, len);
	j->state = PC_QUEUED;
	j->offered_ms = pc_now();

	pc_lock();
	/* the same text fetched again, by a preload and its element or by
	 * two frames: one compile serves both */
	{
		struct pc_job *k;

		for (k = pc_jobs; k != NULL; k = k->next) {
			if (k->len == len && k->hash == j->hash &&
			    strcmp(k->url, url) == 0 && !k->abandoned) {
				pc_unlock();
				free(j->url);
				free(j->src);
				free(j);
				return;
			}
		}
	}
	jobs_trim(len + 1);
	if (pc_held + len + 1 > PC_MAX_HELD || pc_count >= PC_MAX_JOBS) {
		pc_unlock();
		st_refused++;
		free(j->url);
		free(j->src);
		free(j);
		return;
	}
	/* at the end, so the worker takes them in the order they came */
	{
		struct pc_job **pp = &pc_jobs;

		while (*pp != NULL)
			pp = &(*pp)->next;
		*pp = j;
	}
	pc_held += len + 1;
	pc_count++;
	pc_unlock();
	st_offered++;
	st_offered_kb += (unsigned int)(len / 1024);
	pc_signal();
}

/* with the lock held */
static struct pc_job *job_find(const char *url, size_t len, uint64_t hash)
{
	struct pc_job *j;

	for (j = pc_jobs; j != NULL; j = j->next) {
		if (j->len == len && j->hash == hash &&
		    strcmp(j->url, url) == 0)
			return j;
	}
	return NULL;
}

/*
 * Whether a compile thread is compiling the script url of len bytes now
 * (VitaSurf): the page waits for it from its scheduler, drawing, taking
 * input and converting what else has come, where precompile_take would
 * hold the page's thread until it is done or compile it a second time
 * there. Matched by address and length alone, as it is asked every few
 * milliseconds; precompile_take checks the text's hash.
 */
bool precompile_busy(const char *url, size_t len)
{
	struct pc_job *j;
	bool busy = false;

	if (!pc_started || url == NULL || len < PC_MIN_BYTES)
		return false;
	pc_lock();
	for (j = pc_jobs; j != NULL; j = j->next) {
		if (j->len == len && j->state == PC_RUNNING &&
		    strcmp(j->url, url) == 0) {
			busy = true;
			break;
		}
	}
	pc_unlock();
	return busy;
}

JSValue precompile_take(JSContext *ctx, const char *url, size_t len,
			uint64_t hash, struct precompile_took *took,
			bool module)
{
	struct pc_job *j;
	uint32_t t0, t1;
	JSValue fn;

	if (!pc_started || url == NULL || len < PC_MIN_BYTES)
		return JS_UNDEFINED;
	t0 = pc_now();
	pc_lock();
	j = job_find(url, len, hash);
	if (j == NULL) {
		pc_unlock();
		return JS_UNDEFINED;
	}
	/* compiled as the other kind: left for the other kind's ask, the
	   page's module compile after its classic one failed (VitaSurf) */
	if ((j->state == PC_DONE && j->module != module) ||
	    (module && j->state == PC_DEEPENING)) {
		pc_unlock();
		return JS_UNDEFINED;
	}
	if (j->state == PC_QUEUED) {
		/* not begun: compiled here as before, and not twice */
		job_unlink(j);
		job_free(j);
		pc_unlock();
		st_queued_own++;
		if (took != NULL)
			took->queued = true;
		return JS_UNDEFINED;
	}
	if (j->state == PC_RUNNING && rate_worker != 0 && rate_local != 0) {
		/* begun: wait for what is left of it, unless compiling it
		 * here would be done sooner */
		uint64_t kb = len / 1024;
		uint64_t worker = kb * rate_worker / 1000;
		uint64_t local = kb * rate_local / 1000;
		uint32_t elapsed = t0 - j->started_ms;

		/* a quarter more, as a script's rate is not the average's
		 * and a wait leaves the fetches pumped */
		if (worker > elapsed && (worker - elapsed) * 4 > local * 5) {
			job_unlink(j);
			j->abandoned = true;
			pc_unlock();
			st_raced++;
			if (took != NULL)
				took->raced = true;
			return JS_UNDEFINED;
		}
	}
	if (j->state == PC_RUNNING) {
		st_waits++;
		while (j->state == PC_RUNNING) {
			pc_unlock();
			fetch_pump();
			pc_nap();
			pc_lock();
		}
		/* and it may have turned out the other kind */
		if ((j->state == PC_DONE && j->module != module) ||
		    (module && j->state == PC_DEEPENING)) {
			pc_unlock();
			return JS_UNDEFINED;
		}
	}
	/*
	 * A module's bytecode stays with its job until a page's take of it
	 * resolves (VitaSurf): one taken while an import it names is still
	 * arriving fails to resolve, and its retries would otherwise have
	 * compiled it from its text. A copy is read here; the caller lets
	 * the job go once it has resolved (precompile_forget).
	 */
	if (module && j->state == PC_DONE && j->module) {
		uint8_t *copy = malloc(j->bc_len);
		size_t copy_len = j->bc_len;
		uint32_t worker_ms = j->took_ms;
		int worker = j->worker;
		uint32_t queued_ms = j->started_ms - j->offered_ms;

		pc_unlock();
		if (copy == NULL)
			return JS_UNDEFINED;
		pc_lock();
		/* still there, as only this thread and the trim let a done
		 * job go, and the trim runs under the lock from this one */
		memcpy(copy, j->bc, copy_len);
		pc_unlock();
		t1 = pc_now();
		fn = JS_ReadObject(ctx, copy, copy_len, JS_READ_OBJ_BYTECODE);
		free(copy);
		if (JS_IsException(fn)) {
			JS_FreeValue(ctx, JS_GetException(ctx));
			return JS_UNDEFINED;
		}
		if (took != NULL) {
			took->queued_ms = queued_ms;
			took->worker = worker;
			took->waited_ms = t1 - t0;
			took->worker_ms = worker_ms;
			took->read_ms = pc_now() - t1;
		}
		return fn;
	}
	job_unlink(j);
	if (j->state == PC_DEEPENING) {
		/* the worker is compiling its functions still: the page takes
		 * the bytecode there now, and the worker frees the rest */
		struct pc_job *k = calloc(1, sizeof(*k));

		if (k == NULL) {
			j->abandoned = true;
			pc_unlock();
			st_failed++;
			return JS_UNDEFINED;
		}
		k->bc = j->bc;
		k->bc_len = j->bc_len;
		k->took_ms = j->took_ms;
		k->offered_ms = j->offered_ms;
		k->started_ms = j->started_ms;
		k->worker = j->worker;
		k->state = PC_DONE;
		/* with what a level written so far holds */
		k->deep_funcs = j->deep_written;
		if (j->deep_written > 0) {
			st_deepened++;
			st_deep_funcs += j->deep_written;
			st_deep_ms += j->deep_ms;
			if (j->deep_inner_written)
				st_deep_inner++;
		} else if (took != NULL) {
			took->deep_early = true;
		}
		j->bc = NULL;
		j->bc_len = 0;
		j->abandoned = true;
		j = k;
	}
	pc_unlock();
	t1 = pc_now();
	st_wait_ms += t1 - t0;
	st_worker_ms += j->took_ms;
	if (j->state != PC_DONE) {
		if (took != NULL)
			took->failed = true;
		st_failed++;
		job_free(j);
		return JS_UNDEFINED;
	}
	fn = JS_ReadObject(ctx, j->bc, j->bc_len, JS_READ_OBJ_BYTECODE);
	if (JS_IsException(fn)) {
		JS_FreeValue(ctx, JS_GetException(ctx));
		st_failed++;
		job_free(j);
		return JS_UNDEFINED;
	}
	{
		uint32_t read = pc_now() - t1;

		if (took != NULL) {
			took->deep_funcs = j->deep_funcs;
			took->queued_ms = j->started_ms - j->offered_ms;
			took->worker = j->worker;
			took->waited_ms = t1 - t0;
			took->worker_ms = j->took_ms;
			took->read_ms = read;
		}
		st_read_ms += read;
		st_taken++;
		if (module)
			st_modules_taken++;
		st_taken_kb += (unsigned int)(len / 1024);
		if (j->took_ms > read + (t1 - t0))
			st_saved_ms += j->took_ms - read - (t1 - t0);
	}
	job_free(j);
	return fn;
}

int precompile_module_imports(const char *url, size_t len, uint64_t hash,
			      char *out, size_t outsz)
{
	struct pc_job *j;
	int r = -1;

	if (!pc_started || url == NULL || len < PC_MIN_BYTES)
		return -1;
	pc_lock();
	j = job_find(url, len, hash);
	if (j != NULL && (j->state == PC_QUEUED || j->state == PC_RUNNING)) {
		r = -2;
	} else if (j != NULL && j->state == PC_DONE && j->module &&
		   j->imports != NULL) {
		const char *p = j->imports;
		size_t used = 0;
		int i;

		r = j->n_imports;
		for (i = 0; i < j->n_imports; i++) {
			size_t n = strlen(p);

			/* as bc_scan_imports writes them: one
			 * import "<spec>"; a line */
			if (memchr(p, '"', n) != NULL ||
			    memchr(p, '\n', n) != NULL ||
			    used + n + 11 >= outsz) {
				r = -1;
				break;
			}
			memcpy(out + used, "import \"", 8);
			memcpy(out + used + 8, p, n);
			memcpy(out + used + 8 + n, "\";\n", 3);
			used += n + 11;
			p += n + 1;
		}
		if (r >= 0)
			out[used] = '\0';
	}
	pc_unlock();
	return r;
}

void precompile_module_resolved(const char *url, size_t len, uint64_t hash)
{
	st_taken++;
	st_taken_kb += (unsigned int)(len / 1024);
	st_modules_taken++;
	precompile_forget(url, len, hash);
}

void precompile_forget(const char *url, size_t len, uint64_t hash)
{
	struct pc_job *j;

	if (!pc_started || url == NULL || len < PC_MIN_BYTES)
		return;
	pc_lock();
	j = job_find(url, len, hash);
	if (j != NULL) {
		job_unlink(j);
		if (j->state == PC_RUNNING || j->state == PC_DEEPENING)
			j->abandoned = true;
		else
			job_free(j);
	}
	pc_unlock();
}

void precompile_stats_reset(void)
{
	st_offered = st_offered_kb = st_taken = st_taken_kb = 0;
	st_worker_ms = st_read_ms = st_wait_ms = st_waits = 0;
	st_failed = st_refused = st_unused = st_queued_own = 0;
	st_saved_ms = st_raced = 0;
	st_deepened = st_deep_funcs = st_deep_ms = st_deep_late = 0;
	st_deep_no_room = st_deep_inner = 0;
	st_modules = st_modules_taken = 0;
}

void precompile_stats_log(void)
{
	if (st_offered == 0 && st_taken == 0)
		return;
	vita_log("page: %u scripts (%u KB) went to the compile thread; %u "
		 "(%u KB) were taken from it, compiled there in %u ms and "
		 "read back in %u ms, %u ms of it spent waiting on %u still "
		 "compiling, about %u ms of compiling the page did not do; "
		 "%u had not been begun there and %u were sooner compiled "
		 "here than waited for, %u could not be (modules, errors, room), "
		 "%u went unused, %u were refused for room; a kilobyte took "
		 "%u us there and %u us here",
		 st_offered, st_offered_kb, st_taken, st_taken_kb,
		 st_worker_ms, st_read_ms, st_wait_ms, st_waits, st_saved_ms,
		 st_queued_own, st_raced, st_failed, st_unused, st_refused,
		 rate_worker, rate_local);
	if (st_deepened + st_deep_late + st_deep_no_room > 0)
		vita_log("page: the compile thread then compiled the top-level "
			 "functions (and a wrapper's) of %u of them, and of %u "
			 "the functions inside those too, %u "
			 "functions in %u ms, so "
			 "their first calls here compile nothing; %u more were "
			 "taken before it had, and %u passes ended for want "
			 "of room",
			 st_deepened, st_deep_inner, st_deep_funcs, st_deep_ms,
			 st_deep_late, st_deep_no_room);
	if (st_modules > 0)
		vita_log("page: %u of the scripts were compiled there as "
			 "modules, which they are, and %u of those were taken "
			 "as modules", st_modules, st_modules_taken);
}
