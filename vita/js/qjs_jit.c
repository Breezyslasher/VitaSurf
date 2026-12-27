/*
 * Memory for the machine code QuickJS makes of hot functions (VitaSurf;
 * deps/libquickjs/quickjs-jit.h). Off unless Settings' "Machine code for
 * scripts" (the jit flag file) was on as the browser started.
 *
 * An application may run code from one kind of memory alone, a block from
 * sceKernelAllocMemBlockForVM, 16 MB at most. One is taken when the first
 * runtime asks and split between the runtimes there may be at once: the
 * window's, the one the page left is waiting to be freed with, and those
 * being freed. A runtime that finds none runs in the interpreter.
 */
#include <stdbool.h>
#include <stdint.h>
#include <stdlib.h>

#ifdef __vita__
#include <psp2/kernel/sysmem.h>
#endif

#include "quickjs.h"
#include "../platform/vita_platform.h"
#include "../vproc/vproc.h"
#include "qjs_jit.h"

#define JIT_SLOTS 4
/* Cloudflare's check on claude.ai had 12,400 functions made in 768 KB and
   10,100 of them let go of, to run in the interpreter until they were hot
   once more; tried smaller where the console has not that much to give */
#define JIT_SLOT_BYTES (2048 * 1024)
#define JIT_SLOT_BYTES_LEAST (768 * 1024)
/* calls and loop turns before a function is compiled */
#define JIT_THRESHOLD 400

#ifdef __vita__
static SceUID jit_block = -1;
static uint8_t *jit_base;
static bool jit_tried;
static size_t jit_slot = JIT_SLOT_BYTES;
static JSRuntime *jit_owner[JIT_SLOTS];

static void jit_sync(void *opaque, void *p, size_t size)
{
	(void)opaque;
	sceKernelSyncVMDomain(jit_block, p, size);
}

static bool jit_memory(void)
{
	void *base = NULL;
	int err;

	if (jit_tried) {
		return jit_base != NULL;
	}
	jit_tried = true;
	jit_block = sceKernelAllocMemBlockForVM("vitasurf-jit",
			(JIT_SLOTS * jit_slot + 0xfffff) & ~0xfffff);
	if (jit_block < 0) {
		jit_slot = JIT_SLOT_BYTES_LEAST;
		jit_block = sceKernelAllocMemBlockForVM("vitasurf-jit",
			(JIT_SLOTS * jit_slot + 0xfffff) & ~0xfffff);
	}
	if (jit_block < 0) {
		vita_log("jit: no memory for machine code (0x%08x)",
			 (unsigned int)jit_block);
		return false;
	}
	err = sceKernelGetMemBlockBase(jit_block, &base);
	if (err >= 0) {
		/* this thread, the only one that runs script here, may
		   write the block from now on */
		err = sceKernelOpenVMDomain();
	}
	if (err < 0) {
		vita_log("jit: the memory for machine code cannot be used "
			 "(0x%08x)", (unsigned int)err);
		sceKernelFreeMemBlock(jit_block);
		jit_block = -1;
		return false;
	}
	jit_base = base;
	vproc_maps_changed();
	vita_log("jit: hot script functions are made machine code, %d KB "
		 "for each of %d runtimes", (int) (jit_slot / 1024),
		 JIT_SLOTS);
	return true;
}
#endif

bool qjs_jit_attach(JSRuntime *rt)
{
#ifdef __vita__
	int i;

	if (rt == NULL || !vita_flag_saved(VITA_FLAG_JIT) ||
	    !jit_memory()) {
		return false;
	}
	for (i = 0; i < JIT_SLOTS; i++) {
		if (jit_owner[i] == NULL) {
			if (JS_SetJIT(rt, jit_base + i * jit_slot,
				      jit_slot, jit_sync, NULL,
				      JIT_THRESHOLD) != 0) {
				return false;
			}
			jit_owner[i] = rt;
			return true;
		}
	}
	vita_log("jit: every runtime's memory is taken; this one runs in "
		 "the interpreter");
#else
	(void)rt;
#endif
	return false;
}

void qjs_jit_detach(JSRuntime *rt)
{
#ifdef __vita__
	int i;

	for (i = 0; i < JIT_SLOTS; i++) {
		if (jit_owner[i] == rt) {
			jit_owner[i] = NULL;
		}
	}
#else
	(void)rt;
#endif
}
