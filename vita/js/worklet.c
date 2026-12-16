/*
 * Copyright 2026 VitaSurf contributors
 *
 * This file is part of VitaSurf, a port of NetSurf, http://www.netsurf-browser.org/
 *
 * VitaSurf is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation; version 2 of the License.
 */

/**
 * \file
 * AudioWorklet (VitaSurf). Each context's AudioWorkletGlobalScope is a
 * QuickJS runtime of its own, as Chrome's is a worklet thread's: its
 * processors run in the render thread's quanta (vita/media/webaudio.c's
 * hooks, under the context's lock), and the page's thread enters it
 * only with that lock held, to evaluate a module or make a processor.
 * Messages between a node's port and its processor's are written with
 * QuickJS's serialiser and read in the other runtime, a SharedArrayBuffer
 * going by reference: every runtime here allocates them through the
 * same counted blocks (wk_sab_functions).
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "quickjs.h"
#include "webaudio.h"
#include "media_sys.h"
#include "worklet.h"
#include "vita_platform.h"

#define WK_STACK (256 * 1024)
#define WK_JOBS 64

/* --- shared array buffers -------------------------------------------- */

struct sab_hdr {
	int refs;
	int pad;		/* 8 bytes, so the data stays aligned */
};

static void *sab_alloc(void *opaque, size_t size)
{
	struct sab_hdr *h = calloc(1, sizeof(*h) + size);

	(void)opaque;
	if (h == NULL) {
		return NULL;
	}
	h->refs = 1;
	return h + 1;
}

static void sab_free(void *opaque, void *ptr)
{
	struct sab_hdr *h = (struct sab_hdr *)ptr - 1;

	(void)opaque;
	if (__atomic_sub_fetch(&h->refs, 1, __ATOMIC_ACQ_REL) == 0) {
		free(h);
	}
}

static void sab_dup(void *opaque, void *ptr)
{
	struct sab_hdr *h = (struct sab_hdr *)ptr - 1;

	(void)opaque;
	__atomic_add_fetch(&h->refs, 1, __ATOMIC_ACQ_REL);
}

static const JSSharedArrayBufferFunctions sab_functions = {
	sab_alloc, sab_free, sab_dup, NULL
};

const JSSharedArrayBufferFunctions *wk_sab_functions(void)
{
	return &sab_functions;
}

/* --- messages ------------------------------------------------------- */

struct wk_msg {
	struct wk_msg *next;
	int port;
	int kind;		/* 0 a message, 1 a processor's error */
	uint8_t *data;
	size_t len;
	void **sab;		/* the shared buffers it holds, held */
	int n_sab;
	char *text;
};

static void msg_free(struct wk_msg *m)
{
	int i;

	for (i = 0; i < m->n_sab; i++) {
		sab_free(NULL, m->sab[i]);
	}
	free(m->sab);
	free(m->data);
	free(m->text);
	free(m);
}

/* a value of ctx's written for another runtime */
static struct wk_msg *msg_write(JSContext *ctx, JSValueConst v, int port)
{
	struct wk_msg *m = calloc(1, sizeof(*m));
	JSSABTab tab = { NULL, 0 };
	uint8_t *buf;
	size_t len = 0;
	int i;

	if (m == NULL) {
		JS_ThrowOutOfMemory(ctx);
		return NULL;
	}
	buf = JS_WriteObject2(ctx, &len, v,
			      JS_WRITE_OBJ_SAB | JS_WRITE_OBJ_REFERENCE, &tab);
	if (buf == NULL) {
		free(m);
		return NULL;
	}
	m->data = malloc(len > 0 ? len : 1);
	if (m->data == NULL || (tab.len > 0 &&
	    (m->sab = malloc((size_t)tab.len * sizeof(void *))) == NULL)) {
		free(m->data);
		free(m);
		js_free(ctx, buf);
		js_free(ctx, tab.tab);
		JS_ThrowOutOfMemory(ctx);
		return NULL;
	}
	memcpy(m->data, buf, len);
	m->len = len;
	for (i = 0; i < (int)tab.len; i++) {
		m->sab[i] = tab.tab[i];
		sab_dup(NULL, tab.tab[i]);
	}
	m->n_sab = (int)tab.len;
	m->port = port;
	js_free(ctx, buf);
	js_free(ctx, tab.tab);
	return m;
}

