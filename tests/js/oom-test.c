/* Scripts run with the memory running out at every point in turn (VitaSurf):
 * an allocation that fails throws, or gives an error without its stack, and
 * frees nothing twice. Booking.com, out of memory, ended the browser where a
 * page's own Error.prepareStackTrace was being told of an error. Built with
 * AddressSanitizer by run.sh, which says what was freed.
 *
 * oom-test [first last]: only those of the scripts below. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "quickjs.h"

/* by how much more memory each run has than the one before, and how many must
 * go well in a row for the memory to be enough */
#define STEP 16
#define ENOUGH 64

static const struct { const char *name, *js; } tests[] = {
	{ "errors told to prepareStackTrace",
	  "Error.prepareStackTrace=(e,s)=>s.map(c=>c.getFunctionName()+"
	  "c.getFileName()+c.getLineNumber());"
	  "function f(n){if(n)return f(n-1);return new Error('x').stack}"
	  "for(let i=0;i<4;i++){f(6);try{null.x}catch(e){e.stack}"
	  "try{JSON.parse('{')}catch(e){e.stack}}" },
	{ "errors",
	  "function f(n){if(n)return f(n-1);return new Error('x',{cause:1})}"
	  "for(let i=0;i<4;i++){f(6).stack;try{null.x}catch(e){}"
	  "try{undefined_name}catch(e){}try{new RegExp('(')}catch(e){}"
	  "new AggregateError([1,2],'m');Error.captureStackTrace&&"
	  "Error.captureStackTrace({},f)}" },
	{ "classes",
	  "for(let i=0;i<6;i++){class A{#p=1;static s=2;get g(){return this.#p}"
	  "static{this.t=1}#m(){return 1}m(){return this.#m()}}"
	  "class B extends A{constructor(){super();this.z=[...'abc']}}"
	  "new B().m();new B().g}" },
	{ "generators and async",
	  "function* g(){try{yield* [1,2,3]}finally{}}"
	  "async function a(x){for await(const y of g())x+=y;return x}"
	  "for(let i=0;i<5;i++){[...g()];a(i).then(x=>x,e=>e);"
	  "Promise.all([a(1),2]).catch(()=>1)}" },
	{ "collections",
	  "for(let i=0;i<5;i++){const m=new Map([[1,{}],['b',[]]]);"
	  "const s=new Set(m.keys());new WeakMap([[m,s]]);"
	  "s.union&&s.union(new Set([9]));Object.groupBy([1,2,3],x=>x%2);"
	  "[...m.entries()].sort();m.size}" },
	{ "strings",
	  "for(let i=0;i<5;i++){let t='';for(let j=0;j<30;j++)t+=j+'é';"
	  "t.replace(/(\\d+)/g,(a,b)=>b*2).split('é').join('-').padEnd(200);"
	  "t.match(/\\d(?<n>.)/).groups.n;[...t.matchAll(/(\\d)/g)];"
	  "`${t}${i}`.normalize('NFD').toUpperCase();encodeURIComponent(t)}" },
	{ "JSON",
	  "const o={a:[1,2,{b:'c',d:null}],e:{f:1.5,'g h':'\\u20ac'}};"
	  "for(let i=0;i<8;i++){const t=JSON.stringify(o,null,2);"
	  "JSON.parse(t,(k,v)=>v);JSON.stringify(JSON.parse(t),['a'])}" },
	{ "proxies and properties",
	  "for(let i=0;i<6;i++){const p=new Proxy({a:1},{ownKeys:t=>['a','b'],"
	  "getOwnPropertyDescriptor:()=>({value:1,configurable:true,"
	  "enumerable:true}),get:(t,k)=>k});({...p});Object.entries(p);"
	  "const o={};for(let j=0;j<20;j++)o['k'+j]=j;delete o.k3;"
	  "Object.freeze(o);Object.defineProperties({},{x:{get(){return 1}},"
	  "y:{value:2}});Reflect.ownKeys(o)}" },
	{ "arrays and buffers",
	  "for(let i=0;i<6;i++){const a=Array.from({length:30},(x,j)=>j);"
	  "a.splice(3,4,'x','y');a.flatMap(x=>[x,x]).toSorted();a.with(1,2);"
	  "new Uint8Array(a).buffer.slice(2);new Float32Array([1,2]).map(x=>x);"
	  "a.concat([1],[[2]]).copyWithin(1,3)}" },
	{ "code made from text",
	  "for(let i=0;i<5;i++){new Function('a','b','return a+b+'+i)(1,2);"
	  "(0,eval)('var q'+i+'=function(x){const {a,...r}={a:1,b:2};"
	  "label:for(const k in r){switch(k){case 1:break;default:"
	  "continue label}}return (()=>r)()};q'+i+'()');"
	  "try{eval('let 3x')}catch(e){}}" },
	{ "big integers and dates",
	  "for(let i=1;i<8;i++){(2n**300n*BigInt(i)).toString();"
	  "BigInt.asUintN(64,-5n);new Date(i*1e11).toISOString();"
	  "(1234.5678*i).toFixed(3);(i/3).toString(7)}" },
};

static void run(size_t i, size_t room, int *thrown)
{
	JSRuntime *rt = JS_NewRuntime();
	JSContext *ctx = JS_NewContext(rt);
	JSMemoryUsage use;
	JSContext *c2;
	JSValue v;
	int n;

	JS_ComputeMemoryUsage(rt, &use);
	if (room != 0)
		JS_SetMemoryLimit(rt, (size_t) use.malloc_size + room);
	v = JS_Eval(ctx, tests[i].js, strlen(tests[i].js), "t",
			JS_EVAL_TYPE_GLOBAL);
	*thrown = JS_IsException(v);
	JS_FreeValue(ctx, v);
	for (n = 0; n < 500 && JS_ExecutePendingJob(rt, &c2) != 0; n++)
		;
	JS_SetMemoryLimit(rt, (size_t) -1);
	JS_FreeValue(ctx, JS_GetException(ctx));
	/* the next script runs as if nothing had been */
	v = JS_Eval(ctx, "delete Error.prepareStackTrace;"
			"try{null.x}catch(e){e.stack.length>0?7:8}", 72, "t",
			JS_EVAL_TYPE_GLOBAL);
	if (JS_VALUE_GET_TAG(v) != JS_TAG_INT || JS_VALUE_GET_INT(v) != 7) {
		printf("FAIL %s: a script after it, %u more bytes\n",
				tests[i].name, (unsigned) room);
		exit(1);
	}
	JS_FreeValue(ctx, v);
	JS_FreeContext(ctx);
	JS_FreeRuntime(rt);
}

int main(int argc, char **argv)
{
	size_t i, n = sizeof(tests) / sizeof(tests[0]);
	size_t from = argc > 2 ? (size_t) atoi(argv[1]) : 0;
	size_t to = argc > 2 ? (size_t) atoi(argv[2]) : n - 1;

	setvbuf(stdout, NULL, _IOLBF, 0);
	for (i = from; i <= to && i < n; i++) {
		int k, thrown, failed = 0, well = 0;

		run(i, 0, &thrown);
		if (thrown) {
			printf("FAIL %s does not run\n", tests[i].name);
			return 1;
		}
		for (k = 1; well < ENOUGH; k++) {
			run(i, (size_t) k * STEP, &thrown);
			failed += thrown;
			well = thrown ? 0 : well + 1;
		}
		printf("%s %s: memory ran out in %d of %d runs\n",
				failed > 20 ? "PASS" : "FAIL", tests[i].name,
				failed, k - 1);
	}
	return 0;
}
