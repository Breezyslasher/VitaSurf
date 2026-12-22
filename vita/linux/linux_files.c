/*
 * Copyright 2026 VitaSurf contributors
 *
 * This file is part of VitaSurf, a PS Vita port of NetSurf.
 * Licensed under the GNU General Public License version 2.
 */

/* Linux's openat, read and close over the Vita's files: linux_files.h */

#include <errno.h>
#include <pthread.h>
#include <stdbool.h>
#include <stdlib.h>
#include <string.h>

#ifdef __vita__
#include <psp2/io/fcntl.h>
#include <psp2/io/stat.h>
#include <psp2/kernel/rng.h>
#else
#include <fcntl.h>
#include <sys/random.h>
#include <sys/stat.h>
#include <unistd.h>
#endif

#include "linux_files.h"

#define MOUNTS_MAX 8
#define NAME_LEN_MAX 255
#define READ_MAX 0x7ffff000u	/* the most Linux reads at once */

enum kind { K_FREE, K_FILE, K_DIR, K_RANDOM };

struct lx_fd {
	enum kind kind;
	bool closing;		/* closed while a read of it runs */
	unsigned int reads;	/* reads of it running */
	int native;		/* a file's native descriptor */
	char *dir;		/* a directory's path in the virtual tree */
};

struct lx_mount_entry {
	char at[64];		/* no slash at its end: "" is the root */
	char native[256];
};

static pthread_mutex_t lock = PTHREAD_MUTEX_INITIALIZER;
static struct lx_fd fds[LX_FD_MAX];
static struct lx_mount_entry mounts[MOUNTS_MAX];
static unsigned int mount_count;

/* ---- the native side: 0 or more, or a negative Linux error ---- */

/** This system's error number as Linux's: newlib's part from 35 on. */
static int linux_error(int e)
{
	switch (e) {
	case ENOENT: return -LX_ENOENT;
	case EINTR: return -LX_EINTR;
	case EBADF: return -LX_EBADF;
	case EAGAIN: return -LX_EAGAIN;
	case ENOMEM: return -LX_ENOMEM;
	case EPERM:
	case EACCES: return -LX_EACCES;
	case EFAULT: return -LX_EFAULT;
	case EBUSY: return -LX_EBUSY;
	case EEXIST: return -LX_EEXIST;
	case ENODEV: return -LX_ENODEV;
	case ENOTDIR: return -LX_ENOTDIR;
	case EISDIR: return -LX_EISDIR;
	case EINVAL: return -LX_EINVAL;
	case EMFILE: return -LX_EMFILE;
	case ENOSPC: return -LX_ENOSPC;
	case EROFS: return -LX_EROFS;
	case ENAMETOOLONG: return -LX_ENAMETOOLONG;
	case ELOOP: return -LX_ELOOP;
	default: return -LX_EIO;
	}
}

#ifdef __vita__
/** SceIo's result: its errors are 0x80010000 and newlib's number. */
static int native_result(int r)
{
	if (r >= 0)
		return r;
	if (((unsigned int)r & 0xffff0000u) == 0x80010000u)
		return linux_error((int)((unsigned int)r & 0xffffu));
	return -LX_EIO;
}

static int native_is_dir(const char *path)
{
	SceIoStat st;
	int r;

	memset(&st, 0, sizeof(st));
	r = native_result(sceIoGetstat(path, &st));
	return r < 0 ? r : (SCE_S_ISDIR(st.st_mode) ? 1 : 0);
}

static int native_open(const char *path)
{
	return native_result(sceIoOpen(path, SCE_O_RDONLY, 0));
}

static int32_t native_read(int fd, void *buf, uint32_t n)
{
	return native_result(sceIoRead(fd, buf, n));
}

static int native_close(int fd)
{
	return native_result(sceIoClose(fd));
}

