/* A script that is stopped ends, whatever it catches and however little memory
 * is left to say so (VitaSurf): with none for the error, what was thrown was
 * null, a catch took it, and the browser was held for good. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "quickjs.h"

static int asked;

static int stop(JSRuntime *rt, void *pw)
{
	(void)rt;
	(void)pw;
	if (++asked > 1000) {
		/* it goes on for good */
		puts("FAIL not stopped");
		exit(1);
	}
	return asked > 20;
}

static const struct { const char *name, *js; size_t limit; } tests[] = {
	{ "memory to spare", "while(true){try{for(;;);}catch(e){}}", 0 },
	{ "none left", "var a=[],n=0;try{for(;;)a.push(new Uint8Array(4096))}"
	  "catch(e){}try{for(;;)a.push({x:n++})}catch(e){}"
	  "while(true){try{for(;;)n=n+1|0}catch(e){}}", 4 << 20 },
	{ "none left, in a for-of", "var a=[],n=0;"
	  "function* g(){for(;;){try{yield n++}finally{n=0}}}"
	  "try{for(;;)a.push(new Uint8Array(4096))}catch(e){}"
	  "try{for(;;)a.push({x:n++})}catch(e){}"
	  "while(true){try{for(var v of [1,2,3])for(;;);}catch(e){}}",
	  4 << 20 },
	{ "none left, in a finally", "var a=[],n=0;"
	  "try{for(;;)a.push({x:[n++]})}catch(e){}"
	  "while(true){try{try{for(;;);}finally{n=1}}catch(e){n=2}}",
	  4 << 20 },
};

int main(void)
{
	int bad = 0;
	size_t i;

	setvbuf(stdout, NULL, _IOLBF, 0);

	for (i = 0; i < sizeof(tests) / sizeof(tests[0]); i++) {
		JSRuntime *rt = JS_NewRuntime();
		JSContext *ctx = JS_NewContext(rt);
		JSValue v;
		bool ok;

		asked = 0;
		if (tests[i].limit != 0)
			JS_SetMemoryLimit(rt, tests[i].limit);
		JS_SetInterruptHandler(rt, stop, NULL);
		v = JS_Eval(ctx, tests[i].js, strlen(tests[i].js), "t",
				JS_EVAL_TYPE_GLOBAL);
		ok = JS_IsException(v) && asked < 40;
		printf("%s stopped with %s: asked %d times\n",
				ok ? "PASS" : "FAIL", tests[i].name, asked);
		bad |= !ok;
		/* and the next script runs as if nothing had been */
		JS_SetInterruptHandler(rt, NULL, NULL);
		JS_SetMemoryLimit(rt, (size_t)-1);
		JS_FreeValue(ctx, JS_GetException(ctx));
		v = JS_Eval(ctx, "try{null.x}catch(e){7}", 22, "t",
				JS_EVAL_TYPE_GLOBAL);
		if (JS_VALUE_GET_INT(v) != 7) {
			printf("FAIL a catch after it\n");
			bad = 1;
		}
		JS_FreeValue(ctx, v);
		JS_FreeContext(ctx);
		JS_FreeRuntime(rt);
	}
	return bad;
}
