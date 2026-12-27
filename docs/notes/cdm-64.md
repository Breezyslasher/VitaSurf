# Widevine after the 32-bit module

Looked into using Google's 64-bit Widevine module on the Vita. The answer
so far is that it can only be done by translating AArch64 on the console;
there is no hardware mode for it, and the cost is a new emulator layer.

## What Google ships (25 December 2026)

- `recovery.json` still lists 32-bit ARM boards `bob`, `kevin` and `scarlet`,
  all frozen at Chrome OS `15509.81.0` (Widevine 4.10.2662.3). Newer ARM
  images (for example `asurada` `16868.39.0`, Chrome 158) have no 32-bit
  module.
- Extracted `libwidevinecdm.so` from `asurada`:
  `/opt/google/chrome/WidevineCdm/_platform_specific/` has only
  `cros_arm64/libwidevinecdm.so`; there is no `cros_arm` directory.
- The 64-bit file is 10,291,416 bytes, ELF64 little-endian AArch64
  (`ET_DYN`), stripped. Its three load segments span 23.81 MB (0x17d02a0),
  about the same as the 32-bit module's 23.5 MB. It needs the same six
  libraries (`libdl.so.2`, `libpthread.so.0`, `libnspr4.so`, `libm.so.6`,
  `libc.so.6`, `ld-linux-aarch64.so.1`) and has 134 undefined dynamic
  symbols.
- Its manifest says version **4.10.2662.3**, the same as the current 32-bit
  module. Moving to 64-bit today would not bring a newer CDM version; it
  only keeps a path open if Google later ships newer Widevine only for
  arm64.
- The `.text` section is 4,191,412 bytes (~1.04 million AArch64
  instructions). Disassembly counts ~23.7k vector/Advanced SIMD
  instructions, ~816 floating-point, ~500 crypto (`aese`, `aesmc`,
  `sha1*`, `pmull`), very few LSE atomics, and mostly integer moves, loads,
  stores and branches (obfuscated code).

## Why it cannot run directly

The Vita's CPU is a 32-bit ARMv7-A Cortex-A9 (AArch32, NEON/VFPv3); it has
no AArch64 execution state, no AArch64 kernel, and no 64-bit address space.
A 64-bit `.so` cannot be loaded by `elf_arm.c` or executed by the kernel.
An on-device AArch64-to-ARMv7 translator/emulator is required.

QEMU user mode is not a route: its design maps guest addresses directly
into host addresses, and a 64-bit guest address space does not fit a 32-bit
host (32-bit host QEMU support is deprecated/removed as well). System-mode
QEMU would need a full virtual machine and is far heavier.

## On-device options

### 1. Port an AArch64 user-mode emulator with an ARMv7 JIT

