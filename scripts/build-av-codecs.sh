#!/usr/bin/env bash
# Build the decoders for what WebM and Ogg hold, which the Vita's hardware
# has none for (vita/media/codec_soft.c): libopus, libvorbis with libogg,
# and libvpx's VP8 and VP9 decoders with their NEON code; and dav1d, which
# decodes AVIF pictures (vita/media/avif.c).
#
# Decoders only, static, and as libraries of VitaSurf's own names, so that
# neither a system's nor vdpm's are linked in their place. All of them are
# under BSD licenses. The sources come from git, as build-freetype-woff2.sh
# explains.
#
# Usage: ./scripts/build-av-codecs.sh       (VITASURF_NATIVE=1 for the host)
set -euo pipefail

. "$(dirname "${BASH_SOURCE[0]}")/vita-env.sh"

OGG_TAG="${OGG_TAG:-v1.3.6}"
VORBIS_TAG="${VORBIS_TAG:-v1.3.7}"
OPUS_TAG="${OPUS_TAG:-v1.6.1}"
VPX_TAG="${VPX_TAG:-v1.15.2}"
DAV1D_TAG="${DAV1D_TAG:-1.5.1}"

work="$(mktemp -d)"
trap 'rm -rf "${work:?}"' EXIT

# AV_SOURCES names a directory that already has the five of them
get() {
    if [ -n "${AV_SOURCES:-}" ]; then
        cp -r "$AV_SOURCES/$1" "$work/$1"
    else
        git clone --quiet --depth 1 --branch "$2" "$3" "$work/$1"
    fi
}
get ogg "$OGG_TAG" https://github.com/xiph/ogg
get vorbis "$VORBIS_TAG" https://github.com/xiph/vorbis
get opus "$OPUS_TAG" https://github.com/xiph/opus
get libvpx "$VPX_TAG" https://github.com/webmproject/libvpx
get dav1d "$DAV1D_TAG" https://github.com/videolan/dav1d

mkdir -p "$PREFIX/include/vitaav" "$PREFIX/lib" "$work/obj"
cflags=(-O2 -ffunction-sections -fdata-sections)
if [ -z "${VITASURF_NATIVE:-}" ]; then
    # int32_t is a long there, which these pass for an int in places
    cflags+=(-mfpu=neon -Wno-incompatible-pointer-types -Wno-int-conversion)
fi

