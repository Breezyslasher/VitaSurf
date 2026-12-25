/*
 * vproc - Linux file syscall compatibility + virtual filesystem for PS Vita.
 * See vproc.h for the API and README.md for how to hook it in.
 *
 * Structure:
 *   - ABI translation (Linux/ARM flag, AT_FDCWD and errno values)
 *   - vproc_buf, the provider output buffer
 *   - the VFS registry: providers by canonical path, claimed prefixes
 *   - the fd table: virtual handles with private snapshots and offsets
 *   - the emulated calls, which forward everything not virtual
 *   - built-in procfs providers
 *
 * Locking: g_vfs_lock guards the registry, g_fd_lock the fd table and
 * g_region_lock the extra maps regions. No two are ever held at once, and
 * provider callbacks run with none held.
 */
#ifndef _GNU_SOURCE
#define _GNU_SOURCE /* fopencookie */
#endif
#include "vproc.h"

#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <pthread.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#ifdef __vita__
#include <malloc.h>
#include <psp2/appmgr.h>
#include <psp2/kernel/modulemgr.h>
#include <psp2/kernel/processmgr.h>
#include <psp2/kernel/sysmem.h>
#include <psp2/kernel/threadmgr.h>
#endif

#ifndef AT_FDCWD
#define AT_FDCWD -2 /* newlib value */
#endif
#ifndef SSIZE_MAX
#define SSIZE_MAX ((ssize_t)(~(size_t)0 >> 1))
#endif

/* newlib has no openat(); glibc and friends do. */
#if !defined(__vita__) && !defined(VPROC_NO_NATIVE_OPENAT)
#define VPROC_HAVE_NATIVE_OPENAT 1
#endif

#define VPROC_MAX_EXTRA   64
#define VPROC_MAX_REGIONS 512
#define VPROC_MAX_CLAIMS  16
#define VPROC_PAGE        0x1000u

/* ------------------------------------------------------------------ */
/* ABI translation                                                     */
/* ------------------------------------------------------------------ */
/* Open-flag bits vproc itself cares about, independent of the ABI. */
#define VF_CREAT     1u
#define VF_EXCL      2u
#define VF_TRUNC     4u
#define VF_DIRECTORY 8u

#ifdef VPROC_LINUX_ABI
/* Linux/ARM (bionic) values */
#define LX_AT_FDCWD    (-100)
#define LX_O_CREAT     000000100
#define LX_O_EXCL      000000200
#define LX_O_NOCTTY    000000400
#define LX_O_TRUNC     000001000
#define LX_O_APPEND    000002000
#define LX_O_NONBLOCK  000004000
#define LX_O_DIRECTORY 000040000
#define LX_O_NOFOLLOW  000100000
#define LX_O_CLOEXEC   002000000

static int lx_to_native_flags(int f)
{
    int o = f & 3; /* O_RDONLY/O_WRONLY/O_RDWR are identical */
    if (f & LX_O_CREAT)     o |= O_CREAT;
    if (f & LX_O_EXCL)      o |= O_EXCL;
    if (f & LX_O_TRUNC)     o |= O_TRUNC;
    if (f & LX_O_APPEND)    o |= O_APPEND;
    if (f & LX_O_NONBLOCK)  o |= O_NONBLOCK;
#ifdef O_DIRECTORY
    if (f & LX_O_DIRECTORY) o |= O_DIRECTORY;
#endif
#ifdef O_NOFOLLOW
    if (f & LX_O_NOFOLLOW)  o |= O_NOFOLLOW;
#endif
#ifdef O_CLOEXEC
    if (f & LX_O_CLOEXEC)   o |= O_CLOEXEC;
#endif
    (void)LX_O_NOCTTY;
    return o;
}

static unsigned decode_vflags(int f)
{
    unsigned v = 0;
    if (f & LX_O_CREAT)     v |= VF_CREAT;
    if (f & LX_O_EXCL)      v |= VF_EXCL;
    if (f & LX_O_TRUNC)     v |= VF_TRUNC;
    if (f & LX_O_DIRECTORY) v |= VF_DIRECTORY;
    return v;
}
#define CREAT_BIT LX_O_CREAT
#else
#define lx_to_native_flags(f) (f)
static unsigned decode_vflags(int f)
{
    unsigned v = 0;
    if (f & O_CREAT) v |= VF_CREAT;
    if (f & O_EXCL)  v |= VF_EXCL;
    if (f & O_TRUNC) v |= VF_TRUNC;
#ifdef O_DIRECTORY
    if (f & O_DIRECTORY) v |= VF_DIRECTORY;
#endif
    return v;
}
#define CREAT_BIT O_CREAT
#endif

static int is_cwd_fd(int dirfd)
{
#ifdef LX_AT_FDCWD
    if (dirfd == LX_AT_FDCWD) return 1;
#endif
    return dirfd == AT_FDCWD;
}

/* native errno -> Linux errno. An if-chain, not a switch: several names
 * share a value on some C libraries (EAGAIN/EWOULDBLOCK, ENOTSUP/EOPNOTSUPP). */
