#!/usr/bin/env bash
# Build QuickJS from deps/libquickjs, with the patches in patches/, over
# the top of vdpm's copy.
#
# vdpm's quickjs-ng is the stock release, and the stock release keeps a
# copy of every function's source for Function.prototype.toString. A
# nested function's text is inside its parent's, so a bundle is held once
# per level of nesting: 35-47% of the memory compiling a large bundle
# takes. claude.ai compiled about 20 MB of script and ran out of the
# 96 MB the page's runtime is allowed. Patch 0243 has every function of a
# script point into one shared copy instead.
#
# The version and the build are vdpm's (v0.14.0, CMake Release, no libc,
# a static library named libquickjs.a), so the one difference is the
# patches. The library and quickjs.h replace vdpm's; nothing else of the
# package is used.
#
# VITASURF_NATIVE=1 builds for the host into out/native, for the test
# harness.
#
# Usage: ./scripts/build-quickjs.sh
set -euo pipefail

. "$(dirname "${BASH_SOURCE[0]}")/vita-env.sh"

SRC="$VITASURF_ROOT/deps/libquickjs"
[ -f "$SRC/quickjs.c" ] || {
    echo "no $SRC/quickjs.c -- run: git submodule update --init deps/libquickjs" >&2
    exit 1
}

"$VITASURF_ROOT/scripts/apply-patches.sh" libquickjs
grep -q 'QJS_VITASURF_SHARED_SOURCE' "$SRC/quickjs.h" || {
    echo "deps/libquickjs is missing the shared source patch" >&2
    exit 1
}

work="$(mktemp -d)"
trap 'rm -rf "$work"' EXIT

cmake_args=(
    -DCMAKE_BUILD_TYPE=Release
    -DBUILD_SHARED_LIBS=OFF
    -DQJS_BUILD_LIBC=OFF
    -DQJS_BUILD_EXAMPLES=OFF
    -DQJS_BUILD_CLI_STATIC=OFF
    -DQJS_BUILD_CLI_WITH_MIMALLOC=OFF
    -DQJS_BUILD_CLI_WITH_STATIC_MIMALLOC=OFF
)
if [ "${VITASURF_NATIVE:-0}" != "1" ]; then
    cmake_args+=(-DCMAKE_TOOLCHAIN_FILE="$VITASDK/share/vita.toolchain.cmake")
fi
# VITASURF_QJS_ARM=1 compiles QuickJS as ARM code rather than the
# compiler's default, Thumb-2: the interpreter loop's dispatch and its
# prologue may run faster as ARM on the Cortex-A9, which only a measurement
# on the Vita can say. Through the Release flags, which come after the
# toolchain's own on every compile line: given as CFLAGS it was never read,
# as the toolchain file sets the C flags itself, and build 896's "ARM" VPK
# was Thumb-2 throughout. The disassembly below is checked for it.
if [ "${VITASURF_QJS_ARM:-0}" = "1" ]; then
    cmake_args+=(-DCMAKE_C_FLAGS_RELEASE="-O3 -DNDEBUG -marm")
    echo "==== QuickJS compiled as ARM code (-marm)"
fi

echo "==== QuickJS $(git -C "$SRC" describe --tags 2>/dev/null || echo '?') (patched)"
# Out of the tree, so the submodule holds only source and the patches.
cmake -S "$SRC" -B "$work/build" "${cmake_args[@]}"
cmake --build "$work/build" --target qjs -j"$JOBS"

lib="$work/build/libqjs.a"
[ -f "$lib" ] || { echo "no libqjs.a was built" >&2; exit 1; }
if [ "${VITASURF_NATIVE:-0}" != "1" ]; then
    no_pic_relocations "$lib"
    # What the interpreter was built as, for comparing builds: the
    # compiler's default instruction set, and how a call into the
    # interpreter loop saves and restores registers.
    echo "==== the compiler's instruction set by default"
    echo | arm-vita-eabi-gcc -dM -E - | grep -E '__thumb2?__|__ARM_ARCH |__ARM_FP |__ARM_NEON__' || true
    echo "==== JS_CallInternal as built: its first instructions"
    arm-vita-eabi-objdump -d --no-show-raw-insn "$lib" > "$work/qjs.dis" || true
    awk '/<JS_CallInternal>:/ { p = 1 } p { print; if (++n > 30) exit }' "$work/qjs.dis"
    echo "==== JS_CallInternal as built: register saves and returns"
    awk '/<JS_CallInternal>:/ { p = 1; next } p && /^[0-9a-f]+ </ { exit }
         p && /push|vpush|vpop|stmdb|ldmia.*pc|pop.*pc|sub[ \t]+sp|add[ \t]+sp/ { print; if (++n > 24) exit }' "$work/qjs.dis"
    awk '/<JS_CallInternal>:/ { p = 1; next } p && /^[0-9a-f]+ </ { exit }
         p && NF > 1 { n++ } END { print "JS_CallInternal: " n " instructions" }' "$work/qjs.dis"
    # Thumb-2's 32-bit encodings print with ".w"; ARM code has none
    wide=$(awk '/<JS_CallInternal>:/ { p = 1; next } p && /^[0-9a-f]+ </ { exit }
         p && /\.w[ \t]/ { n++ } END { print n + 0 }' "$work/qjs.dis")
    echo "JS_CallInternal: $wide Thumb-2 wide instructions"
    if [ "${VITASURF_QJS_ARM:-0}" = "1" ] && [ "$wide" != "0" ]; then
        echo "QuickJS was asked for ARM code and is Thumb-2" >&2
        exit 1
    fi
fi
install -d "$PREFIX/lib" "$PREFIX/include"
install -m 644 "$lib" "$PREFIX/lib/libquickjs.a"
install -m 644 "$SRC/quickjs.h" "$PREFIX/include/quickjs.h"
echo "QuickJS installed with shared function source"
