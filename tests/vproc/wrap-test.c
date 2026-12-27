/*
 * vproc linked as VitaSurf links it (CMakeLists.txt, VITASURF_VPROC), natively.
 *
 * This file calls the plain libc names; --wrap sends them through vproc.
 * Virtual files must read correctly, and real files must behave exactly
 * as without vproc, including NetSurf's file fetcher pattern
 * (content/fetchers/file/file.c without mmap: stat, fopen, fread up to
 * st_size).
 *
 *   gcc -std=gnu99 -U_FORTIFY_SOURCE -Ivita/vproc \
 *       -DVPROC_WRAP -DVPROC_WRAP_PREAD -DVPROC_WRAP_STAT -DVPROC_WRAP_STDIO \
 *       -o /tmp/vproc-wrap tests/vproc/wrap-test.c vita/vproc/vproc.c \
 *       -Wl,--wrap=open,--wrap=openat,--wrap=read,--wrap=close \
 *       -Wl,--wrap=lseek,--wrap=fstat,--wrap=pread,--wrap=stat,--wrap=fopen \
 *       -lpthread && /tmp/vproc-wrap
 *
 * (No sanitizers: they intercept the same names.) It must print "all passed".
 * The same file links for the Vita with arm-vita-eabi-gcc and those flags.
 */
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include "vproc.h"

static int fails;
#define CHECK(c) do { if (!(c)) { printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); fails++; } } while (0)

/* NetSurf's fetch_file_process + fetch_file_process_plain, without mmap. */
static char *fetch_like_netsurf(const char *path, size_t *len_out, int *is_dir)
{
	struct stat st;
	*is_dir = 0;
	if (stat(path, &st) != 0) return NULL;
	if (S_ISDIR(st.st_mode)) { *is_dir = 1; return NULL; }
	if (!S_ISREG(st.st_mode)) return NULL;
	FILE *f = fopen(path, "rb");
	if (!f) return NULL;
	char *buf = malloc((size_t)st.st_size + 1);
	size_t tot = 0;
	while (tot < (size_t)st.st_size) {
		size_t r = fread(buf + tot, 1, (size_t)st.st_size - tot, f);
		if (r == 0) break;
		tot += r;
	}
	fclose(f);
	buf[tot] = 0;
	*len_out = tot;
	return buf;
}

int main(void)
{
	static const char page[] = "<!doctype html><title>virtual</title><p>from vproc\n";
	char buf[128];
	size_t len;
	int is_dir;

	CHECK(vproc_vfs_register_static("/vfs-test/page.html", page, sizeof page - 1) == 0);

	/* virtual file through the fetcher pattern */
	char *got = fetch_like_netsurf("/vfs-test/page.html", &len, &is_dir);
	CHECK(got && len == sizeof page - 1 && !strcmp(got, page));
	free(got);
	got = fetch_like_netsurf("/vfs-test", &len, &is_dir);
	CHECK(!got && is_dir);
	errno = 0;
	CHECK(!fetch_like_netsurf("/proc/nothing-here", &len, &is_dir) && errno == ENOENT);

	/* built-in procfs through plain calls */
	int fd = open("/proc/net/unix", O_RDONLY);
	CHECK(vproc_is_virtual_fd(fd));
	CHECK(read(fd, buf, 3) == 3 && !memcmp(buf, "Num", 3));
	CHECK(pread(fd, buf, 3, 4) == 3);
	CHECK(lseek(fd, 0, SEEK_END) > 0);
	struct stat st;
	CHECK(fstat(fd, &st) == 0 && S_ISREG(st.st_mode));
	CHECK(close(fd) == 0);
	CHECK(close(fd) == -1 && errno == EBADF);
	FILE *f = fopen("/proc/self/maps", "r");
	CHECK(f != NULL);
	if (f) fclose(f);

	/* a real file: unchanged behaviour */
	char path[] = "/tmp/vproc-vitasurf-XXXXXX";
	fd = mkstemp(path);
	CHECK(fd >= 0 && fd < VPROC_FD_BASE);
	CHECK(write(fd, "real contents\n", 14) == 14);
	CHECK(close(fd) == 0);
	got = fetch_like_netsurf(path, &len, &is_dir);
	CHECK(got && len == 14 && !strcmp(got, "real contents\n"));
	free(got);
	fd = open(path, O_RDONLY);
	CHECK(fd >= 0 && !vproc_is_virtual_fd(fd));
	CHECK(read(fd, buf, 4) == 4 && !memcmp(buf, "real", 4));
	CHECK(pread(fd, buf, 8, 5) == 8 && !memcmp(buf, "contents", 8));
	CHECK(fstat(fd, &st) == 0 && st.st_size == 14);
	CHECK(close(fd) == 0);
	f = fopen(path, "a"); /* writes still reach the native fs */
	CHECK(f && fputs("more\n", f) >= 0);
	if (f) fclose(f);
	CHECK(stat(path, &st) == 0 && st.st_size == 19);
	unlink(path);
	errno = 0;
	CHECK(stat(path, &st) == -1 && errno == ENOENT);
	errno = 0;
	CHECK(fopen(path, "r") == NULL && errno == ENOENT);
	/* relative paths are never looked up in the registry */
	errno = 0;
	CHECK(open("vfs-test/page.html", O_RDONLY) == -1 && errno == ENOENT);

	CHECK(vproc_open_handles() == 0);
	vproc_vfs_reset();
	puts(fails ? "FAILED" : "all passed");
	return fails != 0;
}