static JSValue msg_read(JSContext *ctx, const struct wk_msg *m)
{
	return JS_ReadObject(ctx, m->data, m->len,
			     JS_READ_OBJ_SAB | JS_READ_OBJ_REFERENCE);
}

/* --- the scope ------------------------------------------------------- */

struct wk_module {
	struct wk_module *next;
	char *url;
	char *src;
	size_t len;
};

struct wk_link {
	struct wk_link *next;
	char *base, *spec, *url;
};

struct wk_proc {
	struct wk_proc *next;
	struct wk_scope *s;
	int node;
	JSValue obj;
	bool errored;
	/* the arrays process() is handed, kept while their shapes hold */
	int n_in, n_out, n_p;
	int in_ch[WA_MAX_CHANNELS], out_ch[WA_MAX_CHANNELS];
	JSValue inputs, outputs, params;
	float *in_store, *out_store, *p_store;
	JSValue *p_one, *p_all;	/* each parameter's views, 1 and 128 */
	JSAtom *p_name;
	int n_names;
	int *p_len_was;
};

struct wk_scope {
	struct wa_ctx *c;
	JSRuntime *rt;
	JSContext *ctx;
	JSValue clock, deliver, construct, take_reg, report;
	JSAtom process_atom;
	media_mutex qlock;
	struct wk_msg *in_head, *in_tail, *out_head, *out_tail;
	struct wk_proc *procs;
	struct wk_module *modules;
	struct wk_link *links;
	float rate;
	unsigned calls, errors;
};

static const char *worklet_src;
static size_t worklet_len;

void wk_set_source(const char *src, size_t len)
{
	worklet_src = src;
	worklet_len = len;
}

static void queue_push(struct wk_scope *s, bool to_main, struct wk_msg *m)
{
	media_lock(&s->qlock);
	if (to_main) {
		if (s->out_tail) s->out_tail->next = m; else s->out_head = m;
		s->out_tail = m;
	} else {
		if (s->in_tail) s->in_tail->next = m; else s->in_head = m;
		s->in_tail = m;
	}
	media_unlock(&s->qlock);
}

static struct wk_msg *queue_pop(struct wk_scope *s, bool to_main)
{
	struct wk_msg *m;

	media_lock(&s->qlock);
	if (to_main) {
		m = s->out_head;
		if (m != NULL) {
			s->out_head = m->next;
			if (s->out_head == NULL) s->out_tail = NULL;
		}
	} else {
		m = s->in_head;
		if (m != NULL) {
			s->in_head = m->next;
			if (s->in_head == NULL) s->in_tail = NULL;
		}
	}
	media_unlock(&s->qlock);
	if (m != NULL) {
		m->next = NULL;
	}
	return m;
}

static char *exception_text(JSContext *ctx)
{
	JSValue e = JS_GetException(ctx);
	const char *str = JS_ToCString(ctx, e);
	char *out = strdup(str != NULL ? str : "an error");

	if (str != NULL) {
		JS_FreeCString(ctx, str);
	}
	if (JS_IsError(e)) {
		JSValue st = JS_GetPropertyStr(ctx, e, "stack");
		const char *ss = JS_IsString(st) ? JS_ToCString(ctx, st) : NULL;

		if (ss != NULL && out != NULL) {
			char *both = malloc(strlen(out) + strlen(ss) + 4);

			if (both != NULL) {
				sprintf(both, "%s | %s", out, ss);
				free(out);
				out = both;
			}
			JS_FreeCString(ctx, ss);
		}
		JS_FreeValue(ctx, st);
	}
	JS_FreeValue(ctx, e);
	return out;
}

static void run_jobs(struct wk_scope *s)
{
	JSContext *jc;
	int i;

	for (i = 0; i < WK_JOBS && JS_IsJobPending(s->rt); i++) {
		if (JS_ExecutePendingJob(s->rt, &jc) < 0) {
			char *t = exception_text(jc);

			vita_log("worklet: a promise job threw %.300s",
				 t ? t : "");
			free(t);
		}
	}
}