int vproc_errno_to_linux(int e)
{
    static const int map[][2] = {
#define M(name, lx) { name, lx },
#ifdef EPERM
        M(EPERM, 1)
#endif
#ifdef ENOENT
        M(ENOENT, 2)
#endif
#ifdef ESRCH
        M(ESRCH, 3)
#endif
#ifdef EINTR
        M(EINTR, 4)
#endif
#ifdef EIO
        M(EIO, 5)
#endif
#ifdef ENXIO
        M(ENXIO, 6)
#endif
#ifdef E2BIG
        M(E2BIG, 7)
#endif
#ifdef ENOEXEC
        M(ENOEXEC, 8)
#endif
#ifdef EBADF
        M(EBADF, 9)
#endif
#ifdef ECHILD
        M(ECHILD, 10)
#endif
#ifdef EAGAIN
        M(EAGAIN, 11)
#endif
#ifdef EWOULDBLOCK
        M(EWOULDBLOCK, 11)
#endif
#ifdef ENOMEM
        M(ENOMEM, 12)
#endif
#ifdef EACCES
        M(EACCES, 13)
#endif
#ifdef EFAULT
        M(EFAULT, 14)
#endif
#ifdef EBUSY
        M(EBUSY, 16)
#endif
#ifdef EEXIST
        M(EEXIST, 17)
#endif
#ifdef EXDEV
        M(EXDEV, 18)
#endif
#ifdef ENODEV
        M(ENODEV, 19)
#endif
#ifdef ENOTDIR
        M(ENOTDIR, 20)
#endif
#ifdef EISDIR
        M(EISDIR, 21)
#endif
#ifdef EINVAL
        M(EINVAL, 22)
#endif
#ifdef ENFILE
        M(ENFILE, 23)
#endif
#ifdef EMFILE
        M(EMFILE, 24)
#endif
#ifdef ENOTTY
        M(ENOTTY, 25)
#endif
#ifdef ETXTBSY
        M(ETXTBSY, 26)
#endif
#ifdef EFBIG
        M(EFBIG, 27)
#endif
#ifdef ENOSPC
        M(ENOSPC, 28)
#endif
#ifdef ESPIPE
        M(ESPIPE, 29)
#endif
#ifdef EROFS
        M(EROFS, 30)
#endif
#ifdef EMLINK
        M(EMLINK, 31)
#endif
#ifdef EPIPE
        M(EPIPE, 32)
#endif
#ifdef EDOM
        M(EDOM, 33)
#endif
#ifdef ERANGE
        M(ERANGE, 34)
#endif
#ifdef EDEADLK
        M(EDEADLK, 35)
#endif
#ifdef ENAMETOOLONG
        M(ENAMETOOLONG, 36)
#endif
#ifdef ENOLCK
        M(ENOLCK, 37)
#endif
#ifdef ENOSYS
        M(ENOSYS, 38)
#endif
#ifdef ENOTEMPTY
        M(ENOTEMPTY, 39)
#endif
#ifdef ELOOP
        M(ELOOP, 40)
#endif
#ifdef EOVERFLOW
        M(EOVERFLOW, 75)
#endif
#ifdef EILSEQ
        M(EILSEQ, 84)
#endif
#ifdef ENOTSOCK
        M(ENOTSOCK, 88)
#endif
#ifdef EDESTADDRREQ
        M(EDESTADDRREQ, 89)
#endif
#ifdef EMSGSIZE
        M(EMSGSIZE, 90)
#endif
#ifdef EPROTOTYPE
        M(EPROTOTYPE, 91)
#endif
#ifdef ENOPROTOOPT
        M(ENOPROTOOPT, 92)
#endif
#ifdef EPROTONOSUPPORT
        M(EPROTONOSUPPORT, 93)
#endif
#ifdef EOPNOTSUPP
        M(EOPNOTSUPP, 95)
#endif
#ifdef ENOTSUP
        M(ENOTSUP, 95)
#endif
#ifdef EAFNOSUPPORT
        M(EAFNOSUPPORT, 97)
#endif
#ifdef EADDRINUSE
        M(EADDRINUSE, 98)
#endif
#ifdef EADDRNOTAVAIL
        M(EADDRNOTAVAIL, 99)
#endif
#ifdef ENETDOWN
        M(ENETDOWN, 100)
#endif
#ifdef ENETUNREACH
        M(ENETUNREACH, 101)
#endif
#ifdef ENETRESET
        M(ENETRESET, 102)
#endif
#ifdef ECONNABORTED
        M(ECONNABORTED, 103)
#endif
#ifdef ECONNRESET
        M(ECONNRESET, 104)
#endif
#ifdef ENOBUFS
        M(ENOBUFS, 105)
#endif
#ifdef EISCONN
        M(EISCONN, 106)
#endif
#ifdef ENOTCONN
        M(ENOTCONN, 107)
#endif
#ifdef ESHUTDOWN
        M(ESHUTDOWN, 108)
#endif
#ifdef ETIMEDOUT
        M(ETIMEDOUT, 110)
#endif
#ifdef ECONNREFUSED
        M(ECONNREFUSED, 111)
#endif
#ifdef EHOSTDOWN
        M(EHOSTDOWN, 112)
#endif
#ifdef EHOSTUNREACH
        M(EHOSTUNREACH, 113)
#endif
#ifdef EALREADY
        M(EALREADY, 114)
#endif
#ifdef EINPROGRESS
        M(EINPROGRESS, 115)
#endif
#ifdef ESTALE
        M(ESTALE, 116)
#endif
#ifdef EDQUOT
        M(EDQUOT, 122)
#endif
#ifdef ECANCELED
        M(ECANCELED, 125)
#endif
#undef M
    };
    for (size_t i = 0; i < sizeof map / sizeof map[0]; i++)
        if (map[i][0] == e) return map[i][1];
    return e;
}

#if defined(VPROC_LINUX_ABI) && !defined(VPROC_NATIVE_ERRNO)
#define abi_errno(e) vproc_errno_to_linux(e)
#else
#define abi_errno(e) (e)
#endif

/* Fail with a native errno value, reported in the caller's ABI. */
static int fail(int e)
{
    errno = abi_errno(e);
    return -1;
}

/* After a forwarded call failed: report its errno in the caller's ABI. */
#define FIX_ERRNO(r) do { if ((r) < 0) errno = abi_errno(errno); } while (0)

/* ------------------------------------------------------------------ */
/* Fallbacks to the real implementation                                */
/* ------------------------------------------------------------------ */
#ifdef VPROC_WRAP
int     __real_open(const char *, int, ...);
ssize_t __real_read(int, void *, size_t);
int     __real_close(int);
off_t   __real_lseek(int, off_t, int);
int     __real_fstat(int, struct stat *);
#define REAL_OPEN  __real_open
#define REAL_READ  __real_read
#define REAL_CLOSE __real_close
#define REAL_LSEEK __real_lseek
#define REAL_FSTAT __real_fstat
#ifdef VPROC_HAVE_NATIVE_OPENAT
int __real_openat(int, const char *, int, ...);
#define REAL_OPENAT __real_openat
#endif
#else
#define REAL_OPEN  open
#define REAL_READ  read
#define REAL_CLOSE close
#define REAL_LSEEK lseek
#define REAL_FSTAT fstat
#ifdef VPROC_HAVE_NATIVE_OPENAT
#define REAL_OPENAT openat
#endif
#endif

#ifdef VPROC_WRAP_PREAD
ssize_t __real_pread(int, void *, size_t, off_t);
#define REAL_PREAD __real_pread
#else
#define REAL_PREAD pread
#endif

#ifdef VPROC_WRAP_STAT
int __real_stat(const char *, struct stat *);
#define REAL_STAT __real_stat
#else
#define REAL_STAT stat
#endif

#ifdef VPROC_WRAP_STDIO
FILE *__real_fopen(const char *, const char *);
#define REAL_FOPEN __real_fopen
#else
#define REAL_FOPEN fopen
#endif

static int fd_reserved(int fd)
{
    return fd >= VPROC_FD_BASE && fd < VPROC_FD_BASE + VPROC_MAX_FILES;
}

/* A native fd that lands in our reserved range would be unreachable. */
static int guard_native_fd(int fd)
{
    if (fd_reserved(fd)) {
        REAL_CLOSE(fd);
        return fail(EMFILE);
    }
    return fd;
}

static int real_open(const char *path, int flags, mode_t mode)
{
    int fd = REAL_OPEN(path, lx_to_native_flags(flags), mode);
    FIX_ERRNO(fd);
    return fd < 0 ? fd : guard_native_fd(fd);
}

static int real_openat(int dirfd, const char *path, int flags, mode_t mode)
{
    /* Absolute or cwd-relative: plain open() works everywhere. */
    if (path[0] == '/' || is_cwd_fd(dirfd))
        return real_open(path, flags, mode);
#ifdef REAL_OPENAT
    int fd = REAL_OPENAT(dirfd, path, lx_to_native_flags(flags), mode);
    FIX_ERRNO(fd);
    return fd < 0 ? fd : guard_native_fd(fd);
#else
    /* The Vita has no native directory fds. */
    return fail(EBADF);
#endif
}

/* ------------------------------------------------------------------ */
/* Provider output buffer                                              */
/* ------------------------------------------------------------------ */
struct vproc_buf { char *p; size_t len, cap; int oom; };

static int buf_reserve(vproc_buf *b, size_t extra)
{
    if (b->oom) return -1;
    if (extra <= b->cap - b->len) return 0;
    if (extra > (size_t)SSIZE_MAX - b->len) { b->oom = 1; return -1; }
    size_t need = b->len + extra, ncap = b->cap ? b->cap : 1024;
    while (ncap < need) ncap = ncap > (size_t)SSIZE_MAX / 2 ? need : ncap * 2;
    char *np = realloc(b->p, ncap);
    if (!np) { b->oom = 1; return -1; }
    b->p = np;
    b->cap = ncap;
    return 0;
}

int vproc_buf_append(vproc_buf *b, const void *data, size_t len)
{
    if (!b) return -1;
    if (!len) return b->oom ? -1 : 0;
    if (!data || buf_reserve(b, len) < 0) return -1;
    memcpy(b->p + b->len, data, len);
    b->len += len;
    return 0;
}