static int32_t native_random(void *buf, uint32_t n)
{
	uint8_t *p = buf;
	uint32_t at, part;

	for (at = 0; at < n; at += part) {
		part = n - at > 64 ? 64 : n - at;	/* the most a call gives */
		if (sceKernelGetRandomNumber(p + at, part) < 0)
			return at > 0 ? (int32_t)at : -LX_EIO;
	}
	return (int32_t)n;
}
#else
static int native_is_dir(const char *path)
{
	struct stat st;

	if (stat(path, &st) != 0)
		return linux_error(errno);
	if (S_ISDIR(st.st_mode))
		return 1;
	/* the Vita has files and directories alone; a FIFO would block */
	return S_ISREG(st.st_mode) ? 0 : -LX_EACCES;
}

static int native_open(const char *path)
{
	int fd = open(path, O_RDONLY | O_CLOEXEC);

	return fd < 0 ? linux_error(errno) : fd;
}

static int32_t native_read(int fd, void *buf, uint32_t n)
{
	ssize_t r = read(fd, buf, n);

	return r < 0 ? linux_error(errno) : (int32_t)r;
}

static int native_close(int fd)
{
	return close(fd) != 0 ? linux_error(errno) : 0;
}

static int32_t native_random(void *buf, uint32_t n)
{
	ssize_t r = getrandom(buf, n, 0);

	return r < 0 ? linux_error(errno) : (int32_t)r;
}
#endif

/* ---- paths ---- */

/**
 * Add a path to an absolute one, taking out ".", ".." and empty names.
 *
 * ".." is resolved in the virtual tree, before any mount is looked for,
 * so no path reaches above a mounted directory.
 *
 * \param out   the path so far, "" for the root; takes LX_PATH_MAX bytes
 * \param path  what to add
 * \param dir   set when the path can only name a directory
 */
static int path_add(char *out, const char *path, bool *dir)
{
	size_t len = strlen(out);
	const char *p = path;

	*dir = false;
	while (*p != '\0') {
		size_t n;

		if (*p == '/') {
			*dir = true;
			p++;
			continue;
		}
		n = strcspn(p, "/");
		*dir = false;
		if (n == 1 && p[0] == '.') {
			*dir = true;
		} else if (n == 2 && p[0] == '.' && p[1] == '.') {
			while (len > 0 && out[len - 1] != '/')
				len--;
			if (len > 0)
				len--;
			out[len] = '\0';
			*dir = true;
		} else {
			if (n > NAME_LEN_MAX || len + 1 + n >= LX_PATH_MAX)
				return -LX_ENAMETOOLONG;
			/* a colon ends a device's name in a native path, and
			 * a backslash may part names there */
			if (memchr(p, ':', n) != NULL ||
			    memchr(p, '\\', n) != NULL)
				return -LX_ENOENT;
			out[len++] = '/';
			memcpy(out + len, p, n);
			len += n;
			out[len] = '\0';
		}
		p += n;
	}
	return 0;
}

/** Whether a path is another or is under it. */
static bool path_in(const char *path, const char *top)
{
	size_t n = strlen(top);

	return strncmp(path, top, n) == 0 &&
			(path[n] == '\0' || path[n] == '/');
}

/**
 * The Linux kernel's own trees. There is no Linux kernel here to describe,
 * so nothing is ever found in them, whatever is mounted.
 */
static bool path_is_kernels(const char *path)
{
	return path_in(path, "/proc") || path_in(path, "/sys");
}

/**
 * The native path a virtual one has.
 *
 * \return 1 with it in native, 0 for a directory that is only on the way
 *         to a mount, or a negative error
 */
static int path_native(const char *path, char *native)
{
	const struct lx_mount_entry *best = NULL;
	bool above = path[0] == '\0';
	size_t best_len = 0, n, rest;
	unsigned int i;
	int r;

	pthread_mutex_lock(&lock);
	for (i = 0; i < mount_count; i++) {
		n = strlen(mounts[i].at);
		if (path_in(path, mounts[i].at) &&
		    (best == NULL || n > best_len)) {
			best = &mounts[i];
			best_len = n;
		}
		if (path_in(mounts[i].at, path))
			above = true;
	}
	if (best == NULL) {
		r = above ? 0 : -LX_ENOENT;
	} else {
		n = strlen(best->native);
		path += best_len;
		if (*path == '/' && (best->native[n - 1] == ':' ||
				best->native[n - 1] == '/'))
			path++;
		rest = strlen(path);
		if (n + rest >= LX_PATH_MAX) {
			r = -LX_ENAMETOOLONG;
		} else {
			memcpy(native, best->native, n);
			memcpy(native + n, path, rest + 1);
			r = 1;
		}
	}
	pthread_mutex_unlock(&lock);
	return r;
}

