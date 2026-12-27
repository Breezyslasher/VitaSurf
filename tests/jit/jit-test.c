/*
 * Run a script with QuickJS's machine code off or on (VitaSurf): run.sh
 * compares what each prints. For 32-bit ARM, under qemu-arm where the
 * machine is another.
 *
 * Usage: jit-test THRESHOLD FILE; a threshold of 0 is the interpreter alone.
 * JIT_ROOM is how many bytes of code there may be, for functions' code to be
 * let go of and made again.
 */
#define _GNU_SOURCE
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <time.h>

#include "quickjs.h"

static void jit_sync(void *opaque, void *p, size_t size)
{
	(void) opaque;
	__builtin___clear_cache((char *) p, (char *) p + size);
}

static JSValue print(JSContext *ctx, JSValueConst self, int argc,
		JSValueConst *argv)
{
	int i;

	(void) self;
	for (i = 0; i < argc; i++) {
		const char *s = JS_ToCString(ctx, argv[i]);

		if (s == NULL)
			return JS_EXCEPTION;
		printf("%s%s", i > 0 ? " " : "", s);
		JS_FreeCString(ctx, s);
	}
	putchar('\n');
	return JS_UNDEFINED;
}

static JSValue gc(JSContext *ctx, JSValueConst self, int argc,
		JSValueConst *argv)
{
	(void) self;
	(void) argc;
	(void) argv;
	JS_RunGC(JS_GetRuntime(ctx));
	return JS_UNDEFINED;
}

int main(int argc, char **argv)
{
	int threshold = argc > 2 ? atoi(argv[1]) : 0, ret = 0;
	size_t room = getenv("JIT_ROOM") != NULL ?
			(size_t) atoi(getenv("JIT_ROOM")) : 768 * 1024;
	JSRuntime *rt = JS_NewRuntime();
	JSContext *ctx = JS_NewContext(rt), *job;
	JSJitStats st;
	JSValue v, global;
	void *mem = NULL;
	struct timespec t0, t1;
	char *text;
	long size;
	FILE *f;

	if (argc < 3 || (f = fopen(argv[2], "rb")) == NULL) {
		fprintf(stderr, "usage: jit-test THRESHOLD FILE\n");
		return 2;
	}
	fseek(f, 0, SEEK_END);
	size = ftell(f);
	rewind(f);
	text = malloc((size_t) size + 1);
	if (text == NULL || fread(text, 1, (size_t) size, f) != (size_t) size)
		return 2;
	text[size] = '\0';
	fclose(f);

	if (threshold > 0) {
		mem = mmap(NULL, room, PROT_READ | PROT_WRITE | PROT_EXEC,
				MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
		if (mem == MAP_FAILED || JS_SetJIT(rt, mem, room, jit_sync,
				NULL, threshold) != 0) {
			fprintf(stderr, "no machine code here\n");
			return 3;
		}
	}
	global = JS_GetGlobalObject(ctx);
	JS_SetPropertyStr(ctx, global, "print",
			JS_NewCFunction(ctx, print, "print", 1));
	JS_SetPropertyStr(ctx, global, "gc",
			JS_NewCFunction(ctx, gc, "gc", 0));
	JS_FreeValue(ctx, global);

	clock_gettime(CLOCK_MONOTONIC, &t0);
	v = JS_Eval(ctx, text, (size_t) size, argv[2], JS_EVAL_TYPE_GLOBAL);
	if (JS_IsException(v)) {
		JSValue e = JS_GetException(ctx);
		const char *s = JS_ToCString(ctx, e);

		printf("threw %s\n", s != NULL ? s : "?");
		JS_FreeCString(ctx, s);
		JS_FreeValue(ctx, e);
		ret = 1;
	}
	JS_FreeValue(ctx, v);
	while (JS_ExecutePendingJob(rt, &job) > 0)
		;
	clock_gettime(CLOCK_MONOTONIC, &t1);
	fprintf(stderr, "%s, %d: %ld ms", argv[2], threshold,
			(long) (t1.tv_sec - t0.tv_sec) * 1000 +
			(t1.tv_nsec - t0.tv_nsec) / 1000000);
	if (JS_GetJITStats(rt, &st))
		fprintf(stderr, ", %u made, %u left, %u entered, %u guards, "
				"%u evicted, %u of them made again",
				st.compiled, st.refused,
				st.entered, st.guards, st.evicted, st.again);
	fputc('\n', stderr);
	JS_FreeContext(ctx);
	JS_FreeRuntime(rt);
	if (mem != NULL)
		munmap(mem, room);
	free(text);
	return ret;
}
