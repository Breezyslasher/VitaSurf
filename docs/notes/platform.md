# Platform and memory

What was found, changed and measured, in the order it was written down. Build
numbers are CI builds; a patch number names a file in `patches/`.

## CPU

CPU: 32-bit ARMv7 (Cortex-A9, NEON). Toolchain prefix `arm-vita-eabi-`. The compiler defines `__vita__`. An app runs at 333 MHz unless it asks for more: `set_clocks` in `vita_platform.c` raises the ARM clock to 444 MHz and the bus to 222 at startup, after a resume and whenever a page load finds them lower, and every page load logs them ("cpu:").

## Memory

Memory is the main constraint. The system has 512 MB total and the app gets only part of it. Set `_newlib_heap_size_user` explicitly, log free memory at startup and after each page load, and treat any unbounded cache as a bug. The newlib heap is sized at startup from the memory then free, less a reserve (`vita/platform/vita_heap.c`), so `_newlib_heap_size_user` is only its fallback. Extended memory mode (`ATTRIBUTE2=12` in the SFO) is verified on hardware and is on in every build (`VITASURF_EXTENDED_MEMORY`, default ON). newlib's free lists are checked about once a second from the main loop, at each page load and around a runtime's last free (`vita_heap_check` in `vita_platform.c`, patch 0646): every free chunk in every bin, under malloc's lock, for being in the heap and aligned, a size that fits, a back link to the chunk before it, and the chunk after it marking it free with its size; the first damage is logged with the chunk, the test it failed, its first 64 bytes and when the lists were last sound ("heap: newlib's free lists are damaged"), and checking stops there.

Build 930 crashed in newlib's free() on a large bin whose chunk's forward link had been zeroed, a block written after it was freed, and the dump could not say what wrote it; natively, valgrind with every block from malloc found nothing over Fandom then Pinterest, BBC then CNN, and a heap reported short.

## No JIT

No JIT. Both Duktape and QuickJS are interpreters, so JS performance comes from doing less work, not from engine tricks.

## Screen

Screen: 960x544. Front touch reports coordinates at 1920x1088, so divide by 2.

## app0:

`app0:` is read-only. All writable data goes under `ux0:data/VitaSurf/`.

## File buffering

newlib's stdio never asks the system for more than the FILE's buffer holds, a kilobyte unless it is given one, and each request to the memory card costs about a quarter of a millisecond. A file of any size is opened with `vita_fopen_buffered` (`vita_platform.c`, a 128 KB buffer) or given its own with `setvbuf` before the first call, as the script cache does (`BC_IO_BUF`): Wikipedia's 1 MB localStorage took 292 ms to read and 288 ms to write a kilobyte at a time.

## After the heap is found damaged

mallinfo() walks the free lists, so once `vita_heap_check` finds them damaged nothing calls it (`heap_info` in `vita_platform.c`): `vita_heap_free_kb` goes on with the last sound figure, and each page load still logs a "memory" line, with that figure, the kernel's own and that the lists are damaged. The line had stopped for the session at the first damage, and the free figure had gone on calling mallinfo().

## Linux file calls

Linux file calls: `vita/vproc` (its README documents the API) is linked with `-Wl,--wrap` for `open`, `openat`, `read`, `close`, `lseek`, `fstat`, `pread`, `stat` and `fopen` (`VITASURF_VPROC`, default ON), over every object in the link. Paths and fds that are not virtual go to newlib unchanged: a relative path is never looked up, and only fds from `VPROC_FD_BASE` (0x6000, 64 of them) are vproc's. Virtual files come from providers registered at a path (`vproc_vfs_register`); the only ones are the built-in `/proc/self/maps` and `/proc/self/net/unix`, and `/proc` is claimed. A virtual file opened with `fopen` is a `fopencookie` stream: `fdopen` on a virtual fd cannot work, since newlib's stdio reads with its own `_read`. The startup log says it is on ("vproc:"). `tests/vproc/run-native.sh` runs its tests natively (ASan, UBSan, TSan, the Linux ABI and the wrapped link), and `tests/vproc/CMakeLists.txt` builds them as a Vita app.