int vproc_buf_vprintf(vproc_buf *b, const char *fmt, va_list ap)
{
    if (!b || b->oom) return -1;
    for (;;) {
        va_list cp;
        va_copy(cp, ap);
        size_t room = b->cap - b->len;
        int n = vsnprintf(b->p ? b->p + b->len : NULL, room, fmt, cp);
        va_end(cp);
        if (n < 0) { b->oom = 1; return -1; }
        if ((size_t)n < room) { b->len += (size_t)n; return 0; }
        if (buf_reserve(b, (size_t)n + 1) < 0) return -1;
    }
}

int vproc_buf_printf(vproc_buf *b, const char *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    int r = vproc_buf_vprintf(b, fmt, ap);
    va_end(ap);
    return r;
}

/* ------------------------------------------------------------------ */
/* Paths                                                               */
/* ------------------------------------------------------------------ */
static int g_proc_alias = 1;

/* /proc/<pid>/..., /proc/thread-self/..., /proc/net/... -> /proc/self/... */
static void proc_alias(char *p, size_t cap)
{
    if (strncmp(p, "/proc/", 6) != 0) return;
    const char *c = p + 6;
    size_t clen = strcspn(c, "/");
    const char *rest = c + clen;
    const char *repl = NULL;

    if (clen == 11 && !strncmp(c, "thread-self", 11)) repl = "self";
    else if (clen == 3 && !strncmp(c, "net", 3))      repl = "self/net";
    else if (clen > 0) {
        size_t i = 0;
        while (i < clen && c[i] >= '0' && c[i] <= '9') i++;
        if (i == clen) repl = "self";
    }
    if (!repl) return;

    char tmp[VPROC_PATH_MAX];
    int n = snprintf(tmp, sizeof tmp, "/proc/%s%s", repl, rest);
    if (n < 0 || (size_t)n >= cap || (size_t)n >= sizeof tmp) return;
    memcpy(p, tmp, (size_t)n + 1);
}

/*
 * Lexically normalise an absolute path into out: collapse "//", drop ".",
 * resolve "..". *must_dir is set when the path ends in "/", "." or "..",
 * i.e. it can only name a directory. Returns 0 or an errno value.
 */
static int canonicalize(const char *in, char *out, size_t cap, int *must_dir)
{
    if (!in || in[0] != '/') return EINVAL;
    size_t len = 1;
    out[0] = '/'; out[1] = 0;
    *must_dir = 0;

    const char *s = in;
    while (*s) {
        while (*s == '/') s++;
        if (!*s) { *must_dir = 1; break; }
        const char *e = s;
        while (*e && *e != '/') e++;
        size_t n = (size_t)(e - s);
        *must_dir = 0;
        if (n == 1 && s[0] == '.') {
            *must_dir = 1;
        } else if (n == 2 && s[0] == '.' && s[1] == '.') {
            *must_dir = 1;
            while (len > 1 && out[len - 1] != '/') len--;
            if (len > 1) len--;          /* drop the slash too */
            out[len] = 0;
        } else {
            size_t need = len + (len > 1) + n;
            if (need >= cap) return ENAMETOOLONG;
            if (len > 1) out[len++] = '/';
            memcpy(out + len, s, n);
            len += n;
            out[len] = 0;
        }
        s = e;
    }
    if (g_proc_alias) proc_alias(out, cap);
    return 0;
}

void vproc_vfs_set_proc_alias(int enabled) { g_proc_alias = enabled != 0; }

static uint32_t path_hash(const char *s)
{
    uint32_t h = 2166136261u; /* FNV-1a */
    while (*s) { h ^= (unsigned char)*s++; h *= 16777619u; }
    return h ? h : 1;
}

/* ------------------------------------------------------------------ */
/* VFS registry                                                        */
/* ------------------------------------------------------------------ */
typedef struct vnode {
    struct vnode  *next;
    vproc_provider prov;
    int            refs;  /* open() calls inside generate() */
    int            dead;  /* unregistered; freed when refs drops to 0 */
    char           path[];
} vnode;

static vnode          *g_nodes;
static char            g_claims[VPROC_MAX_CLAIMS][VPROC_PATH_MAX];
static int             g_nclaims;
static int             g_inited;
static pthread_mutex_t g_vfs_lock = PTHREAD_MUTEX_INITIALIZER;

static void install_builtins_locked(void);

static void ensure_init(void)
{
    pthread_mutex_lock(&g_vfs_lock);
    if (!g_inited) {
        g_inited = 1;
        install_builtins_locked();
    }
    pthread_mutex_unlock(&g_vfs_lock);
}

static void node_destroy(vnode *n)
{
    if (n->prov.release) n->prov.release(n->prov.ctx);
    free(n);
}

static vnode *find_node_locked(const char *path)
{
    for (vnode *n = g_nodes; n; n = n->next)
        if (!strcmp(n->path, path)) return n;
    return NULL;
}

static int is_prefix_dir(const char *dir, const char *path)
{
    size_t l = strlen(dir);
    return !strncmp(path, dir, l) && path[l] == '/';
}

/* A virtual directory: a claimed root, or the parent of a registered file. */
static int is_vdir_locked(const char *path)
{
    if (!strcmp(path, "/")) return 0;
    for (int i = 0; i < g_nclaims; i++)
        if (!strcmp(g_claims[i], path)) return 1;
    for (vnode *n = g_nodes; n; n = n->next)
        if (is_prefix_dir(path, n->path)) return 1;
    return 0;
}

static int is_claimed_locked(const char *path)
{
    for (int i = 0; i < g_nclaims; i++)
        if (!strcmp(g_claims[i], path) || is_prefix_dir(g_claims[i], path))
            return 1;
    return 0;
}

static int register_locked(const char *path, const vproc_provider *p)
{
    char canon[VPROC_PATH_MAX];
    int must_dir, e;

    if (!path || !p || !p->generate) return EINVAL;
    if ((e = canonicalize(path, canon, sizeof canon, &must_dir)) != 0) return e;
    if (must_dir || !strcmp(canon, "/")) return EINVAL;
    if (find_node_locked(canon) || is_vdir_locked(canon)) return EEXIST;
    for (vnode *n = g_nodes; n; n = n->next)
        if (is_prefix_dir(n->path, canon)) return ENOTDIR;

    size_t len = strlen(canon);
    vnode *n = malloc(sizeof *n + len + 1);
    if (!n) return ENOMEM;
    n->prov = *p;
    n->refs = 0;
    n->dead = 0;
    memcpy(n->path, canon, len + 1);
    n->next = g_nodes;
    g_nodes = n;
    return 0;
}

int vproc_vfs_register(const char *path, const vproc_provider *p)
{
    ensure_init();
    pthread_mutex_lock(&g_vfs_lock);
    int e = register_locked(path, p);
    pthread_mutex_unlock(&g_vfs_lock);
    if (e) { errno = e; return -1; }
    return 0;
}

typedef struct { size_t len; char data[]; } static_blob;

static int static_generate(void *ctx, vproc_buf *out)
{
    static_blob *b = ctx;
    return vproc_buf_append(out, b->data, b->len) < 0 ? ENOMEM : 0;
}

int vproc_vfs_register_static(const char *path, const void *data, size_t len)
{
    if (len && !data) { errno = EINVAL; return -1; }
    static_blob *b = malloc(sizeof *b + (len ? len : 1));
    if (!b) { errno = ENOMEM; return -1; }
    b->len = len;
    if (len) memcpy(b->data, data, len);
    vproc_provider p = { static_generate, free, b, 0 };
    if (vproc_vfs_register(path, &p) < 0) {
        int e = errno;
        free(b);
        errno = e;
        return -1;
    }
    return 0;
}