/* __wkPost(port, value): to the node's port, on the page */
static JSValue wk_native_post(JSContext *ctx, JSValueConst this_val,
			      int argc, JSValueConst *argv)
{
	struct wk_scope *s = JS_GetContextOpaque(ctx);
	struct wk_msg *m;
	int32_t port = 0;

	(void)this_val;
	if (s == NULL || argc < 2 || JS_ToInt32(ctx, &port, argv[0]) != 0) {
		return JS_UNDEFINED;
	}
	m = msg_write(ctx, argv[1], port);
	if (m == NULL) {
		JS_FreeValue(ctx, JS_GetException(ctx));
		return JS_Throw(ctx, JS_NewError(ctx));
	}
	queue_push(s, true, m);
	return JS_UNDEFINED;
}

/* __wkLog(level, text) */
static JSValue wk_native_log(JSContext *ctx, JSValueConst this_val,
			     int argc, JSValueConst *argv)
{
	const char *t;
	int32_t level = 0;

	(void)this_val;
	if (argc < 2) {
		return JS_UNDEFINED;
	}
	JS_ToInt32(ctx, &level, argv[0]);
	t = JS_ToCString(ctx, argv[1]);
	if (t != NULL) {
		vita_log("worklet%s: %.400s", level == 2 ? " error" :
			 (level == 1 ? " warning" : ""), t);
		JS_FreeCString(ctx, t);
	}
	return JS_UNDEFINED;
}

/* the modules addModule handed over, by what their specifiers name */
static char *wk_normalize(JSContext *ctx, const char *base, const char *name,
			  void *opaque)
{
	struct wk_scope *s = opaque;
	struct wk_link *l;

	for (l = s->links; l != NULL; l = l->next) {
		if (strcmp(l->base, base) == 0 && strcmp(l->spec, name) == 0) {
			return js_strdup(ctx, l->url);
		}
	}
	return js_strdup(ctx, name);
}

static JSModuleDef *wk_load(JSContext *ctx, const char *name, void *opaque)
{
	struct wk_scope *s = opaque;
	struct wk_module *m;
	JSValue fn;
	JSModuleDef *def;

	for (m = s->modules; m != NULL; m = m->next) {
		if (strcmp(m->url, name) == 0) {
			break;
		}
	}
	if (m == NULL) {
		JS_ThrowReferenceError(ctx, "could not load module '%s'", name);
		return NULL;
	}
	fn = JS_Eval(ctx, m->src, m->len, m->url,
		     JS_EVAL_TYPE_MODULE | JS_EVAL_FLAG_COMPILE_ONLY);
	if (JS_IsException(fn)) {
		return NULL;
	}
	def = JS_VALUE_GET_PTR(fn);
	JS_FreeValue(ctx, fn);
	return def;
}

static JSValue get_fn(JSContext *ctx, JSValueConst global, const char *name)
{
	JSValue v = JS_GetPropertyStr(ctx, global, name);
	JSAtom a = JS_NewAtom(ctx, name);

	JS_DeleteProperty(ctx, global, a, 0);
	JS_FreeAtom(ctx, a);
	return v;
}

static void proc_free(struct wk_proc *p);

/* --- the render thread's hooks ---------------------------------------- */

/* what the page posted, to the processors' ports */
static void deliver_in(struct wk_scope *s)
{
	struct wk_msg *m;
	JSValue args[2], r;

	while ((m = queue_pop(s, false)) != NULL) {
		JSValue v = msg_read(s->ctx, m);

		if (JS_IsException(v)) {
			JS_FreeValue(s->ctx, JS_GetException(s->ctx));
		} else {
			args[0] = JS_NewInt32(s->ctx, m->port);
			args[1] = v;
			r = JS_Call(s->ctx, s->deliver, JS_UNDEFINED, 2, args);
			if (JS_IsException(r)) {
				JS_FreeValue(s->ctx, JS_GetException(s->ctx));
			}
			JS_FreeValue(s->ctx, r);
			JS_FreeValue(s->ctx, v);
		}
		msg_free(m);
	}
}

