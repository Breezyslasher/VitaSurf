/*
 * A trace of the calls a loaded module makes into VitaSurf (cdm_trace.h).
 *
 * Each function the module imports by call (its PLT slots, and GOT entries
 * of functions) is given a thunk of its own when the trace is on: eight
 * bytes that put the function's number in ip and go to cdm_trace_common.
 * That writes the call (the function, r0 to r3, the caller) and keeps the
 * caller's return address on a stack of the thread's own, puts every
 * argument register back, and calls the function with the stack as the
 * module left it, so stack arguments and variadic calls are untouched.
 * On its return the result (r0, r1, d0 to d3) is kept while the return is
 * written, and the thunk goes back to the module's caller.
 *
 * Lines go to the file at once, with no buffer, as a crash loses whatever
 * has not reached the card. A function called over and over by one thread
 * with nothing in between is written three times, then counted, and the
 * count written when something else is.
 *
 * Not wrapped: setjmp and its kin, which return twice, and longjmp and its
 * kin, which return to a setjmp, not to their caller. A longjmp, or a C++
 * exception, from a callback through one of VitaSurf's functions would
 * leave the thread's stack of return addresses with entries no return
 * takes off; nothing in the module test does that.
 */
#include <errno.h>
#include <fcntl.h>
#include <pthread.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "cdm_trace.h"
#include "glibc_shim.h"

#if defined(__arm__)

#define THUNKS 1024		/* must match the .rept below */
#define DEPTH 256

uint32_t cdm_trace_enter(uint32_t index, const uint32_t *regs);
uint32_t cdm_trace_leave(uint32_t r0, uint32_t r1);

/*
 * regs, as cdm_trace_enter sees them: r0 to r3 at [0] to [3], the
 * module's r4 to r6 at [4] to [6], its return address at [7]. d0 to d7
 * (arguments under the hard-float ABI) are kept below them.
 */
__asm__(
	".pushsection .text.cdm_trace,\"ax\",%progbits\n"
	".arm\n"
	".align 3\n"
	".global cdm_trace_thunks\n"
	".type cdm_trace_thunks, %function\n"
	"cdm_trace_thunks:\n"
	".set cdm_trace_i, 0\n"
	".rept 1024\n"
	"	movw ip, #cdm_trace_i\n"
	"	b cdm_trace_common\n"
	"	.set cdm_trace_i, cdm_trace_i + 1\n"
	".endr\n"
	".size cdm_trace_thunks, . - cdm_trace_thunks\n"
	"cdm_trace_common:\n"
	"	push {r0-r6, lr}\n"
	"	vpush {d0-d7}\n"
	"	mov r0, ip\n"
	"	add r1, sp, #64\n"
	"	bl cdm_trace_enter\n"
	"	mov ip, r0\n"
	"	vpop {d0-d7}\n"
	"	pop {r0-r6, lr}\n"
	"	blx ip\n"
	"	push {r0-r3}\n"
	"	vpush {d0-d3}\n"
	"	bl cdm_trace_leave\n"
	"	mov ip, r0\n"
	"	vpop {d0-d3}\n"
	"	pop {r0-r3}\n"
	"	bx ip\n"
	".popsection\n"
#if defined(__thumb__)
	".thumb\n"
#endif
);
extern const char cdm_trace_thunks[];

struct wrapped {
	const char *name;
	uint32_t addr;
	uint8_t str_arg;	/* 1 or 2: that argument is a string; 3: both */
};

struct frame {
	uint32_t lr;
	uint16_t index;
	bool quiet;		/* counted, not written */
};

struct tstack {
	unsigned int id;
	unsigned int depth;
	struct frame f[DEPTH];
};

static struct wrapped wrapped[THUNKS];
static unsigned int nwrapped;
static int trace_fd = -1;
static pthread_key_t stack_key;
static pthread_mutex_t lock = PTHREAD_MUTEX_INITIALIZER;
static unsigned int next_thread_id = 1;