int vproc_vfs_unregister(const char *path)
{
    char canon[VPROC_PATH_MAX];
    int must_dir;
    if (!path || canonicalize(path, canon, sizeof canon, &must_dir)) {
        errno = ENOENT;
        return -1;
    }
    ensure_init();
    pthread_mutex_lock(&g_vfs_lock);
    vnode **pp = &g_nodes, *n = NULL;
    for (; *pp; pp = &(*pp)->next)
        if (!strcmp((*pp)->path, canon)) { n = *pp; *pp = n->next; break; }
    int destroy = 0;
    if (n) { n->dead = 1; destroy = n->refs == 0; }
    pthread_mutex_unlock(&g_vfs_lock);
    if (!n) { errno = ENOENT; return -1; }
    if (destroy) node_destroy(n);
    return 0;
}

static int claim_locked(const char *prefix)
{
    char canon[VPROC_PATH_MAX];
    int must_dir, e;
    if (!prefix) return EINVAL;
    if ((e = canonicalize(prefix, canon, sizeof canon, &must_dir)) != 0) return e;
    if (!strcmp(canon, "/")) return EINVAL;
    for (int i = 0; i < g_nclaims; i++)
        if (!strcmp(g_claims[i], canon)) return EEXIST;
    if (g_nclaims >= VPROC_MAX_CLAIMS) return ENOMEM;
    memcpy(g_claims[g_nclaims++], canon, strlen(canon) + 1);
    return 0;
}

int vproc_vfs_claim_prefix(const char *prefix)
{
    ensure_init();
    pthread_mutex_lock(&g_vfs_lock);
    int e = claim_locked(prefix);
    pthread_mutex_unlock(&g_vfs_lock);
    if (e) { errno = e; return -1; }
    return 0;
}

int vproc_vfs_unclaim_prefix(const char *prefix)
{
    char canon[VPROC_PATH_MAX];
    int must_dir, found = 0;
    if (!prefix || canonicalize(prefix, canon, sizeof canon, &must_dir)) {
        errno = EINVAL;
        return -1;
    }
    ensure_init();
    pthread_mutex_lock(&g_vfs_lock);
    for (int i = 0; i < g_nclaims; i++) {
        if (!strcmp(g_claims[i], canon)) {
            memmove(g_claims[i], g_claims[g_nclaims - 1], VPROC_PATH_MAX);
            g_nclaims--;
            found = 1;
            break;
        }
    }
    pthread_mutex_unlock(&g_vfs_lock);
    if (!found) { errno = ENOENT; return -1; }
    return 0;
}

static void node_unref(vnode *n)
{
    pthread_mutex_lock(&g_vfs_lock);
    int destroy = --n->refs == 0 && n->dead;
    pthread_mutex_unlock(&g_vfs_lock);
    if (destroy) node_destroy(n);
}

/* ------------------------------------------------------------------ */
/* Path resolution                                                     */
/* ------------------------------------------------------------------ */
enum { R_PASS = 0, R_FILE, R_DIR, R_ERR };

typedef struct {
    int    kind;           /* R_* */
    int    err;            /* R_ERR: native errno */
    int    must_dir;
    vnode *node;           /* R_FILE: referenced, node_unref() when done */
    char   path[VPROC_PATH_MAX];
} resolved;

/* Fill r->path with the directory path of a virtual dir fd. */
static int vdir_path(int fd, char *out, size_t cap);

static void resolve(int dirfd, const char *path, resolved *r)
{
    char joined[VPROC_PATH_MAX * 2];
    const char *abs = path;
    int from_vdir = 0;

    r->kind = R_PASS;
    r->node = NULL;
    if (!path) { r->kind = R_ERR; r->err = EFAULT; return; }

    if (path[0] != '/') {
        if (!fd_reserved(dirfd)) return; /* cwd or native dirfd: not ours */
        char dir[VPROC_PATH_MAX];
        int e = vdir_path(dirfd, dir, sizeof dir);
        if (e) { r->kind = R_ERR; r->err = e; return; }
        if (!path[0]) { r->kind = R_ERR; r->err = ENOENT; return; }
        int n = snprintf(joined, sizeof joined, "%s/%s", dir, path);
        if (n < 0 || (size_t)n >= sizeof joined) {
            r->kind = R_ERR; r->err = ENAMETOOLONG; return;
        }
        abs = joined;
        from_vdir = 1;
    }

    ensure_init();
    int e = canonicalize(abs, r->path, sizeof r->path, &r->must_dir);
    if (e) {
        /* Too long to be virtual: the native filesystem decides. */
        if (!from_vdir) return;
        r->kind = R_ERR; r->err = e; return;
    }

    pthread_mutex_lock(&g_vfs_lock);
    vnode *n = find_node_locked(r->path);
    if (n) {
        n->refs++;
        r->node = n;
        r->kind = R_FILE;
    } else if (is_vdir_locked(r->path)) {
        r->kind = R_DIR;
    } else if (from_vdir || is_claimed_locked(r->path)) {
        r->kind = R_ERR;
        r->err = ENOENT;
    }
    pthread_mutex_unlock(&g_vfs_lock);
}

static void resolved_done(resolved *r)
{
    if (r->node) { node_unref(r->node); r->node = NULL; }
}

/* ------------------------------------------------------------------ */
/* fd table                                                            */
/* ------------------------------------------------------------------ */
enum { H_FREE = 0, H_RESERVED, H_OPEN };

typedef struct {
    int      state;
    int      is_dir;
    unsigned pflags;   /* provider flags */
    char    *data;
    size_t   len;
    size_t   pos;
    char    *path;     /* canonical path */
    uint32_t ino;
} vhandle;

static vhandle         g_fds[VPROC_MAX_FILES];
static int             g_nopen;
static pthread_mutex_t g_fd_lock = PTHREAD_MUTEX_INITIALIZER;

/* Caller holds g_fd_lock. */
static vhandle *get_open(int fd)
{
    if (!fd_reserved(fd)) return NULL;
    vhandle *h = &g_fds[fd - VPROC_FD_BASE];
    return h->state == H_OPEN ? h : NULL;
}

static int vdir_path(int fd, char *out, size_t cap)
{
    int e = 0;
    pthread_mutex_lock(&g_fd_lock);
    vhandle *h = get_open(fd);
    if (!h)              e = EBADF;
    else if (!h->is_dir) e = ENOTDIR;
    else snprintf(out, cap, "%s", h->path);
    pthread_mutex_unlock(&g_fd_lock);
    return e;
}

static void handle_free(vhandle *h)
{
    free(h->data);
    free(h->path);
    *h = (vhandle){0};
}

static int slot_reserve(void)
{
    int slot = -1;
    pthread_mutex_lock(&g_fd_lock);
    for (int i = 0; i < VPROC_MAX_FILES; i++)
        if (g_fds[i].state == H_FREE) { slot = i; break; }
    if (slot >= 0) { g_fds[slot].state = H_RESERVED; g_nopen++; }
    pthread_mutex_unlock(&g_fd_lock);
    return slot;
}

static void slot_release(int slot)
{
    pthread_mutex_lock(&g_fd_lock);
    g_fds[slot] = (vhandle){0};
    g_nopen--;
    pthread_mutex_unlock(&g_fd_lock);
}

int vproc_open_handles(void)
{
    pthread_mutex_lock(&g_fd_lock);
    int n = g_nopen;
    pthread_mutex_unlock(&g_fd_lock);
    return n;
}

int vproc_is_virtual_fd(int fd)
{
    if (!fd_reserved(fd)) return 0;
    pthread_mutex_lock(&g_fd_lock);
    int r = get_open(fd) != NULL;
    pthread_mutex_unlock(&g_fd_lock);
    return r;
}

