/*
 * Copyright 2026 VitaSurf contributors
 *
 * This file is part of VitaSurf, a PS Vita port of NetSurf.
 * Licensed under the GNU General Public License version 2.
 */

/*
 * A loader for a 32-bit ARM ELF shared object (VitaSurf); see elf_arm.h.
 *
 * The object is read whole, its PT_LOAD segments laid out at their
 * addresses relative to one another in one block that may run code (on
 * the Vita a block made for a virtual machine, sceKernelAllocMemBlockForVM,
 * the one kind of memory an application may run code from; on Linux an
 * mmap), and its dynamic section read: the relocations of DT_REL,
 * DT_JMPREL and DT_RELR, the symbol table and its hash for the exports,
 * the libraries it was linked against (logged; their functions are the
 * resolver's), the initialisers and finalisers, TLS and the ARM
 * exception index.
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <pthread.h>

#ifdef __vita__
#include <malloc.h>
#include <psp2/kernel/sysmem.h>
#include "vita_platform.h"
#else
#include <sys/mman.h>
#endif

#include "cdm_log.h"
#include "elf_arm.h"
#include "glibc_shim.h"
#include "vproc.h"

/* ---- ELF32, as much of it as is read here ---- */
#define EI_NIDENT 16
struct elf_ehdr {
	unsigned char ident[EI_NIDENT];
	uint16_t type, machine;
	uint32_t version, entry, phoff, shoff, flags;
	uint16_t ehsize, phentsize, phnum, shentsize, shnum, shstrndx;
};
struct elf_phdr {
	uint32_t type, offset, vaddr, paddr, filesz, memsz, flags, align;
};
struct elf_sym {
	uint32_t name, value, size;
	unsigned char info, other;
	uint16_t shndx;
};
#define ET_DYN 3
#define EM_ARM 40
#define PT_LOAD 1
#define PT_DYNAMIC 2
#define PT_TLS 7
#define PT_ARM_EXIDX 0x70000001u
#define DT_NULL 0
#define DT_NEEDED 1
#define DT_PLTRELSZ 2
#define DT_HASH 4
#define DT_STRTAB 5
#define DT_SYMTAB 6
#define DT_RELA 7
#define DT_STRSZ 10
#define DT_INIT 12
#define DT_FINI 13
#define DT_SONAME 14
#define DT_REL 17
#define DT_RELSZ 18
#define DT_PLTREL 20
#define DT_TEXTREL 22
#define DT_JMPREL 23
#define DT_INIT_ARRAY 25
#define DT_FINI_ARRAY 26
#define DT_INIT_ARRAYSZ 27
#define DT_FINI_ARRAYSZ 28
#define DT_RELRSZ 35
#define DT_RELR 36
#define DT_GNU_HASH 0x6ffffef5u
#define DT_ANDROID_REL 0x6000000fu
#define STB_WEAK 2
#define STT_FUNC 2
#define STT_TLS 6
#define STT_GNU_IFUNC 10
#define R_ARM_NONE 0
#define R_ARM_ABS32 2
#define R_ARM_REL32 3
#define R_ARM_TLS_DTPMOD32 17
#define R_ARM_TLS_DTPOFF32 18
#define R_ARM_TLS_TPOFF32 19
#define R_ARM_GLOB_DAT 21
#define R_ARM_JUMP_SLOT 22
#define R_ARM_RELATIVE 23
#define R_ARM_IRELATIVE 160

#define FILE_MAX (64u << 20)
#define SPAN_MAX (64u << 20)	/* the addresses a module may cover */
#define SHN_ABS 0xfff1u
#define MODULES_MAX 4

/* an import nothing answers: what its stub logs */
struct missing {
	const char *name;
	unsigned int calls;
};

/* a run of whole pages of the module, or its stubs, in a block of its own:
   writable while it is filled and relocated, then run-only if it is code */
#define SEGS_MAX 10
struct seg {
	uintptr_t addr;
	size_t size;
	bool exec;
#ifdef __vita__
	SceUID uid;
#endif
};

struct elf_module {
	char name[64];
	char path[256];	/* as /proc/self/maps names it */
	uint8_t *mem;		/* the block the segments are in */
	size_t size;
	uintptr_t base;		/* what each address in the object is added to */
	uintptr_t lo, hi;	/* where the module is */
#ifdef __vita__
	SceUID block;
	SceUID stub_block;
#endif
	/* laid out a segment at a time, where one block cannot hold it */
	bool segmented;
	int nsegs;
	struct seg segs[SEGS_MAX];
	struct elf_phdr *phdr;
	int phnum;
	const char *strtab;	/* strsz bytes, the last of them 0 */
	uint32_t strsz;
	const uint8_t *symtab;	/* struct elf_sym, read with memcpy */
	uint32_t nsyms;
	uintptr_t init, fini, init_array, fini_array;
	uint32_t init_count, fini_count;
	uintptr_t exidx;
	int exidx_count;
	/* TLS */
	const uint8_t *tls_image;
	uint32_t tls_filesz, tls_memsz, tls_align;
	pthread_key_t tls_key;
	bool tls_keyed;
	uint32_t id;		/* its TLS module number, from 1 */
	/* stubs for imports nothing answers, one per symbol */
	uint32_t *stubs;
	size_t stubs_size;
	struct missing *missing;
	void **stub_of;
	void **data_of;		/* zeroed stand-ins for data imports */
	unsigned int unresolved, tpoff_relocs;
	/* the Widevine build whose code checks the UDF immediate balances */
	bool widevine_4_10_2662_3;
};

static struct elf_module *loaded[MODULES_MAX];
static pthread_mutex_t loaded_lock = PTHREAD_MUTEX_INITIALIZER;

/* the hardware, as an ifunc resolver is told it (AT_HWCAP): a Cortex-A9
   with VFPv3 of 32 registers and NEON */
#define HWCAP_ARM (2u | 4u | 16u | 64u | 128u | 4096u | 8192u | 32768u | (1u << 19))

