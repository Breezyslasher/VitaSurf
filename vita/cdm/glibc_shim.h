/*
 * Copyright 2026 VitaSurf contributors
 *
 * This file is part of VitaSurf, a PS Vita port of NetSurf.
 * Licensed under the GNU General Public License version 2.
 */

/*
 * glibc's functions as a module built for Linux on ARM calls them
 * (VitaSurf): each in glibc's ABI (its errno numbers, its clock numbers,
 * its 32-bit time_t and timespec, its pthread objects' sizes, its FILE
 * pointers) over what this system has. They describe the system as it
 * is: a Cortex-A9 with three cores for the application, no files but
 * the random device, no users, no signals, no environment. What the
 * module asks that this cannot answer is refused and logged, never made
 * up.
 */
#ifndef VITASURF_GLIBC_SHIM_H
#define VITASURF_GLIBC_SHIM_H

#include <stdbool.h>

/** The loader's resolver (elf_resolver): glibc's symbol of that name. */
void *glibc_shim_resolve(const char *name, void *ctx);

/**
 * What to call when the module stops the program (abort, a failed
 * assertion or stack check, exit): it is given a line to log before.
 */
void glibc_shim_set_fatal(void (*fatal)(const char *why));

/* Install a handler that emulates raw Linux ARM syscalls (svc #0) issued
 * by loaded module code. Needed on Vita+kubridge because the module is a
 * Linux/Android binary that may syscall directly. No-op off Vita/without
 * kubridge. */
void glibc_shim_install_syscall_handler(void);

/** Whether raw Linux syscalls can be trapped and emulated on this system. */
bool glibc_shim_syscall_handler_active(void);

/** Run what the module registered with atexit and __cxa_atexit. */
void glibc_shim_run_atexit(void);

/** How many calls the module made that were refused, since loading. */
unsigned int glibc_shim_refusals(void);

/** The module's errno on this thread, as the stand-ins set it. */
int glibc_shim_errno(void);

#endif
