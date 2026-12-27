/*
 * vproc test suite, shared by the host runner (test/host_main.c) and the
 * Vita runner (test/vita_main.c). Every fixture is synthetic.
 *
 * Built with -DVPROC_LINUX_ABI, the calls take Linux/ARM flag values and
 * report Linux errno values, so the T_* constants below follow the ABI.
 */
#include "vproc_tests.h"
#include "vproc.h"

#include <errno.h>
#include <fcntl.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#ifdef VPROC_LINUX_ABI
#define T_AT_FDCWD     (-100)
#define T_O_RDONLY     0
#define T_O_WRONLY     1
#define T_O_RDWR       2
#define T_O_CREAT      0100
#define T_O_EXCL       0200
#define T_O_TRUNC      01000
#define T_O_DIRECTORY  040000
#define T_ENAMETOOLONG 36
#else
#define T_AT_FDCWD     AT_FDCWD
#define T_O_RDONLY     O_RDONLY
#define T_O_WRONLY     O_WRONLY
#define T_O_RDWR       O_RDWR
#define T_O_CREAT      O_CREAT
#define T_O_EXCL       O_EXCL
#define T_O_TRUNC      O_TRUNC
#define T_O_DIRECTORY  O_DIRECTORY
#define T_ENAMETOOLONG ENAMETOOLONG
#endif

static void (*say)(const char *fmt, ...);
static int fails;
static int checks;

