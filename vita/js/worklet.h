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
 * AudioWorklet's global scopes and processors (VitaSurf): see worklet.c.
 */

#ifndef VITASURF_JS_WORKLET_H
#define VITASURF_JS_WORKLET_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "quickjs.h"

struct wa_ctx;
struct wk_scope;
struct wk_proc;

/** The scope's script, vita/js/worklet.js, set once. */
void wk_set_source(const char *src, size_t len);

/** SharedArrayBuffer blocks every runtime shares, the page's included. */
const JSSharedArrayBufferFunctions *wk_sab_functions(void);

struct wk_scope *wk_scope_new(struct wa_ctx *c, float rate);
void wk_scope_free(struct wk_scope *s);

/** A module's text, and where a specifier in a module leads. */
bool wk_add_source(struct wk_scope *s, const char *url, const char *src,
		   size_t len);
bool wk_add_link(struct wk_scope *s, const char *base, const char *spec,
		 const char *url);

/**
 * Evaluate a module given with wk_add_source.
 *
 * \param registered set to the JSON of [name, descriptors] it registered
 * \return NULL, or why it failed (to free) after a letter: S a syntax
 *         error, T an import that would not load, E an error as it ran
 */
char *wk_run_module(struct wk_scope *s, const char *url, char **registered);

/** A processor for an AudioWorkletNode, its options written by the page. */
struct wk_proc *wk_processor_new(struct wk_scope *s, JSContext *page,
				 JSValueConst options, int node,
				 const char *name, const char *const *params,
				 int n_params, char **err);

/** A message from the page to a processor's port (false: it would not
 * clone, an exception thrown in page). */
bool wk_post(struct wk_scope *s, JSContext *page, JSValueConst v, int port);

/**
 * What a processor sent the page, oldest first: -1 nothing, 0 a message
 * (v), 1 an error in a processor (text, to free).
 */
int wk_take(struct wk_scope *s, JSContext *page, int *port, JSValue *v,
	    char **text);

bool wk_has_out(struct wk_scope *s);

/** Deliver what the page sent while the context does not render. */
void wk_pump(struct wk_scope *s);

void wk_stats(struct wk_scope *s, unsigned *calls, unsigned *errors);

#endif
