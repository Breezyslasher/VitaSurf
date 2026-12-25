# Platform and memory

What was found, changed and measured, in the order it was written down. Build
numbers are CI builds; a patch number names a file in `patches/`.

## CPU

CPU: 32-bit ARMv7 (Cortex-A9, NEON). Toolchain prefix `arm-vita-eabi-`. The compiler defines `__vita__`. An app runs at 333 MHz unless it asks for more: `set_clocks` in `vita_platform.c` raises the ARM clock to 444 MHz and the bus to 222 at startup, after a resume and whenever a page load finds them lower, and every page load logs them ("cpu:").

## Memory

Memory is the main constraint. The system has 512 MB total and the app gets only part of it. Set `_newlib_heap_size_user` explicitly, log free memory at startup and after each page load, and treat any unbounded cache as a bug. The newlib heap is sized at startup from the memory then free, less a reserve (`vita/platform/vita_heap.c`), so `_newlib_heap_size_user` is only its fallback. Extended memory mode (`ATTRIBUTE2=12` in the SFO) is verified on hardware and is on in every build (`VITASURF_EXTENDED_MEMORY`, default ON). newlib's free lists are checked about once a second from the main loop, at each page load and around a runtime's last free (`vita_heap_check` in `vita_platform.c`, patch 0646): every free chunk in every bin, under malloc's lock, for being in the heap and aligned, a size that fits, a back link to the chunk before it, and the chunk after it marking it free with its size; the first damage is logged with the chunk, the test it failed, its first 64 bytes and when the lists were last sound ("heap: newlib's free lists are damaged"), and checking stops there.

Build 930 crashed in newlib's free() on a large bin whose chunk's forward link had been zeroed, a block written after it was freed, and the dump could not say what wrote it; natively, valgrind with every block from malloc found nothing over Fandom then Pinterest, BBC then CNN, and a heap reported short.

## Machine code

An application may run code it has written from one kind of memory alone, a block from `sceKernelAllocMemBlockForVM`, 16 MB at most, written between `sceKernelOpenVMDomain` and a `sceKernelSyncVMDomain` of what was written. The experimental JIT is its one user (`vita/js/qjs_jit.c`; see `quickjs.md`), off unless switched on in Settings, so script performance still comes from doing less work.

## Screen

Screen: 960x544. Front touch reports coordinates at 1920x1088, so divide by 2.

## app0:

`app0:` is read-only. All writable data goes under `ux0:data/VitaSurf/`.

## File buffering

newlib's stdio never asks the system for more than the FILE's buffer holds, a kilobyte unless it is given one, and each request to the memory card costs about a quarter of a millisecond. A file of any size is opened with `vita_fopen_buffered` (`vita_platform.c`, a 128 KB buffer) or given its own with `setvbuf` before the first call, as the script cache does (`BC_IO_BUF`): Wikipedia's 1 MB localStorage took 292 ms to read and 288 ms to write a kilobyte at a time.

## After the heap is found damaged

mallinfo() walks the free lists, so once `vita_heap_check` finds them damaged nothing calls it (`heap_info` in `vita_platform.c`): `vita_heap_free_kb` goes on with the last sound figure, and each page load still logs a "memory" line, with that figure, the kernel's own and that the lists are damaged. The line had stopped for the session at the first damage, and the free figure had gone on calling mallinfo().

The last run's log is set aside as `log-DATE_TIME.txt`, named for when that run started, which its second line says, and the newest two are kept beside `log.txt` (`keep_old_logs` in `vita_platform.c`, by taron-sys): opening the browser again after a crash had lost what the crash's run said.

## Crashes under remote test

With Settings' "Take commands from a file" on, the overlay's thread writes the log out every tenth of a second and ends a freeze of a minute and a half in a crash, for its dump. The system saves no dump while the error box of an earlier crash is up, and a crash then looks like a freeze, spinner and all: press OK on the console first. The plugin on the console can press buttons in an application, but not on that box.

Where the user has kubridge, `vita_crash.c` takes a fault first and writes its registers and the return addresses on the stack to `ux0:data/VitaSurf/crash.txt`; the next start puts them in the log ("crash: the last run"). Turn the addresses into lines with `arm-vita-eabi-addr2line -f -e build/VitaSurf` of that build.

## Tests on a console with an error box up

One night, from the moment a crash of an older build put up the system's error box, every later run stopped within two minutes of heavy work, at no fixed place: all threads at once, no fault that kubridge saw, no dump, and starting it again did not wake it. A light page ran on. Five builds did it, the oldest of which had run thirteen sites in a row before the box came up. The box is the likely cause and not a proven one. Presses from a PC do not reach it, so someone has to press OK (or restart the console) first, and a stop like this with no box up is a bug to look for. It happened a second time: four builds in a row stopped at bbc.com 20 to 55 s in, a system keyboard left over every screenshot, while Wikipedia ran on, and once the console had been restarted the last of them opened it.

Under test from a PC (`remote`), `watch:` lines say once a second what a busy main thread is in, the heap taken, the stack left and the script's place; the commands `fault` and `unhook` crash on purpose, to try the crash report, and leave faults to the system alone.

## Linux file calls

Linux file calls: `vita/vproc` (its README documents the API) is linked with `-Wl,--wrap` for `open`, `openat`, `read`, `close`, `lseek`, `fstat`, `pread`, `stat` and `fopen` (`VITASURF_VPROC`, default ON), over every object in the link. Paths and fds that are not virtual go to newlib unchanged: a relative path is never looked up, and only fds from `VPROC_FD_BASE` (0x6000, 64 of them) are vproc's. Virtual files come from providers registered at a path (`vproc_vfs_register`); the only ones are the built-in `/proc/self/maps`, `/proc/self/status`, `/proc/self/net/unix` and `/proc/meminfo`, and `/proc` is claimed. A virtual file opened with `fopen` is a `fopencookie` stream: `fdopen` on a virtual fd cannot work, since newlib's stdio reads with its own `_read`. The startup log says it is on ("vproc:"). `tests/vproc/run-native.sh` runs its tests natively (ASan, UBSan, TSan, the Linux ABI and the wrapped link), and `tests/vproc/CMakeLists.txt` builds them as a Vita app. `/proc/self/maps` caches the memory-block walk, since asking about every 64 KB of the user range costs about 300 ms on a Vita and Widevine opens it repeatedly; `vproc_maps_changed` drops the cache when a block is allocated or freed (the video decoder and the JIT call it), and a minute's expiry bounds anything else.