/* the run being counted: one thread's calls of one function, each
 * returning before the next, with nothing else between */
static struct {
	unsigned int tid;
	int index;		/* -1: none */
	bool open;		/* its last call has been written, not its return */
	unsigned int pairs;	/* calls written with their returns */
	unsigned int counted;	/* calls since, not written */
} run = { 0, -1, false, 0, 0 };

/* the functions whose arguments are file names, names or the like */
static uint8_t string_args(const char *name)
{
	static const char *const first[] = {
		"open", "open64", "fopen", "fopen64", "stat", "stat64",
		"lstat", "lstat64", "access", "getenv", "secure_getenv",
		"dlopen", "opendir", "mkdir", "unlink", "remove", "rmdir",
		"realpath", "statfs", "statvfs", "readlink", NULL
	};
	static const char *const second[] = {
		"openat", "openat64", "__xstat", "__xstat64", "__lxstat",
		"__lxstat64", "dlsym", "dlvsym", "setlocale", "newlocale",
		"fstatat", "fstatat64", "__fxstatat", "__fxstatat64",
		"__open_2", "rename", NULL
	};
	unsigned int i;

	if (strcmp(name, "iconv_open") == 0 || strcmp(name, "rename") == 0)
		return 3;
	for (i = 0; first[i] != NULL; i++)
		if (strcmp(name, first[i]) == 0)
			return 1;
	for (i = 0; second[i] != NULL; i++)
		if (strcmp(name, second[i]) == 0)
			return 2;
	return 0;
}

static void put(const char *fmt, ...) __attribute__((format(printf, 1, 2)));
static void put(const char *fmt, ...)
{
	char buf[384];
	va_list ap;
	int n;

	va_start(ap, fmt);
	n = vsnprintf(buf, sizeof(buf), fmt, ap);
	va_end(ap);
	if (n < 0)
		return;
	if ((size_t)n >= sizeof(buf))
		n = sizeof(buf) - 1;
	if (write(trace_fd, buf, (size_t)n) < 0) {
		/* nothing to be done from inside the module's call */
	}
}

/* the count of a run that has ended, under the lock */
static void put_counted(void)
{
	if (run.counted != 0)
		put("        (%s on thread %u: %u more calls like these)\n",
		    wrapped[run.index].name, run.tid, run.counted);
	run.counted = 0;
}

static struct tstack *tstack_get(void)
{
	struct tstack *t = pthread_getspecific(stack_key);

	if (t == NULL) {
		t = calloc(1, sizeof(*t));
		if (t == NULL)
			return NULL;
		pthread_mutex_lock(&lock);
		t->id = next_thread_id++;
		pthread_mutex_unlock(&lock);
		pthread_setspecific(stack_key, t);
	}
	return t;
}

static void put_string(const char *what, uint32_t p)
{
	if (p == 0)
		put(" %s=NULL", what);
	else
		put(" %s=\"%.120s\"", what, (const char *)(uintptr_t)p);
}

uint32_t cdm_trace_enter(uint32_t index, const uint32_t *regs)
{
	struct tstack *t = tstack_get();
	const struct wrapped *w = &wrapped[index];
	struct frame *f;

	if (t == NULL || t->depth == DEPTH) {
		pthread_mutex_lock(&lock);
		put("trace: %s from 0x%08x: calls nested %u deep, or no memory "
		    "for this thread's stack; stopping\n", w->name,
		    (unsigned int)regs[7], t ? t->depth : 0);
		pthread_mutex_unlock(&lock);
		abort();
	}
	f = &t->f[t->depth++];
	f->lr = regs[7];
	f->index = (uint16_t)index;
	f->quiet = false;

	pthread_mutex_lock(&lock);
	if (run.index == (int)index && run.tid == t->id && !run.open &&
	    run.pairs >= 3) {
		run.counted++;
		f->quiet = true;
		pthread_mutex_unlock(&lock);
		return w->addr;
	}
	if (run.index != (int)index || run.tid != t->id || run.open) {
		put_counted();
		run.pairs = 0;
	}
	run.index = (int)index;
	run.tid = t->id;
	run.open = true;
	put("%u %*s%s(0x%x, 0x%x, 0x%x, 0x%x) from 0x%08x", t->id,
	    (int)(t->depth - 1) * 2, "", w->name, (unsigned int)regs[0],
	    (unsigned int)regs[1], (unsigned int)regs[2],
	    (unsigned int)regs[3], (unsigned int)regs[7]);
	if (w->str_arg & 1)
		put_string("arg1", regs[0]);
	if (w->str_arg & 2)
		put_string("arg2", regs[1]);
	put("\n");
	pthread_mutex_unlock(&lock);
	return w->addr;
}

