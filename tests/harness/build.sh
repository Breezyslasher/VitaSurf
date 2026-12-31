#!/usr/bin/env bash
# Build nsmonkey, the test harness: NetSurf's monkey frontend, which is
# driven by lines on its standard input and says what it does on its
# standard output, with VitaSurf's QuickJS bindings, prelude and media code,
# for the machine this runs on. It becomes deps/netsurf/nsmonkey.
#
#   tests/harness/build.sh          build what has changed
#   tests/harness/build.sh deps     build NetSurf's libraries, QuickJS and
#                                   WAMR for this machine again first
#                                   (done anyway the first time)
#
# On Debian or Ubuntu it needs:
#   build-essential cmake pkg-config perl gperf flex bison python3
#   libcurl4-openssl-dev libssl-dev libpng-dev libjpeg-dev zlib1g-dev
#   libfreetype-dev libavcodec-dev libavutil-dev libexpat1-dev
#
# HARNESS_CFLAGS and HARNESS_LDFLAGS are added to VitaSurf's own code and
# the link, for instance -fsanitize=address in both, with HARNESS_OUT
# naming another directory for the objects.
set -euo pipefail

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/../.." && pwd)"
HERE="$ROOT/tests/harness"
OUT="${HARNESS_OUT:-$ROOT/out/harness}"
NATIVE="$ROOT/out/native"
JOBS="${JOBS:-$(nproc 2>/dev/null || echo 2)}"

if [ "${1:-}" = "deps" ] || [ ! -f "$NATIVE/lib/libdom.a" ] ||
   [ ! -f "$NATIVE/lib/libquickjs.a" ] ||
   [ ! -f "$NATIVE/lib/libvitawamr.a" ]; then
    VITASURF_NATIVE=1 "$ROOT/scripts/build-deps.sh"
    VITASURF_NATIVE=1 "$ROOT/scripts/build-quickjs.sh"
    VITASURF_NATIVE=1 "$ROOT/scripts/build-wamr.sh"
fi
if [ "${1:-}" = "deps" ] || [ ! -f "$NATIVE/lib/libvitadav1d.a" ]; then
    VITASURF_NATIVE=1 "$ROOT/scripts/build-av-codecs.sh"
fi

if [ "${1:-}" = "deps" ] || [ ! -f "$NATIVE/lib/libvitambedcrypto.a" ]; then
    "$ROOT/scripts/build-mbedcrypto-native.sh"
fi

export PKG_CONFIG_PATH="$NATIVE/lib/pkgconfig${PKG_CONFIG_PATH:+:$PKG_CONFIG_PATH}"
export PATH="$ROOT/out/host/bin:$PATH"
mkdir -p "$OUT/obj"
python3 -I "$HERE/gen-prelude.py" "$ROOT" "$OUT/gen"

CFLAGS_ALL="-O1 -g -std=gnu99 -Wno-format-truncation
    -Wno-deprecated-declarations -DVITASURF=1 -Dnsmonkey -D_GNU_SOURCE
    $(pkg-config --cflags libdom libcss libwapcaplet libparserutils \
        libnsutils libnslog libcurl freetype2)
    -I$OUT/gen -I$ROOT/vita/js -I$ROOT/vita/media -I$ROOT/vita/platform
    -I$ROOT/vita/input -I$ROOT/vita/surface -I$ROOT/vita/cdm
    -I$ROOT/deps/netsurf
    -I$ROOT/deps/netsurf/include -I$ROOT/deps/netsurf/frontends
    -I$ROOT/deps/netsurf/build/Linux-monkey -I$NATIVE/include/vitambed
    -I$NATIVE/include
    -I$NATIVE/include/wamr -I$NATIVE/include/vitaav -I$ROOT/deps/monocypher/src
    -I$ROOT/deps/monocypher/src/optional ${HARNESS_CFLAGS:-}"
# the frontend's generated headers (testament.h) come from its make
[ -f "$ROOT/deps/netsurf/build/Linux-monkey/testament.h" ] || {
    mkdir -p "$ROOT/deps/netsurf/build/Linux-monkey"
}