The most suitable existing base found is
[`sylirre/arm64emu-user`](https://github.com/sylirre/arm64emu-user)
(Apache-2.0, clean-room C11, ~65k lines):

- It already has a 32-bit host memory model: a 47-bit guest virtual address
  space mapped through a two-level software page table whose leaves are
  32-bit host pointers. That is exactly what a 64-bit guest needs on the
  Vita.
- It has an optional JIT with a dedicated ARM32 (`backend_arm32.c`) host
  backend, plus interpreter fallback.
- It implements the AArch64 user ISA including FP, Advanced SIMD, crypto
  and LSE atomics, and runs dynamically linked AArch64 Linux binaries with
  their own glibc and `ld.so`.
- It cross-compiles statically for armhf with the existing toolchain: the
  32-bit ARM build was made here and is 1.3 MB of executable, so code size
  is not the obstacle.

What a Vita port would need:

- **Host adaptation.** Replace its Linux host syscall layer with Vita
  services (files, time, random, `/proc` synthesis from `vproc`, memory
  allocation). Its guest `mmap`/page-table layer can back pages with Vita
  memory instead of host `mmap`; guest `openat/read/close` on
  `/proc/self/maps` and `/proc/net/unix` would use the existing `vproc`
  answers. Pthread/futex/signal emulation must be mapped to Vita
  primitives (the current 32-bit path already has a thread-safe wait
  primitive and the raw media thread cannot use newlib pthread waits).
- **Executable JIT memory.** The ARM32 JIT emits host code at run time. On
  the Vita that means executable blocks from `sceKernelAllocMemBlockForVM`
  or kubridge, cache maintenance, and code-cache sizing within the 16 MB
  per-block limit (the emulator's default is 32 MB per thread; ARM32
  branches reach ±32 MB). Interpreter-only is probably too slow; a smaller
  code cache or multiple blocks would be needed.
- **Guest software.** Either run an AArch64 rootfs (the arm64 `libc`,
  `ld.so`, `libm`, `libnspr4` from a recovery image or a small built rootfs)
  with a small guest-side CDM host helper, or write a 64-bit ABI shim for
  the module's 134 imports. Running the guest glibc is reusing the
  emulator's strength but adds Linux syscall surface; the shim approach is
  closer to the existing `glibc_shim.c` but has to be redone for 64-bit
  types/ABI and is a large piece on its own.
- **CDM host integration.** `arm64emu-user` runs a whole Linux process, not
  a shared library inside our 32-bit browser process. Because the Vita
  only runs one foreground application, the emulator must live in a thread
  inside VitaSurf, not as a separate app. A guest CDM helper could talk to
  the native browser through a shared-memory/futex RPC (the guest helper
  implements the CDM host and calls native via a custom trap), while the
  native browser still owns networking and MSE. Alternatively the 64-bit
  callback/vtable bridge can be built in-process, which is more custom
  work.
- **Speed.** This is the main risk. The docs ship interpreter vs JIT
  numbers (JIT is roughly 1.2×–7.6× the interpreter on 32-bit hosts; on
  the ARM32 JIT, FP/SIMD and crypto mostly remain helper/interpreter paths
  and memory accesses go through helper calls). On the Vita, the 32-bit
  native module is already slower than real time: the Angel One test
  decrypted ~400–470 frames per 10 s on the media thread while 240p H.264
  + AAC playback needs about 720 frames per 10 s, so playback spends time
  buffering. An AArch64 JIT on ARMv7, with 64-bit register pairs, software
  page-table probes and software emulation of arm64 crypto instructions,
  would likely be several times slower again. License acquisition and
  module startup would also be much slower (the licence/startup paths are
  billions of AArch64 instructions). Realtime video is therefore unlikely;
  slow licence/decrypt or a reduced workload is more plausible.
- **Unknowns for Widevine.** It is heavily obfuscated and self-checking;
  the emulator must handle every AArch64 instruction it encounters,
  computed control flow, its own `/proc` syscalls and TLS. The guest
  glibc/libnspr object layouts and pthread use will exercise a lot of the
  emulator; only a real prototype on the module will show whether it
  initialises.

### 2. Static recompilation to ARMv7 (for example a64port)

[`a64port`](https://github.com/erhan-/a64port) translates an AArch64 Linux
program (including its `ld.so`, glibc and threads) to C, which can then be
compiled for 32-bit ARMv7. It aims for near-native speed and reports
running a large C++ GUI application on an ARMv7 board.

For Widevine it is a poor fit:

- It rewrites the code rather than loading the module as shipped. Widevine
  has self-checking/obfuscated code and the 32-bit work deliberately kept
  every module byte untouched; translated code would not match the
  original text seen by self-checks, and a static recompiler has no
  fallback for code pointers it cannot discover.
- Translation is a build-time PC-toolchain step for each specific module;
  it cannot translate a user-supplied 64-bit module on the Vita at runtime.
- Its runtime still assumes Linux syscalls/threads/futex/signals and would
  need a Vita adaptation too.

It is worth remembering as a performance experiment only if the emulator
route proves too slow and a way is found around the self-check issue.

### 3. Other ideas

- QEMU user-mode / Unicorn: too large and does not solve the 64-bit address
  space on 32-bit host problem; not suitable.
- Changing or patching Google's module: not allowed by the requirement to
  run it unchanged and would break its checks.
- Keeping the 32-bit module on the card and in a backup is the only
  zero-cost immediate protection. The `cdm_fetch` path already refuses
  arm64-only images cleanly.

## Recommendation

Do not commit to a full 64-bit port yet. First, preserve the 32-bit module
and its recovery image/module file; 64-bit Google images currently ship the
same CDM version, so there is no immediate capability gain.

If the 64-bit path is worth pursuing for the long term, do a bounded spike:

1. Port the `arm64emu-user` core + ARM32 JIT to a Vita thread with a small
   freestanding AArch64 benchmark (64-bit integer loops, memory, AES/SIMD,
   and a Widevine-like decrypt call pattern) and measure real throughput on
   a Cortex-A9.
2. Only if that is fast enough, add the guest libc/helper and try
   `InitializeCdmModule_4` / `GetCdmVersion` / licence decryption on the
   extracted 4.10.2662.3 arm64 module.
3. Measure licence time and decrypted-frames/second before implementing the
   full CDM host bridge.

If the JIT is an order of magnitude slower than the current 32-bit path,
an on-device 64-bit Widevine cannot replace 32-bit playback; the only
on-device paths left would be a much smaller/optimised custom emulator or
accepting non-realtime/offline decryption.