/* Run a provider into a fresh buffer. Returns 0 or an errno value. */
static int run_provider(vnode *n, vproc_buf *b)
{
    *b = (vproc_buf){0};
    int e = n->prov.generate(n->prov.ctx, b);
    if (!e && b->oom) e = ENOMEM;
    if (e) { free(b->p); *b = (vproc_buf){0}; }
    return e;
}

/* ------------------------------------------------------------------ */
/* open                                                                */
/* ------------------------------------------------------------------ */
/*
 * Open a resolved virtual path. acc is the O_ACCMODE part of the flags,
 * vf the VF_* bits. Returns the fd, or -1 with errno set (caller's ABI).
 */
static int open_resolved(resolved *r, int acc, unsigned vf)
{
    int e = 0;
    if (acc == 3) e = EINVAL;
    else if (r->kind == R_FILE) {
        if ((vf & (VF_CREAT | VF_EXCL)) == (VF_CREAT | VF_EXCL)) e = EEXIST;
        else if (r->must_dir || (vf & VF_DIRECTORY))         e = ENOTDIR;
        else if (acc != 0 || (vf & VF_TRUNC))                 e = EACCES;
    } else { /* R_DIR */
        if ((vf & (VF_CREAT | VF_EXCL)) == (VF_CREAT | VF_EXCL)) e = EEXIST;
        else if (acc != 0 || (vf & VF_CREAT))                 e = EISDIR;
    }
    if (e) return fail(e);

    int slot = slot_reserve();
    if (slot < 0) return fail(EMFILE);

    vhandle h = {0};
    h.state = H_OPEN;
    h.path  = strdup(r->path);
    h.ino   = path_hash(r->path);
    if (!h.path) { slot_release(slot); return fail(ENOMEM); }

    if (r->kind == R_DIR) {
        h.is_dir = 1;
    } else {
        vproc_buf b;
        h.pflags = r->node->prov.flags;
        e = run_provider(r->node, &b); /* no lock held */
        if (e) { free(h.path); slot_release(slot); return fail(e); }
        h.data = b.p;
        h.len  = b.len;
    }

    pthread_mutex_lock(&g_fd_lock);
    g_fds[slot] = h;
    pthread_mutex_unlock(&g_fd_lock);
    return VPROC_FD_BASE + slot;
}

static int do_openat(int dirfd, const char *path, int flags, mode_t mode)
{
    resolved r;
    resolve(dirfd, path, &r);
    switch (r.kind) {
    case R_ERR:
        return fail(r.err);
    case R_PASS:
        return real_openat(dirfd, path, flags, mode);
    default: {
        int fd = open_resolved(&r, flags & 3, decode_vflags(flags));
        int e = errno;
        resolved_done(&r);
        errno = e;
        return fd;
    }
    }
}

int vproc_openat(int dirfd, const char *path, int flags, ...)
{
    mode_t mode = 0;
    if (flags & CREAT_BIT) {
        va_list ap;
        va_start(ap, flags);
        mode = (mode_t)va_arg(ap, int);
        va_end(ap);
    }
    return do_openat(dirfd, path, flags, mode);
}

int vproc_open(const char *path, int flags, ...)
{
    mode_t mode = 0;
    if (flags & CREAT_BIT) {
        va_list ap;
        va_start(ap, flags);
        mode = (mode_t)va_arg(ap, int);
        va_end(ap);
    }
#ifdef LX_AT_FDCWD
    return do_openat(LX_AT_FDCWD, path, flags, mode);
#else
    return do_openat(AT_FDCWD, path, flags, mode);
#endif
}

/* ------------------------------------------------------------------ */
/* read / pread / lseek / close / fstat / stat                         */
/* ------------------------------------------------------------------ */
ssize_t vproc_read(int fd, void *buf, size_t count)
{
    if (!fd_reserved(fd)) {
        ssize_t r = REAL_READ(fd, buf, count);
        FIX_ERRNO(r);
        return r;
    }
    pthread_mutex_lock(&g_fd_lock);
    vhandle *h = get_open(fd);
    int e = !h ? EBADF : h->is_dir ? EISDIR : 0;
    size_t n = 0;
    if (!e) {
        size_t avail = h->pos < h->len ? h->len - h->pos : 0;
        if (count > (size_t)SSIZE_MAX) count = (size_t)SSIZE_MAX;
        n = count < avail ? count : avail;
        if (n && !buf) e = EFAULT;
        else if (n) {
            memcpy(buf, h->data + h->pos, n);
            h->pos += n;
        }
    }
    pthread_mutex_unlock(&g_fd_lock);
    if (e) return fail(e);
    return (ssize_t)n;
}

ssize_t vproc_pread(int fd, void *buf, size_t count, off_t offset)
{
    if (!fd_reserved(fd)) {
        ssize_t r = REAL_PREAD(fd, buf, count, offset);
        FIX_ERRNO(r);
        return r;
    }
    pthread_mutex_lock(&g_fd_lock);
    vhandle *h = get_open(fd);
    int e = !h ? EBADF : h->is_dir ? EISDIR : offset < 0 ? EINVAL : 0;
    size_t n = 0;
    if (!e && (unsigned long long)offset < (unsigned long long)h->len) {
        size_t avail = h->len - (size_t)offset;
        if (count > (size_t)SSIZE_MAX) count = (size_t)SSIZE_MAX;
        n = count < avail ? count : avail;
        if (n && !buf) e = EFAULT;
        else if (n) memcpy(buf, h->data + (size_t)offset, n);
    }
    pthread_mutex_unlock(&g_fd_lock);
    if (e) return fail(e);
    return (ssize_t)n;
}

off_t vproc_lseek(int fd, off_t offset, int whence)
{
    if (!fd_reserved(fd)) {
        off_t r = REAL_LSEEK(fd, offset, whence);
        FIX_ERRNO(r);
        return r;
    }
    pthread_mutex_lock(&g_fd_lock);
    vhandle *h = get_open(fd);
    int e = h ? 0 : EBADF;
    long long base = 0, np = 0;
    if (!e) {
        switch (whence) {
        case SEEK_SET: base = 0; break;
        case SEEK_CUR: base = (long long)h->pos; break;
        case SEEK_END: base = (long long)h->len; break;
        default: e = EINVAL;
        }
    }
    if (!e) {
        np = base + (long long)offset;
        if (np < 0) e = EINVAL;
        else if ((off_t)np != np || (unsigned long long)np > (size_t)-1) e = EOVERFLOW;
        else h->pos = (size_t)np;
    }
    pthread_mutex_unlock(&g_fd_lock);
    if (e) return fail(e);
    return (off_t)np;
}

int vproc_close(int fd)
{
    if (!fd_reserved(fd)) {
        int r = REAL_CLOSE(fd);
        FIX_ERRNO(r);
        return r;
    }
    pthread_mutex_lock(&g_fd_lock);
    vhandle *h = get_open(fd);
    if (h) { handle_free(h); g_nopen--; }
    pthread_mutex_unlock(&g_fd_lock);
    return h ? 0 : fail(EBADF);
}

static void fill_stat(struct stat *st, int is_dir, size_t size, uint32_t ino)
{
    memset(st, 0, sizeof *st);
    st->st_mode  = is_dir ? (S_IFDIR | 0555) : (S_IFREG | 0444);
    st->st_nlink = is_dir ? 2 : 1;
    st->st_size  = (off_t)size;
    st->st_ino   = (ino_t)ino;
#ifndef __vita__
    st->st_blksize = 1024;
#endif
}