static void hook_begin(void *scope, uint64_t frame, double time)
{
	struct wk_scope *s = scope;
	JSValue args[2], r;

	JS_UpdateStackTop(s->rt);
	args[0] = JS_NewFloat64(s->ctx, (double)frame);
	args[1] = JS_NewFloat64(s->ctx, time);
	r = JS_Call(s->ctx, s->clock, JS_UNDEFINED, 2, args);
	JS_FreeValue(s->ctx, r);
	deliver_in(s);
}

static void hook_end(void *scope)
{
	run_jobs(scope);
}

static void proc_arrays_free(struct wk_proc *p)
{
	JSContext *ctx = p->s->ctx;
	int i;

	JS_FreeValue(ctx, p->inputs);
	JS_FreeValue(ctx, p->outputs);
	JS_FreeValue(ctx, p->params);
	p->inputs = p->outputs = p->params = JS_UNDEFINED;
	for (i = 0; i < p->n_p; i++) {
		if (p->p_one != NULL) JS_FreeValue(ctx, p->p_one[i]);
		if (p->p_all != NULL) JS_FreeValue(ctx, p->p_all[i]);
	}
	free(p->p_one);
	free(p->p_all);
	free(p->p_len_was);
	p->p_one = p->p_all = NULL;
	p->p_len_was = NULL;
	free(p->in_store);
	free(p->out_store);
	free(p->p_store);
	p->in_store = p->out_store = p->p_store = NULL;
}

/* a Float32Array over n floats at f, which the proc owns */
static JSValue f32_over(JSContext *ctx, float *f, int n)
{
	JSValue ab = JS_NewArrayBuffer(ctx, (uint8_t *)f,
				       (size_t)n * sizeof(float), NULL, NULL,
				       false);
	JSValue args[3], ta;

	if (JS_IsException(ab)) {
		return ab;
	}
	/* all three: QuickJS's constructor reads the offset and length
	 * whatever argc says */
	args[0] = ab;
	args[1] = JS_NewInt32(ctx, 0);
	args[2] = JS_NewInt32(ctx, n);
	ta = JS_NewTypedArray(ctx, 3, args, JS_TYPED_ARRAY_FLOAT32);
	JS_FreeValue(ctx, ab);
	return ta;
}

static JSValue bus_list(JSContext *ctx, float *store, const int *ch, int n)
{
	JSValue outer = JS_NewArray(ctx);
	int i, k, at = 0;

	for (i = 0; i < n; i++) {
		JSValue inner = JS_NewArray(ctx);

		for (k = 0; k < ch[i]; k++) {
			JS_SetPropertyUint32(ctx, inner, (uint32_t)k,
				f32_over(ctx, store + (size_t)at * WA_QUANTUM,
					 WA_QUANTUM));
			at++;
		}
		JS_FreezeObject(ctx, inner);
		JS_SetPropertyUint32(ctx, outer, (uint32_t)i, inner);
	}
	JS_FreezeObject(ctx, outer);
	return outer;
}

/* (re)make the arrays for the shapes this quantum has */
static bool proc_shape(struct wk_proc *p, const struct wa_worklet_io *io)
{
	JSContext *ctx = p->s->ctx;
	int i, nin = 0, nout = 0;
	bool same = p->in_store != NULL && io->n_in == p->n_in &&
		io->n_out == p->n_out && io->n_params == p->n_p;

	for (i = 0; same && i < io->n_in; i++) {
		same = io->in_ch[i] == p->in_ch[i];
	}
	for (i = 0; same && i < io->n_out; i++) {
		same = io->out_ch[i] == p->out_ch[i];
	}
	if (same) {
		return true;
	}
	proc_arrays_free(p);
	p->n_in = io->n_in;
	p->n_out = io->n_out;
	p->n_p = io->n_params;
	for (i = 0; i < io->n_in; i++) {
		p->in_ch[i] = io->in_ch[i];
		nin += io->in_ch[i];
	}
	for (i = 0; i < io->n_out; i++) {
		p->out_ch[i] = io->out_ch[i];
		nout += io->out_ch[i];
	}
	p->in_store = calloc((size_t)(nin > 0 ? nin : 1) * WA_QUANTUM,
			     sizeof(float));
	p->out_store = calloc((size_t)(nout > 0 ? nout : 1) * WA_QUANTUM,
			      sizeof(float));
	p->p_store = calloc((size_t)(p->n_p > 0 ? p->n_p : 1) * WA_QUANTUM,
			    sizeof(float));
	p->p_one = calloc((size_t)(p->n_p > 0 ? p->n_p : 1), sizeof(JSValue));
	p->p_all = calloc((size_t)(p->n_p > 0 ? p->n_p : 1), sizeof(JSValue));
	p->p_len_was = calloc((size_t)(p->n_p > 0 ? p->n_p : 1), sizeof(int));
	if (p->in_store == NULL || p->out_store == NULL || p->p_store == NULL ||
	    p->p_one == NULL || p->p_all == NULL || p->p_len_was == NULL) {
		p->n_p = 0;
		proc_arrays_free(p);
		return false;
	}
	p->inputs = bus_list(ctx, p->in_store, p->in_ch, p->n_in);
	p->outputs = bus_list(ctx, p->out_store, p->out_ch, p->n_out);
	p->params = JS_NewObjectProto(ctx, JS_NULL);
	for (i = 0; i < p->n_p; i++) {
		float *at = p->p_store + (size_t)i * WA_QUANTUM;

		p->p_one[i] = f32_over(ctx, at, 1);
		p->p_all[i] = f32_over(ctx, at, WA_QUANTUM);
		p->p_len_was[i] = 0;
	}
	return true;
}

