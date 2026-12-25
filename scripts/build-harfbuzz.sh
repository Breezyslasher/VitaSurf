#!/usr/bin/env bash
# Build HarfBuzz, which lays out the scripts whose letters join, stack and
# change places (Hindi, Bengali, Thai and the rest; see
# frontends/framebuffer/shape.c).
#
# Only shaping is wanted, so it is the one file HarfBuzz builds as, in its
# smallest configuration, and with nothing of the C++ library in it: some
# 240 KB of code. The source comes from git, as build-freetype-woff2.sh
# explains. HarfBuzz is under the Old MIT license.
#
# Usage: ./scripts/build-harfbuzz.sh       (VITASURF_NATIVE=1 for the host)
set -euo pipefail

. "$(dirname "${BASH_SOURCE[0]}")/vita-env.sh"

HARFBUZZ_TAG="${HARFBUZZ_TAG:-14.6.0}"

work="$(mktemp -d)"
trap 'rm -rf "${work:?}"' EXIT

echo "==== harfbuzz $HARFBUZZ_TAG"
git clone --quiet --depth 1 --branch "$HARFBUZZ_TAG" \
    https://github.com/harfbuzz/harfbuzz "$work/harfbuzz"
src="$work/harfbuzz/src"
"$TARGET_CXX" -std=c++11 -Os -DHB_TINY -fno-exceptions -fno-rtti \
    -fno-threadsafe-statics -ffunction-sections -fdata-sections \
    -c "$src/harfbuzz.cc" -o "$work/harfbuzz.o"

mkdir -p "$PREFIX/include/harfbuzz" "$PREFIX/lib/pkgconfig"
cp "$src"/hb.h "$src"/hb-*.h "$PREFIX/include/harfbuzz/"
rm -f "$PREFIX/lib/libharfbuzz-small.a"
"$TARGET_AR" rcs "$PREFIX/lib/libharfbuzz-small.a" "$work/harfbuzz.o"
[ -n "${VITASURF_NATIVE:-}" ] || no_pic_relocations "$PREFIX/lib/libharfbuzz-small.a"
echo "built $PREFIX/lib/libharfbuzz-small.a"
