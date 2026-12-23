#!/usr/bin/env bash
# Build and run the font tests against NetSurf's FreeType backend, the code
# the Vita lays text out with: fonttest.c (the advance cache gives what
# FreeType gives, and a character with no glyph does not hang) and
# fallback-test.c (a character a web font lacks comes from the next face);
# canvas-text-test.c, vita/js/canvas.c's text, and any drawing at all; and
# emoji-test.c, colour emoji from resources/emoji.pak; and shape-test.c, the
# scripts HarfBuzz lays out (SHAPE_PICTURE=out.pgm to look at them); and
# lean-test.c, italics where there is no italic face.
# Needs tests/harness/build.sh run once, for its objects and libraries.
set -euo pipefail
ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/../.." && pwd)"
NS="$ROOT/deps/netsurf"
OUT="$ROOT/out/native"
FONTS="$ROOT/resources/fonts"
WORK=$(mktemp -d)
trap 'rm -rf "${WORK:?}"' EXIT

[ -f "$NS/build/Linux-monkey/utils_utf8.o" ] || {
    echo "run tests/harness/build.sh first"; exit 1; }

[ -f "$OUT/lib/libharfbuzz-small.a" ] ||
    VITASURF_NATIVE=1 "$ROOT/scripts/build-harfbuzz.sh" >/dev/null

# fb_font_init() takes the font file names as build-time defines
for f in SANS_SERIF SANS_SERIF_BOLD SANS_SERIF_ITALIC SANS_SERIF_ITALIC_BOLD \
         SERIF SERIF_BOLD MONOSPACE MONOSPACE_BOLD CURSIVE FANTASY; do
    echo "#define NETSURF_FB_FONT_$f \"x.ttf\""
done > "$WORK/defs.h"

bad=0
for t in fonttest fallback-test canvas-text-test emoji-test shape-test lean-test; do
    more=()
    [ "$t" = canvas-text-test ] && more=(-fsanitize=undefined -I"$ROOT" \
        -I"$ROOT/vita/js" -I"$ROOT/vita/platform" -DVITASURF=1 \
        -lpng -ljpeg)
    # shellcheck disable=SC2046
    gcc -O1 -g -Wall -fsanitize=address -o "$WORK/$t" \
        "$ROOT/tests/font/$t.c" "$ROOT/tests/font/fontstubs.c" \
        -Dnsframebuffer -include "$WORK/defs.h" \
        -I"$NS" -I"$NS/include" -I"$NS/frontends" -I"$NS/content/handlers" \
        -I"$OUT/include" $(pkg-config --cflags freetype2) \
        "$NS/frontends/framebuffer/font_freetype.c" \
        "$NS/frontends/framebuffer/emoji.c" \
        "$NS/frontends/framebuffer/shape.c" "$NS/utils/word_break.c" \
        "$NS/build/Linux-monkey/utils_utf8.o" \
        -L"$OUT/lib" -lnsutils -lparserutils -lnslog -lwapcaplet \
        "${more[@]}" -L"$OUT/lib" -ldom -lwapcaplet \
        $(pkg-config --libs freetype2) -lwebp -lharfbuzz-small -lm
    ASAN_OPTIONS=detect_leaks=0 "$WORK/$t" "$FONTS" $( [ $t != emoji-test ] || echo ${EMOJI_PICTURE:-}) \
        $( [ $t != shape-test ] || echo ${SHAPE_PICTURE:-}) || bad=1
done
exit $bad