static void proc_error(struct wk_proc *p)
{
	struct wk_scope *s = p->s;
	struct wk_msg *m = calloc(1, sizeof(*m));
	char *t = exception_text(s->ctx);

	p->errored = true;
	s->errors++;
	vita_log("worklet: a processor threw %.300s", t ? t : "");
	if (m == NULL) {
		free(t);
		return;
	}
	m->port = p->node;
	m->kind = 1;
	m->text = t;
	queue_push(s, true, m);
}

static bool hook_process(void *scope, void *proc,
			 const struct wa_worklet_io *io)
{
	struct wk_scope *s = scope;
	struct wk_proc *p = proc;
	JSContext *ctx = s->ctx;
	JSValue fn, args[3], r;
	int i, at;
	bool keep;

	if (p->errored || !proc_shape(p, io)) {
		return false;
	}
	for (i = 0, at = 0; i < io->n_in; i++) {
		int k;

		for (k = 0; k < io->in_ch[i]; k++, at++) {
			memcpy(p->in_store + (size_t)at * WA_QUANTUM, io->in[at],
			       WA_QUANTUM * sizeof(float));
		}
	}
	for (i = 0, at = 0; i < io->n_out; i++) {
		at += io->out_ch[i];
	}
	memset(p->out_store, 0, (size_t)(at > 0 ? at : 1) * WA_QUANTUM *
	       sizeof(float));
	for (i = 0; i < io->n_params; i++) {
		int len = io->param_len[i];

		memcpy(p->p_store + (size_t)i * WA_QUANTUM, io->param[i],
		       (size_t)len * sizeof(float));
		if (len != p->p_len_was[i] && p->p_name != NULL) {
			JS_SetProperty(ctx, p->params, p->p_name[i],
				       JS_DupValue(ctx, len == 1 ? p->p_one[i] :
						   p->p_all[i]));
			p->p_len_was[i] = len;
		}
	}
	/* process is looked up at every call, as the specification has it */
	fn = JS_GetProperty(ctx, p->obj, s->process_atom);
	if (!JS_IsFunction(ctx, fn)) {
		JS_FreeValue(ctx, fn);
		JS_ThrowTypeError(ctx, "the processor has no process method");
		proc_error(p);
		return false;
	}
	args[0] = p->inputs;
	args[1] = p->outputs;
	args[2] = p->params;
	r = JS_Call(ctx, fn, p->obj, 3, args);
	JS_FreeValue(ctx, fn);
	s->calls++;
	if (JS_IsException(r)) {
		proc_error(p);
		return false;
	}
	keep = JS_ToBool(ctx, r);
	JS_FreeValue(ctx, r);
	for (i = 0, at = 0; i < io->n_out; i++) {
		int k;

		for (k = 0; k < io->out_ch[i]; k++, at++) {
			memcpy(io->out[at], p->out_store + (size_t)at * WA_QUANTUM,
			       WA_QUANTUM * sizeof(float));
		}
	}
	return keep;
}