int lx_mount(const char *at, const char *native)
{
	char path[LX_PATH_MAX] = "";
	unsigned int i;
	bool dir;
	int r;

	if (at == NULL || native == NULL || at[0] != '/' || native[0] == '\0')
		return -LX_EINVAL;
	r = path_add(path, at, &dir);
	if (r < 0)
		return r;
	if (path_is_kernels(path) || path_in(path, "/dev"))
		return -LX_EINVAL;
	if (strlen(path) >= sizeof(mounts[0].at) ||
	    strlen(native) >= sizeof(mounts[0].native))
		return -LX_ENAMETOOLONG;

	pthread_mutex_lock(&lock);
	for (i = 0; i < mount_count; i++) {
		if (strcmp(mounts[i].at, path) == 0)
			r = -LX_EEXIST;
	}
	if (r == 0 && mount_count == MOUNTS_MAX)
		r = -LX_ENOSPC;
	if (r == 0) {
		strcpy(mounts[mount_count].at, path);
		strcpy(mounts[mount_count].native, native);
		mount_count++;
	}
	pthread_mutex_unlock(&lock);
	return r;
}

/* ---- descriptors ---- */

/** The entry a descriptor names, or NULL. The lock is held. */
static struct lx_fd *fd_entry(int32_t fd)
{
	if (fd < 3 || fd >= LX_FD_MAX || fds[fd].kind == K_FREE ||
	    fds[fd].closing)
		return NULL;
	return &fds[fd];
}

/** Take the lowest free descriptor, as Linux does. */
static int fd_take(enum kind kind, int native, char *dir)
{
	int fd;

	pthread_mutex_lock(&lock);
	for (fd = 3; fd < LX_FD_MAX; fd++) {
		if (fds[fd].kind == K_FREE)
			break;
	}
	if (fd == LX_FD_MAX) {
		fd = -LX_EMFILE;
	} else {
		fds[fd].kind = kind;
		fds[fd].closing = false;
		fds[fd].reads = 0;
		fds[fd].native = native;
		fds[fd].dir = dir;
	}
	pthread_mutex_unlock(&lock);
	return fd;
}

/** Let go of what an entry taken out of the table held. */
static int fd_let_go(const struct lx_fd *was)
{
	free(was->dir);
	return was->kind == K_FILE ? native_close(was->native) : 0;
}

static int open_dir(const char *path)
{
	size_t n = strlen(path) + 1;
	char *dir = malloc(n);
	int fd;

	if (dir == NULL)
		return -LX_ENOMEM;
	memcpy(dir, path, n);
	fd = fd_take(K_DIR, -1, dir);
	if (fd < 0)
		free(dir);
	return fd;
}

