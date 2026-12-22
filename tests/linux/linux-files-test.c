/*
 * Copyright 2026 VitaSurf contributors
 *
 * This file is part of VitaSurf, a PS Vita port of NetSurf.
 * Licensed under the GNU General Public License version 2.
 */

/*
 * Tests of vita/linux/linux_files.c: linux-files-test [openat|read|close]
 * run.sh links it with --wrap for read, close and malloc, so that each can
 * be made to fail.
 */
#include <errno.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include "../../vita/linux/linux_files.h"

ssize_t __real_read(int fd, void *buf, size_t n);
ssize_t __wrap_read(int fd, void *buf, size_t n);
int __real_close(int fd);
int __wrap_close(int fd);
void *__real_malloc(size_t n);
void *__wrap_malloc(size_t n);

static int read_errno, close_errno, malloc_fails, native_closes;
static pthread_mutex_t gate = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t gate_cond = PTHREAD_COND_INITIALIZER;
static int hold_reads, held;
static size_t asked;

ssize_t __wrap_read(int fd, void *buf, size_t n)
{
	pthread_mutex_lock(&gate);
	if (hold_reads) {
		held = 1;
		pthread_cond_broadcast(&gate_cond);
		while (hold_reads)
			pthread_cond_wait(&gate_cond, &gate);
	}
	pthread_mutex_unlock(&gate);
	if (read_errno != 0) {
		errno = read_errno;
		return -1;
	}
	/* no test's buffer is this long: the count alone is looked at */
	__atomic_store_n(&asked, n, __ATOMIC_SEQ_CST);
	return __real_read(fd, buf, n > 4096 ? 1 : n);
}

int __wrap_close(int fd)
{
	__atomic_add_fetch(&native_closes, 1, __ATOMIC_SEQ_CST);
	__real_close(fd);
	if (close_errno != 0) {
		errno = close_errno;
		return -1;
	}
	return 0;
}

void *__wrap_malloc(size_t n)
{
	return malloc_fails ? NULL : __real_malloc(n);
}

static int bad, ran;
static char root[256];

static void is(const char *what, long got, long want)
{
	ran++;
	if (got != want) {
		bad++;
		printf("FAIL %s: %ld, not %ld\n", what, got, want);
	}
}

static void put(const char *name, const char *text)
{
	char p[400];
	FILE *f;

	snprintf(p, sizeof(p), "%s/%s", root, name);
	f = fopen(p, "wb");
	if (f == NULL || fputs(text, f) < 0 || fclose(f) != 0) {
		perror(p);
		exit(2);
	}
}

static void folder(const char *name)
{
	char p[400];

	snprintf(p, sizeof(p), "%s/%s", root, name);
	if (mkdir(p, 0755) != 0) {
		perror(p);
		exit(2);
	}
}

static int at(const char *path, int flags)
{
	return lx_openat(LX_AT_FDCWD, path, flags, 0);
}

/* open, compare what is read, close */
static void holds(const char *path, const char *want)
{
	char buf[64];
	int fd = at(path, LX_O_RDONLY), n;

	is(path, fd >= 3, 1);
	n = lx_read(fd, buf, sizeof(buf));
	is(path, n, (long)strlen(want));
	is(path, n >= 0 && memcmp(buf, want, (size_t)n) == 0, 1);
	is(path, lx_close(fd), 0);
}

static void mount_all(void)
{
	char p[400];

	snprintf(p, sizeof(p), "%s/files", root);
	is("mount", lx_mount("/data/", p), 0);
}