uint32_t cdm_trace_leave(uint32_t r0, uint32_t r1)
{
	struct tstack *t = pthread_getspecific(stack_key);
	struct frame *f = &t->f[--t->depth];
	const struct wrapped *w = &wrapped[f->index];

	if (f->quiet)
		return f->lr;
	pthread_mutex_lock(&lock);
	if (run.index == (int)f->index && run.tid == t->id && run.open) {
		run.open = false;
		run.pairs++;
	} else {
		put_counted();
		run.index = -1;
		run.pairs = 0;
	}
	if (r0 == 0xffffffffu)
		put("%u %*s%s returned 0x%x (r1 0x%x), errno %d\n", t->id,
		    (int)t->depth * 2, "", w->name, (unsigned int)r0,
		    (unsigned int)r1, glibc_shim_errno());
	else
		put("%u %*s%s returned 0x%x (r1 0x%x)\n", t->id,
		    (int)t->depth * 2, "", w->name, (unsigned int)r0,
		    (unsigned int)r1);
	pthread_mutex_unlock(&lock);
	return f->lr;
}

bool cdm_trace_start(const char *path)
{
	if (trace_fd >= 0)
		return true;
	if (pthread_key_create(&stack_key, free) != 0)
		return false;
	trace_fd = open(path, O_WRONLY | O_CREAT | O_TRUNC, 0666);
	if (trace_fd < 0)
		return false;
	put("trace: the calls the module makes into VitaSurf, each as it is "
	    "made and as it returns.\n"
	    "trace: a line is the thread's number in this trace, the call "
	    "(r0 to r3, whatever it takes) and the module's return address; "
	    "then what it returned in r0 and r1, and errno where r0 is -1.\n");
	return true;
}

uintptr_t cdm_trace_wrap(const char *name, uintptr_t addr)
{
	static const char *const never[] = {
		"setjmp", "_setjmp", "__setjmp", "sigsetjmp", "__sigsetjmp",
		"longjmp", "_longjmp", "siglongjmp", "__longjmp_chk", NULL
	};
	unsigned int i;
	uintptr_t r = addr;

	if (trace_fd < 0 || addr == 0)
		return addr;
	for (i = 0; never[i] != NULL; i++)
		if (strcmp(name, never[i]) == 0)
			return addr;
	pthread_mutex_lock(&lock);
	for (i = 0; i < nwrapped; i++)
		if (wrapped[i].addr == addr && strcmp(wrapped[i].name, name) == 0)
			break;
	if (i == nwrapped && nwrapped < THUNKS) {
		wrapped[i].name = name;
		wrapped[i].addr = (uint32_t)addr;
		wrapped[i].str_arg = string_args(name);
		nwrapped++;
	}
	if (i < nwrapped)
		r = (uintptr_t)(cdm_trace_thunks + 8 * i);
	else
		put("trace: no thunk left for %s; its calls are not traced\n",
		    name);
	pthread_mutex_unlock(&lock);
	return r;
}

#else

bool cdm_trace_start(const char *path)
{
	(void)path;
	return false;
}

uintptr_t cdm_trace_wrap(const char *name, uintptr_t addr)
{
	(void)name;
	return addr;
}

#endif