int vproc_fstat(int fd, struct stat *st)
{
    if (!fd_reserved(fd)) {
        int r = REAL_FSTAT(fd, st);
        FIX_ERRNO(r);
        return r;
    }
    if (!st) return fail(EFAULT);
    pthread_mutex_lock(&g_fd_lock);
    vhandle *h = get_open(fd);
    if (h) fill_stat(st, h->is_dir,
                     (h->pflags & VPROC_PROVIDER_SIZE_UNKNOWN) ? 0 : h->len,
                     h->ino);
    pthread_mutex_unlock(&g_fd_lock);
    return h ? 0 : fail(EBADF);
}

int vproc_stat(const char *path, struct stat *st)
{
    resolved r;
    resolve(AT_FDCWD, path, &r);
    if (r.kind == R_PASS) {
        int rc = REAL_STAT(path, st);
        FIX_ERRNO(rc);
        return rc;
    }
    if (r.kind == R_ERR) return fail(r.err);
    if (!st) { resolved_done(&r); return fail(EFAULT); }

    if (r.kind == R_DIR) {
        fill_stat(st, 1, 0, path_hash(r.path));
        return 0;
    }
    int e = r.must_dir ? ENOTDIR : 0;
    size_t size = 0;
    if (!e && !(r.node->prov.flags & VPROC_PROVIDER_SIZE_UNKNOWN)) {
        vproc_buf b;           /* the size is the content's length */
        e = run_provider(r.node, &b);
        size = b.len;
        free(b.p);
    }
    uint32_t ino = path_hash(r.path);
    resolved_done(&r);
    if (e) return fail(e);
    fill_stat(st, 0, size, ino);
    return 0;
}

/* ------------------------------------------------------------------ */
/* stdio                                                               */
/* ------------------------------------------------------------------ */
static ssize_t cookie_read(void *c, char *buf, size_t n)
{
    return vproc_read((int)(intptr_t)c, buf, n);
}

#if defined(__NEWLIB__) && defined(__LARGE64_FILES)
typedef _off64_t cookie_off_t;
#elif defined(__NEWLIB__)
typedef off_t cookie_off_t;
#else
typedef off64_t cookie_off_t;
#endif

static int cookie_seek(void *c, cookie_off_t *pos, int whence)
{
    off_t r = vproc_lseek((int)(intptr_t)c, (off_t)*pos, whence);
    if (r < 0) return -1;
    *pos = (cookie_off_t)r;
    return 0;
}

static int cookie_close(void *c)
{
    return vproc_close((int)(intptr_t)c);
}

FILE *vproc_fopen(const char *path, const char *mode)
{
    if (!path || !mode) { fail(EFAULT); return NULL; }
    int acc = 0;
    unsigned vf = 0;
    switch (mode[0]) {
    case 'r': acc = 0; break;
    case 'w': acc = 1; vf = VF_CREAT | VF_TRUNC; break;
    case 'a': acc = 1; vf = VF_CREAT; break;
    default: fail(EINVAL); return NULL;
    }
    for (const char *m = mode + 1; *m; m++) {
        if (*m == '+') acc = 2;
        else if (*m == 'x') vf |= VF_EXCL;
    }

    resolved r;
    resolve(AT_FDCWD, path, &r);
    if (r.kind == R_PASS) {
        FILE *f = REAL_FOPEN(path, mode);
        if (!f) errno = abi_errno(errno);
        return f;
    }
    if (r.kind == R_ERR) { fail(r.err); return NULL; }

    int fd = open_resolved(&r, acc, vf);
    int e = errno;
    resolved_done(&r);
    if (fd < 0) { errno = e; return NULL; }

    cookie_io_functions_t io = { cookie_read, NULL, cookie_seek, cookie_close };
    FILE *f = fopencookie((void *)(intptr_t)fd, mode, io);
    if (!f) { vproc_close(fd); fail(ENOMEM); }
    return f;
}

/* ------------------------------------------------------------------ */
/* Reset                                                               */
/* ------------------------------------------------------------------ */
void vproc_vfs_reset(void)
{
    pthread_mutex_lock(&g_fd_lock);
    for (int i = 0; i < VPROC_MAX_FILES; i++)
        if (g_fds[i].state == H_OPEN) handle_free(&g_fds[i]);
    g_nopen = 0;
    pthread_mutex_unlock(&g_fd_lock);

    pthread_mutex_lock(&g_vfs_lock);
    vnode *list = g_nodes, *keep = NULL;
    g_nodes = NULL;
    g_nclaims = 0;
    g_inited = 0;
    g_proc_alias = 1;
    for (vnode *n = list, *next; n; n = next) {
        next = n->next;
        n->dead = 1;
        if (n->refs) n->next = NULL;     /* freed by its last node_unref() */
        else { n->next = keep; keep = n; }
    }
    pthread_mutex_unlock(&g_vfs_lock);
    for (vnode *n = keep, *next; n; n = next) { next = n->next; node_destroy(n); }

    vproc_clear_regions();
}

/* ------------------------------------------------------------------ */
/* Built-in procfs                                                     */
/* ------------------------------------------------------------------ */
typedef struct {
    uintptr_t start, end;
    unsigned  perms;
    uint32_t  offset;
    char      name[VPROC_PATH_MAX];
} region;

static region          g_extra[VPROC_MAX_EXTRA];
static int             g_extra_n;
static pthread_mutex_t g_region_lock = PTHREAD_MUTEX_INITIALIZER;
#if defined(__vita__) || defined(VPROC_TEST_BLOCKS)
static void block_cache_invalidate(void);
#define VPROC_HAVE_BLOCK_CACHE 1
#endif

int vproc_add_region(uintptr_t start, uintptr_t end, unsigned perms,
                     uint32_t offset, const char *name)
{
    int rc = -1;
    pthread_mutex_lock(&g_region_lock);
    if (g_extra_n < VPROC_MAX_EXTRA) {
        region *x = &g_extra[g_extra_n++];
        x->start = start; x->end = end; x->perms = perms; x->offset = offset;
        snprintf(x->name, sizeof x->name, "%s", name ? name : "");
        rc = 0;
    }
    pthread_mutex_unlock(&g_region_lock);
#ifdef VPROC_HAVE_BLOCK_CACHE
    block_cache_invalidate();
#endif
    return rc;
}

void vproc_clear_regions(void)
{
    pthread_mutex_lock(&g_region_lock);
    g_extra_n = 0;
    pthread_mutex_unlock(&g_region_lock);
#ifdef VPROC_HAVE_BLOCK_CACHE
    block_cache_invalidate();
#endif
}

#ifndef VPROC_NO_BUILTIN_PROCFS
static void add_region(region *r, int *n, uintptr_t s, uintptr_t e,
                       unsigned perms, uint32_t off, const char *name)
{
    if (*n >= VPROC_MAX_REGIONS || e <= s) return;
    region *x = &r[(*n)++];
    x->start  = s & ~(uintptr_t)(VPROC_PAGE - 1);
    x->end    = (e + VPROC_PAGE - 1) & ~(uintptr_t)(VPROC_PAGE - 1);
    x->perms  = perms & 7u;
    x->offset = off;
    snprintf(x->name, sizeof x->name, "%s", name ? name : "");
}