static void test_openat(void)
{
	char lots[LX_PATH_MAX * 2], p[400];
	int fd, d, i;

	is("nothing mounted", at("/data/a.txt", 0), -LX_ENOENT);
	is("mount: relative", lx_mount("data", root), -LX_EINVAL);
	is("mount: null", lx_mount(NULL, root), -LX_EINVAL);
	is("mount: empty native", lx_mount("/x", ""), -LX_EINVAL);
	is("mount: /proc", lx_mount("/proc", root), -LX_EINVAL);
	is("mount: in /proc", lx_mount("/x/../proc/self", root), -LX_EINVAL);
	is("mount: /sys", lx_mount("/sys", root), -LX_EINVAL);
	is("mount: /dev", lx_mount("/dev", root), -LX_EINVAL);
	mount_all();
	is("mount: twice", lx_mount("/data", root), -LX_EEXIST);

	holds("/data/a.txt", "hello\n");
	holds("data/a.txt", "hello\n");
	holds("//data/./sub/../a.txt", "hello\n");
	holds("/../../data/sub/b.txt", "below");

	is("null path", at(NULL, 0), -LX_EFAULT);
	is("empty path", at("", 0), -LX_ENOENT);
	is("missing", at("/data/none", 0), -LX_ENOENT);
	is("missing directory", at("/data/none/a", 0), -LX_ENOENT);
	is("under a file", at("/data/a.txt/x", 0), -LX_ENOTDIR);
	is("a file with a slash", at("/data/a.txt/", 0), -LX_ENOTDIR);
	is("O_DIRECTORY on a file", at("/data/a.txt", LX_O_DIRECTORY),
			-LX_ENOTDIR);
	is("a prefix is not a mount", at("/database", 0), -LX_ENOENT);

	/* nothing above the mounted directory */
	is("..", at("/data/../secret.txt", 0), -LX_ENOENT);
	is("../..", at("/data/sub/../../secret.txt", 0), -LX_ENOENT);
	is("a device", at("/data/ux0:data", 0), -LX_ENOENT);
	is("a backslash", at("/data/..\\secret.txt", 0), -LX_ENOENT);

	/* read-only */
	is("write", at("/data/a.txt", LX_O_WRONLY), -LX_EROFS);
	is("read and write", at("/data/a.txt", LX_O_RDWR), -LX_EROFS);
	is("truncate", at("/data/a.txt", LX_O_TRUNC), -LX_EROFS);
	is("create", at("/data/new", LX_O_WRONLY | LX_O_CREAT), -LX_EROFS);
	is("write, missing", at("/data/none", LX_O_WRONLY), -LX_ENOENT);
	is("write a directory", at("/data/sub", LX_O_WRONLY), -LX_EISDIR);
	is("exclusive", at("/data/a.txt", LX_O_CREAT | LX_O_EXCL),
			-LX_EEXIST);
	is("access mode 3", at("/data/a.txt", 3), -LX_EINVAL);
	is("O_PATH", at("/data/a.txt", LX_O_PATH), -LX_EINVAL);
	is("O_TMPFILE", at("/data", LX_O_TMPFILE | LX_O_DIRECTORY |
			LX_O_RDWR), -LX_EOPNOTSUPP);

	/* relative to a directory */
	d = at("/data/sub", LX_O_DIRECTORY | LX_O_CLOEXEC);
	is("directory", d, 3);
	fd = lx_openat(d, "b.txt", 0, 0);
	is("from it", fd, 4);
	is("from a file", lx_openat(fd, "b.txt", 0, 0), -LX_ENOTDIR);
	is("absolute, any dirfd", lx_openat(-7, "/data/a.txt", 0, 0), 5);
	is("bad dirfd", lx_openat(40, "a.txt", 0, 0), -LX_EBADF);
	is("close", lx_close(5), 0);
	is("close", lx_close(fd), 0);
	is("lowest again", lx_openat(d, "../a.txt", 0, 0), 4);
	is("close", lx_close(4), 0);
	is("close", lx_close(d), 0);
	is("the root", at("/", 0), 3);
	is("close", lx_close(3), 0);

	/* lengths */
	memset(lots, 'n', sizeof(lots));
	memcpy(lots, "/data/", 6);
	lots[6 + 256] = '\0';
	is("a long name", at(lots, 0), -LX_ENAMETOOLONG);
	for (i = 6; i < (int)sizeof(lots) - 1; i++)
		lots[i] = i % 100 == 0 ? '/' : 'n';
	lots[sizeof(lots) - 1] = '\0';
	is("a long path", at(lots, 0), -LX_ENAMETOOLONG);

	/* a mount within a mount, and a tree of Linux's names in one */
	snprintf(p, sizeof(p), "%s/other", root);
	is("mount: inner", lx_mount("/data/in", p), 0);
	holds("/data/in/c.txt", "inner");
	is("mount: the root", lx_mount("/", p), 0);
	holds("/c.txt", "inner");
	is("/proc is never there", at("/proc/self/maps", 0), -LX_ENOENT);
	is("/proc by ..", at("/data/../proc/self/maps", 0), -LX_ENOENT);
	is("/proc itself", at("/proc", 0), -LX_ENOENT);
	is("/sys is never there", at("/sys/x", 0), -LX_ENOENT);
	for (i = 3; i < 8; i++) {
		snprintf(p, sizeof(p), "/m%d", i);
		is("mount: more", lx_mount(p, root), 0);
	}
	is("mount: a ninth", lx_mount("/m9", root), -LX_ENOSPC);

	/* the table full, and no memory */
	for (i = 3; i < LX_FD_MAX; i++)
		is("filling", at("/data/a.txt", 0), i);
	native_closes = 0;
	is("full", at("/data/a.txt", 0), -LX_EMFILE);
	is("full: its file closed", native_closes, 1);
	is("full: directory", at("/data", 0), -LX_EMFILE);
	is("reset", lx_reset(), LX_FD_MAX - 3);
	mount_all();
	malloc_fails = 1;
	d = at("/data", 0);
	malloc_fails = 0;
	is("no memory", d, -LX_ENOMEM);
	is("none left", lx_reset(), 0);
}

