/*
 * VitaSurf - NetSurf for the PS Vita
 *
 * This file is part of VitaSurf, licensed under the GNU GPL version 2.
 */

/**
 * \file
 * Write down where the program was when it faulted.
 *
 * The system's crash dump has it all, but someone has to fetch the dump, it
 * needs the build it came from, and none is saved while the error box of an
 * earlier crash is up. kubridge (github.com/bythos14/kubridge), a kernel
 * plugin the user may have installed, gives a fault to the program first:
 * its registers, and the return addresses found on the stack, go to
 * crash.txt, which the next start puts in the log. Then the fault is the
 * system's again, dump and error box as before. Without kubridge nothing is
 * registered, and nothing changes.
 *
 * What the handler does it does with the kernel's own calls: the C
 * library's locks may be held by what faulted.
 */

#include <stdarg.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include <psp2/io/fcntl.h>
#include <psp2/kernel/modulemgr.h>
#include <psp2/kernel/threadmgr.h>

#include "vita_platform.h"

#ifdef VITASURF_KUBRIDGE

/* kubridge.h's, which only a toolchain with the package has */
struct ku_context {
	uint32_t r[13];
	uint32_t sp, lr, pc;
	uint64_t vfp[32];
	uint32_t spsr, fpscr, fpexc, fsr, far, type;
};
typedef void (*ku_handler)(struct ku_context *);
int kuKernelRegisterExceptionHandler(uint32_t type, ku_handler handler,
				     ku_handler *old, void *opt);
void kuKernelReleaseExceptionHandler(uint32_t type);

/** the most return addresses written down */
#define CRASH_CALLS 48

static uintptr_t text_from, text_to;

/** Whether the four bytes before an address are a call, Thumb or ARM. */
static bool after_call(uintptr_t to)
{
	uintptr_t at = (to & ~(uintptr_t)1) - 4;

	if (to < text_from + 4 || to >= text_to) {
		return false;
	}
	if (to & 1) {
		const uint16_t *h = (const uint16_t *)at;

		/* BL and BLX with an offset, or BLX with a register in the
		 * last two bytes */
		return ((h[0] & 0xf800) == 0xf000 &&
			(h[1] & 0xc000) == 0xc000) ||
			(h[1] & 0xff87) == 0x4780;
	} else {
		uint32_t w = *(const uint32_t *)at;

		return (at & 3) == 0 && ((w & 0x0f000000) == 0x0b000000 ||
			(w & 0xfe000000) == 0xfa000000 ||
			(w & 0x0ffffff0) == 0x012fff30);
	}
}

static void put(SceUID f, const char *fmt, ...)
{
	char line[200];
	va_list ap;
	int n;

	va_start(ap, fmt);
	n = vsnprintf(line, sizeof(line), fmt, ap);
	va_end(ap);
	if (n > (int)sizeof(line) - 1) {
		n = (int)sizeof(line) - 1;
	}
	if (n > 0) {
		sceIoWrite(f, line, (SceSize)n);
	}
}

static void crash_handler(struct ku_context *c)
{
	static volatile int entered;
	static const char *const what[] = { "data abort", "prefetch abort",
					    "undefined instruction" };
	SceKernelThreadInfo info;
	const uint32_t *sp, *top;
	int i, n = 0;
	SceUID f;

	/* the fault is the system's from here on */
	for (i = 0; i < 3; i++) {
		kuKernelReleaseExceptionHandler((uint32_t)i);
	}
	if (entered++ != 0) {
		return;
	}
	f = sceIoOpen(VITASURF_CRASH_PATH,
		      SCE_O_WRONLY | SCE_O_CREAT | SCE_O_TRUNC, 0666);
	if (f < 0) {
		return;
	}
	memset(&info, 0, sizeof(info));
	info.size = sizeof(info);
	if (sceKernelGetThreadInfo(sceKernelGetThreadId(), &info) < 0) {
		info.stack = NULL;
	}
	put(f, "%s at %08x, called from %08x, reading or writing %08x "
	       "(status %x), in thread %.31s\n",
	    c->type < 3 ? what[c->type] : "a fault", (unsigned)c->pc,
	    (unsigned)c->lr, (unsigned)c->far, (unsigned)c->fsr,
	    info.stack != NULL ? info.name : "?");
	put(f, "text %08x to %08x; r0 %08x %08x %08x %08x %08x %08x %08x "
	       "%08x %08x %08x %08x %08x %08x sp %08x\n",
	    (unsigned)text_from, (unsigned)text_to, (unsigned)c->r[0],
	    (unsigned)c->r[1], (unsigned)c->r[2], (unsigned)c->r[3],
	    (unsigned)c->r[4], (unsigned)c->r[5], (unsigned)c->r[6],
	    (unsigned)c->r[7], (unsigned)c->r[8], (unsigned)c->r[9],
	    (unsigned)c->r[10], (unsigned)c->r[11], (unsigned)c->r[12],
	    (unsigned)c->sp);
	put(f, "calls:");
	if (info.stack != NULL && c->sp >= (uintptr_t)info.stack &&
	    c->sp < (uintptr_t)info.stack + (uintptr_t)info.stackSize) {
		sp = (const uint32_t *)(uintptr_t)(c->sp & ~3u);
		top = (const uint32_t *)((uintptr_t)info.stack +
				(uintptr_t)info.stackSize);
		put(f, " (%u KB of stack used)",
		    (unsigned)((uintptr_t)top - c->sp) / 1024);
		for (; sp < top && n < CRASH_CALLS; sp++) {
			if (after_call(*sp)) {
				put(f, " %08x", (unsigned)*sp);
				n++;
			}
		}
	}
	put(f, "\n");
	sceIoClose(f);
}

static void crash_register(void)
{
	SceKernelModuleInfo info;
	int i, r, done = 0;

	memset(&info, 0, sizeof(info));
	info.size = sizeof(info);
	if (sceKernelGetModuleInfo(sceKernelGetModuleIdByAddr(
			(void *)(uintptr_t)crash_handler), &info) < 0) {
		return;
	}
	text_from = (uintptr_t)info.segments[0].vaddr;
	text_to = text_from + info.segments[0].memsz;
	for (i = 0; i < 3; i++) {
		r = kuKernelRegisterExceptionHandler((uint32_t)i, crash_handler,
						     NULL, NULL);
		if (r >= 0) {
			done++;
		}
	}
	vita_log("crash: %s", done > 0 ?
		 "a fault is written down in crash.txt first (kubridge)" :
		 "no kubridge that gives faults, so only the system's dump "
		 "will say where one was");
}

/* exported interface documented in vita_platform.h */
void vita_crash_leave(void)
{
	int i;

	for (i = 0; i < 3; i++) {
		kuKernelReleaseExceptionHandler((uint32_t)i);
	}
	vita_log("crash: faults are the system's alone from here on");
}

#else

static void crash_register(void)
{
}

void vita_crash_leave(void)
{
}

#endif

/* exported interface documented in vita_platform.h */
void vita_crash_init(void)
{
	char text[2048], *line, *next;
	FILE *f = fopen(VITASURF_CRASH_PATH, "rb");

	if (f != NULL) {
		size_t n = fread(text, 1, sizeof(text) - 1, f);

		fclose(f);
		text[n] = '\0';
		remove(VITASURF_CRASH_PATH);
		for (line = text; line != NULL && *line != '\0'; line = next) {
			next = strchr(line, '\n');
			if (next != NULL) {
				*next++ = '\0';
			}
			vita_log("crash: the last run: %.900s", line);
		}
	}
	crash_register();
}
