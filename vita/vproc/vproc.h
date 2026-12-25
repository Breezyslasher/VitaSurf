/*
 * vproc - Linux file syscall compatibility + virtual filesystem for PS Vita
 *
 * Emulates the Linux calls openat / open / read / pread / close / lseek /
 * fstat on a small in-process virtual filesystem (VFS). Files in the VFS
 * come from *providers*: callbacks (or static buffers) registered at a path.
 * Every path and fd the VFS does not own is forwarded unchanged to the real
 * implementation, so ordinary file access keeps working.
 *
 * Built-in providers (disable with -DVPROC_NO_BUILTIN_PROCFS):
 *   /proc/self/maps       the loaded Vita modules, the thread's stack, the heap
 *                         and other memory blocks + vproc_add_region()
 *   /proc/self/status     name, pid and memory sizes; no line for what the
 *                         Vita does not say
 *   /proc/meminfo         the app's memory budget
 *   /proc/self/net/unix   header only (the Vita has no AF_UNIX sockets)
 * with the usual procfs aliases: /proc/<pid>/..., /proc/thread-self/...,
 * /proc/net/... all resolve to /proc/self/...
 *
 * Three ways to hook it in (see README.md):
 *   1. Call vproc_openat()/vproc_read()/vproc_close() directly.
 *   2. Link with -DVPROC_WRAP and -Wl,--wrap=openat,--wrap=open,--wrap=read,
 *      --wrap=close,--wrap=lseek,--wrap=fstat
 *   3. so_loader ports: put vproc_* in the dynlib import table and build
 *      with -DVPROC_LINUX_ABI so Linux/bionic flag, AT_FDCWD and errno
 *      values are translated.
 */
#ifndef VPROC_H
#define VPROC_H

#include <stdarg.h>
#include <stddef.h>
#include <stdio.h>
#include <stdint.h>
#include <sys/types.h>
#include <sys/stat.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Virtual fds are VPROC_FD_BASE .. VPROC_FD_BASE+VPROC_MAX_FILES-1. That
 * range is reserved: fds in it that are not open return EBADF and are never
 * forwarded to the native libc. Keep it clear of newlib's fd range. */
#ifndef VPROC_FD_BASE
#define VPROC_FD_BASE 0x6000
#endif
#ifndef VPROC_MAX_FILES
#define VPROC_MAX_FILES 64
#endif
/* Longest virtual path (including the NUL). */
#ifndef VPROC_PATH_MAX
#define VPROC_PATH_MAX 256
#endif

#define VPROC_R 4u
#define VPROC_W 2u
#define VPROC_X 1u

/* ------------------------------------------------------------------ */
/* Emulated calls                                                      */
/* ------------------------------------------------------------------ */
/* On failure these return -1 and set errno. With VPROC_LINUX_ABI, flags,
 * AT_FDCWD (-100) and errno use Linux/ARM values. */
int     vproc_openat(int dirfd, const char *path, int flags, ...);
int     vproc_open(const char *path, int flags, ...);
ssize_t vproc_read(int fd, void *buf, size_t count);
ssize_t vproc_pread(int fd, void *buf, size_t count, off_t offset);
int     vproc_close(int fd);
off_t   vproc_lseek(int fd, off_t offset, int whence);
int     vproc_fstat(int fd, struct stat *st);
/* stat() and fopen() on virtual paths (others are forwarded). A virtual
 * FILE* reads through vproc_read(); fdopen() on a virtual fd does not work,
 * because newlib's stdio reads with its internal _read(). */
int     vproc_stat(const char *path, struct stat *st);
FILE   *vproc_fopen(const char *path, const char *mode);

/* 1 if fd is an open virtual fd. */
int vproc_is_virtual_fd(int fd);