/* ---- memory that may run code ---- */
#ifdef __vita__
static uintptr_t set_aside_release(size_t want);
/* sceKernelAllocMemBlockForVM's limit */
#define VM_BLOCK_MAX (16u * 1024u * 1024u)
#endif
static void *exec_alloc(struct elf_module *m, size_t size, size_t align,
			bool stubs, size_t *got)
{
#ifdef __vita__
	SceUID uid;
	void *p = NULL;

	(void)align;
	/* a whole megabyte, as the kernel hands these out */
	size = (size + 0xFFFFFu) & ~(size_t)0xFFFFFu;
	if (!stubs)
		set_aside_release(0);
	uid = sceKernelAllocMemBlockForVM(stubs ? "cdm-stubs" : "cdm-module",
					  size);
	if (uid < 0) {
		cdm_log("cdm: no block of %u KB to run code from (0x%08x)",
			(unsigned int)(size >> 10), (unsigned int)uid);
		return NULL;
	}
	if (sceKernelGetMemBlockBase(uid, &p) < 0) {
		sceKernelFreeMemBlock(uid);
		return NULL;
	}
	if (stubs)
		m->stub_block = uid;
	else
		m->block = uid;
	*got = size;
	return p;
#else
	uint8_t *p;
	uintptr_t a;

	(void)m;
	(void)stubs;
	if (align < 4096)
		align = 4096;
	p = mmap(NULL, size + align, PROT_READ | PROT_WRITE | PROT_EXEC,
		 MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
	if (p == MAP_FAILED)
		return NULL;
	a = ((uintptr_t)p + align - 1) & ~(uintptr_t)(align - 1);
	*got = size + align;
	/* the whole mapping is kept, its start where it was made */
	if (stubs)
		m->stubs_size = size + align;
	else
		m->size = size + align;
	if (a != (uintptr_t)p) {
		/* remember the mapping's own start in the word before */
	}
	return (void *)a;
#endif
}

static void exec_sync(struct elf_module *m, void *p, size_t size, bool stubs)
{
#ifdef __vita__
	sceKernelSyncVMDomain(stubs ? m->stub_block : m->block, p, size);
#else
	(void)m;
	(void)stubs;
	__builtin___clear_cache((char *)p, (char *)p + size);
#endif
}

#ifdef __vita__
/* The block set aside for the module as the browser started (vita_heap.c),
   let go so that the blocks it runs from can have its memory. */
static uintptr_t set_aside_release(size_t want)
{
	void *base;
	unsigned int size;
	SceUID uid = vita_heap_cdm_take(&base, &size);

	if (uid <= 0)
		return 0;
	sceKernelFreeMemBlock(uid);
	return size >= want ? (uintptr_t)base : 0;
}

/*
 * kubridge (github.com/bythos14/kubridge), a kernel plugin the user
 * installs, which the Android ports run their libraries with: a block of
 * memory placed where it is asked for, and made to run code. Only its three
 * oldest calls, which every version of it has; VitaSurf links its weak
 * stubs, so that it starts without kubridge, and then a call returns -1.
 */
struct ku_alloc_opt {
	uint32_t size, field_4, attr, vbase;
	uint32_t rest[18];
};
typedef char ku_alloc_opt_is_0x58[sizeof(struct ku_alloc_opt) == 0x58 ? 1 : -1];
SceUID kuKernelAllocMemBlock(const char *name, SceKernelMemBlockType type,
			     SceSize size, void *opt);
void kuKernelFlushCaches(const void *ptr, SceSize len);
int kuKernelCpuUnrestrictedMemcpy(void *dst, const void *src, SceSize len);

#define MEMBLOCK_USER_RW 0x0C20D060u
#define MEMBLOCK_USER_RX 0x0C20D050u
#define KU_ABSENT ((SceUID)-1)

#ifndef VITASURF_KUBRIDGE
/* this build has no kubridge stubs */
SceUID kuKernelAllocMemBlock(const char *name, SceKernelMemBlockType type,
			     SceSize size, void *opt)
{
	(void)name;
	(void)type;
	(void)size;
	(void)opt;
	cdm_log("cdm: this build was made without kubridge's stubs");
	return KU_ABSENT;
}

void kuKernelFlushCaches(const void *ptr, SceSize len)
{
	(void)ptr;
	(void)len;
}

int kuKernelCpuUnrestrictedMemcpy(void *dst, const void *src, SceSize len)
{
	(void)dst;
	(void)src;
	(void)len;
	return -1;
}
#endif

static SceUID ku_alloc_at(const char *name, uint32_t type, uintptr_t addr,
			  size_t size)
{
	struct ku_alloc_opt o;
	SceUID uid;

	memset(&o, 0, sizeof(o));
	o.size = sizeof(o);
	o.attr = 1;		/* SCE_KERNEL_ALLOC_MEMBLOCK_ATTR_HAS_VBASE */
	o.vbase = (uint32_t)addr;
	uid = kuKernelAllocMemBlock(name, type, size, &o);
	if (uid == KU_ABSENT)
		cdm_log("cdm: kubridge is not loaded: a module of more than "
			"16 MB runs only with kubridge.skprx under *KERNEL in "
			"ux0:tai/config.txt");
	else if (uid < 0)
		cdm_log("cdm: kubridge gave no %s block of %u KB at 0x%08x "
			"(0x%08x)", type == MEMBLOCK_USER_RX ? "code" : "data",
			(unsigned int)(size >> 10), (unsigned int)addr,
			(unsigned int)uid);
	return uid;
}
#endif

/* A stretch of addresses `size` long that nothing holds, for the segments
   to go at their places in; 0 if there is none. */
static uintptr_t seg_reserve(struct elf_module *m, size_t size)
{
#ifdef __vita__
	SceUID uid;
	void *p = NULL;
	uintptr_t at = set_aside_release(size);

	(void)m;
	if (at != 0) {
		cdm_log("cdm: laid out where it was set aside at startup");
		return at;
	}
	/* the kernel's choice of where a block that size goes, let go */
	uid = sceKernelAllocMemBlock("cdm-span", MEMBLOCK_USER_RW, size, NULL);
	if (uid < 0) {
		cdm_log("cdm: no %u KB of addresses for the module (0x%08x)",
			(unsigned int)(size >> 10), (unsigned int)uid);
		return 0;
	}
	if (sceKernelGetMemBlockBase(uid, &p) < 0)
		p = NULL;
	sceKernelFreeMemBlock(uid);
	return (uintptr_t)p;
#else
	void *p = mmap(NULL, size, PROT_NONE,
		       MAP_PRIVATE | MAP_ANONYMOUS | MAP_NORESERVE, -1, 0);

	if (p == MAP_FAILED)
		return 0;
	m->size = size;
	return (uintptr_t)p;
#endif
}

/* Writable memory for a segment at its place, or for the stubs where the
   system likes (addr 0). */
static bool seg_map(struct elf_module *m, struct seg *g, const char *name)
{
#ifdef __vita__
	if (g->addr != 0) {
		g->uid = ku_alloc_at(name, MEMBLOCK_USER_RW, g->addr, g->size);
	} else {
		void *p = NULL;

		g->uid = sceKernelAllocMemBlock(name, MEMBLOCK_USER_RW, g->size,
						NULL);
		if (g->uid >= 0 && sceKernelGetMemBlockBase(g->uid, &p) < 0) {
			sceKernelFreeMemBlock(g->uid);
			g->uid = -1;
		}
		g->addr = (uintptr_t)p;
	}
	if (g->uid < 0) {
		g->uid = 0;
		return false;
	}
#else
	void *p;

	(void)name;
	p = mmap(g->addr ? (void *)g->addr : NULL, g->size,
		 PROT_READ | PROT_WRITE,
		 MAP_PRIVATE | MAP_ANONYMOUS | (g->addr ? MAP_FIXED : 0), -1, 0);
	if (p == MAP_FAILED)
		return false;
	g->addr = (uintptr_t)p;
#endif
	(void)m;
	memset((void *)g->addr, 0, g->size);
	return true;
}

/* Linux ARM syscalls in module code: Thumb `svc #0` (DF 00) becomes
 * `udf` (DE xx) so kubridge's undefined-instruction handler can emulate
 * it. Patched while the segment is still writable. */
#if defined(__vita__) && defined(VITASURF_KUBRIDGE)
static const struct { uint32_t at; uint8_t imm; } svc_fixes[] = {
	{ 0x5a10f4u, 0x86u }, { 0x5a1e10u, 0xd7u }, { 0x5a233au, 0x40u },
	{ 0x5a323eu, 0xc0u }, { 0x5a7812u, 0x40u }, { 0x5a8032u, 0x40u },
	{ 0x5a92a4u, 0x9eu }, { 0x5ba452u, 0x80u }, { 0x5c9086u, 0x80u },
	{ 0x5cbc98u, 0x9du }, { 0x5d0ae6u, 0x6fu }, { 0x5d5f52u, 0x98u },
	{ 0x5d65a8u, 0x51u }, { 0x5d6898u, 0x76u }, { 0x5d6ab6u, 0xeau },
	{ 0x5d81acu, 0x7bu }, { 0x5d94e8u, 0x69u }, { 0x5d95e6u, 0x80u },
	{ 0x5da9d0u, 0x55u }, { 0x5db732u, 0x80u }, { 0x5db8c2u, 0x40u },
	{ 0x5dbfb8u, 0x84u }, { 0x5dc3e6u, 0x80u }, { 0x5dcaa0u, 0x37u },
	{ 0x5dd1feu, 0xe0u }, { 0x5ddaf6u, 0x60u }, { 0x5df970u, 0x02u },
	{ 0x5e00feu, 0x80u }, { 0x5e0f12u, 0x80u }, { 0x5e1a9au, 0xa0u },
	{ 0x5e5188u, 0xffu }, { 0x5e6a5au, 0x20u }, { 0x5ea6deu, 0xa2u },
	{ 0x5ea908u, 0xf2u }, { 0x5eb9b0u, 0x0fu }, { 0x5edaccu, 0x83u },
	{ 0x5efcb6u, 0x40u }, { 0x5f0304u, 0xc7u }, { 0x5f03e0u, 0x02u },
	{ 0x5f124eu, 0x20u }, { 0x5f1658u, 0xd7u }, { 0x5f2336u, 0x22u },
	{ 0x5f2460u, 0xc4u }, { 0x5f28a2u, 0x48u }, { 0x5f3870u, 0xf8u },
	{ 0x5f86a8u, 0xf0u }, { 0x5f896au, 0x40u }, { 0x5f89b6u, 0x40u },
	{ 0x5f8a52u, 0xc0u }, { 0x5fd03au, 0xfcu }, { 0x6099c4u, 0x0cu },
	{ 0x60b76au, 0x40u }, { 0x60dc70u, 0xdfu }, { 0x61240cu, 0x27u },
	{ 0x612fa6u, 0x40u }, { 0x613b48u, 0x0fu }, { 0x61646cu, 0x94u },
	{ 0x616a48u, 0xf1u }, { 0x61bf0cu, 0xa4u }, { 0x61daa8u, 0xbau },
	{ 0x61e71au, 0xa0u }, { 0x61fafeu, 0x59u }, { 0x630cc0u, 0x80u },
	{ 0x630f68u, 0x59u }, { 0x63aa0au, 0x21u }, { 0x63ab34u, 0x47u },
	{ 0x642824u, 0x5eu }, { 0x643036u, 0x28u }, { 0x64bc20u, 0x20u },
	{ 0x64e372u, 0xc0u }, { 0x655c78u, 0xb8u }, { 0x65667au, 0x10u },
	{ 0x65a46cu, 0x05u }, { 0x65a7a4u, 0xb2u }, { 0x6608a6u, 0x40u },
	{ 0x6619f8u, 0x53u }, { 0x665ce2u, 0xf8u }, { 0x6667eeu, 0x81u },
	{ 0x66abdau, 0xb7u }, { 0x66c556u, 0x46u }, { 0x66de22u, 0x80u },
	{ 0x671d56u, 0xecu }, { 0x67284au, 0x36u }, { 0x673066u, 0xf0u },
	{ 0x675c2eu, 0xf6u }, { 0x67660cu, 0xb0u }, { 0x67746cu, 0x08u },
	{ 0x6822dau, 0xa0u }, { 0x685facu, 0x6cu }, { 0x686096u, 0x54u },
	{ 0x686368u, 0x4bu }, { 0x686a20u, 0xb0u }, { 0x687fdcu, 0x95u },
	{ 0x6890ceu, 0x51u }, { 0x68afaeu, 0x80u }, { 0x68ca48u, 0xc0u },
	{ 0x695700u, 0xc4u }, { 0x699410u, 0xb6u }, { 0x69ff24u, 0xe0u },
	{ 0x6a04b8u, 0xfcu }, { 0x6a2542u, 0x3fu }, { 0x6a3cb0u, 0xf1u },
	{ 0x6a82f0u, 0x41u }, { 0x6aa5d4u, 0x7bu }, { 0x6b175eu, 0x1du },
	{ 0x6b25eeu, 0xfau }, { 0x6b2b7cu, 0x0bu }, { 0x6b4208u, 0x92u },
	{ 0x6b767au, 0xf1u }, { 0x6c73a8u, 0x60u }, { 0x6ca260u, 0x79u },
};
#endif

/* A 64-bit FNV-1a of libwidevinecdm.so 4.10.2662.3 as bob's image has it. */
#define WIDEVINE_4_10_2662_3_BYTES 9460236u
#define WIDEVINE_4_10_2662_3_FNV 0x2ee315bafe3faa1fULL

static uint64_t fnv1a(const uint8_t *p, size_t n)
{
	uint64_t h = 1469598103934665603ULL;

	while (n-- != 0) {
		h ^= *p++;
		h *= 1099511628211ULL;
	}
	return h;
}

#if defined(__vita__) && defined(VITASURF_KUBRIDGE)
static uint8_t svc_imm(const struct elf_module *m, uint32_t at)
{
	unsigned int lo = 0, hi = sizeof(svc_fixes) / sizeof(svc_fixes[0]);

	if (!m->widevine_4_10_2662_3)
		return 0;
	while (lo < hi) {
		unsigned int mid = lo + (hi - lo) / 2;

		if (svc_fixes[mid].at == at)
			return svc_fixes[mid].imm;
		if (svc_fixes[mid].at < at)
			lo = mid + 1;
		else
			hi = mid;
	}
	return 0;
}
#endif

static unsigned int patch_svcs(const struct elf_module *m, void *addr,
			       size_t size)
{
#if defined(__vita__) && defined(VITASURF_KUBRIDGE)
	uint8_t *p = (uint8_t *)addr;
	unsigned int n = 0;
	size_t i;

	if (!glibc_shim_syscall_handler_active())
		return 0;

	/* Thumb Linux EABI syscall stub pattern used by libwidevinecdm:
	 *   push {r7}        (80 b4)
	 *   mov  r7, ...     (__ __ 46, e.g. 37 46 / 3f 46)
	 *   svc  #0          (00 df)
	 *   pop  {r7}        (80 bc)
	 * Patch only this pattern to avoid touching unrelated SVCs. The SVC
	 * becomes UDF so kubridge's undefined-instruction handler can
	 * emulate it on Vita. The Widevine module hashes its own code, so
	 * for the known build the UDF's immediate byte makes that hash come
	 * out as it did with the original svc byte. */
	for (i = 0; i + 7 < size; i += 2) {
		if (p[i] == 0x80 && p[i + 1] == 0xB4 &&
		    (p[i + 3] == 0x46) &&
		    p[i + 4] == 0x00 && p[i + 5] == 0xDF &&
		    p[i + 6] == 0x80 && p[i + 7] == 0xBC) {
			uint32_t at = (uint32_t)((uintptr_t)p + i + 4 - m->base);

			p[i + 4] = svc_imm(m, at);
			p[i + 5] = 0xDE; /* udf #imm */
			n++;
		}
	}
	return n;
#else
	(void)m;
	(void)addr;
	(void)size;
	return 0;
#endif
}

/* A code segment, filled and relocated, made run-only where it is. */
static bool seg_make_exec(struct elf_module *m, struct seg *g)
{
#ifdef __vita__
	/* kubridge writes into run-only memory; the copy is what was
	   relocated, which goes back unchanged */
	void *copy = malloc(g->size);

	if (copy == NULL) {
		cdm_log("cdm: no %u KB to hold code while its block is made "
			"to run", (unsigned int)(g->size >> 10));
		return false;
	}
	{
		unsigned int svcs = patch_svcs(m, (void *)g->addr, g->size);
		if (svcs != 0)
			cdm_log("cdm: patched %u raw svc instruction(s) for emulation",
				svcs);
	}
	memcpy(copy, (const void *)g->addr, g->size);
	sceKernelFreeMemBlock(g->uid);
	g->uid = ku_alloc_at("cdm-code", MEMBLOCK_USER_RX, g->addr, g->size);
	if (g->uid < 0) {
		g->uid = 0;
		free(copy);
		return false;
	}
	kuKernelCpuUnrestrictedMemcpy((void *)g->addr, copy, g->size);
	kuKernelFlushCaches((const void *)g->addr, g->size);
	free(copy);
	return true;
#else
	{
		unsigned int svcs = patch_svcs(m, (void *)g->addr, g->size);
		if (svcs != 0)
			cdm_log("cdm: patched %u raw svc instruction(s) for emulation",
				svcs);
	}
	if (mprotect((void *)g->addr, g->size, PROT_READ | PROT_EXEC) != 0)
		return false;
	__builtin___clear_cache((char *)g->addr, (char *)g->addr + g->size);
	return true;
#endif
}

/* The module's PT_LOAD segments as runs of whole pages, each at its place
   from `base`, code and data apart: a page cannot be both. */
static bool seg_layout(struct elf_module *m, uint32_t lo, size_t need,
		       char *err, size_t errlen)
{
	uintptr_t base = seg_reserve(m, need);
	int i;

	if (base == 0) {
		snprintf(err, errlen, "no %u KB of addresses to lay it out in",
			 (unsigned int)(need >> 10));
		return false;
	}
	m->segmented = true;
	m->mem = (uint8_t *)base;
	for (i = 0; i < m->phnum; i++) {
		const struct elf_phdr *ph = &m->phdr[i];
		uintptr_t s, e;
		bool exec;
		struct seg *last = m->nsegs ? &m->segs[m->nsegs - 1] : NULL;

		if (ph->type != PT_LOAD || ph->memsz == 0)
			continue;
		s = base + ((ph->vaddr & ~0xfffu) - lo);
		e = base + (((ph->vaddr + ph->memsz + 0xfffu) & ~0xfffu) - lo);
		exec = (ph->flags & 1u) != 0;
		if (last != NULL && s < last->addr) {
			snprintf(err, errlen, "its segments are not in order");
			return false;
		}
		if (last != NULL && s < last->addr + last->size) {
			if (last->exec != exec) {
				snprintf(err, errlen, "a page at 0x%08x holds "
					 "both code and data",
					 (unsigned int)(s - base + lo));
				return false;
			}
			if (e > last->addr + last->size)
				last->size = e - last->addr;
			continue;
		}
		if (last != NULL && s == last->addr + last->size &&
		    last->exec == exec) {
			last->size = e - last->addr;
			continue;
		}
		if (m->nsegs == SEGS_MAX - 1) {
			snprintf(err, errlen, "it has too many segments");
			return false;
		}
		m->segs[m->nsegs].addr = s;
		m->segs[m->nsegs].size = e - s;
		m->segs[m->nsegs].exec = exec;
		m->nsegs++;
	}
	for (i = 0; i < m->nsegs; i++) {
		struct seg *g = &m->segs[i];

		if (!seg_map(m, g, g->exec ? "cdm-code" : "cdm-data")) {
			snprintf(err, errlen, "no %u KB at 0x%08x for a segment",
				 (unsigned int)(g->size >> 10),
				 (unsigned int)(g->addr - base + lo));
			return false;
		}
		cdm_log("cdm: %u KB of %s at 0x%08x", (unsigned int)(g->size >> 10),
			g->exec ? "code" : "data", (unsigned int)g->addr);
	}
	return true;
}

/* The stubs, in a block of their own where the system likes. */
static void *seg_stubs(struct elf_module *m, size_t size)
{
	struct seg *g = &m->segs[m->nsegs];

	g->addr = 0;
	g->size = (size + 0xfffu) & ~(size_t)0xfffu;
	g->exec = true;
	if (!seg_map(m, g, "cdm-stubs"))
		return NULL;
	m->nsegs++;
	return (void *)g->addr;
}

static bool seg_finish(struct elf_module *m, char *err, size_t errlen)
{
	int i;

	for (i = 0; i < m->nsegs; i++) {
		if (m->segs[i].exec && !seg_make_exec(m, &m->segs[i])) {
			snprintf(err, errlen, "its code at 0x%08x could not be "
				 "made to run", (unsigned int)m->segs[i].addr);
			return false;
		}
	}
	return true;
}

void elf_thread_enter(void)
{
#ifdef __vita__
	/* the module's data is in the block with its code */
	sceKernelOpenVMDomain();
#endif
}

/* ---- reading the image ---- */
static uint32_t rd32(uintptr_t a)
{
	uint32_t v;

	memcpy(&v, (const void *)a, 4);
	return v;
}

static void wr32(uintptr_t a, uint32_t v)
{
	memcpy((void *)a, &v, 4);
}

/* whether n bytes at a are the module's and there to be read: laid out a
 * segment at a time, there is nothing between the segments */
static bool in_module(const struct elf_module *m, uintptr_t a, size_t n)
{
	int i;

	if (a < m->lo || a > m->hi || n > m->hi - a)
		return false;
	if (!m->segmented)
		return true;
	for (i = 0; i < m->nsegs; i++) {
		const struct seg *g = &m->segs[i];

		if (a >= g->addr && a - g->addr <= g->size &&
		    n <= g->size - (a - g->addr))
			return true;
	}
	return false;
}

/* whether a is an address in the module's code */
static bool in_code(const struct elf_module *m, uintptr_t a)
{
	int i;

	a &= ~(uintptr_t)1;	/* Thumb's bit */
	for (i = 0; i < m->phnum; i++) {
		const struct elf_phdr *ph = &m->phdr[i];

		if (ph->type == PT_LOAD && (ph->flags & 1u) != 0 &&
		    a >= m->base + ph->vaddr &&
		    a - (m->base + ph->vaddr) < ph->memsz)
			return true;
	}
	return false;
}

/* a string of the string table, "" for one past it */
static const char *str_at(const struct elf_module *m, uint32_t off)
{
	return off < m->strsz ? m->strtab + off : "";
}

static void sym_at(const struct elf_module *m, uint32_t i, struct elf_sym *s)
{
	memcpy(s, m->symtab + (size_t)i * 16, sizeof(*s));
}

static const char *sym_name(const struct elf_module *m,
			    const struct elf_sym *s)
{
	return str_at(m, s->name);
}

/* a word of the module, *ok false for one outside it */
static uint32_t rd32_in(const struct elf_module *m, uint64_t a, bool *ok)
{
	if (a > UINTPTR_MAX || !in_module(m, (uintptr_t)a, 4)) {
		*ok = false;
		return 0;
	}
	return rd32((uintptr_t)a);
}

/* how many symbols a GNU hash table covers, 0 for one that runs past the
 * module */
static uint32_t gnu_hash_count(const struct elf_module *m, uint64_t h)
{
	bool ok = true;
	uint32_t nbuckets = rd32_in(m, h, &ok);
	uint32_t symoffset = rd32_in(m, h + 4, &ok);
	uint32_t bloom_size = rd32_in(m, h + 8, &ok), i, max = 0;
	uint64_t buckets = h + 16 + (uint64_t)bloom_size * 4;
	uint64_t chain = buckets + (uint64_t)nbuckets * 4;

	for (i = 0; ok && i < nbuckets; i++) {
		uint32_t b = rd32_in(m, buckets + (uint64_t)i * 4, &ok);

		if (b > max)
			max = b;
	}
	if (max < symoffset)
		return ok ? symoffset : 0;
	while (ok && !(rd32_in(m, chain + (uint64_t)(max - symoffset) * 4,
			       &ok) & 1u))
		max++;
	return ok ? max + 1 : 0;
}

/* ---- imports ---- */
static uint32_t missing_called(struct missing *ms)
{
	if (ms->calls++ < 3)
		cdm_log("cdm: the module called %s, which nothing here "
			"answers; it was given 0", ms->name);
	return 0;
}

/* a stub of four words: r0 = its record, then on to missing_called, the
 * caller's lr untouched so that it returns to the caller */
static void *make_stub(struct elf_module *m, uint32_t i)
{
	uint32_t *s;

	if (m->stub_of[i] != NULL)
		return m->stub_of[i];
	s = m->stubs + (size_t)i * 4;
	s[0] = 0xe59f0000u;	/* ldr r0, [pc, #0]  (s + 8) */
	s[1] = 0xe59ff000u;	/* ldr pc, [pc, #0]  (s + 12) */
	s[2] = (uint32_t)(uintptr_t)&m->missing[i];
	s[3] = (uint32_t)(uintptr_t)missing_called;
	m->stub_of[i] = s;
	return s;
}

/* what symbol i stands for; *ok false where nothing does */
static uintptr_t symbol_value(struct elf_module *m, uint32_t i,
			      elf_resolver resolve, void *ctx, bool *ok)
{
	struct elf_sym s;
	const char *name;
	void *p;
	unsigned int type;

	*ok = true;
	if (i == 0)
		return 0;
	if (i >= m->nsyms) {
		*ok = false;
		return 0;
	}
	sym_at(m, i, &s);
	type = s.info & 15;
	if (s.shndx == SHN_ABS)
		return s.value;
	if (s.shndx != 0)
		return m->base + s.value;
	name = sym_name(m, &s);
	p = resolve(name, ctx);
	if (p != NULL)
		return (uintptr_t)p;
	if ((s.info >> 4) == STB_WEAK)
		return 0;
	if (m->missing[i].name == NULL) {
		m->missing[i].name = name;
		m->unresolved++;
		cdm_log("cdm: nothing here answers the module's import %s%s",
			name, type == STT_FUNC || type == 0 ?
			"" : " (data)");
	}
	if (type == STT_FUNC || type == 0)
		return (uintptr_t)make_stub(m, i);
	if (m->data_of[i] == NULL)
		m->data_of[i] = calloc(1, s.size > 256 && s.size < (1u << 20) ?
				       s.size : 256);
	*ok = m->data_of[i] != NULL;
	return (uintptr_t)m->data_of[i];
}

/* what the module calls in place of each function it imports
 * (elf_set_call_hook), or none */
static elf_call_hook call_hook;

void elf_set_call_hook(elf_call_hook hook)
{
	call_hook = hook;
}

/* an import's slot for calls: every PLT slot, and a GOT entry of a
 * function; the module's own symbols and imported data keep theirs */
static uintptr_t hook_import(struct elf_module *m, uint32_t i, uint32_t type,
			     uintptr_t v)
{
	struct elf_sym s;

	if (i == 0 || i >= m->nsyms)
		return v;
	sym_at(m, i, &s);
	if (s.shndx != 0)
		return v;
	if (type == R_ARM_GLOB_DAT && (s.info & 15) != STT_FUNC)
		return v;
	return call_hook(sym_name(m, &s), v);
}

static bool relocate(struct elf_module *m, uintptr_t rel, uint32_t size,
		     elf_resolver resolve, void *ctx, char *err, size_t errlen)
{
	uint32_t n = size / 8, k;

	for (k = 0; k < n; k++) {
		uintptr_t at = rel + (uintptr_t)k * 8;
		uint32_t off = rd32(at), info = rd32(at + 4);
		uint32_t type = info & 0xffu, sym = info >> 8;
		uintptr_t p = m->base + off, v;
		bool ok = true;

		if (type == R_ARM_NONE)
			continue;
		if (!in_module(m, p, 4)) {
			snprintf(err, errlen, "a relocation outside the module "
				 "(0x%08x)", (unsigned int)off);
			return false;
		}
		if (sym >= m->nsyms) {
			snprintf(err, errlen, "a relocation of symbol %u, past "
				 "its %u", (unsigned int)sym,
				 (unsigned int)m->nsyms);
			return false;
		}
		switch (type) {
		case R_ARM_RELATIVE:
			wr32(p, rd32(p) + (uint32_t)m->base);
			break;
		case R_ARM_ABS32:
			v = symbol_value(m, sym, resolve, ctx, &ok);
			wr32(p, rd32(p) + (uint32_t)v);
			break;
		case R_ARM_REL32:
			v = symbol_value(m, sym, resolve, ctx, &ok);
			wr32(p, rd32(p) + (uint32_t)(v - p));
			break;
		case R_ARM_GLOB_DAT:
		case R_ARM_JUMP_SLOT:
			v = symbol_value(m, sym, resolve, ctx, &ok);
			if (call_hook != NULL && v != 0)
				v = hook_import(m, sym, type, v);
			wr32(p, (uint32_t)v);
			break;
		case R_ARM_IRELATIVE: {
			/* an ifunc: the resolver the module has, told the
			 * hardware as glibc tells it */
			uint32_t (*fn)(uint32_t) = (uint32_t (*)(uint32_t))
				(m->base + rd32(p));

			if (!in_code(m, (uintptr_t)fn)) {
				snprintf(err, errlen, "an ifunc's resolver "
					 "outside its code");
				return false;
			}
			wr32(p, fn(HWCAP_ARM));
			break;
		}
		case R_ARM_TLS_DTPMOD32: {
			struct elf_sym s;

			if (sym != 0) {
				sym_at(m, sym, &s);
				if (s.shndx == 0) {
					cdm_log("cdm: a thread-local %s of "
						"another library is not had",
						sym_name(m, &s));
				}
			}
			wr32(p, m->id);
			break;
		}
		case R_ARM_TLS_DTPOFF32: {
			struct elf_sym s;
			uint32_t val = 0;

			if (sym != 0) {
				sym_at(m, sym, &s);
				val = s.value;
			}
			wr32(p, rd32(p) + val);
			break;
		}
		case R_ARM_TLS_TPOFF32:
			/* the initial-exec model reads the thread pointer
			 * itself, which glibc's layout of it would have to
			 * be for; counted, and left */
			m->tpoff_relocs++;
			break;
		default:
			snprintf(err, errlen, "a relocation of type %u, which "
				 "this loader does not do", (unsigned int)type);
			return false;
		}
		if (!ok) {
			snprintf(err, errlen, "no memory for one of its "
				 "imports");
			return false;
		}
	}
	return true;
}

/* DT_RELR: relative relocations packed as an address and bitmaps */
static bool relocate_relr(struct elf_module *m, uintptr_t relr, uint32_t size)
{
	uint32_t n = size / 4, k;
	uintptr_t where = 0;

	for (k = 0; k < n; k++) {
		uint32_t e = rd32(relr + (uintptr_t)k * 4);

		if ((e & 1u) == 0) {
			where = m->base + e;
			if (!in_module(m, where, 4))
				return false;
			wr32(where, rd32(where) + (uint32_t)m->base);
			where += 4;
		} else {
			uintptr_t p = where;
			uint32_t bits = e >> 1;

			while (bits != 0) {
				if (bits & 1u) {
					if (!in_module(m, p, 4))
						return false;
					wr32(p, rd32(p) + (uint32_t)m->base);
				}
				bits >>= 1;
				p += 4;
			}
			where += 31 * 4;
		}
	}
	return true;
}

static uint8_t *read_file(const char *path, size_t *len, char *err,
			  size_t errlen)
{
	FILE *f = fopen(path, "rb");
	uint8_t *buf;
	long size;

	if (f == NULL) {
		snprintf(err, errlen, "it could not be opened");
		return NULL;
	}
	fseek(f, 0, SEEK_END);
	size = ftell(f);
	fseek(f, 0, SEEK_SET);
	if (size <= 0 || (unsigned long)size > FILE_MAX) {
		fclose(f);
		snprintf(err, errlen, "its size (%ld bytes) is not that of "
			 "a module", size);
		return NULL;
	}
	buf = malloc((size_t)size);
	if (buf == NULL || fread(buf, 1, (size_t)size, f) != (size_t)size) {
		free(buf);
		fclose(f);
		snprintf(err, errlen, "it could not be read");
		return NULL;
	}
	fclose(f);
	*len = (size_t)size;
	return buf;
}

static void free_module(struct elf_module *m)
{
	unsigned int i;

	if (m == NULL)
		return;
	if (m->data_of != NULL) {
		for (i = 0; i < m->nsyms; i++)
			free(m->data_of[i]);
	}
	free(m->data_of);
	free(m->stub_of);
	free(m->missing);
	free(m->phdr);
#ifdef __vita__
	if (m->block > 0)
		sceKernelFreeMemBlock(m->block);
	if (m->stub_block > 0)
		sceKernelFreeMemBlock(m->stub_block);
	for (i = 0; i < (unsigned int)m->nsegs; i++)
		if (m->segs[i].uid > 0)
			sceKernelFreeMemBlock(m->segs[i].uid);
#endif
	free(m);
}

/* /proc/self/maps (vita/vproc) lists each loaded module's segments
 * under its path, as Linux lists a mapped library; called with
 * loaded_lock held whenever the loaded modules change. */
static void maps_note_modules(void)
{
	unsigned int i;
	int j;

	vproc_clear_regions();
	for (i = 0; i < MODULES_MAX; i++) {
		struct elf_module *m = loaded[i];

		if (m == NULL || m->phdr == NULL)
			continue;
		for (j = 0; j < m->phnum; j++) {
			const struct elf_phdr *ph = &m->phdr[j];

			if (ph->type != PT_LOAD || ph->memsz == 0)
				continue;
			vproc_add_region(m->base + ph->vaddr,
					 m->base + ph->vaddr + ph->memsz,
					 ph->flags & 7u, ph->offset & ~0xfffu,
					 m->path);
		}
	}
}

struct elf_module *elf_load(const char *path, elf_resolver resolve,
			    void *ctx, char *err, size_t errlen)
{
	struct elf_module *m;
	struct elf_ehdr eh;
	uint8_t *file;
	size_t len, got = 0, maxalign = 4096, need;
	bool segmented;
	uint32_t lo = 0xffffffffu, hi = 0, i;
	uintptr_t dyn = 0, rel = 0, jmprel = 0, relr = 0, hash = 0, gnuhash = 0;
	uint32_t ndyn = 0, k;
	uint32_t relsz = 0, pltrelsz = 0, relrsz = 0, pltrel = DT_REL;
	const char *base_name;
	int slot = -1;

	file = read_file(path, &len, err, errlen);
	if (file == NULL)
		return NULL;
	m = calloc(1, sizeof(*m));
	if (m == NULL) {
		free(file);
		snprintf(err, errlen, "no memory");
		return NULL;
	}
	base_name = strrchr(path, '/');
	snprintf(m->name, sizeof(m->name), "%s", base_name ? base_name + 1 : path);
	snprintf(m->path, sizeof(m->path), "%s", path);
	if (len < sizeof(eh)) {
		snprintf(err, errlen, "it is too short to be an ELF file");
		goto fail;
	}
	memcpy(&eh, file, sizeof(eh));
	if (memcmp(eh.ident, "\177ELF", 4) != 0 || eh.ident[4] != 1 ||
	    eh.ident[5] != 1) {
		snprintf(err, errlen, "it is not a 32-bit little-endian ELF "
			 "file");
		goto fail;
	}
	if (eh.type != ET_DYN || eh.machine != EM_ARM) {
		snprintf(err, errlen, "it is not an ARM shared object (type "
			 "%u, machine %u)", eh.type, eh.machine);
		goto fail;
	}
	cdm_log("cdm: %s is an ARM shared object, flags 0x%08x (%s float)",
		m->name, (unsigned int)eh.flags,
		(eh.flags & 0x400u) ? "hard" : (eh.flags & 0x200u) ? "soft" :
		"unstated");
	if (len == WIDEVINE_4_10_2662_3_BYTES &&
	    fnv1a(file, len) == WIDEVINE_4_10_2662_3_FNV)
		m->widevine_4_10_2662_3 = true;
	if (eh.phentsize != sizeof(struct elf_phdr) || eh.phnum == 0 ||
	    eh.phoff > len || (size_t)eh.phnum * sizeof(struct elf_phdr) >
	    len - eh.phoff) {
		snprintf(err, errlen, "its program headers are not readable");
		goto fail;
	}
	m->phnum = eh.phnum;
	m->phdr = malloc((size_t)eh.phnum * sizeof(struct elf_phdr));
	if (m->phdr == NULL) {
		snprintf(err, errlen, "no memory");
		goto fail;
	}
	memcpy(m->phdr, file + eh.phoff, (size_t)eh.phnum * sizeof(struct elf_phdr));
	for (i = 0; i < eh.phnum; i++) {
		struct elf_phdr *ph = &m->phdr[i];

		if (ph->type != PT_LOAD)
			continue;
		if (ph->offset > len || ph->filesz > len - ph->offset ||
		    ph->filesz > ph->memsz) {
			snprintf(err, errlen, "a segment runs past the file");
			goto fail;
		}
		cdm_log("cdm: a segment at 0x%08x, %u KB in memory, %u KB "
			"in the file, %s%s%s", (unsigned int)ph->vaddr,
			(unsigned int)(ph->memsz >> 10),
			(unsigned int)(ph->filesz >> 10),
			(ph->flags & 4) ? "r" : "-", (ph->flags & 2) ? "w" : "-",
			(ph->flags & 1) ? "x" : "-");
		if (ph->memsz > SPAN_MAX || ph->vaddr > 0xffffffffu - ph->memsz) {
			snprintf(err, errlen, "a segment runs past any address");
			goto fail;
		}
		if (ph->vaddr < lo)
			lo = ph->vaddr;
		if (ph->vaddr + ph->memsz > hi)
			hi = ph->vaddr + ph->memsz;
		if (ph->align > maxalign && ph->align <= 65536 &&
		    (ph->align & (ph->align - 1)) == 0)
			maxalign = ph->align;
	}
	if (hi <= lo) {
		snprintf(err, errlen, "it has nothing to load");
		goto fail;
	}
	if (hi - lo > SPAN_MAX) {
		snprintf(err, errlen, "it spans %u MB of addresses",
			 (unsigned int)((hi - lo) >> 20));
		goto fail;
	}
	lo &= ~0xfffu;
	hi = (hi + 0xfffu) & ~0xfffu;
	need = hi - lo;
	/* The segments keep their places relative to one another, as the code
	   reaches its data by offsets fixed when it was linked. A block an
	   application may run code from is 16 MB at most, so a module that
	   spans more is laid out a segment at a time through kubridge; the
	   harness does that too with CDM_SEGMENTED set. */
#ifdef __vita__
	segmented = need > VM_BLOCK_MAX;
#else
	segmented = getenv("CDM_SEGMENTED") != NULL;
#endif
	if (segmented) {
		if (!seg_layout(m, lo, need, err, errlen))
			goto fail;
	} else {
		m->mem = exec_alloc(m, need, maxalign, false, &got);
		if (m->mem == NULL) {
			snprintf(err, errlen, "no memory to run %u KB of code "
				 "from", (unsigned int)(need >> 10));
			goto fail;
		}
#ifdef __vita__
		m->size = got;
#endif
	}
	m->base = (uintptr_t)m->mem - lo;
	m->lo = (uintptr_t)m->mem;
	m->hi = (uintptr_t)m->mem + need;
	elf_thread_enter();
	if (!segmented)
		memset(m->mem, 0, need);
	for (i = 0; i < eh.phnum; i++) {
		struct elf_phdr *ph = &m->phdr[i];

		/* what the other headers name is in a segment, or is not
		 * read */
		if ((ph->type == PT_DYNAMIC || ph->type == PT_TLS ||
		     ph->type == PT_ARM_EXIDX) &&
		    (!in_module(m, m->base + ph->vaddr,
				ph->type == PT_TLS ? ph->filesz : ph->memsz) ||
		     ph->filesz > ph->memsz)) {
			snprintf(err, errlen, "a program header (type 0x%x) "
				 "names what is not in it",
				 (unsigned int)ph->type);
			goto fail;
		}
		switch (ph->type) {
		case PT_LOAD:
			memcpy((void *)(m->base + ph->vaddr), file + ph->offset,
			       ph->filesz);
			break;
		case PT_DYNAMIC:
			dyn = m->base + ph->vaddr;
			ndyn = ph->memsz / 8;
			break;
		case PT_TLS:
			m->tls_image = (const uint8_t *)(m->base + ph->vaddr);
			m->tls_filesz = ph->filesz;
			m->tls_memsz = ph->memsz;
			m->tls_align = ph->align ? ph->align : 4;
			if (ph->memsz > (1u << 20) || m->tls_align > 65536 ||
			    (m->tls_align & (m->tls_align - 1)) != 0) {
				snprintf(err, errlen, "its thread-local memory "
					 "is not as expected (%u bytes at %u)",
					 (unsigned int)ph->memsz,
					 (unsigned int)ph->align);
				goto fail;
			}
			break;
		case PT_ARM_EXIDX:
			m->exidx = m->base + ph->vaddr;
			m->exidx_count = (int)(ph->memsz / 8);
			break;
		default:
			break;
		}
	}
	free(file);
	file = NULL;
	if (dyn == 0) {
		snprintf(err, errlen, "it has no dynamic section");
		goto fail;
	}
	for (k = 0; k < ndyn; k++) {
		uint32_t tag = rd32(dyn + (uintptr_t)k * 8);
		uint32_t val = rd32(dyn + (uintptr_t)k * 8 + 4);
		uintptr_t a = m->base + val;

		if (tag == DT_NULL)
			break;
		switch (tag) {
		case DT_STRTAB: m->strtab = (const char *)a; break;
		case DT_STRSZ: m->strsz = val; break;
		case DT_SYMTAB: m->symtab = (const uint8_t *)a; break;
		case DT_HASH: hash = a; break;
		case DT_GNU_HASH: gnuhash = a; break;
		case DT_REL: rel = a; break;
		case DT_RELSZ: relsz = val; break;
		case DT_JMPREL: jmprel = a; break;
		case DT_PLTRELSZ: pltrelsz = val; break;
		case DT_PLTREL: pltrel = val; break;
		case DT_RELR: relr = a; break;
		case DT_RELRSZ: relrsz = val; break;
		case DT_INIT: m->init = a; break;
		case DT_FINI: m->fini = a; break;
		case DT_INIT_ARRAY: m->init_array = a; break;
		case DT_FINI_ARRAY: m->fini_array = a; break;
		case DT_INIT_ARRAYSZ: m->init_count = val / 4; break;
		case DT_FINI_ARRAYSZ: m->fini_count = val / 4; break;
		case DT_RELA:
			snprintf(err, errlen, "it has RELA relocations, which "
				 "ARM objects do not");
			goto fail;
		case DT_ANDROID_REL:
			snprintf(err, errlen, "it has Android's packed "
				 "relocations");
			goto fail;
		case DT_TEXTREL:
			cdm_log("cdm: the module relocates its own code");
			break;
		default:
			break;
		}
	}
	if (m->strtab == NULL || m->symtab == NULL) {
		snprintf(err, errlen, "it has no symbol table");
		goto fail;
	}
	if (m->strsz == 0 || !in_module(m, (uintptr_t)m->strtab, m->strsz) ||
	    m->strtab[m->strsz - 1] != '\0') {
		snprintf(err, errlen, "its string table is not readable");
		goto fail;
	}
	if ((rel != 0 && !in_module(m, rel, relsz)) ||
	    (jmprel != 0 && !in_module(m, jmprel, pltrelsz)) ||
	    (relr != 0 && !in_module(m, relr, relrsz))) {
		snprintf(err, errlen, "its relocations run past it");
		goto fail;
	}
	if ((m->init_count != 0 &&
	     !in_module(m, m->init_array, (size_t)m->init_count * 4)) ||
	    (m->fini_count != 0 &&
	     !in_module(m, m->fini_array, (size_t)m->fini_count * 4)) ||
	    (m->init != 0 && !in_code(m, m->init)) ||
	    (m->fini != 0 && !in_code(m, m->fini))) {
		snprintf(err, errlen, "its initialisers are not in it");
		goto fail;
	}
	if (pltrel != DT_REL) {
		snprintf(err, errlen, "its PLT relocations are not REL");
		goto fail;
	}
	/* the libraries it was linked against, whose functions the
	 * resolver stands in for */
	{
		char libs[112];
		size_t at = 0;

		libs[0] = '\0';
		for (k = 0; k < ndyn; k++) {
			uint32_t tag = rd32(dyn + (uintptr_t)k * 8);
			uint32_t val = rd32(dyn + (uintptr_t)k * 8 + 4);

			if (tag == DT_NULL)
				break;
			if (tag == DT_NEEDED && at + 2 < sizeof(libs)) {
				int w = snprintf(libs + at, sizeof(libs) - at,
						 "%s%s", at ? " " : "",
						 str_at(m, val));
				if (w > 0)
					at += (size_t)w;
				if (at >= sizeof(libs))
					at = sizeof(libs) - 1;
			} else if (tag == DT_SONAME) {
				cdm_log("cdm: its name for itself is %s",
					str_at(m, val));
			}
		}
		cdm_log("cdm: it was linked against %s", at ? libs : "nothing");
	}
	if (gnuhash != 0)
		m->nsyms = gnu_hash_count(m, gnuhash);
	else if (hash != 0)
		m->nsyms = in_module(m, hash, 8) ? rd32(hash + 4) : 0;
	else if ((uintptr_t)m->strtab > (uintptr_t)m->symtab)
		m->nsyms = (uint32_t)(((uintptr_t)m->strtab -
				       (uintptr_t)m->symtab) / 16);
	if (m->nsyms == 0 || m->nsyms > 1000000 ||
	    !in_module(m, (uintptr_t)m->symtab, (size_t)m->nsyms * 16)) {
		snprintf(err, errlen, "its symbol table's size is not known");
		goto fail;
	}
	m->missing = calloc(m->nsyms, sizeof(*m->missing));
	m->stub_of = calloc(m->nsyms, sizeof(*m->stub_of));
	m->data_of = calloc(m->nsyms, sizeof(*m->data_of));
	m->stubs = segmented ? seg_stubs(m, (size_t)m->nsyms * 16) :
		exec_alloc(m, (size_t)m->nsyms * 16, 4096, true, &got);
	if (m->missing == NULL || m->stub_of == NULL || m->data_of == NULL ||
	    m->stubs == NULL) {
		snprintf(err, errlen, "no memory for its symbols");
		goto fail;
	}
	pthread_mutex_lock(&loaded_lock);
	for (i = 0; i < MODULES_MAX; i++) {
		if (loaded[i] == NULL) {
			loaded[i] = m;
			slot = (int)i;
			break;
		}
	}
	if (slot >= 0)
		maps_note_modules();
	pthread_mutex_unlock(&loaded_lock);
	if (slot < 0) {
		snprintf(err, errlen, "too many modules are loaded");
		goto fail;
	}
	m->id = (uint32_t)slot + 1;
	if (m->tls_memsz != 0) {
		if (pthread_key_create(&m->tls_key, free) != 0) {
			snprintf(err, errlen, "no thread-local key");
			goto fail_slot;
		}
		m->tls_keyed = true;
	}
	if (relr != 0 && !relocate_relr(m, relr, relrsz)) {
		snprintf(err, errlen, "its packed relocations run past it");
		goto fail_slot;
	}
	if (rel != 0 && !relocate(m, rel, relsz, resolve, ctx, err, errlen))
		goto fail_slot;
	if (jmprel != 0 &&
	    !relocate(m, jmprel, pltrelsz, resolve, ctx, err, errlen))
		goto fail_slot;
	cdm_log("cdm: %u symbols, %u imports with nothing to answer them, "
		"%u initial-exec thread-local relocations left as they were; "
		"%u KB at 0x%08x", (unsigned int)m->nsyms, m->unresolved,
		m->tpoff_relocs, (unsigned int)(need >> 10),
		(unsigned int)m->lo);
	if (segmented) {
		if (!seg_finish(m, err, errlen))
			goto fail_slot;
	} else {
		{
			unsigned int svcs = patch_svcs(m, m->mem, need);
			if (svcs != 0)
				cdm_log("cdm: patched %u raw svc instruction(s) for emulation",
					svcs);
		}
		exec_sync(m, m->mem, need, false);
		exec_sync(m, m->stubs, (size_t)m->nsyms * 16, true);
	}
	/* what the log has so far, written before any of its code runs */
	cdm_log("cdm: running its initialisers");
	if (!cdm_log_settle(3000))
		cdm_log("cdm: the log was not written in 3 s; going on");
	{
		static char arg0[] = "vitasurf";
		static char *argv[] = { arg0, NULL };
		static char *envp[] = { NULL };
		typedef void (*init_fn)(int, char **, char **);

		if (m->init != 0)
			((init_fn)m->init)(1, argv, envp);
		for (i = 0; i < m->init_count; i++) {
			uint32_t f = rd32(m->init_array + (uintptr_t)i * 4);

			if (f == 0 || f == 0xffffffffu)
				continue;
			if (!in_code(m, f)) {
				cdm_log("cdm: initialiser %u is at 0x%08x, "
					"outside its code; not run",
					(unsigned int)i, (unsigned int)f);
				continue;
			}
			((init_fn)(uintptr_t)f)(1, argv, envp);
		}
	}
	cdm_log("cdm: its %u initialisers ran", m->init_count +
		(m->init ? 1u : 0u));
	return m;

fail_slot:
	pthread_mutex_lock(&loaded_lock);
	loaded[slot] = NULL;
	maps_note_modules();
	pthread_mutex_unlock(&loaded_lock);
fail:
	free(file);
	free_module(m);
	return NULL;
}

void *elf_symbol(struct elf_module *m, const char *name)
{
	uint32_t i;

	for (i = 1; i < m->nsyms; i++) {
		struct elf_sym s;

		sym_at(m, i, &s);
		if (s.shndx != 0 && strcmp(sym_name(m, &s), name) == 0 &&
		    in_module(m, m->base + s.value, 1))
			return (void *)(m->base + s.value);
	}
	return NULL;
}

void elf_unload(struct elf_module *m)
{
	uint32_t i;

	if (m == NULL)
		return;
	for (i = m->fini_count; i > 0; i--) {
		uint32_t f = rd32(m->fini_array + (uintptr_t)(i - 1) * 4);

		if (f != 0 && f != 0xffffffffu && in_code(m, f))
			((void (*)(void))(uintptr_t)f)();
	}
	if (m->fini != 0)
		((void (*)(void))m->fini)();
	pthread_mutex_lock(&loaded_lock);
	for (i = 0; i < MODULES_MAX; i++)
		if (loaded[i] == m)
			loaded[i] = NULL;
	maps_note_modules();
	pthread_mutex_unlock(&loaded_lock);
	if (m->tls_keyed)
		pthread_key_delete(m->tls_key);
#ifndef __vita__
	/* the mappings stay: the unwinder or a thread may still hold an
	 * address in them, and a test process ends soon after */
#endif
	free_module(m);
}

bool elf_find_exidx(uintptr_t pc, uintptr_t *exidx, int *count)
{
	unsigned int i;
	bool found = false;

	pthread_mutex_lock(&loaded_lock);
	for (i = 0; i < MODULES_MAX; i++) {
		struct elf_module *m = loaded[i];

		if (m != NULL && pc >= m->lo && pc < m->hi && m->exidx) {
			*exidx = m->exidx;
			*count = m->exidx_count;
			found = true;
			break;
		}
	}
	pthread_mutex_unlock(&loaded_lock);
	return found;
}

int elf_iterate_phdr(int (*cb)(uintptr_t base, const char *name,
			       const void *phdr, int phnum, void *ctx),
		     void *ctx)
{
	struct elf_module *list[MODULES_MAX];
	unsigned int i, n = 0;
	int r = 0;

	pthread_mutex_lock(&loaded_lock);
	for (i = 0; i < MODULES_MAX; i++)
		if (loaded[i] != NULL)
			list[n++] = loaded[i];
	pthread_mutex_unlock(&loaded_lock);
	for (i = 0; i < n && r == 0; i++)
		r = cb(list[i]->base, list[i]->name, list[i]->phdr,
		       list[i]->phnum, ctx);
	return r;
}

void *elf_tls_get(uint32_t module, uint32_t offset)
{
	struct elf_module *m = NULL;
	uint8_t *block;

	pthread_mutex_lock(&loaded_lock);
	if (module >= 1 && module <= MODULES_MAX)
		m = loaded[module - 1];
	pthread_mutex_unlock(&loaded_lock);
	if (m == NULL || !m->tls_keyed)
		return NULL;
	block = pthread_getspecific(m->tls_key);
	if (block == NULL) {
		size_t align = m->tls_align < sizeof(void *) ?
			sizeof(void *) : m->tls_align;
		void *p = NULL;

#ifdef __vita__
		p = memalign(align, m->tls_memsz + 1);
#else
		if (posix_memalign(&p, align, m->tls_memsz + 1) != 0)
			p = NULL;
#endif
		if (p == NULL)
			return NULL;
		block = p;
		memcpy(block, m->tls_image, m->tls_filesz);
		memset(block + m->tls_filesz, 0, m->tls_memsz - m->tls_filesz);
		pthread_setspecific(m->tls_key, block);
	}
	return offset <= m->tls_memsz ? block + offset : NULL;
}