static void *read_thread(void *arg)
{
	char buf[8];

	return (void *)(intptr_t)lx_read((int32_t)(intptr_t)arg, buf, 5);
}

static void test_read(void)
{
	unsigned char a[200], b[200];
	char buf[16];
	int fd, d, i, any = 0;
	pthread_t t;
	void *got;

	mount_all();
	fd = at("/data/a.txt", 0);
	is("part", lx_read(fd, buf, 4), 4);
	is("part", memcmp(buf, "hell", 4), 0);
	is("nothing asked", lx_read(fd, NULL, 0), 0);
	is("null buffer", lx_read(fd, NULL, 4), -LX_EFAULT);
	is("the rest", lx_read(fd, buf, sizeof(buf)), 2);
	is("the rest", memcmp(buf, "o\n", 2), 0);
	is("the end", lx_read(fd, buf, sizeof(buf)), 0);
	is("the most", lx_read(fd, buf, 0xffffffffu), 0);
	is("the most", (long)asked, 0x7ffff000);

	read_errno = EIO;
	is("EIO", lx_read(fd, buf, 4), -LX_EIO);
	read_errno = EINTR;
	is("EINTR", lx_read(fd, buf, 4), -LX_EINTR);
	read_errno = EXDEV;
	is("an error with no name here", lx_read(fd, buf, 4), -LX_EIO);
	read_errno = 0;
	is("still open", lx_read(fd, buf, 4), 0);
	is("close", lx_close(fd), 0);

	is("closed", lx_read(fd, buf, 4), -LX_EBADF);
	is("closed, nothing asked", lx_read(fd, buf, 0), -LX_EBADF);
	is("-1", lx_read(-1, buf, 4), -LX_EBADF);
	is("0", lx_read(0, buf, 4), -LX_EBADF);
	is("past the table", lx_read(LX_FD_MAX, buf, 4), -LX_EBADF);
	is("the least", lx_read(INT32_MIN, buf, 4), -LX_EBADF);
	d = at("/data/sub", 0);
	is("a directory", lx_read(d, buf, 4), -LX_EISDIR);
	is("close", lx_close(d), 0);

	/* two descriptors of one file keep places of their own */
	fd = at("/data/a.txt", 0);
	d = at("/data/a.txt", 0);
	is("one", lx_read(fd, buf, 3), 3);
	is("other", lx_read(d, buf, 1), 1);
	is("other", buf[0], 'h');
	is("close", lx_close(d), 0);
	is("close", lx_close(fd), 0);

	fd = at("/dev/urandom", 0);
	is("random", lx_read(fd, a, sizeof(a)), sizeof(a));
	is("random", lx_read(fd, b, sizeof(b)), sizeof(b));
	is("random differs", memcmp(a, b, sizeof(a)) != 0, 1);
	for (i = 150; i < 200; i++)
		any |= a[i];
	is("random to its end", any != 0, 1);
	is("close", lx_close(fd), 0);

	/* closed by one thread while another reads */
	fd = at("/data/a.txt", 0);
	native_closes = 0;
	hold_reads = 1;
	pthread_create(&t, NULL, read_thread, (void *)(intptr_t)fd);
	pthread_mutex_lock(&gate);
	while (!held)
		pthread_cond_wait(&gate_cond, &gate);
	pthread_mutex_unlock(&gate);
	is("close under a read", lx_close(fd), 0);
	is("not closed yet", native_closes, 0);
	is("gone to others", lx_read(fd, buf, 1), -LX_EBADF);
	is("not closed twice", lx_close(fd), -LX_EBADF);
	d = at("/dev/random", 0);
	is("nor given again", d != fd && d > 0, 1);
	is("close", lx_close(d), 0);
	pthread_mutex_lock(&gate);
	hold_reads = 0;
	pthread_cond_broadcast(&gate_cond);
	pthread_mutex_unlock(&gate);
	pthread_join(t, &got);
	is("the read ends", (long)(intptr_t)got, 5);
	is("then it closes", native_closes, 1);
	is("none left", lx_reset(), 0);
}