static void collect_platform_regions(region *r, int *n)
{
#ifdef __vita__
    SceUID  ids[128];
    SceSize num = sizeof ids / sizeof ids[0];
    if (sceKernelGetModuleList(0xFF, ids, &num) >= 0) {
        for (SceSize i = 0; i < num; i++) {
            SceKernelModuleInfo info;
            memset(&info, 0, sizeof info);
            info.size = sizeof info;
            if (sceKernelGetModuleInfo(ids[i], &info) < 0) continue;
            const char *name = info.path[0] ? info.path : info.module_name;
            for (int s = 0; s < 4; s++) {
                SceKernelSegmentInfo *seg = &info.segments[s];
                if (!seg->vaddr || !seg->memsz) continue;
                /* seg->perms uses ELF p_flags bits: R=4 W=2 X=1 */
                uintptr_t base = (uintptr_t)seg->vaddr;
                add_region(r, n, base, base + seg->memsz, seg->perms, 0, name);
            }
        }
    }
    SceKernelThreadInfo ti;
    memset(&ti, 0, sizeof ti);
    ti.size = sizeof ti;
    if (sceKernelGetThreadInfo(sceKernelGetThreadId(), &ti) >= 0 && ti.stack)
        add_region(r, n, (uintptr_t)ti.stack,
                   (uintptr_t)ti.stack + (uintptr_t)ti.stackSize,
                   VPROC_R | VPROC_W, 0, "[stack]");
#else
    (void)r; (void)n;
#endif
}

/* The memory blocks this process has. A walk of the whole user address
 * range asks the kernel about thousands of addresses, so its answer is
 * cached: the layout changes only when a module or memory block is made
 * or freed. vproc_add_region() and vproc_clear_regions() drop the cache,
 * as does vproc_maps_changed(), and it is rebuilt after a minute anyway. */
#define VPROC_BLOCK_CACHE_TTL_MS 60000
#define VPROC_BLOCK_WALK_START 0x60000000u /* CDRAM and physically contiguous */
#define VPROC_BLOCK_WALK_END   0xF0000000u
#define VPROC_BLOCK_WALK_STEP  0x10000u

#if defined(__vita__)
#define VPROC_HAVE_BLOCKS 1
/* 1 if a block holds addr, with its bounds and permissions. */
static int block_at(uintptr_t addr, uintptr_t *start, uintptr_t *end,
                    unsigned *perms)
{
    SceKernelMemBlockInfo info;
    memset(&info, 0, sizeof info);
    info.size = sizeof info;
    if (sceKernelGetMemBlockInfoByAddr((void *)addr, &info) < 0) return 0;
    *start = (uintptr_t)info.mappedBase;
    *end   = *start + info.mappedSize;
    *perms = info.access & 7u; /* SCE_KERNEL_MEMORY_ACCESS_*: R=4 W=2 X=1 */
    return 1;
}
#elif defined(VPROC_TEST_BLOCKS)
#define VPROC_HAVE_BLOCKS 1
/* The test suite's address space. */
int vproc_test_block_at(uintptr_t addr, uintptr_t *start, uintptr_t *end,
                        unsigned *perms);
#define block_at vproc_test_block_at
#endif

#ifdef VPROC_HAVE_BLOCKS
struct cached_block {
    uintptr_t start, end;
    unsigned  perms;
};
static struct cached_block g_blocks[VPROC_MAX_REGIONS];
static int g_blocks_n;
static int g_blocks_valid;
static int64_t g_blocks_at_ms;
static pthread_mutex_t g_blocks_lock = PTHREAD_MUTEX_INITIALIZER;

static int64_t maps_now_ms(void)
{
#ifdef __vita__
    return (int64_t)(sceKernelGetProcessTimeWide() / 1000);
#else
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (int64_t)ts.tv_sec * 1000 + ts.tv_nsec / 1000000;
#endif
}

static void block_cache_invalidate(void)
{
    pthread_mutex_lock(&g_blocks_lock);
    g_blocks_valid = 0;
    pthread_mutex_unlock(&g_blocks_lock);
}

void vproc_maps_changed(void)
{
    block_cache_invalidate();
}

static int blocks_snapshot(struct cached_block *out)
{
    int n;
    int64_t now = maps_now_ms();

    pthread_mutex_lock(&g_blocks_lock);
    if (!g_blocks_valid || now - g_blocks_at_ms >= VPROC_BLOCK_CACHE_TTL_MS) {
        uintptr_t at = VPROC_BLOCK_WALK_START;

        g_blocks_n = 0;
        while (at < VPROC_BLOCK_WALK_END) {
            uintptr_t s, e;
            unsigned perms;

            if (block_at(at, &s, &e, &perms) && e > at) {
                if (g_blocks_n < VPROC_MAX_REGIONS) {
                    g_blocks[g_blocks_n].start = s;
                    g_blocks[g_blocks_n].end = e;
                    g_blocks[g_blocks_n].perms = perms;
                    g_blocks_n++;
                }
                at = e;
            } else {
                at = (at & ~(uintptr_t)(VPROC_BLOCK_WALK_STEP - 1)) +
                     VPROC_BLOCK_WALK_STEP;
            }
        }
        g_blocks_valid = 1;
        g_blocks_at_ms = now;
    }
    n = g_blocks_n;
    if (n > 0)
        memcpy(out, g_blocks, sizeof(*out) * (size_t)n);
    pthread_mutex_unlock(&g_blocks_lock);
    return n;
}

/* Add [s, e) less what the regions already there cover, as maps lists no
 * address twice: a module's segments and the stack are inside blocks too. */
static void add_uncovered(region *r, int *n, uintptr_t s, uintptr_t e,
                          unsigned perms, const char *name)
{
    while (s < e) {
        uintptr_t next = e, skip = 0;
        for (int i = 0; i < *n; i++) {
            if (r[i].end <= s || r[i].start >= next) continue;
            if (r[i].start <= s) { skip = r[i].end; break; }
            next = r[i].start;
        }
        if (skip) { s = skip; continue; }
        if (*n >= VPROC_MAX_REGIONS) return;
        add_region(r, n, s, next, perms, 0, name);
        s = next;
    }
}

/* heap: an address malloc gave, whose block is the heap. */
static void collect_blocks(region *r, int *n, uintptr_t heap)
{
    struct cached_block blocks[VPROC_MAX_REGIONS];
    int count = blocks_snapshot(blocks);

    for (int i = 0; i < count; i++)
        add_uncovered(r, n, blocks[i].start, blocks[i].end, blocks[i].perms,
                      heap >= blocks[i].start && heap < blocks[i].end ?
                      "[heap]" : "");
}
#else
void vproc_maps_changed(void)
{
}
#endif

static int region_cmp(const void *a, const void *b)
{
    const region *x = a, *y = b;
    return (x->start > y->start) - (x->start < y->start);
}

/* Everything maps lists, in address order, in r[VPROC_MAX_REGIONS], which
 * is malloc's; returns how many. */
static int collect_regions(region *r)
{
    int n = 0;

    collect_platform_regions(r, &n);
    pthread_mutex_lock(&g_region_lock);
    for (int i = 0; i < g_extra_n; i++)
        add_region(r, &n, g_extra[i].start, g_extra[i].end,
                   g_extra[i].perms, g_extra[i].offset, g_extra[i].name);
    pthread_mutex_unlock(&g_region_lock);
#ifdef VPROC_HAVE_BLOCKS
    collect_blocks(r, &n, (uintptr_t)r);
#endif
    qsort(r, (size_t)n, sizeof *r, region_cmp);
    return n;
}

static int gen_maps(void *ctx, vproc_buf *b)
{
    (void)ctx;
    region *r = malloc(sizeof(region) * VPROC_MAX_REGIONS);
    if (!r) return ENOMEM;
    int n = collect_regions(r);

    for (int i = 0; i < n; i++) {
        size_t start_len = b->len;
        vproc_buf_printf(b, "%08lx-%08lx %c%c%cp %08lx 00:00 0",
                         (unsigned long)r[i].start, (unsigned long)r[i].end,
                         (r[i].perms & VPROC_R) ? 'r' : '-',
                         (r[i].perms & VPROC_W) ? 'w' : '-',
                         (r[i].perms & VPROC_X) ? 'x' : '-',
                         (unsigned long)r[i].offset);
        if (r[i].name[0]) {
            /* Linux pads to column 25 + 6*sizeof(void*) - 1 (=48 on 32-bit) */
            size_t col = b->len - start_len;
            int pad = col < 48 ? (int)(48 - col) : 1;
            vproc_buf_printf(b, "%*s%s", pad, "", r[i].name);
        }
        vproc_buf_printf(b, "\n");
    }
    free(r);
    return 0;
}

