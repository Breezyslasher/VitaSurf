/*
 * A trace of the calls a loaded module makes into VitaSurf's stand-ins
 * (vita/cdm/glibc_shim.c), for finding whether one of their answers was
 * wrong: off unless asked for (the cdmtrace flag, or the test's argument).
 */
#ifndef VITASURF_CDM_TRACE_H
#define VITASURF_CDM_TRACE_H

#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/**
 * Start writing the trace to path, replacing what it held. Each call is
 * written as it is made and each return as it returns, with no buffer,
 * so what came before a crash is in the file. Only on 32-bit ARM, where
 * the module runs; false elsewhere or if the file cannot be made.
 */
bool cdm_trace_start(const char *path);

/**
 * The address the module should call for the function name at addr: a
 * thunk that writes the call and its return to the trace, or addr itself
 * when the trace is off, full, or the function must not be wrapped
 * (setjmp and longjmp, which return twice or not to their caller).
 * Has elf_arm's call hook's form (elf_set_call_hook).
 */
uintptr_t cdm_trace_wrap(const char *name, uintptr_t addr);

#ifdef __cplusplus
}
#endif

#endif