/* ------------------------------------------------------------------ */
/* Virtual filesystem                                                  */
/* ------------------------------------------------------------------ */
/* Output buffer handed to a provider's generate() callback. */
typedef struct vproc_buf vproc_buf;
/* Both return 0, or -1 on out-of-memory (generate() may then just return). */
int vproc_buf_append(vproc_buf *b, const void *data, size_t len);
int vproc_buf_printf(vproc_buf *b, const char *fmt, ...)
#if defined(__GNUC__)
    __attribute__((format(printf, 2, 3)))
#endif
    ;
int vproc_buf_vprintf(vproc_buf *b, const char *fmt, va_list ap);

/* fstat() reports st_size 0, like Linux procfs files. */
#define VPROC_PROVIDER_SIZE_UNKNOWN 1u

typedef struct {
    /* Required. Called once per successful open(), outside vproc's locks,
     * to produce that handle's content. The content is a snapshot: later
     * reads of that handle never call back. Return 0, or a positive errno
     * value (ENOENT, EACCES, ...) to make open() fail with it. May be called
     * from several threads at once. */
    int  (*generate)(void *ctx, vproc_buf *out);
    /* Optional. Called once when the provider has been unregistered and no
     * open() is still inside generate(). Use it to free ctx. */
    void (*release)(void *ctx);
    void    *ctx;
    unsigned flags; /* VPROC_PROVIDER_* */
} vproc_provider;

/*
 * Register a read-only virtual file at an absolute path (e.g.
 * "/sys/devices/system/cpu/possible"). The path is normalised ("//", ".",
 * ".." are resolved). Its parent components become virtual directories.
 * Returns 0, or -1 with errno: EINVAL (bad path / no generate), EEXIST (path
 * taken, or is already a virtual directory), ENOTDIR (a parent is a virtual
 * file), ENAMETOOLONG, ENOMEM.
 */
int vproc_vfs_register(const char *path, const vproc_provider *p);
/* Same, serving a private copy of data[0..len). */
int vproc_vfs_register_static(const char *path, const void *data, size_t len);
/* Remove a file. Handles that are already open keep their content.
 * Returns 0, or -1 with errno ENOENT. */
int vproc_vfs_unregister(const char *path);

/*
 * Claim a directory prefix (e.g. "/proc", "/sys"): every path at or under it
 * is served by the VFS only, and unregistered names give ENOENT instead of
 * reaching the native filesystem. The built-in procfs claims "/proc".
 * Returns 0, or -1 with errno EINVAL / ENOMEM / EEXIST.
 */
int vproc_vfs_claim_prefix(const char *prefix);
int vproc_vfs_unclaim_prefix(const char *prefix);

/* Toggle the /proc/<pid>, /proc/thread-self, /proc/net -> /proc/self
 * aliases (on by default). */
void vproc_vfs_set_proc_alias(int enabled);

/* Number of virtual fds currently open (diagnostics / leak checks). */
int vproc_open_handles(void);

/*
 * Close every virtual fd, unregister every provider (calling release()),
 * drop all claims and extra regions. The built-in providers come back on
 * the next open. Do not call while other threads are using vproc.
 */
void vproc_vfs_reset(void);

/* Translate a native errno value to the Linux value (identity on Linux). */
int vproc_errno_to_linux(int e);

/* ------------------------------------------------------------------ */
/* /proc/self/maps extra regions                                       */
/* ------------------------------------------------------------------ */
/*
 * Register an extra memory region to show in /proc/self/maps, e.g. the
 * text/data segments of an Android .so loaded by so_loader, so code that
 * scans maps for "libfoo.so" finds it. perms = VPROC_R|VPROC_W|VPROC_X.
 * Returns 0 on success, -1 if the table is full.
 */
int  vproc_add_region(uintptr_t start, uintptr_t end, unsigned perms,
                      uint32_t offset, const char *name);
void vproc_clear_regions(void);

/*
 * Drop the cached memory-block layout /proc/self/maps is built from, after
 * allocating or freeing a kernel memory block. The cache also expires by
 * itself, and vproc_add_region()/vproc_clear_regions() drop it too.
 */
void vproc_maps_changed(void);

#ifdef __cplusplus
}
#endif
#endif
