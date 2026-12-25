/* Machine code for a page's scripts (VitaSurf); see qjs_jit.c. */
#ifndef VITASURF_QJS_JIT_H
#define VITASURF_QJS_JIT_H

#include <stdbool.h>
#include "quickjs.h"

/** Let a runtime just made compile its hot functions, if the user asked. */
bool qjs_jit_attach(JSRuntime *rt);

/** The runtime has been freed: its memory for code may be another's. */
void qjs_jit_detach(JSRuntime *rt);

#endif