compile() {     # name, flags..., -- files...
    local name="$1" f o pids=()
    shift
    local flags=()
    while [ "$1" != "--" ]; do flags+=("$1"); shift; done
    shift
    for f in "$@"; do
        o="$work/obj/$name-$(echo "${f#"$work"/}" | tr '/.' '__').o"
        "$TARGET_CC" "${cflags[@]}" "${flags[@]}" -c "$f" -o "$o" &
        pids+=($!)
        if [ "${#pids[@]}" -ge "$JOBS" ]; then
            wait "${pids[0]}"
            pids=("${pids[@]:1}")
        fi
    done
    for f in "${pids[@]}"; do wait "$f"; done
}

archive() {     # library, objects...
    local lib="$PREFIX/lib/$1"
    shift
    rm -f "$lib"
    "$TARGET_AR" rcs "$lib" "$@"
    [ -n "${VITASURF_NATIVE:-}" ] || no_pic_relocations "$lib"
    echo "built $lib"
}

# --- Vorbis: the decoder's files, and Ogg's bit reader ---------------------
echo "==== libogg $OGG_TAG, libvorbis $VORBIS_TAG"
cat > "$work/ogg/include/ogg/config_types.h" <<'H'
#ifndef __CONFIG_TYPES_H__
#define __CONFIG_TYPES_H__
#include <stdint.h>
typedef int16_t ogg_int16_t;
typedef uint16_t ogg_uint16_t;
typedef int32_t ogg_int32_t;
typedef uint32_t ogg_uint32_t;
typedef int64_t ogg_int64_t;
typedef uint64_t ogg_uint64_t;
#endif
H
v="$work/vorbis/lib"
compile vorbis -w -I"$work/ogg/include" -I"$work/vorbis/include" -I"$v" -- \
    "$work/ogg/src/framing.c" "$work/ogg/src/bitwise.c" \
    "$v"/{mdct,smallft,block,envelope,window,lsp,lpc,analysis,synthesis}.c \
    "$v"/{psy,info,floor1,floor0,res0,mapping0,registry,codebook}.c \
    "$v"/{sharedbook,lookup,bitrate}.c
archive libvitavorbis.a "$work"/obj/vorbis-*.o
mkdir -p "$PREFIX/include/vitaav/ogg" "$PREFIX/include/vitaav/vorbis"
cp "$work/ogg/include/ogg"/{ogg,os_types,config_types}.h \
    "$PREFIX/include/vitaav/ogg/"
cp "$work/vorbis/include/vorbis/codec.h" "$PREFIX/include/vitaav/vorbis/"

# --- Opus ------------------------------------------------------------------
echo "==== opus $OPUS_TAG"
o="$work/opus"
# the lists of files are makefiles': "NAME = \", a file a line
list() {
    make -s --no-print-directory -f - all <<M
include $o/celt_sources.mk
include $o/silk_sources.mk
include $o/opus_sources.mk
all:
	@echo $1
M
}
src="$(list '$(CELT_SOURCES) $(SILK_SOURCES) $(SILK_SOURCES_FLOAT) $(OPUS_SOURCES) $(OPUS_SOURCES_FLOAT)')"
opus_flags=(-w -DOPUS_BUILD -DUSE_ALLOCA -DHAVE_LRINTF -DHAVE_LRINT
    -DFLOAT_APPROX
    "-DPACKAGE_VERSION=\"$OPUS_TAG\""
    -I"$o" -I"$o/include" -I"$o/celt" -I"$o/silk" -I"$o/silk/float")
if [ -z "${VITASURF_NATIVE:-}" ]; then
    # NEON is always there, so it is taken without asking the processor
    src="$src $(list '$(CELT_SOURCES_ARM_NEON_INTR) $(SILK_SOURCES_ARM_NEON_INTR)')"
    opus_flags+=(-DOPUS_ARM_MAY_HAVE_NEON_INTR -DOPUS_ARM_PRESUME_NEON_INTR
        -DOPUS_ARM_PRESUME_NEON -DOPUS_ARM_MAY_HAVE_NEON
        -DOPUS_ARM_INLINE_ASM -DOPUS_ARM_INLINE_EDSP
        -DOPUS_ARM_INLINE_MEDIA -DOPUS_ARM_INLINE_NEON
        -DOPUS_ARM_PRESUME_EDSP -DOPUS_ARM_PRESUME_MEDIA)
fi
files=()
for f in $src; do files+=("$o/$f"); done
compile opus "${opus_flags[@]}" -- "${files[@]}"
archive libvitaopus.a "$work"/obj/opus-*.o
mkdir -p "$PREFIX/include/vitaav/opus"
cp "$o"/include/opus*.h "$PREFIX/include/vitaav/opus/"

# --- VP8 and VP9 -------------------------------------------------------------
echo "==== libvpx $VPX_TAG"
mkdir "$work/vpx"
vpx=(--disable-examples --disable-tools --disable-docs --disable-unit-tests
    --disable-vp8-encoder --disable-vp9-encoder --disable-webm-io
    --disable-libyuv --disable-runtime-cpu-detect --disable-shared
    --enable-static --disable-postproc --disable-vp9-postproc
    --disable-debug --size-limit=1920x1088
    "--extra-cflags=-w -Wno-incompatible-pointer-types -Wno-int-conversion")
if [ -n "${VITASURF_NATIVE:-}" ]; then
    # no assembler needed, and the same C as the NEON code is checked by
    (cd "$work/vpx" && CC="$TARGET_CC" ../libvpx/configure \
        --target=generic-gnu "${vpx[@]}" > configure.log) || {
        cat "$work/vpx/configure.log" >&2; exit 1; }
else
    (cd "$work/vpx" && CROSS="${VPX_CROSS:-arm-vita-eabi-}" \
        ../libvpx/configure --target=armv7-linux-gcc --enable-neon \
        --enable-neon-asm --disable-pic "${vpx[@]}" > configure.log) || {
        cat "$work/vpx/configure.log" "$work/vpx/config.log" >&2; exit 1; }
fi
make -C "$work/vpx" -j"$JOBS" libvpx.a > "$work/vpx/make.log" 2>&1 || {
    tail -40 "$work/vpx/make.log" >&2; exit 1; }
install -m 644 "$work/vpx/libvpx.a" "$PREFIX/lib/libvitavpx.a"
[ -n "${VITASURF_NATIVE:-}" ] || no_pic_relocations "$PREFIX/lib/libvitavpx.a"
mkdir -p "$PREFIX/include/vitaav/vpx"
cp "$work"/libvpx/vpx/{vpx_codec,vpx_decoder,vpx_image,vpx_integer}.h \
    "$work"/libvpx/vpx/{vpx_frame_buffer,vp8dx,vp8}.h \
    "$PREFIX/include/vitaav/vpx/"
echo "built $PREFIX/lib/libvitavpx.a"

# --- AV1, for pictures -------------------------------------------------------
# Its own build wants meson; what it works out is the same for every Vita, and
# the host's needs only its C.
echo "==== dav1d $DAV1D_TAG"
d="$work/dav1d"
arm=1 posix=0
[ -z "${VITASURF_NATIVE:-}" ] || arm=0 posix=1
cat > "$d/config.h" <<H
#define CONFIG_8BPC 1
#define CONFIG_16BPC 1
#define CONFIG_LOG 0
#define TRIM_DSP_FUNCTIONS $arm
#define HAVE_ASM $arm
#define HAVE_AS_FUNC 1
#define ARCH_ARM $arm
#define ARCH_AARCH64 0
#define ARCH_X86 0
#define ARCH_X86_32 0
#define ARCH_X86_64 0
#define ARCH_PPC64LE 0
#define ARCH_RISCV 0
#define ARCH_LOONGARCH 0
#define ENDIANNESS_BIG 0
#define HAVE_POSIX_MEMALIGN $posix
#define HAVE_MEMALIGN 1
#define HAVE_CLOCK_GETTIME 1
#define HAVE_SYS_TYPES_H 1
#define HAVE_UNISTD_H 1
#define HAVE_IO_H 0
#define HAVE_DLSYM 0
#define HAVE_GETAUXVAL 0
#define HAVE_ELF_AUX_INFO 0
#define HAVE_PTHREAD_NP_H 0
#define HAVE_PTHREAD_GETAFFINITY_NP 0
#define HAVE_PTHREAD_SETAFFINITY_NP 0
#define HAVE_PTHREAD_SETNAME_NP 0
#define HAVE_PTHREAD_SET_NAME_NP 0
#define HAVE_C11_GENERIC 1
H
echo "#define DAV1D_VERSION \"$DAV1D_TAG\"" > "$d/include/vcs_version.h"
dav1d_flags=(-w -D_GNU_SOURCE -std=c11 -fomit-frame-pointer
    -I"$d" -I"$d/include" -I"$d/include/dav1d" -I"$d/src")
common=() depth=()
for f in "$d"/src/*.c; do
    case "$f" in
    *_tmpl.c) depth+=("$f");;
    */win32/*) ;;
    *) common+=("$f");;
    esac
done
[ "$arm" = 0 ] || common+=("$d/src/arm/cpu.c" "$d"/src/arm/32/*.S)
compile dav1d "${dav1d_flags[@]}" -- "${common[@]}"
compile dav1d8 "${dav1d_flags[@]}" -DBITDEPTH=8 -- "${depth[@]}"
compile dav1d16 "${dav1d_flags[@]}" -DBITDEPTH=16 -- "${depth[@]}"
archive libvitadav1d.a "$work"/obj/dav1d*.o
mkdir -p "$PREFIX/include/vitaav/dav1d"
cp "$d"/include/dav1d/*.h "$PREFIX/include/vitaav/dav1d/"
