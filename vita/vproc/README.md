# vproc: Linux file calls and a virtual filesystem

vproc emulates the Linux file calls `openat`, `open`, `read`, `pread`, `close`,
`lseek`, `fstat`, `stat` and `fopen` over a small in-process virtual filesystem
(VFS). Files in the VFS come from **providers**: callbacks or static buffers
registered at a path. Any path or fd the VFS does not own goes to newlib
unchanged, so ordinary file access keeps working. It is `vproc.c` and
`vproc.h`, with no dependencies beyond newlib and pthread.

## In VitaSurf

CMakeLists.txt (`VITASURF_VPROC`, default ON) compiles it with `VPROC_WRAP`,
`VPROC_WRAP_PREAD`, `VPROC_WRAP_STAT` and `VPROC_WRAP_STDIO` and links with
`-Wl,--wrap` for `open`, `openat`, `read`, `close`, `lseek`, `fstat`, `pread`,
`stat` and `fopen`. That covers every object in the link, so NetSurf's libraries
and newlib's own calls to those names go through vproc. The checks are cheap:

- a relative path is passed straight on;
- an absolute path is looked up in the registry;
- an fd is range-checked.

The only virtual files are the built-ins below. `/proc` does not exist on the
Vita, so nothing that worked before changes. `-DVITASURF_VPROC=OFF` links the
calls straight to newlib. The startup log line "vproc:" says it is on.

To add a file, register a provider before NetSurf reads it, for example from
`vita_platform_init()`.

## Built-in files

| Path | Content |
|---|---|
| `/proc/self/maps` | Built when opened from the loaded Vita modules' segments (`sceKernelGetModuleList` / `sceKernelGetModuleInfo`), the calling thread's stack, any regions you register, and the heap and other memory blocks, found by asking the kernel which block holds an address 64 KB apart. The block layout is cached until `vproc_maps_changed()`, `vproc_add_region()`, `vproc_clear_regions()`, or for a minute, since each walk is thousands of kernel calls. Uses the Linux line format. |
| `/proc/self/net/unix` | Only the header line. The Vita has no AF_UNIX sockets, so an empty table is the correct answer. |
| `/proc/self/status` | Name, state, pid and memory sizes. What the Vita does not say (the parent, users, the thread count, a tracer) has no line. |
| `/proc/meminfo` | The app's memory budget, with malloc's free memory counted in `MemAvailable`. Opening it fails with `EIO` where the system does not give the budget. |

The usual procfs aliases work: `/proc/<pid>/…`, `/proc/thread-self/…` and `/proc/net/…` all resolve to `/proc/self/…`. vproc claims `/proc`, so any other name under it fails with `ENOENT` on every platform. Build with `-DVPROC_NO_BUILTIN_PROCFS` to leave these files out.

## Virtual files of your own

```c
#include "vproc.h"

/* Fixed content (vproc keeps a copy) */
vproc_vfs_register_static("/etc/os-release", "NAME=PSVita\n", 12);

/* Generated content: called once per open(), outside vproc's locks */
static int gen_status(void *ctx, vproc_buf *out)
{
    vproc_buf_printf(out, "uptime %u\n", (unsigned)get_uptime());
    return 0; /* or a positive errno such as EACCES to fail the open */
}
vproc_provider p = { gen_status, NULL /* release(ctx) */, NULL /* ctx */, 0 };
vproc_vfs_register("/sys/kernel/status", &p);

/* Optionally keep a directory away from the native filesystem */
vproc_vfs_claim_prefix("/sys");
```

Semantics:

- **Snapshots.** Each `open` runs the provider once. That handle then reads its own copy, so content never changes under a reader, as with Linux procfs.
- **Read-only files.** Opening one for write or with `O_TRUNC` fails with `EACCES`. `O_CREAT|O_EXCL` gives `EEXIST`, and `O_DIRECTORY` on a file gives `ENOTDIR`.
- **Directories.** The parents of registered files are virtual directories. You can open them (`read` gives `EISDIR`) and use them as the `dirfd` of `openat`, for example `openat(dirfd_of("/proc/self"), "maps", O_RDONLY)`.
- **Path normalisation.** Paths are normalised (`//`, `.`, `..`). A trailing `/` on a file gives `ENOTDIR`.
- **`fstat`/`stat` sizes.** They report the content's length. A provider flagged `VPROC_PROVIDER_SIZE_UNKNOWN` reports 0, as procfs files do.
- **Unregistering.** `vproc_vfs_unregister` is safe while handles are open: they keep their content. `release(ctx)` runs once no `open` is still inside the provider.
- **Teardown.** `vproc_vfs_reset()` closes every virtual fd and drops every provider, claim and region. `vproc_open_handles()` counts open virtual fds, for leak checks.