static const struct wa_worklet_hooks hooks = {
	hook_begin, hook_process, hook_end
};

/* --- the page's thread ------------------------------------------------- */

struct wk_scope *wk_scope_new(struct wa_ctx *c, float rate)
{
	struct wk_scope *s;
	JSValue global, r;

	if (worklet_src == NULL) {
		return NULL;
	}
	s = calloc(1, sizeof(*s));
	if (s == NULL) {
		return NULL;
	}
	s->c = c;
	s->rate = rate;
	s->rt = JS_NewRuntime();
	if (s->rt == NULL) {
		free(s);
		return NULL;
	}
	JS_SetMaxStackSize(s->rt, WK_STACK);
	JS_SetSharedArrayBufferFunctions(s->rt, &sab_functions);
	JS_SetModuleLoaderFunc(s->rt, wk_normalize, wk_load, s);
	s->ctx = JS_NewContext(s->rt);
	if (s->ctx == NULL) {
		JS_FreeRuntime(s->rt);
		free(s);
		return NULL;
	}
	JS_SetContextOpaque(s->ctx, s);
	media_mutex_init(&s->qlock, "vitasurf_wkq");
	global = JS_GetGlobalObject(s->ctx);
	JS_SetPropertyStr(s->ctx, global, "__wkPost",
			  JS_NewCFunction(s->ctx, wk_native_post, "postMessage", 2));
	JS_SetPropertyStr(s->ctx, global, "__wkLog",
			  JS_NewCFunction(s->ctx, wk_native_log, "log", 2));
	JS_SetPropertyStr(s->ctx, global, "__wkRate",
			  JS_NewFloat64(s->ctx, rate));
	r = JS_Eval(s->ctx, worklet_src, worklet_len,
		    "<audio-worklet-scope>", JS_EVAL_TYPE_GLOBAL);
	if (JS_IsException(r)) {
		char *t = exception_text(s->ctx);

		vita_log("worklet: its scope would not start: %.300s",
			 t ? t : "");
		free(t);
	}
	JS_FreeValue(s->ctx, r);
	s->clock = get_fn(s->ctx, global, "__wkClock");
	s->deliver = get_fn(s->ctx, global, "__wkDeliver");
	s->construct = get_fn(s->ctx, global, "__wkConstruct");
	s->take_reg = get_fn(s->ctx, global, "__wkTakeRegistered");
	s->report = get_fn(s->ctx, global, "__wkReport");
	s->process_atom = JS_NewAtom(s->ctx, "process");
	JS_FreeValue(s->ctx, global);
	wa_set_worklet(c, &hooks, s);
	return s;
}

static void proc_free(struct wk_proc *p)
{
	int i;

	proc_arrays_free(p);
	if (p->p_name != NULL) {
		for (i = 0; i < p->n_names; i++) {
			JS_FreeAtom(p->s->ctx, p->p_name[i]);
		}
		free(p->p_name);
	}
	JS_FreeValue(p->s->ctx, p->obj);
	free(p);
}

void wk_scope_free(struct wk_scope *s)
{
	struct wk_msg *m;

	if (s == NULL) {
		return;
	}
	/* the render thread stops calling it before it goes */
	wa_set_worklet(s->c, NULL, NULL);
	wa_ctx_lock(s->c);
	JS_UpdateStackTop(s->rt);
	while (s->procs != NULL) {
		struct wk_proc *p = s->procs;

		s->procs = p->next;
		proc_free(p);
	}
	JS_FreeValue(s->ctx, s->clock);
	JS_FreeValue(s->ctx, s->deliver);
	JS_FreeValue(s->ctx, s->construct);
	JS_FreeValue(s->ctx, s->take_reg);
	JS_FreeValue(s->ctx, s->report);
	JS_FreeAtom(s->ctx, s->process_atom);
	JS_FreeContext(s->ctx);
	JS_FreeRuntime(s->rt);
	wa_ctx_unlock(s->c);
	while ((m = queue_pop(s, false)) != NULL) msg_free(m);
	while ((m = queue_pop(s, true)) != NULL) msg_free(m);
	while (s->modules != NULL) {
		struct wk_module *x = s->modules;

		s->modules = x->next;
		free(x->url);
		free(x->src);
		free(x);
	}
	while (s->links != NULL) {
		struct wk_link *l = s->links;

		s->links = l->next;
		free(l->base);
		free(l->spec);
		free(l->url);
		free(l);
	}
	media_mutex_destroy(&s->qlock);
	free(s);
}

