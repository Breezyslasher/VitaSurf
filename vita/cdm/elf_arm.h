/*
 * Copyright 2026 VitaSurf contributors
 *
 * This file is part of VitaSurf, a PS Vita port of NetSurf.
 * Licensed under the GNU General Public License version 2.
 */

/*
 * A loader for one 32-bit ARM ELF shared object built for Linux
 * (VitaSurf), as a content decryption module is: its segments are put in
 * memory that may run code, its relocations done as the dynamic linker
 * would do them, its imports bound to what the resolver gives (glibc's
 * functions, as glibc_shim.c answers them), and its initialisers run.
 * Nothing in the object is changed but what relocation writes, which is
 * what a dynamic linker writes. An import nothing answers is bound to a
 * stub that logs its name when called and returns 0, so a first run
 * says what the module needs.
 *
 * Only built for ARM: the Vita, and Linux on ARM for its test.
 */
#ifndef VITASURF_ELF_ARM_H
#define VITASURF_ELF_ARM_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

struct elf_module;

/**
 * What an import is bound to.
 *
 * \param name the symbol's name, without its version
 * \param ctx  the loader's caller's
 * \return the address, or NULL where nothing answers it
 */
typedef void *(*elf_resolver)(const char *name, void *ctx);

/**
 * Load a shared object and run its initialisers.
 *
 * \param path     where it is
 * \param resolve  what its imports are bound to
 * \param ctx      for resolve
 * \param err      a reason, when it is not loaded
 * \param errlen   err's size
 * \return the module, or NULL
 */
struct elf_module *elf_load(const char *path, elf_resolver resolve,
			    void *ctx, char *err, size_t errlen);

/** An exported symbol's address, or NULL. */
void *elf_symbol(struct elf_module *m, const char *name);

/**
 * A function the loader asks, for each function a module imports, what
 * the module should call in its place (given the import's name and the
 * address it resolved to). NULL, as it starts, keeps the addresses as
 * they are. Set before elf_load; cdm_trace_wrap is one.
 */
typedef uintptr_t (*elf_call_hook)(const char *name, uintptr_t addr);
void elf_set_call_hook(elf_call_hook hook);

/** Run the finalisers and let the module's memory go. */
void elf_unload(struct elf_module *m);

/**
 * Called on each thread before it runs the module's code, and kept so
 * (on the Vita, the memory the module is in is made writable as well as
 * runnable for the thread: its data is beside its code).
 */
void elf_thread_enter(void);

/**
 * The module whose code holds pc, with its exception index
 * (PT_ARM_EXIDX), for the unwinder (__gnu_Unwind_Find_exidx).
 */
bool elf_find_exidx(uintptr_t pc, uintptr_t *exidx, int *count);

/**
 * What dl_iterate_phdr asks of each module: its load address, name and
 * program headers. Calls cb for each loaded module until it returns
 * other than 0, and returns that.
 */
int elf_iterate_phdr(int (*cb)(uintptr_t base, const char *name,
			       const void *phdr, int phnum, void *ctx),
		     void *ctx);

/**
 * A thread-local variable of a module (__tls_get_addr): the module's
 * number and the variable's offset in its TLS block. NULL for a module
 * with none.
 */
void *elf_tls_get(uint32_t module, uint32_t offset);

#endif