/* /proc/self/status: the lines this system has an answer for, in Linux's
 * order and form. The Vita does not page an app's memory out, so all that is
 * mapped is resident. What cannot be learnt (the parent, users, the thread
 * count, a tracer) has no line. */
static int gen_status(void *ctx, vproc_buf *b)
{
    (void)ctx;
    char name[32] = "";
    long pid;
#ifdef __vita__
    SceKernelModuleInfo info;
    SceUID mod = sceKernelGetModuleIdByAddr((void *)(uintptr_t)gen_status);
    memset(&info, 0, sizeof info);
    info.size = sizeof info;
    if (mod >= 0 && sceKernelGetModuleInfo(mod, &info) >= 0)
        snprintf(name, sizeof name, "%s", info.module_name);
    pid = (long)sceKernelGetProcessId();
#else
#ifdef __GLIBC__
    snprintf(name, sizeof name, "%s", program_invocation_short_name);
#endif
    pid = (long)getpid();
#endif
    region *r = malloc(sizeof(region) * VPROC_MAX_REGIONS);
    if (!r) return ENOMEM;
    int n = collect_regions(r);
    unsigned long size = 0, exe = 0, stk = 0; /* kB */
    for (int i = 0; i < n; i++) {
        unsigned long kb = (unsigned long)((r[i].end - r[i].start) / 1024);
        size += kb;
        if (r[i].perms & VPROC_X) exe += kb;
        if (!strcmp(r[i].name, "[stack]")) stk += kb;
    }
    free(r);

    vproc_buf_printf(b, "Name:\t%.15s\n", name); /* Linux keeps 15 characters */
    vproc_buf_printf(b, "State:\tR (running)\n");
    vproc_buf_printf(b, "Tgid:\t%ld\nPid:\t%ld\n", pid, pid);
    if (!size) return 0; /* nothing is known of the map here */
    vproc_buf_printf(b, "VmSize:\t%8lu kB\n", size);
    vproc_buf_printf(b, "VmRSS:\t%8lu kB\n", size);
    vproc_buf_printf(b, "VmStk:\t%8lu kB\n", stk);
    vproc_buf_printf(b, "VmExe:\t%8lu kB\n", exe);
    return 0;
}

/* /proc/meminfo, in kB. On the Vita the memory is the app's budget, all that
 * an app can have or see, and what is available counts what malloc holds
 * free, as a heap taken whole at startup leaves the system's figure low. */
static int gen_meminfo(void *ctx, vproc_buf *b)
{
    (void)ctx;
    unsigned long total, unused, avail;
#ifdef __vita__
    SceAppMgrBudgetInfo info;
    memset(&info, 0, sizeof info);
    info.size = sizeof info;
    if (sceAppMgrGetBudgetInfo(&info) < 0) return EIO;
    struct mallinfo mi = mallinfo();
    total  = info.total_user_rw_mem / 1024;
    unused = info.free_user_rw / 1024;
    avail  = unused + (unsigned long)mi.fordblks / 1024;
#else
    long pages = sysconf(_SC_PHYS_PAGES), left = sysconf(_SC_AVPHYS_PAGES);
    long page = sysconf(_SC_PAGESIZE);
    if (pages < 0 || left < 0 || page < 1024) return EIO;
    total  = (unsigned long)pages * (unsigned long)(page / 1024);
    unused = avail = (unsigned long)left * (unsigned long)(page / 1024);
#endif
    vproc_buf_printf(b, "MemTotal:       %8lu kB\n", total);
    vproc_buf_printf(b, "MemFree:        %8lu kB\n", unused);
    vproc_buf_printf(b, "MemAvailable:   %8lu kB\n", avail);
#ifdef __vita__
    /* there is no swap */
    vproc_buf_printf(b, "SwapTotal:      %8lu kB\n", 0ul);
    vproc_buf_printf(b, "SwapFree:       %8lu kB\n", 0ul);
#endif
    return 0;
}

static int gen_net_unix(void *ctx, vproc_buf *b)
{
    (void)ctx;
    /* No AF_UNIX sockets exist on Vita: header only, exactly as Linux prints it. */
    vproc_buf_printf(b, "Num       RefCount Protocol Flags    Type St Inode Path\n");
    return 0;
}
#endif /* VPROC_NO_BUILTIN_PROCFS */

static void install_builtins_locked(void)
{
#ifndef VPROC_NO_BUILTIN_PROCFS
    vproc_provider maps = { gen_maps, NULL, NULL, VPROC_PROVIDER_SIZE_UNKNOWN };
    vproc_provider netunix = { gen_net_unix, NULL, NULL, VPROC_PROVIDER_SIZE_UNKNOWN };
    vproc_provider status = { gen_status, NULL, NULL, VPROC_PROVIDER_SIZE_UNKNOWN };
    vproc_provider meminfo = { gen_meminfo, NULL, NULL, VPROC_PROVIDER_SIZE_UNKNOWN };
    register_locked("/proc/self/maps", &maps);
    register_locked("/proc/self/status", &status);
    register_locked("/proc/meminfo", &meminfo);
    register_locked("/proc/self/net/unix", &netunix);
    claim_locked("/proc");
#endif
}

/* ------------------------------------------------------------------ */
/* Optional: -Wl,--wrap=... entry points                               */
/* ------------------------------------------------------------------ */
#ifdef VPROC_WRAP
int     __wrap_openat(int dirfd, const char *path, int flags, ...);
int     __wrap_open(const char *path, int flags, ...);
ssize_t __wrap_read(int fd, void *buf, size_t n);
int     __wrap_close(int fd);
off_t   __wrap_lseek(int fd, off_t o, int w);
int     __wrap_fstat(int fd, struct stat *st);

int __wrap_openat(int dirfd, const char *path, int flags, ...)
{
    mode_t mode = 0;
    if (flags & CREAT_BIT) {
        va_list ap; va_start(ap, flags); mode = (mode_t)va_arg(ap, int); va_end(ap);
    }
    return do_openat(dirfd, path, flags, mode);
}
int __wrap_open(const char *path, int flags, ...)
{
    mode_t mode = 0;
    if (flags & CREAT_BIT) {
        va_list ap; va_start(ap, flags); mode = (mode_t)va_arg(ap, int); va_end(ap);
    }
    return vproc_open(path, flags, mode);
}
ssize_t __wrap_read(int fd, void *buf, size_t n) { return vproc_read(fd, buf, n); }
int     __wrap_close(int fd)                     { return vproc_close(fd); }
off_t   __wrap_lseek(int fd, off_t o, int w)     { return vproc_lseek(fd, o, w); }
int     __wrap_fstat(int fd, struct stat *st)    { return vproc_fstat(fd, st); }
#endif

#ifdef VPROC_WRAP_PREAD
ssize_t __wrap_pread(int fd, void *buf, size_t n, off_t off);
ssize_t __wrap_pread(int fd, void *buf, size_t n, off_t off)
{
    return vproc_pread(fd, buf, n, off);
}
#endif

#ifdef VPROC_WRAP_STAT
int __wrap_stat(const char *path, struct stat *st);
int __wrap_stat(const char *path, struct stat *st) { return vproc_stat(path, st); }
#endif

#ifdef VPROC_WRAP_STDIO
FILE *__wrap_fopen(const char *path, const char *mode);
FILE *__wrap_fopen(const char *path, const char *mode) { return vproc_fopen(path, mode); }
#endif