bool wk_add_source(struct wk_scope *s, const char *url, const char *src,
		   size_t len)
{
	struct wk_module *m;

	for (m = s->modules; m != NULL; m = m->next) {
		if (strcmp(m->url, url) == 0) {
			return true;
		}
	}
	m = calloc(1, sizeof(*m));
	if (m == NULL) {
		return false;
	}
	m->url = strdup(url);
	m->src = malloc(len + 1);
	if (m->url == NULL || m->src == NULL) {
		free(m->url);
		free(m->src);
		free(m);
		return false;
	}
	memcpy(m->src, src, len);
	m->src[len] = '\0';
	m->len = len;
	m->next = s->modules;
	s->modules = m;
	return true;
}

bool wk_add_link(struct wk_scope *s, const char *base, const char *spec,
		 const char *url)
{
	struct wk_link *l = calloc(1, sizeof(*l));

	if (l == NULL) {
		return false;
	}
	l->base = strdup(base);
	l->spec = strdup(spec);
	l->url = strdup(url);
	if (l->base == NULL || l->spec == NULL || l->url == NULL) {
		free(l->base);
		free(l->spec);
		free(l->url);
		free(l);
		return false;
	}
	l->next = s->links;
	s->links = l;
	return true;
}

/* an error's text after a letter saying what failed */
static char *prefixed(char kind, char *text)
{
	size_t n = text != NULL ? strlen(text) : 0;
	char *out = malloc(n + 2);

	if (out != NULL) {
		out[0] = kind;
		memcpy(out + 1, text != NULL ? text : "", n + 1);
	}
	free(text);
	return out;
}

char *wk_run_module(struct wk_scope *s, const char *url, char **registered)
{
	struct wk_module *m;
	JSValue r;
	char *err = NULL;

	*registered = NULL;
	for (m = s->modules; m != NULL; m = m->next) {
		if (strcmp(m->url, url) == 0) {
			break;
		}
	}
	if (m == NULL) {
		return strdup("the module was not fetched");
	}
	wa_ctx_lock(s->c);
	JS_UpdateStackTop(s->rt);
	/* as Chrome tells them apart: a syntax error rejects with it, an
	 * import that will not load with a TypeError, and an error as the
	 * module runs is reported while addModule still resolves */
	r = JS_Eval(s->ctx, m->src, m->len, m->url,
		    JS_EVAL_TYPE_MODULE | JS_EVAL_FLAG_COMPILE_ONLY);
	if (JS_IsException(r)) {
		/* QuickJS loads the imports as it compiles: only a
		 * SyntaxError is the module's own */
		JSValue e = JS_GetException(s->ctx);
		JSValue name = JS_GetPropertyStr(s->ctx, e, "name");
		const char *ns = JS_ToCString(s->ctx, name);
		char kind = ns != NULL && strcmp(ns, "SyntaxError") == 0 ?
			'S' : 'T';

		if (ns != NULL) {
			JS_FreeCString(s->ctx, ns);
		}
		JS_FreeValue(s->ctx, name);
		JS_Throw(s->ctx, e);
		err = prefixed(kind, exception_text(s->ctx));
	} else {
		r = JS_EvalFunction(s->ctx, r);
		if (JS_IsException(r)) {
			err = prefixed('T', exception_text(s->ctx));
		} else {
			run_jobs(s);
			if (JS_PromiseState(s->ctx, r) == JS_PROMISE_REJECTED) {
				JSValue why = JS_PromiseResult(s->ctx, r);

				JS_Throw(s->ctx, why);
				err = prefixed('E', exception_text(s->ctx));
			}
		}
	}
	JS_FreeValue(s->ctx, r);
	r = JS_Call(s->ctx, s->take_reg, JS_UNDEFINED, 0, NULL);
	if (JS_IsString(r)) {
		const char *t = JS_ToCString(s->ctx, r);

		if (t != NULL) {
			*registered = strdup(t);
			JS_FreeCString(s->ctx, t);
		}
	} else if (JS_IsException(r)) {
		JS_FreeValue(s->ctx, JS_GetException(s->ctx));
	}
	JS_FreeValue(s->ctx, r);
	wa_ctx_unlock(s->c);
	return err;
}