SRC="qjs qjs_alloc qjs_jit canvas wasm websocket intl url ifaces precompile worklet xmldoc blobfetch subtle
    zstream timezone precompile_alloc precompile2_alloc"
MEDIA="avif mp4 audio_demux webm ogg demux yuv codec codec_soft codec_native audio_out bytestore player
    media_fetch h264 mse cenc webaudio"
files=()
for f in $SRC; do files+=("$ROOT/vita/js/$f.c"); done
for f in $MEDIA; do files+=("$ROOT/vita/media/$f.c"); done
files+=("$ROOT/deps/monocypher/src/monocypher.c"
    "$ROOT/deps/monocypher/src/optional/monocypher-ed25519.c"
    "$HERE/stubs.c")

objs=()
pids=()
for f in "${files[@]}"; do
    o="$OUT/obj/$(basename "$f" .c).o"
    objs+=("$o")
    # each object's .d says which headers it read
    # (read to the end: leaving off at the first newer one broke the pipe,
    # and with pipefail the object was sometimes taken for up to date)
    if [ -f "$o" ] && [ -f "${o%.o}.d" ] && ! {
            sed -e 's/^[^:]*://' -e 's/\\$//' "${o%.o}.d" | tr ' ' '\n' |
            while read -r dep; do
                [ -z "$dep" ] || [ ! "$dep" -nt "$o" ] || echo stale
            done | grep -c stale > /dev/null; }; then
        continue
    fi
    extra=()
    if [ "$(basename "$f")" = "qjs.c" ] ||
       [ "$(basename "$f")" = "precompile.c" ]; then
        # what it does to ux0: paths goes to stubs.c, which maps them
        extra=(-Drename=harness_rename -Dremove=harness_remove
               -Dmkdir=harness_mkdir -Dfopen=harness_fopen)
    fi
    # shellcheck disable=SC2086
    ${CC:-cc} $CFLAGS_ALL "${extra[@]}" -MMD -c "$f" -o "$o" &
    pids+=($!)
    if [ "${#pids[@]}" -ge "$JOBS" ]; then
        wait "${pids[0]}"
        pids=("${pids[@]:1}")
    fi
done
for p in "${pids[@]}"; do wait "$p"; done
# the host of a content decryption module, in C++ as the module's interface is
o="$OUT/obj/cdm_eme.o"
objs+=("$o")
# shellcheck disable=SC2086
${CXX:-c++} -O1 -g -std=c++17 -fno-exceptions -fno-rtti -DVITASURF_CDM_HARNESS \
    -I"$ROOT/vita/cdm" -I"$ROOT/vita/media" ${HARNESS_CFLAGS:-} \
    -c "$ROOT/vita/cdm/cdm_eme.cpp" -o "$o"
rm -f "$OUT/libvitajs.a"
ar rcs "$OUT/libvitajs.a" "${objs[@]}"

NETSURF="$ROOT/deps/netsurf"
cp "$HERE/Makefile.config" "$NETSURF/Makefile.config"
libs="$OUT/libvitajs.a ${QJSLIB:-$NATIVE/lib/libquickjs.a}
    $NATIVE/lib/libvitawamr.a $NATIVE/lib/libvitavorbis.a
    $NATIVE/lib/libvitaopus.a $NATIVE/lib/libvitavpx.a $NATIVE/lib/libvitadav1d.a $NATIVE/lib/libvitambedcrypto.a -lfreetype -lavcodec -lavutil
    -lcurl -lssl -lcrypto -lz -lm -lpthread -ldl -lstdc++ ${HARNESS_LDFLAGS:-}"
# a new library alone does not make make link again
rm -f "$NETSURF/nsmonkey"
make -C "$NETSURF" TARGET=monkey -j"$JOBS" Q=@ \
    HARNESS_LIBS="$(echo $libs)" > "$OUT/netsurf.log" 2>&1 || {
    grep -E "error|undefined" "$OUT/netsurf.log" | head -40 >&2
    echo "NetSurf did not build; see $OUT/netsurf.log" >&2
    exit 1
}
ls -l "$NETSURF/nsmonkey"