static void *churn(void *arg)
{
	char buf[8];
	long wrong = 0;
	int i, fd;

	(void)arg;
	for (i = 0; i < 2000; i++) {
		fd = at(i % 3 ? "/data/a.txt" : "/data/sub", 0);
		if (fd < 3)
			wrong++;
		else if (i % 3 && (lx_read(fd, buf, 6) != 6 ||
				memcmp(buf, "hello\n", 6) != 0))
			wrong++;
		if (lx_close(fd) != 0)
			wrong++;
	}
	return (void *)wrong;
}

static void test_close(void)
{
	pthread_t t[4];
	void *wrong;
	char buf[4];
	int fd, i;

	mount_all();
	fd = at("/data/a.txt", 0);
	is("close", lx_close(fd), 0);
	is("twice", lx_close(fd), -LX_EBADF);
	is("never opened", lx_close(20), -LX_EBADF);
	is("-1", lx_close(-1), -LX_EBADF);
	is("1", lx_close(1), -LX_EBADF);
	is("past the table", lx_close(LX_FD_MAX), -LX_EBADF);
	is("the greatest", lx_close(INT32_MAX), -LX_EBADF);

	/* the descriptor goes whatever closing it says */
	fd = at("/data/a.txt", 0);
	close_errno = EIO;
	is("EIO", lx_close(fd), -LX_EIO);
	close_errno = 0;
	is("gone all the same", lx_read(fd, buf, 1), -LX_EBADF);

	for (i = 0; i < 4; i++)
		pthread_create(&t[i], NULL, churn, NULL);
	for (i = 0; i < 4; i++) {
		pthread_join(t[i], &wrong);
		is("four threads", (long)wrong, 0);
	}

	at("/data/a.txt", 0);
	at("/data/sub", 0);
	is("reset closes them", lx_reset(), 2);
	is("reset again", lx_reset(), 0);
	is("reset forgets mounts", at("/data/a.txt", 0), -LX_ENOENT);
}

int main(int argc, char **argv)
{
	const char *only = argc > 2 ? argv[2] : NULL;

	if (argc < 2) {
		fprintf(stderr, "linux-files-test EMPTY_DIR [CALL]\n");
		return 2;
	}
	snprintf(root, sizeof(root), "%s", argv[1]);
	folder("files");
	folder("files/sub");
	folder("other");
	folder("other/proc");
	folder("other/proc/self");
	put("files/a.txt", "hello\n");
	put("files/sub/b.txt", "below");
	put("other/c.txt", "inner");
	put("other/proc/self/maps", "not to be read");
	put("secret.txt", "secret");

	if (only == NULL || strcmp(only, "openat") == 0)
		test_openat();
	if (only == NULL || strcmp(only, "read") == 0)
		test_read();
	if (only == NULL || strcmp(only, "close") == 0)
		test_close();
	printf("%d checks, %d failed\n", ran, bad);
	return bad != 0 || ran == 0;
}