## File descriptors

- **Reserved range.** Virtual fds are `VPROC_FD_BASE` (0x6000) to `VPROC_FD_BASE + VPROC_MAX_FILES - 1` (64 fds by default; both can be overridden with `-D`).
- **Not forwarded.** An fd in that range that is not open gives `EBADF`; it is never passed to newlib. A native fd that lands in the range is closed and the open fails with `EMFILE`, so the two can never be confused.
- **Allocation and offsets.** Each open gets the lowest free slot and its own offset. A table that is full gives `EMFILE`.
- **Thread safety.** Every call is thread-safe. Concurrent `read`s on one fd each get a distinct part of the file, as on Linux.

## Other ways to hook it in

Without `--wrap`, call `vproc_openat(AT_FDCWD, "/proc/self/maps", O_RDONLY)`,
`vproc_fopen(...)` and so on directly. newlib has no `openat`, so a relative
`openat` with a native `dirfd` fails with `EBADF`; absolute and `AT_FDCWD`
paths go to `open`.

### Android `.so` loaded with so_loader

Build with `-DVPROC_LINUX_ABI`. This translates the Linux/ARM `O_*` flags and `AT_FDCWD` (-100) into newlib's values. It also reports errno in Linux numbering: newlib differs for `ENAMETOOLONG`, `ENOSYS`, `ELOOP`, `ENOTSUP` and others. Add `-DVPROC_NATIVE_ERRNO` if your `__errno` shim already translates.

Then point the imports at vproc in your dynlib table:
```c
{ "openat", (uintptr_t)&vproc_openat },
{ "open",   (uintptr_t)&vproc_open   },
{ "read",   (uintptr_t)&vproc_read   },
{ "pread",  (uintptr_t)&vproc_pread  },
{ "close",  (uintptr_t)&vproc_close  },
{ "lseek",  (uintptr_t)&vproc_lseek  },
{ "fstat",  (uintptr_t)&vproc_fstat  }, // only if your struct stat matches bionic's; otherwise keep your existing fstat shim
```
The loaded `.so` isn't a Vita module, so register its segments. Code that scans maps for `libfoo.so` will then find them:
```c
vproc_add_region((uintptr_t)so.text_base, (uintptr_t)so.text_base + so.text_size,
                 VPROC_R | VPROC_X, 0, "/data/app/lib/libfoo.so");
vproc_add_region((uintptr_t)so.data_base, (uintptr_t)so.data_base + so.data_size,
                 VPROC_R | VPROC_W, 0, "/data/app/lib/libfoo.so");
```

### C. Call it directly
`vproc_openat(AT_FDCWD, "/proc/self/maps", O_RDONLY)`, `vproc_fopen("/proc/self/maps", "r")` and so on.

## Limitations
- `fdopen()` on a virtual fd does not work. newlib's stdio reads through its internal `_read`, which never reaches the wrapped `read`. Use `vproc_fopen` (or `VPROC_WRAP_STDIO`) instead.
- **Read-only.** No virtual file can be written, created or renamed, and directories can't be listed (`getdents`/`opendir`).
- **Dynamic content is a snapshot per open.** A provider can't stream content that grows while a reader holds it open.
- **Unwrapped calls bypass vproc.** `access`, `lstat`, `fstatat` and `dup` of a virtual fd are not emulated. `stat` and `fstat` use the native `struct stat`; with so_loader, keep your bionic `stat` shim and call `vproc_stat`/`vproc_fstat` from it.

## Tests

`tests/vproc/run-native.sh` builds and runs the suite (`vproc_tests.c`) under
AddressSanitizer and UBSan, with `-DVPROC_LINUX_ABI`, and under
ThreadSanitizer. It also runs `wrap-test.c`, which links the plain libc names
with `--wrap` the way VitaSurf does and walks NetSurf's file fetcher pattern
(`stat`, `fopen`, `fread` up to `st_size`) over virtual and real files.
`tests/vproc/CMakeLists.txt` builds the same suite as a Vita app,
`vproc_test.vpk`, which writes `ux0:data/vproc_test/results.txt`.
