/*
 * Copyright 2026 VitaSurf contributors
 *
 * This file is part of VitaSurf, a PS Vita port of NetSurf.
 * Licensed under the GNU General Public License version 2.
 */

/*
 * Linux's openat, read and close over the Vita's own files (VitaSurf).
 *
 * Each call takes 32-bit ARM Linux's flags and returns as the kernel
 * does: a result of 0 or more, or a negative Linux error number. They are
 * ordinary functions for ported code to call; nothing here intercepts a
 * system call instruction. See README.md beside this file.
 */
#ifndef VITASURF_LINUX_FILES_H
#define VITASURF_LINUX_FILES_H

#include <stdint.h>

/* Linux's error numbers, the same on every machine that uses them here */
#define LX_ENOENT 2
#define LX_EINTR 4
#define LX_EIO 5
#define LX_EBADF 9
#define LX_EAGAIN 11
#define LX_ENOMEM 12
#define LX_EACCES 13
#define LX_EFAULT 14
#define LX_EBUSY 16
#define LX_EEXIST 17
#define LX_ENODEV 19
#define LX_ENOTDIR 20
#define LX_EISDIR 21
#define LX_EINVAL 22
#define LX_EMFILE 24
#define LX_ENOSPC 28
#define LX_EROFS 30
#define LX_ENAMETOOLONG 36
#define LX_ELOOP 40
#define LX_EOPNOTSUPP 95

/* openat's flags as 32-bit ARM Linux numbers them */
#define LX_O_ACCMODE 03
#define LX_O_RDONLY 00
#define LX_O_WRONLY 01
#define LX_O_RDWR 02
#define LX_O_CREAT 0100
#define LX_O_EXCL 0200
#define LX_O_TRUNC 01000
#define LX_O_DIRECTORY 040000
#define LX_O_CLOEXEC 02000000
#define LX_O_PATH 010000000
#define LX_O_TMPFILE 020000000

#define LX_AT_FDCWD (-100)

/** Descriptors at once: 3 to LX_FD_MAX - 1, as 0 to 2 are never given. */
#define LX_FD_MAX 64

/** The longest path, its end included: the Vita's own limit. */
#define LX_PATH_MAX 1024

/**
 * Show a native directory, read-only, at a path of the virtual filesystem.
 *
 * \param at      an absolute path; not in /proc, /sys or /dev
 * \param native  the directory, such as "ux0:data/VitaSurf/files"
 * \return 0, or a negative error: -LX_EINVAL, -LX_EEXIST for a path that
 *         has one, -LX_ENOSPC when there are eight, -LX_ENAMETOOLONG
 */
int lx_mount(const char *at, const char *native);

/** openat(2), read-only. \return a descriptor or a negative error */
int32_t lx_openat(int32_t dirfd, const char *path, int32_t flags,
		uint32_t mode);

/** read(2). \return bytes read, 0 at the end, or a negative error */
int32_t lx_read(int32_t fd, void *buf, uint32_t count);

/** close(2). \return 0 or a negative error; the descriptor goes anyway */
int32_t lx_close(int32_t fd);

/**
 * Close every descriptor and forget every mount.
 *
 * \return how many descriptors had been left open
 */
unsigned int lx_reset(void);

#endif