#define CHECK(c) do { checks++; if (!(c)) { \
    say("FAIL %s:%d: %s (errno %d)", __FILE__, __LINE__, #c, errno); fails++; } } while (0)
/* The call fails with -1 and this errno. */
#define CHECK_ERR(call, e) do { errno = 0; long r_ = (long)(call); int e_ = errno; checks++; \
    if (r_ != -1 || e_ != (e)) { say("FAIL %s:%d: %s -> %ld errno %d, want -1 errno %d", \
        __FILE__, __LINE__, #call, r_, e_, (int)(e)); fails++; } } while (0)

static const char HELLO[] = "Hello, virtual world!\nSecond line.\nThird and last line.\n";
#define HELLO_LEN (sizeof HELLO - 1)

/* Read fd to EOF in chunk-sized reads into a malloc'd NUL-terminated string. */
static char *slurp_fd(int fd, size_t chunk, size_t *len_out)
{
    size_t cap = 256, len = 0;
    char *out = malloc(cap);
    char tmp[4096];
    ssize_t n;
    if (chunk > sizeof tmp) chunk = sizeof tmp;
    while ((n = vproc_read(fd, tmp, chunk)) > 0) {
        while (len + (size_t)n + 1 > cap) out = realloc(out, cap *= 2);
        memcpy(out + len, tmp, (size_t)n);
        len += (size_t)n;
    }
    CHECK(n == 0);
    out[len] = 0;
    if (len_out) *len_out = len;
    return out;
}

static char *slurp(const char *path, size_t chunk)
{
    int fd = vproc_openat(T_AT_FDCWD, path, T_O_RDONLY);
    if (fd < 0) return NULL;
    char *s = slurp_fd(fd, chunk, NULL);
    CHECK(vproc_close(fd) == 0);
    return s;
}

/* ---- synthetic providers ---------------------------------------------- */
typedef struct {
    pthread_mutex_t lock;
    int generated;
    int released;
    int fail_with;
} counter_ctx;

static int counter_generate(void *ctx, vproc_buf *out)
{
    counter_ctx *c = ctx;
    pthread_mutex_lock(&c->lock);
    int n = ++c->generated;
    int fw = c->fail_with;
    pthread_mutex_unlock(&c->lock);
    if (fw) return fw;
    return vproc_buf_printf(out, "generation %d\n", n) < 0 ? ENOMEM : 0;
}

static void counter_release(void *ctx) { ((counter_ctx *)ctx)->released++; }

/* A large file built from many appends, to cross buffer growth. */
static int big_generate(void *ctx, vproc_buf *out)
{
    (void)ctx;
    for (int i = 0; i < 5000; i++)
        if (vproc_buf_printf(out, "%05d abcdefghijklmnopqrstuvwxyz\n", i) < 0) return ENOMEM;
    return 0;
}
#define BIG_LINE 33
#define BIG_LEN  (5000 * BIG_LINE)

static int empty_generate(void *ctx, vproc_buf *out) { (void)ctx; (void)out; return 0; }

/* ---- tests ------------------------------------------------------------- */
#if defined(VPROC_TEST_BLOCKS) && !defined(__vita__)
/* An address space for maps to walk, natively; none until a test says so. */
int vproc_test_block_at(uintptr_t addr, uintptr_t *start, uintptr_t *end,
                        unsigned *perms);
static struct { uintptr_t s, e; unsigned perms; } blocks[4];

int vproc_test_block_at(uintptr_t addr, uintptr_t *start, uintptr_t *end,
                        unsigned *perms)
{
    for (size_t i = 0; i < sizeof blocks / sizeof *blocks; i++)
        if (addr >= blocks[i].s && addr < blocks[i].e) {
            *start = blocks[i].s; *end = blocks[i].e; *perms = blocks[i].perms;
            return 1;
        }
    return 0;
}

static void test_memory_blocks(void)
{
    /* one holding a module's two segments, a small one straight after it,
       one all of which a region covers, and one ending the range */
    blocks[0].s = 0x90000000; blocks[0].e = 0x90100000; blocks[0].perms = 6;
    blocks[1].s = 0x90100000; blocks[1].e = 0x90101000; blocks[1].perms = 4;
    blocks[2].s = 0xa0000000; blocks[2].e = 0xa0010000; blocks[2].perms = 6;
    blocks[3].s = 0xeff00000; blocks[3].e = 0xf0000000; blocks[3].perms = 5;
    vproc_add_region(0x90020000, 0x90030000, VPROC_R | VPROC_X, 0, "a.so");
    vproc_add_region(0x90030000, 0x90040000, VPROC_R | VPROC_W, 0, "a.so");
    vproc_add_region(0xa0000000, 0xa0010000, VPROC_R | VPROC_W, 0, "[stack]");
    char *maps = slurp("/proc/self/maps", 100);
    CHECK(maps && !strcmp(maps,
        "90000000-90020000 rw-p 00000000 00:00 0\n"
        "90020000-90030000 r-xp 00000000 00:00 0         a.so\n"
        "90030000-90040000 rw-p 00000000 00:00 0         a.so\n"
        "90040000-90100000 rw-p 00000000 00:00 0\n"
        "90100000-90101000 r--p 00000000 00:00 0\n"
        "a0000000-a0010000 rw-p 00000000 00:00 0         [stack]\n"
        "eff00000-f0000000 r-xp 00000000 00:00 0\n"));
    free(maps);

    /* a block that changes is listed again once the cache is dropped */
    blocks[3].s = 0xefe00000;
    vproc_maps_changed();
    maps = slurp("/proc/self/maps", 100);
    CHECK(maps && strstr(maps, "efe00000-f0000000 r-xp 00000000 00:00 0\n"));
    free(maps);
    blocks[3].s = 0xeff00000;
    vproc_maps_changed();

    char *st = slurp("/proc/self/status", 100);
    CHECK(st && strstr(st, "\nVmSize:\t    2116 kB\nVmRSS:\t    2116 kB\n"
                           "VmStk:\t      64 kB\nVmExe:\t    1088 kB\n"));
    free(st);
    vproc_clear_regions();
    memset(blocks, 0, sizeof blocks);
}
#endif

static void test_status_and_meminfo(void)
{
    long tgid = -1, pid = -2;
    char *st = slurp("/proc/self/status", 7);
    CHECK(st && !strncmp(st, "Name:\t", 6) && st[6] != '\n');
    char *at = st ? strstr(st, "\nTgid:\t") : NULL;
    CHECK(at && sscanf(at, " Tgid: %ld Pid: %ld", &tgid, &pid) == 2 && tgid == pid);
#ifndef __vita__
    CHECK(pid == (long)getpid());
#endif
    free(st);

    unsigned long total = 0, unused = 0, avail = 0;
    char *mi = slurp("/proc/meminfo", 7);
    CHECK(mi && sscanf(mi, "MemTotal: %lu kB MemFree: %lu kB MemAvailable: %lu kB",
                       &total, &unused, &avail) == 3);
    CHECK(total > 0 && unused <= total && avail >= unused);
    free(mi);
}

static void test_builtin_procfs(void)
{
    vproc_add_region(0x81000000, 0x81023456, VPROC_R | VPROC_X, 0, "app0:eboot.bin");
    vproc_add_region(0x98000000, 0x98100000, VPROC_R | VPROC_X, 0, "ux0:data/test/libfixture.so");
    vproc_add_region(0x98100000, 0x98120000, VPROC_R | VPROC_W, 0x100000, "ux0:data/test/libfixture.so");
    vproc_add_region(0x70000000, 0x70040000, VPROC_R | VPROC_W, 0, "[stack]");
    vproc_add_region(0x90000000, 0x90010000, VPROC_R | VPROC_W, 0, NULL);

    char *maps = slurp("/proc/self/maps", 7);
    CHECK(maps != NULL);
    if (maps) {
        int lines = 0, found = 0, ok_fmt = 1;
        unsigned long prev = 0;
        char *save = NULL;
        for (char *l = strtok_r(maps, "\n", &save); l; l = strtok_r(NULL, "\n", &save)) {
            unsigned long s, e, off; char perms[5], path[256] = "";
            int k = sscanf(l, "%lx-%lx %4s %lx %*s %*s %255s", &s, &e, perms, &off, path);
            if (k < 4 || s >= e || (s & 0xfff) || (e & 0xfff) || s < prev) ok_fmt = 0;
            prev = s;
            if (strstr(path, "libfixture.so")) found++;
            lines++;
        }
        CHECK(ok_fmt);
        CHECK(found == 2);
#ifndef __vita__
        CHECK(lines == 5); /* on the Vita the loaded modules are listed too */
#else
        CHECK(lines >= 5);
#endif
        free(maps);
    }

    static const char *aliases[] = {
        "/proc/1234/maps", "/proc/thread-self/maps", "//proc/./self/maps",
        "/proc/self/../self/maps",
    };
    for (size_t i = 0; i < sizeof aliases / sizeof *aliases; i++) {
        char *m = slurp(aliases[i], 4096);
        CHECK(m != NULL && strstr(m, "libfixture.so"));
        free(m);
    }

    const char *hdr = "Num       RefCount Protocol Flags    Type St Inode Path\n";
    char *nu = slurp("/proc/net/unix", 5);
    CHECK(nu && !strcmp(nu, hdr));
    free(nu);
    nu = slurp("/proc/self/net/unix", 100);
    CHECK(nu && !strcmp(nu, hdr));
    free(nu);

    /* /proc is claimed: unknown names fail the same way on every platform */
    CHECK_ERR(vproc_openat(T_AT_FDCWD, "/proc/self/nope", T_O_RDONLY), ENOENT);
    CHECK_ERR(vproc_openat(T_AT_FDCWD, "/proc/cpuinfo", T_O_RDONLY), ENOENT);
    CHECK_ERR(vproc_openat(T_AT_FDCWD, "/proc/self/maps/", T_O_RDONLY), ENOTDIR);

    /* procfs files report size 0, like Linux */
    struct stat st;
    int fd = vproc_open("/proc/self/maps", T_O_RDONLY);
    CHECK(fd >= VPROC_FD_BASE && vproc_fstat(fd, &st) == 0 && S_ISREG(st.st_mode) && st.st_size == 0);
    CHECK(vproc_close(fd) == 0);
    vproc_clear_regions();
}

static void test_static_reads(void)
{
    CHECK(vproc_vfs_register_static("/vfs-test/hello.txt", HELLO, HELLO_LEN) == 0);

    /* whole file in one read */
    int fd = vproc_openat(T_AT_FDCWD, "/vfs-test/hello.txt", T_O_RDONLY);
    CHECK(fd >= VPROC_FD_BASE && fd < VPROC_FD_BASE + VPROC_MAX_FILES);
    CHECK(vproc_is_virtual_fd(fd));
    char buf[256];
    CHECK(vproc_read(fd, buf, sizeof buf) == (ssize_t)HELLO_LEN && !memcmp(buf, HELLO, HELLO_LEN));
    /* EOF is sticky */
    CHECK(vproc_read(fd, buf, sizeof buf) == 0);
    CHECK(vproc_read(fd, buf, sizeof buf) == 0);
    CHECK(vproc_close(fd) == 0);
    CHECK(!vproc_is_virtual_fd(fd));

    /* partial reads of every chunk size reassemble the file */
    for (size_t chunk = 1; chunk <= HELLO_LEN + 1; chunk++) {
        char *s = slurp("/vfs-test/hello.txt", chunk);
        CHECK(s && !strcmp(s, HELLO));
        free(s);
    }

    /* zero-length read, NULL buffer */
    fd = vproc_open("/vfs-test/hello.txt", T_O_RDONLY);
    CHECK(vproc_read(fd, buf, 0) == 0);
    CHECK(vproc_read(fd, NULL, 0) == 0);
    CHECK_ERR(vproc_read(fd, NULL, 4), EFAULT);
    CHECK(vproc_read(fd, buf, 5) == 5 && !memcmp(buf, "Hello", 5)); /* offset untouched */
    CHECK(vproc_close(fd) == 0);

    /* fstat reports the real size for sized providers */
    struct stat st;
    fd = vproc_open("/vfs-test/hello.txt", T_O_RDONLY);
    CHECK(vproc_fstat(fd, &st) == 0 && S_ISREG(st.st_mode) && st.st_size == (off_t)HELLO_LEN);
    CHECK((st.st_mode & 0777) == 0444);
    CHECK(vproc_close(fd) == 0);

    /* empty file: immediate EOF */
    vproc_provider empty = { empty_generate, NULL, NULL, 0 };
    CHECK(vproc_vfs_register("/vfs-test/empty", &empty) == 0);
    fd = vproc_open("/vfs-test/empty", T_O_RDONLY);
    CHECK(fd >= 0 && vproc_read(fd, buf, sizeof buf) == 0);
    CHECK(vproc_fstat(fd, &st) == 0 && st.st_size == 0);
    CHECK(vproc_close(fd) == 0);

    /* large generated file across many reads */
    vproc_provider big = { big_generate, NULL, NULL, 0 };
    CHECK(vproc_vfs_register("/vfs-test/big", &big) == 0);
    fd = vproc_open("/vfs-test/big", T_O_RDONLY);
    size_t len = 0;
    char *s = slurp_fd(fd, 1000, &len);
    CHECK(len == BIG_LEN && !strncmp(s, "00000 abc", 9) && !strncmp(s + BIG_LEN - BIG_LINE, "04999 ", 6));
    free(s);
    CHECK(vproc_close(fd) == 0);
}

static void test_independent_offsets(void)
{
    int a = vproc_open("/vfs-test/hello.txt", T_O_RDONLY);
    int b = vproc_open("/vfs-test/hello.txt", T_O_RDONLY);
    int c = vproc_openat(T_AT_FDCWD, "/vfs-test/hello.txt", T_O_RDONLY);
    CHECK(a >= 0 && b >= 0 && c >= 0 && a != b && b != c && a != c);
    char x[64], y[64], z[64];
    CHECK(vproc_read(a, x, 6) == 6);
    CHECK(vproc_read(b, y, 1) == 1);
    CHECK(vproc_read(a, x + 6, 6) == 6);
    CHECK(vproc_read(c, z, 22) == 22);
    CHECK(vproc_read(b, y + 1, 4) == 4);
    CHECK(!memcmp(x, HELLO, 12) && !memcmp(y, HELLO, 5) && !memcmp(z, HELLO, 22));
    CHECK(vproc_lseek(a, 0, SEEK_CUR) == 12);
    CHECK(vproc_lseek(b, 0, SEEK_CUR) == 5);
    CHECK(vproc_lseek(c, 0, SEEK_CUR) == 22);
    /* closing one leaves the others intact */
    CHECK(vproc_close(b) == 0);
    CHECK(vproc_read(a, x, 1) == 1 && x[0] == HELLO[12]);
    CHECK(vproc_read(c, z, 1) == 1 && z[0] == HELLO[22]);
    CHECK(vproc_close(a) == 0 && vproc_close(c) == 0);
}

static void test_seek_and_pread(void)
{
    int fd = vproc_open("/vfs-test/hello.txt", T_O_RDONLY);
    char buf[64];
    CHECK(vproc_lseek(fd, 7, SEEK_SET) == 7);
    CHECK(vproc_read(fd, buf, 7) == 7 && !memcmp(buf, "virtual", 7));
    CHECK(vproc_lseek(fd, -7, SEEK_CUR) == 7);
    CHECK(vproc_lseek(fd, -5, SEEK_END) == (off_t)HELLO_LEN - 5);
    CHECK(vproc_read(fd, buf, 64) == 5 && !memcmp(buf, "ine.\n", 5));
    /* past EOF is allowed and reads 0 */
    CHECK(vproc_lseek(fd, 1000, SEEK_SET) == 1000);
    CHECK(vproc_read(fd, buf, 64) == 0);
    CHECK_ERR(vproc_lseek(fd, -1, SEEK_SET), EINVAL);
    CHECK_ERR(vproc_lseek(fd, -2000, SEEK_CUR), EINVAL);
    CHECK_ERR(vproc_lseek(fd, 0, 12345), EINVAL);
    CHECK(vproc_lseek(fd, 1000, SEEK_SET) == 1000); /* failed seeks left it alone */

    /* pread neither uses nor moves the offset */
    CHECK(vproc_lseek(fd, 3, SEEK_SET) == 3);
    CHECK(vproc_pread(fd, buf, 5, 0) == 5 && !memcmp(buf, "Hello", 5));
    CHECK(vproc_pread(fd, buf, 64, (off_t)HELLO_LEN - 3) == 3);
    CHECK(vproc_pread(fd, buf, 64, (off_t)HELLO_LEN) == 0);
    CHECK(vproc_pread(fd, buf, 64, 100000) == 0);
    CHECK_ERR(vproc_pread(fd, buf, 4, -1), EINVAL);
    CHECK(vproc_lseek(fd, 0, SEEK_CUR) == 3);
    CHECK(vproc_close(fd) == 0);
}

static void test_open_flags(void)
{
    const char *p = "/vfs-test/hello.txt";
    CHECK_ERR(vproc_open(p, T_O_WRONLY), EACCES);
    CHECK_ERR(vproc_open(p, T_O_RDWR), EACCES);
    CHECK_ERR(vproc_open(p, T_O_RDONLY | T_O_TRUNC), EACCES);
    CHECK_ERR(vproc_open(p, T_O_RDONLY | T_O_CREAT | T_O_EXCL, 0644), EEXIST);
    CHECK_ERR(vproc_open(p, T_O_RDONLY | T_O_DIRECTORY), ENOTDIR);
    CHECK_ERR(vproc_open("/vfs-test/hello.txt/", T_O_RDONLY), ENOTDIR);
    CHECK_ERR(vproc_open("/vfs-test/hello.txt/.", T_O_RDONLY), ENOTDIR);
    CHECK_ERR(vproc_open(p, 3), EINVAL);
    CHECK_ERR(vproc_open(NULL, T_O_RDONLY), EFAULT);
    /* O_CREAT without O_EXCL on an existing read-only file opens it */
    int fd = vproc_open(p, T_O_RDONLY | T_O_CREAT, 0644);
    CHECK(fd >= VPROC_FD_BASE);
    CHECK(vproc_close(fd) == 0);
    CHECK(vproc_open_handles() == 0);
}

static void test_directories(void)
{
    int d = vproc_open("/vfs-test", T_O_RDONLY | T_O_DIRECTORY);
    CHECK(d >= VPROC_FD_BASE);
    char buf[16];
    CHECK_ERR(vproc_read(d, buf, sizeof buf), EISDIR);
    CHECK_ERR(vproc_pread(d, buf, sizeof buf, 0), EISDIR);
    struct stat st;
    CHECK(vproc_fstat(d, &st) == 0 && S_ISDIR(st.st_mode));

    /* openat relative to a virtual directory fd */
    int f = vproc_openat(d, "hello.txt", T_O_RDONLY);
    CHECK(f >= VPROC_FD_BASE);
    CHECK(vproc_read(f, buf, 5) == 5 && !memcmp(buf, "Hello", 5));
    CHECK(vproc_close(f) == 0);
    f = vproc_openat(d, "./../vfs-test//hello.txt", T_O_RDONLY);
    CHECK(f >= VPROC_FD_BASE);
    CHECK(vproc_close(f) == 0);
    /* an absolute path ignores dirfd */
    f = vproc_openat(d, "/proc/net/unix", T_O_RDONLY);
    CHECK(f >= VPROC_FD_BASE);
    CHECK(vproc_close(f) == 0);
    CHECK_ERR(vproc_openat(d, "missing", T_O_RDONLY), ENOENT);
    CHECK_ERR(vproc_openat(d, "", T_O_RDONLY), ENOENT);

    /* nested: /proc/self is a directory of the built-in procfs */
    int self = vproc_open("/proc/self", T_O_RDONLY);
    CHECK(self >= VPROC_FD_BASE);
    int net = vproc_openat(self, "net", T_O_RDONLY | T_O_DIRECTORY);
    CHECK(net >= VPROC_FD_BASE);
    f = vproc_openat(net, "unix", T_O_RDONLY);
    CHECK(f >= VPROC_FD_BASE && vproc_read(f, buf, 3) == 3 && !memcmp(buf, "Num", 3));
    CHECK(vproc_close(f) == 0 && vproc_close(net) == 0 && vproc_close(self) == 0);

    /* errors */
    f = vproc_open("/vfs-test/hello.txt", T_O_RDONLY);
    CHECK_ERR(vproc_openat(f, "x", T_O_RDONLY), ENOTDIR);
    CHECK(vproc_close(f) == 0);
    CHECK_ERR(vproc_openat(f, "x", T_O_RDONLY), EBADF);     /* closed */
    CHECK_ERR(vproc_open("/vfs-test", T_O_WRONLY), EISDIR);
    CHECK_ERR(vproc_open("/vfs-test", T_O_RDONLY | T_O_CREAT, 0644), EISDIR);
    CHECK_ERR(vproc_open("/vfs-test", T_O_RDONLY | T_O_CREAT | T_O_EXCL, 0644), EEXIST);

    /* the directory fd is an ordinary handle */
    CHECK(vproc_lseek(d, 0, SEEK_SET) == 0);
    CHECK(vproc_close(d) == 0);

    /* joined path too long for a virtual dir */
    char longname[VPROC_PATH_MAX + 8];
    memset(longname, 'a', sizeof longname - 1);
    longname[sizeof longname - 1] = 0;
    d = vproc_open("/vfs-test", T_O_RDONLY);
    CHECK_ERR(vproc_openat(d, longname, T_O_RDONLY), T_ENAMETOOLONG);
    CHECK(vproc_close(d) == 0);
    CHECK(vproc_open_handles() == 0);
}

static void test_generator_provider(void)
{
    static counter_ctx c = { PTHREAD_MUTEX_INITIALIZER, 0, 0, 0 };
    vproc_provider p = { counter_generate, counter_release, &c, 0 };
    CHECK(vproc_vfs_register("/vfs-test/gen/counter", &p) == 0);

    /* each open is a fresh snapshot; a handle keeps its own */
    int a = vproc_open("/vfs-test/gen/counter", T_O_RDONLY);
    int b = vproc_open("/vfs-test/gen/counter", T_O_RDONLY);
    char *sa = slurp_fd(a, 3, NULL), *sb = slurp_fd(b, 3, NULL);
    CHECK(!strcmp(sa, "generation 1\n") && !strcmp(sb, "generation 2\n"));
    free(sa); free(sb);
    CHECK(vproc_lseek(a, 0, SEEK_SET) == 0);
    sa = slurp_fd(a, 100, NULL);
    CHECK(!strcmp(sa, "generation 1\n"));
    free(sa);
    CHECK(vproc_close(b) == 0);

    /* a provider error fails the open and leaks no handle */
    int before = vproc_open_handles();
    c.fail_with = EIO;
    CHECK_ERR(vproc_open("/vfs-test/gen/counter", T_O_RDONLY), EIO);
    CHECK(vproc_open_handles() == before);
    c.fail_with = 0;

    /* unregister while open: the open handle keeps reading */
    CHECK(vproc_vfs_unregister("/vfs-test/gen/counter") == 0);
    CHECK(c.released == 1);
    CHECK(vproc_lseek(a, 0, SEEK_SET) == 0);
    char buf[32];
    CHECK(vproc_read(a, buf, 10) == 10 && !memcmp(buf, "generation", 10));
    CHECK(vproc_close(a) == 0);
    /* /vfs-test is not claimed, so the gone file falls to the native fs */
    errno = 0;
    CHECK(vproc_open("/vfs-test/gen/counter", T_O_RDONLY) == -1);
    CHECK_ERR(vproc_vfs_unregister("/vfs-test/gen/counter"), ENOENT);
}

static void test_registration_errors(void)
{
    char buf[1];
    vproc_provider p = { empty_generate, NULL, NULL, 0 };
    vproc_provider none = { NULL, NULL, NULL, 0 };
    CHECK_ERR(vproc_vfs_register("relative/path", &p), EINVAL);
    CHECK_ERR(vproc_vfs_register("/", &p), EINVAL);
    CHECK_ERR(vproc_vfs_register("/vfs-test/dir/", &p), EINVAL);
    CHECK_ERR(vproc_vfs_register("/vfs-test/x", &none), EINVAL);
    CHECK_ERR(vproc_vfs_register("/vfs-test/x", NULL), EINVAL);
    CHECK_ERR(vproc_vfs_register("/vfs-test/hello.txt", &p), EEXIST);
    CHECK_ERR(vproc_vfs_register("//vfs-test/./hello.txt", &p), EEXIST);
    CHECK_ERR(vproc_vfs_register("/vfs-test", &p), EEXIST);          /* a directory */
    CHECK_ERR(vproc_vfs_register("/vfs-test/hello.txt/sub", &p), ENOTDIR);
    CHECK_ERR(vproc_vfs_register_static("/vfs-test/y", NULL, 3), EINVAL);
    char longp[VPROC_PATH_MAX + 2];
    longp[0] = '/';
    memset(longp + 1, 'b', sizeof longp - 2);
    longp[sizeof longp - 1] = 0;
    CHECK_ERR(vproc_vfs_register(longp, &p), ENAMETOOLONG);
    /* a path too long to be virtual is handed to the native fs */
    errno = 0;
    CHECK(vproc_open(longp, T_O_RDONLY) == -1);
    (void)buf;
    /* ".." registration is normalised */
    CHECK(vproc_vfs_register("/vfs-test/sub/../norm", &p) == 0);
    int fd = vproc_open("/vfs-test/norm", T_O_RDONLY);
    CHECK(fd >= VPROC_FD_BASE);
    CHECK(vproc_close(fd) == 0);
    CHECK(vproc_vfs_unregister("/vfs-test/./norm") == 0);
}

static void test_claims(void)
{
    vproc_provider p = { empty_generate, NULL, NULL, 0 };
    CHECK(vproc_vfs_claim_prefix("/vfs-claimed") == 0);
    CHECK_ERR(vproc_vfs_claim_prefix("/vfs-claimed/"), EEXIST);
    CHECK_ERR(vproc_vfs_claim_prefix("/"), EINVAL);
    CHECK_ERR(vproc_open("/vfs-claimed/anything", T_O_RDONLY), ENOENT);
    CHECK_ERR(vproc_open("/vfs-claimed/a", T_O_WRONLY | T_O_CREAT, 0644), ENOENT);
    /* the claimed root itself is a directory */
    int d = vproc_open("/vfs-claimed", T_O_RDONLY);
    CHECK(d >= VPROC_FD_BASE);
    CHECK(vproc_close(d) == 0);
    CHECK(vproc_vfs_register("/vfs-claimed/f", &p) == 0);
    int fd = vproc_open("/vfs-claimed/f", T_O_RDONLY);
    CHECK(fd >= VPROC_FD_BASE);
    CHECK(vproc_close(fd) == 0);
    CHECK(vproc_vfs_unregister("/vfs-claimed/f") == 0);
    CHECK(vproc_vfs_unclaim_prefix("/vfs-claimed") == 0);
    CHECK_ERR(vproc_vfs_unclaim_prefix("/vfs-claimed"), ENOENT);
    /* no longer claimed: the native fs answers (and has no such file) */
    errno = 0;
    CHECK(vproc_open("/vfs-claimed/anything", T_O_RDONLY) == -1);
}

static void test_invalid_fds(void)
{
    char buf[4];
    struct stat st;
    int unused = VPROC_FD_BASE + VPROC_MAX_FILES - 1;
    CHECK(!vproc_is_virtual_fd(unused));
    CHECK_ERR(vproc_read(unused, buf, 4), EBADF);
    CHECK_ERR(vproc_pread(unused, buf, 4, 0), EBADF);
    CHECK_ERR(vproc_lseek(unused, 0, SEEK_SET), EBADF);
    CHECK_ERR(vproc_fstat(unused, &st), EBADF);
    CHECK_ERR(vproc_close(unused), EBADF);
    CHECK_ERR(vproc_openat(unused, "x", T_O_RDONLY), EBADF);
    /* negative and never-opened native fds go to libc, which says EBADF */
    CHECK_ERR(vproc_read(-1, buf, 4), EBADF);
    CHECK_ERR(vproc_close(-1), EBADF);
    CHECK(!vproc_is_virtual_fd(-1) && !vproc_is_virtual_fd(0));

    /* double close */
    int fd = vproc_open("/vfs-test/hello.txt", T_O_RDONLY);
    CHECK(vproc_close(fd) == 0);
    CHECK_ERR(vproc_close(fd), EBADF);
    CHECK_ERR(vproc_read(fd, buf, 1), EBADF);
    struct stat *nst = NULL;
    fd = vproc_open("/vfs-test/hello.txt", T_O_RDONLY);
    CHECK_ERR(vproc_fstat(fd, nst), EFAULT);
    CHECK(vproc_close(fd) == 0);
}

static void test_fd_table(void)
{
    int fds[VPROC_MAX_FILES + 4], n = 0;
    while (n < VPROC_MAX_FILES + 4 &&
           (fds[n] = vproc_open("/vfs-test/hello.txt", T_O_RDONLY)) >= 0) n++;
    int e = errno;
    CHECK(n == VPROC_MAX_FILES && e == EMFILE);
    CHECK(vproc_open_handles() == VPROC_MAX_FILES);
    /* every fd distinct and in range */
    int ok = 1;
    for (int i = 0; i < n; i++)
        if (fds[i] != VPROC_FD_BASE + i) ok = 0;
    CHECK(ok);
    /* a directory open also needs a slot */
    CHECK_ERR(vproc_open("/vfs-test", T_O_RDONLY), EMFILE);
    /* the lowest free slot is reused */
    CHECK(vproc_close(fds[5]) == 0);
    int again = vproc_open("/vfs-test/hello.txt", T_O_RDONLY);
    CHECK(again == fds[5]);
    for (int i = 0; i < n; i++) CHECK(vproc_close(fds[i]) == 0);
    CHECK(vproc_open_handles() == 0);

    /* churn */
    int bad = 0;
    for (int i = 0; i < 20000; i++) {
        int fd = vproc_open((i & 1) ? "/vfs-test/hello.txt" : "/proc/net/unix", T_O_RDONLY);
        char c;
        if (fd != VPROC_FD_BASE || vproc_read(fd, &c, 1) != 1 || vproc_close(fd) != 0) bad++;
    }
    CHECK(bad == 0);
    CHECK(vproc_open_handles() == 0);
}

/* ---- threads ----------------------------------------------------------- */
#define THREADS 6
#define ITERS   400

static void *open_read_close_thread(void *arg)
{
    unsigned seed = (unsigned)(uintptr_t)arg * 2654435761u;
    long bad = 0;
    for (int i = 0; i < ITERS; i++) {
        int fd = vproc_open("/vfs-test/hello.txt", T_O_RDONLY);
        if (fd < 0) { bad++; continue; }
        char buf[128];
        size_t got = 0;
        ssize_t n;
        do {
            seed = seed * 1103515245u + 12345u;
            size_t chunk = 1 + (seed >> 16) % 9;
            n = vproc_read(fd, buf + got, chunk);
            if (n > 0) got += (size_t)n;
        } while (n > 0 && got < sizeof buf - 9);
        if (n < 0 || got != HELLO_LEN || memcmp(buf, HELLO, HELLO_LEN)) bad++;
        if (vproc_close(fd) != 0) bad++;
    }
    return (void *)bad;
}

typedef struct { int fd; size_t got; } shared_read;
static shared_read *g_shared;
static pthread_mutex_t g_shared_lock = PTHREAD_MUTEX_INITIALIZER;

static void *shared_fd_thread(void *arg)
{
    (void)arg;
    char buf[257];
    for (;;) {
        ssize_t n = vproc_read(g_shared->fd, buf, sizeof buf);
        if (n <= 0) return (void *)(long)(n < 0);
        pthread_mutex_lock(&g_shared_lock);
        g_shared->got += (size_t)n;
        pthread_mutex_unlock(&g_shared_lock);
    }
}

static void test_threads(void)
{
    pthread_t t[THREADS];
    for (int i = 0; i < THREADS; i++)
        CHECK(pthread_create(&t[i], NULL, open_read_close_thread, (void *)(uintptr_t)(i + 1)) == 0);
    long bad = 0;
    for (int i = 0; i < THREADS; i++) {
        void *r;
        pthread_join(t[i], &r);
        bad += (long)r;
    }
    CHECK(bad == 0);
    CHECK(vproc_open_handles() == 0);

    /* one fd read from several threads: each byte is delivered exactly once */
    g_shared = calloc(1, sizeof *g_shared);
    g_shared->fd = vproc_open("/vfs-test/big", T_O_RDONLY);
    CHECK(g_shared->fd >= VPROC_FD_BASE);
    for (int i = 0; i < THREADS; i++)
        CHECK(pthread_create(&t[i], NULL, shared_fd_thread, NULL) == 0);
    bad = 0;
    for (int i = 0; i < THREADS; i++) {
        void *r;
        pthread_join(t[i], &r);
        bad += (long)r;
    }
    CHECK(bad == 0);
    CHECK(g_shared->got == BIG_LEN);
    CHECK(vproc_close(g_shared->fd) == 0);
    free(g_shared);
    g_shared = NULL;
}

/* ---- passthrough --------------------------------------------------------- */
static void test_passthrough(const char *scratch)
{
    char path[512];
    snprintf(path, sizeof path, "%s/vproc_real.txt", scratch);
    FILE *w = fopen(path, "wb"); /* created natively, not through vproc */
    CHECK(w != NULL);
    if (!w) return;
    fputs("real file contents\n", w);
    fclose(w);

    int fd = vproc_open(path, T_O_RDONLY);
    CHECK(fd >= 0 && fd < VPROC_FD_BASE && !vproc_is_virtual_fd(fd));
    char buf[64];
    CHECK(vproc_read(fd, buf, 4) == 4 && !memcmp(buf, "real", 4));
    CHECK(vproc_lseek(fd, 5, SEEK_SET) == 5);
    CHECK(vproc_read(fd, buf, 4) == 4 && !memcmp(buf, "file", 4));
    CHECK(vproc_pread(fd, buf, 4, 0) == 4 && !memcmp(buf, "real", 4));
    struct stat st;
    CHECK(vproc_fstat(fd, &st) == 0 && S_ISREG(st.st_mode) && st.st_size == 19);
    CHECK(vproc_close(fd) == 0);
    CHECK(vproc_stat(path, &st) == 0 && st.st_size == 19);

    fd = vproc_openat(T_AT_FDCWD, path, T_O_RDONLY);
    CHECK(fd >= 0 && fd < VPROC_FD_BASE);
    CHECK(vproc_close(fd) == 0);

    /* writable opens are the native fs's business */
    fd = vproc_open(path, T_O_WRONLY | T_O_TRUNC);
    CHECK(fd >= 0 && fd < VPROC_FD_BASE);
    CHECK(vproc_close(fd) == 0);
    CHECK(vproc_stat(path, &st) == 0 && st.st_size == 0);

    FILE *f = vproc_fopen(path, "rb");
    CHECK(f != NULL);
    if (f) { CHECK(fgetc(f) == EOF); fclose(f); }

    snprintf(path, sizeof path, "%s/does-not-exist", scratch);
    CHECK_ERR(vproc_open(path, T_O_RDONLY), ENOENT);
    CHECK_ERR(vproc_stat(path, &st), ENOENT);
    CHECK(vproc_open_handles() == 0);
}

static void test_stat_and_stdio(void)
{
    struct stat st;
    CHECK(vproc_stat("/vfs-test/hello.txt", &st) == 0 && S_ISREG(st.st_mode) && st.st_size == (off_t)HELLO_LEN);
    CHECK(vproc_stat("/vfs-test", &st) == 0 && S_ISDIR(st.st_mode));
    CHECK(vproc_stat("/proc/self/maps", &st) == 0 && S_ISREG(st.st_mode) && st.st_size == 0);
    CHECK(vproc_stat("/proc", &st) == 0 && S_ISDIR(st.st_mode));
    CHECK_ERR(vproc_stat("/proc/nothing", &st), ENOENT);
    CHECK_ERR(vproc_stat("/vfs-test/hello.txt/", &st), ENOTDIR);

    FILE *f = vproc_fopen("/vfs-test/hello.txt", "r");
    CHECK(f != NULL);
    if (f) {
        char line[64];
        CHECK(fgets(line, sizeof line, f) && !strcmp(line, "Hello, virtual world!\n"));
        CHECK(fgets(line, sizeof line, f) && !strcmp(line, "Second line.\n"));
        CHECK(fseek(f, 0, SEEK_SET) == 0 && fgetc(f) == 'H');
        CHECK(fseek(f, -5, SEEK_END) == 0 && ftell(f) == (long)HELLO_LEN - 5);
        CHECK(fgets(line, sizeof line, f) && !strcmp(line, "ine.\n"));
        CHECK(fgets(line, sizeof line, f) == NULL && feof(f));
        CHECK(vproc_open_handles() == 1);
        CHECK(fclose(f) == 0);
    }
    CHECK(vproc_open_handles() == 0);
    errno = 0;
    CHECK(vproc_fopen("/vfs-test/hello.txt", "w") == NULL && errno == EACCES);
    errno = 0;
    CHECK(vproc_fopen("/proc/missing", "r") == NULL && errno == ENOENT);
    errno = 0;
    CHECK(vproc_fopen("/vfs-test/hello.txt", "q") == NULL && errno == EINVAL);
    CHECK(vproc_open_handles() == 0);
}

static void test_linux_abi(void)
{
#ifdef VPROC_LINUX_ABI
    /* The raw Linux/ARM values, as an Android .so would pass them. */
    int fd = vproc_openat(-100, "/vfs-test/hello.txt", 0);
    CHECK(fd >= VPROC_FD_BASE);
    CHECK(vproc_close(fd) == 0);
    CHECK_ERR(vproc_openat(-100, "/vfs-test/hello.txt", 040000), 20);      /* ENOTDIR */
    CHECK_ERR(vproc_openat(-100, "/vfs-test/hello.txt", 0300, 0644), 17);  /* EEXIST */
    CHECK_ERR(vproc_openat(-100, "/vfs-test/hello.txt", 01000), 13);       /* EACCES */
    fd = vproc_openat(-100, "/vfs-test", 040000);
    CHECK(fd >= VPROC_FD_BASE);
    CHECK(vproc_close(fd) == 0);
#endif
#ifdef ENOTSUP
    CHECK(vproc_errno_to_linux(ENOTSUP) == 95);
#endif
    CHECK(vproc_errno_to_linux(ENAMETOOLONG) == 36);
    CHECK(vproc_errno_to_linux(ENOENT) == 2);
    CHECK(vproc_errno_to_linux(EBADF) == 9);
    CHECK(vproc_errno_to_linux(ENOSYS) == 38);
    CHECK(vproc_errno_to_linux(100000) == 100000);
}

static void test_reset(void)
{
    static counter_ctx c = { PTHREAD_MUTEX_INITIALIZER, 0, 0, 0 };
    vproc_provider p = { counter_generate, counter_release, &c, 0 };
    CHECK(vproc_vfs_register("/vfs-reset/f", &p) == 0);
    int fd = vproc_open("/vfs-reset/f", T_O_RDONLY);
    CHECK(fd >= VPROC_FD_BASE);
    vproc_vfs_reset();
    CHECK(c.released == 1);
    CHECK(vproc_open_handles() == 0);
    CHECK(!vproc_is_virtual_fd(fd));
    errno = 0;
    CHECK(vproc_open("/vfs-reset/f", T_O_RDONLY) == -1);
    errno = 0;
    CHECK(vproc_open("/vfs-test/hello.txt", T_O_RDONLY) == -1);
    /* the built-ins come back */
    char *nu = slurp("/proc/net/unix", 64);
    CHECK(nu && !strncmp(nu, "Num", 3));
    free(nu);
    CHECK(vproc_open_handles() == 0);
}

int vproc_run_tests(void (*log)(const char *fmt, ...), const char *scratch_dir)
{
    say = log;
    fails = checks = 0;
    vproc_vfs_reset();

    struct { const char *name; void (*fn)(void); } tests[] = {
        { "builtin procfs",       test_builtin_procfs },
        { "status and meminfo",   test_status_and_meminfo },
#if defined(VPROC_TEST_BLOCKS) && !defined(__vita__)
        { "memory blocks",        test_memory_blocks },
#endif
        { "static file reads",    test_static_reads },
        { "independent offsets",  test_independent_offsets },
        { "lseek and pread",      test_seek_and_pread },
        { "open flags",           test_open_flags },
        { "directories",          test_directories },
        { "generator provider",   test_generator_provider },
        { "registration errors",  test_registration_errors },
        { "claimed prefixes",     test_claims },
        { "invalid descriptors",  test_invalid_fds },
        { "fd table",             test_fd_table },
        { "threads",              test_threads },
        { "stat and stdio",       test_stat_and_stdio },
        { "linux abi",            test_linux_abi },
    };
    for (size_t i = 0; i < sizeof tests / sizeof *tests; i++) {
        int before = fails;
        tests[i].fn();
        say("%-22s %s", tests[i].name, fails == before ? "ok" : "FAILED");
    }
    int before = fails;
    test_passthrough(scratch_dir);
    say("%-22s %s", "native passthrough", fails == before ? "ok" : "FAILED");
    before = fails;
    test_reset();
    say("%-22s %s", "reset", fails == before ? "ok" : "FAILED");

    vproc_vfs_reset();
    say("%d checks, %d failures", checks, fails);
    return fails;
}