struct wk_proc *wk_processor_new(struct wk_scope *s, JSContext *page,
				 JSValueConst options, int node,
				 const char *name, const char *const *params,
				 int n_params, char **err)
{
	struct wk_proc *p;
	struct wk_msg *in;
	JSValue args[3], obj;
	int i;

	*err = NULL;
	/* the options as the processor's constructor sees them: a clone */
	in = msg_write(page, options, 0);
	if (in == NULL) {
		*err = exception_text(page);
		return NULL;
	}
	p = calloc(1, sizeof(*p));
	if (p == NULL) {
		msg_free(in);
		*err = strdup("out of memory");
		return NULL;
	}
	p->s = s;
	p->node = node;
	p->inputs = p->outputs = p->params = JS_UNDEFINED;
	wa_ctx_lock(s->c);
	JS_UpdateStackTop(s->rt);
	args[0] = JS_NewString(s->ctx, name);
	args[1] = JS_NewInt32(s->ctx, node);
	args[2] = msg_read(s->ctx, in);
	if (JS_IsException(args[2])) {
		args[2] = JS_NewObject(s->ctx);
		JS_FreeValue(s->ctx, JS_GetException(s->ctx));
	}
	obj = JS_Call(s->ctx, s->construct, JS_UNDEFINED, 3, args);
	for (i = 0; i < 3; i++) {
		JS_FreeValue(s->ctx, args[i]);
	}
	msg_free(in);
	if (JS_IsException(obj)) {
		*err = exception_text(s->ctx);
		run_jobs(s);
		wa_ctx_unlock(s->c);
		free(p);
		return NULL;
	}
	p->obj = obj;
	if (n_params > 0) {
		p->p_name = calloc((size_t)n_params, sizeof(JSAtom));
		if (p->p_name != NULL) {
			for (i = 0; i < n_params; i++) {
				p->p_name[i] = JS_NewAtom(s->ctx, params[i]);
			}
			p->n_names = n_params;
		}
	}
	p->next = s->procs;
	s->procs = p;
	run_jobs(s);
	wa_ctx_unlock(s->c);
	return p;
}

bool wk_post(struct wk_scope *s, JSContext *page, JSValueConst v, int port)
{
	struct wk_msg *m = msg_write(page, v, port);

	if (m == NULL) {
		return false;
	}
	queue_push(s, false, m);
	return true;
}

int wk_take(struct wk_scope *s, JSContext *page, int *port, JSValue *v,
	    char **text)
{
	struct wk_msg *m = queue_pop(s, true);
	int kind;

	if (m == NULL) {
		return -1;
	}
	*port = m->port;
	kind = m->kind;
	*text = NULL;
	*v = JS_UNDEFINED;
	if (kind == 1) {
		*text = m->text;
		m->text = NULL;
	} else {
		*v = msg_read(page, m);
		if (JS_IsException(*v)) {
			JS_FreeValue(page, JS_GetException(page));
			*v = JS_UNDEFINED;
		}
	}
	msg_free(m);
	return kind;
}

/* with the context not rendering, what the page sent is delivered here */
void wk_pump(struct wk_scope *s)
{
	bool any;

	media_lock(&s->qlock);
	any = s->in_head != NULL;
	media_unlock(&s->qlock);
	if (!any && !JS_IsJobPending(s->rt)) {
		return;
	}
	wa_ctx_lock(s->c);
	JS_UpdateStackTop(s->rt);
	deliver_in(s);
	run_jobs(s);
	wa_ctx_unlock(s->c);
}

bool wk_has_out(struct wk_scope *s)
{
	bool any;

	media_lock(&s->qlock);
	any = s->out_head != NULL;
	media_unlock(&s->qlock);
	return any;
}

void wk_stats(struct wk_scope *s, unsigned *calls, unsigned *errors)
{
	*calls = s->calls;
	*errors = s->errors;
}