int32_t lx_openat(int32_t dirfd, const char *path, int32_t flags,
		uint32_t mode)
{
	char full[LX_PATH_MAX] = "";
	char native[LX_PATH_MAX];
	bool writes = (flags & LX_O_ACCMODE) != LX_O_RDONLY ||
			(flags & LX_O_TRUNC) != 0;
	bool must_be_dir, random;
	int r, fd, nfd;

	(void)mode;	/* nothing is created */

	if ((flags & LX_O_ACCMODE) == LX_O_ACCMODE || (flags & LX_O_PATH))
		return -LX_EINVAL;
	if (flags & LX_O_TMPFILE)
		return -LX_EOPNOTSUPP;
	if (path == NULL)
		return -LX_EFAULT;
	if (path[0] == '\0')
		return -LX_ENOENT;

	/* an absolute path has no use for dirfd, as in Linux; the working
	 * directory is the root */
	if (path[0] != '/' && dirfd != LX_AT_FDCWD) {
		const struct lx_fd *d;

		pthread_mutex_lock(&lock);
		d = fd_entry(dirfd);
		if (d == NULL)
			r = -LX_EBADF;
		else if (d->kind != K_DIR)
			r = -LX_ENOTDIR;
		else {
			strcpy(full, d->dir);
			r = 0;
		}
		pthread_mutex_unlock(&lock);
		if (r < 0)
			return r;
	}
	r = path_add(full, path, &must_be_dir);
	if (r < 0)
		return r;
	if (flags & LX_O_DIRECTORY)
		must_be_dir = true;
	if (path_is_kernels(full))
		return -LX_ENOENT;

	random = strcmp(full, "/dev/urandom") == 0 ||
			strcmp(full, "/dev/random") == 0;
	native[0] = '\0';
	if (random) {
		r = 0;
	} else {
		r = path_native(full, native);
		if (r == 0)
			r = 1;			/* on the way to a mount */
		else if (r > 0)
			r = native_is_dir(native);
	}
	if (r == -LX_ENOENT && (flags & LX_O_CREAT) && !must_be_dir)
		return -LX_EROFS;
	if (r < 0)
		return r;
	if ((flags & LX_O_CREAT) && (flags & LX_O_EXCL))
		return -LX_EEXIST;
	if (r > 0) {
		if (writes || (flags & LX_O_CREAT))
			return -LX_EISDIR;
		return open_dir(full);
	}
	if (must_be_dir)
		return -LX_ENOTDIR;
	if (writes)
		return -LX_EROFS;
	if (random)
		return fd_take(K_RANDOM, -1, NULL);

	nfd = native_open(native);
	if (nfd < 0)
		return nfd;
	fd = fd_take(K_FILE, nfd, NULL);
	if (fd < 0)
		native_close(nfd);
	return fd;
}

int32_t lx_read(int32_t fd, void *buf, uint32_t count)
{
	struct lx_fd was = { K_FREE, false, 0, -1, NULL };
	struct lx_fd *f;
	enum kind kind;
	int native;
	int32_t r;

	pthread_mutex_lock(&lock);
	f = fd_entry(fd);
	if (f == NULL || f->kind == K_DIR) {
		r = f == NULL ? -LX_EBADF : -LX_EISDIR;
		pthread_mutex_unlock(&lock);
		return r;
	}
	kind = f->kind;
	native = f->native;
	f->reads++;
	pthread_mutex_unlock(&lock);

	if (count > READ_MAX)
		count = READ_MAX;
	if (count == 0)
		r = 0;
	else if (buf == NULL)
		r = -LX_EFAULT;
	else if (kind == K_RANDOM)
		r = native_random(buf, count);
	else
		r = native_read(native, buf, count);

	/* closed meanwhile: the native file goes with its last read */
	pthread_mutex_lock(&lock);
	if (--f->reads == 0 && f->closing) {
		was = *f;
		f->kind = K_FREE;
	}
	pthread_mutex_unlock(&lock);
	if (was.kind != K_FREE)
		fd_let_go(&was);
	return r;
}

int32_t lx_close(int32_t fd)
{
	struct lx_fd was = { K_FREE, false, 0, -1, NULL };
	struct lx_fd *f;

	pthread_mutex_lock(&lock);
	f = fd_entry(fd);
	if (f == NULL) {
		pthread_mutex_unlock(&lock);
		return -LX_EBADF;
	}
	if (f->reads > 0) {
		f->closing = true;
	} else {
		was = *f;
		f->kind = K_FREE;
	}
	pthread_mutex_unlock(&lock);
	return was.kind != K_FREE ? fd_let_go(&was) : 0;
}

unsigned int lx_reset(void)
{
	unsigned int left = 0;
	int fd;

	for (fd = 3; fd < LX_FD_MAX; fd++) {
		if (lx_close(fd) != -LX_EBADF)
			left++;
	}
	pthread_mutex_lock(&lock);
	mount_count = 0;
	pthread_mutex_unlock(&lock);
	return left;
}
