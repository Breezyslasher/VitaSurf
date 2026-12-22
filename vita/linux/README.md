# Linux file calls on the Vita

`linux_files.c` gives ported code Linux's `openat`, `read` and `close` over
the Vita's own files. It is a small library with no dependency on the rest
of VitaSurf. CI compiles it for the Vita; it is not linked into the VPK, as
nothing in VitaSurf calls it yet.

## How it works

    ported code
      lx_openat, lx_read, lx_close     Linux's flags and error numbers
        paths                          "." and "..", mounts, limits
        descriptors                    64, static, lowest free first
          native                       sceIo on the Vita, POSIX elsewhere

- **Calls** are ordinary C functions. Each returns as the kernel does, 0 or
  more or a negative Linux error number. Flags are 32-bit ARM Linux's.
- **Paths** are resolved in a virtual tree that is empty until
  `lx_mount("/data", "ux0:data/VitaSurf/files")` shows a native directory in
  it. Up to eight mounts, the longest match deciding. `..` is worked out in
  the virtual tree before a mount is looked for, so no path reaches above a
  mounted directory, and a name with a colon or backslash, which a native
  path reads as more than a name, is not found.
- **Descriptors** are in a static table under a lock that is not held while
  a file is read. A descriptor closed while another thread reads it is gone
  at once, and its file closes, and its number is given again, when that
  read ends. Only a directory's path is allocated.

## Supported

| Call | ARM number | What it does |
|---|---|---|
| `openat` | 322 | files and directories for reading, `AT_FDCWD` (the root) and directory descriptors, `O_DIRECTORY`, `O_CREAT`/`O_EXCL` checks; `/dev/urandom` and `/dev/random` from the system's random numbers |
| `read` | 3 | files and the random devices; short reads as the system gives them |
| `close` | 6 | any descriptor; it goes even when closing reports an error |

The numbers are for reference: nothing here is reached by number.

## Limits

- **Read-only.** Writing, truncating or creating gives `EROFS`.
- **No `/proc` and no `/sys`.** They describe a running Linux kernel, and
  there is none, so everything in them is `ENOENT`, as on a system without
  them, even under a mount of the root. A mount only shows files that are on
  the card; there is no way to register contents made by code. Software that
  inspects its process or sockets through them, as copy protection does,
  will see that this is not Linux.
- **No system call instruction is intercepted.** Code that runs `svc` itself
  reaches the Vita's kernel, which is not Linux. This is for source that can
  be compiled against these functions. The content decryption module test
  (`vita/cdm`) does not use this library.
- No `lseek`, `fstat`, `getdents`, `mmap`, `ioctl`, `fcntl`, `dup`, `poll`,
  sockets, or `O_PATH` and `O_TMPFILE`. `O_CLOEXEC`, `O_NONBLOCK` and other
  flags that change nothing for a file being read are ignored.
- `a/../b` does not check that `a` exists, and creating a file in a
  directory that does not exist gives `EROFS` where Linux gives `ENOENT`.
- Names compare as the card's filesystem does, without case. Paths are 1023
  bytes at most, where Linux allows 4095.
- Only a null buffer or path is `EFAULT`; any other bad pointer crashes.
- A native error with no number in `linux_files.h` is `EIO`.

## Tests

`tests/linux/run.sh` runs each call's tests alone, then all of them under
ASan and UBSan, ThreadSanitizer and valgrind, and as Thumb-2 ARM code under
qemu-arm. Those use the POSIX native side. The `sceIo` side is compiled by
CI and has not been run on a Vita.
