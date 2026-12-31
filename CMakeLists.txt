# VitaSurf: PS Vita port of the NetSurf web browser.
#
# CMake only does the final link, SELF creation and VPK packaging. NetSurf
# and its libraries are built by the make-based scripts first:
#
#   ./scripts/build-deps.sh
#   ./scripts/build-netsurf.sh
#   cmake -B build -DCMAKE_TOOLCHAIN_FILE=$VITASDK/share/vita.toolchain.cmake
#   cmake --build build
#
# Licensed under the GNU General Public License version 2.

cmake_minimum_required(VERSION 3.16)

if(NOT DEFINED CMAKE_TOOLCHAIN_FILE)
    if(DEFINED ENV{VITASDK})
        set(CMAKE_TOOLCHAIN_FILE "$ENV{VITASDK}/share/vita.toolchain.cmake"
            CACHE PATH "toolchain file")
    else()
        message(FATAL_ERROR "Set VITASDK or pass -DCMAKE_TOOLCHAIN_FILE=\$VITASDK/share/vita.toolchain.cmake")
    endif()
endif()

project(VitaSurf VERSION 0.1.0 LANGUAGES C CXX ASM)

include("${VITASDK}/share/vita.cmake" REQUIRED)

set(VITA_APP_NAME "VitaSurf")
set(VITA_TITLEID  "VSRF00001")
# APP_VER must be XX.YY
if(PROJECT_VERSION_MAJOR LESS 10)
    set(VITA_VERSION "0${PROJECT_VERSION_MAJOR}.${PROJECT_VERSION_MINOR}${PROJECT_VERSION_PATCH}")
else()
    set(VITA_VERSION "${PROJECT_VERSION_MAJOR}.${PROJECT_VERSION_MINOR}${PROJECT_VERSION_PATCH}")
endif()

option(VITASURF_DEBUG "Verbose logging and debug symbols" OFF)
# The newlib heap is sized at startup from the user memory then free, less
# VITASURF_HEAP_RESERVE_MB for what is allocated outside it later (the
# screen texture, the GPU contexts, the network stack and the system
# dialogs); see vita/platform/vita_heap.c. The ordinary budget gives about
# 204 MB that way, the extended one about 109 MB more. VITASURF_HEAP_MB is
# the size taken if the free memory cannot be read: the fixed size used
# before, which a build 472 log ran to 178 of 180 MB with 60 MB unused.
set(VITASURF_HEAP_MB 176 CACHE STRING "newlib heap size in MB when free memory cannot be read")
set(VITASURF_HEAP_RESERVE_MB 32 CACHE STRING "user memory in MB left outside the newlib heap")
set(VITASURF_BUILD_ID "local" CACHE STRING "Build identifier written to the log (CI run number)")
set(VITASURF_BUILD_SHA "" CACHE STRING "Short commit hash written to the log")
if(VITASURF_BUILD_SHA STREQUAL "")
    execute_process(
        COMMAND git rev-parse --short HEAD
        WORKING_DIRECTORY ${CMAKE_SOURCE_DIR}
        OUTPUT_VARIABLE VITASURF_BUILD_SHA
        OUTPUT_STRIP_TRAILING_WHITESPACE
        ERROR_QUIET
    )
    if(VITASURF_BUILD_SHA STREQUAL "")
        set(VITASURF_BUILD_SHA "unknown")
    endif()
endif()
set(VITASURF_STACK_KB 4096 CACHE STRING "main thread stack size in KB")
# Must match the VITASURF_JS_ENGINE scripts/build-netsurf.sh was run with:
# quickjs (default) leaves the js_* symbols for vita/js/qjs.c and
# libquickjs.a (built from deps/libquickjs), no uses NetSurf's stub
# engine. The Duktape build was dropped once QuickJS had long outgrown it.
set(VITASURF_JS_ENGINE "quickjs" CACHE STRING "JavaScript engine: quickjs or no")
set_property(CACHE VITASURF_JS_ENGINE PROPERTY STRINGS quickjs no)
if(NOT VITASURF_JS_ENGINE MATCHES "^(quickjs|no)$")
    message(FATAL_ERROR "VITASURF_JS_ENGINE must be quickjs or no, not '${VITASURF_JS_ENGINE}'")
endif()
set(NETSURF_STAGE "${CMAKE_SOURCE_DIR}/out/netsurf" CACHE PATH
    "Output of scripts/build-netsurf.sh (libnetsurf.a and resources/)")

# Extended memory mode (ATTRIBUTE2=12) asks for a 365 MB main memory
# budget in place of about 256 MB. It ran on hardware from build 483 on
# with a 312 MB heap against 203 MB without, so every build asks for it;
# the heap takes whatever budget the system actually grants, so a build
# that asks and is refused starts with the ordinary heap.
option(VITASURF_EXTENDED_MEMORY "Request the extended memory budget" ON)
# Linux file calls through vproc's virtual filesystem (vita/vproc): open,
# openat, read, close, lseek, fstat, pread, stat and fopen are wrapped at
# the final link, and everything that is not a virtual path or fd goes to
# newlib unchanged. OFF links the calls straight to newlib as before.
option(VITASURF_VPROC "Virtual filesystem for Linux file calls (vita/vproc)" ON)
set(VITA_MKSFOEX_FLAGS "${VITA_MKSFOEX_FLAGS} -d PARENTAL_LEVEL=1")
if(VITASURF_EXTENDED_MEMORY)
    set(VITA_MKSFOEX_FLAGS "${VITA_MKSFOEX_FLAGS} -d ATTRIBUTE2=12")
endif()

set(NETSURF_LIB "${NETSURF_STAGE}/libnetsurf.a")
if(NOT EXISTS "${NETSURF_LIB}")
    message(FATAL_ERROR "${NETSURF_LIB} not found: run ./scripts/build-deps.sh and ./scripts/build-netsurf.sh first")
endif()

set(SYSROOT "${VITASDK}/arm-vita-eabi")
set(NETSURF_LIBNSFB_SRC "${CMAKE_SOURCE_DIR}/deps/libnsfb")

# ---------------------------------------------------------------------------
# Executable
# ---------------------------------------------------------------------------
add_executable(${PROJECT_NAME}
    vita/platform/vita_main.c
    vita/platform/vita_heap.c
    vita/platform/vita_platform.c
    # Names the failing assertion in the log; without it a failed assert
    # reaches the dump as an undefined instruction inside newlib.
    vita/platform/vita_assert.c
    # Writes down where a fault was, where the user has kubridge.
    vita/platform/vita_crash.c
    # newlib's iconv_open() fails for every charset; this replaces it.
    vita/platform/vita_iconv.c
    # NetSurf file table: drive prefixes inside file: URLs.
    vita/platform/vita_file.c
    # SceNet and SceNetCtl bring-up.
    vita/platform/vita_net.c
    vita/platform/vita_clipboard.c
    vita/platform/vita_picture.c
    # the console's fonts for what the bundled ones lack
    vita/platform/vita_sysfont.c
    # Host name lookups on threads of their own, for the fetcher and
    # WebSockets, so that no lookup holds the browser up.
    vita/platform/vita_resolve.c
    vita/platform/vita_dns.c
    # NetSurf download table: files saved under ux0:data/VitaSurf/downloads.
    vita/platform/vita_download.c
    # Optional FlareSolverr client for Cloudflare browser checks.
    vita/platform/vita_flaresolverr.c
    vita/surface/vita.c
    vita/input/vita_input.c
    vita/input/vita_ime.c
    vita/input/vita_dialog.c
    vita/input/vita_logview.c
    vita/input/vita_picker.c
    # saved logins and form entries
    vita/input/vita_autofill.c
    vita/platform/vita_logins.c
    vita/input/vita_menu.c
    vita/input/vita_settings.c
    vita/input/vita_sitetest.c
    vita/input/vita_remote.c
)
# vproc itself is always built: a decryption module's opens of
# /proc/self/maps and /proc/net/unix (vita/cdm/glibc_shim.c) call it.
target_sources(${PROJECT_NAME} PRIVATE vita/vproc/vproc.c)
if(VITASURF_VPROC)
    target_compile_definitions(${PROJECT_NAME} PRIVATE
        VITASURF_VPROC=1
        VPROC_WRAP VPROC_WRAP_PREAD VPROC_WRAP_STAT VPROC_WRAP_STDIO)
    # Every object in the link, NetSurf's libraries and newlib's own
    # included, reaches these names through vproc.
    target_link_options(${PROJECT_NAME} PRIVATE
        -Wl,--wrap=open,--wrap=openat,--wrap=read,--wrap=close
        -Wl,--wrap=lseek,--wrap=fstat,--wrap=pread,--wrap=stat,--wrap=fopen)
endif()
if(VITASURF_JS_ENGINE STREQUAL "quickjs")
    if(NOT EXISTS "${VITASDK}/arm-vita-eabi/include/quickjs.h")
        message(FATAL_ERROR "quickjs.h not found: build it with scripts/build-quickjs.sh")
    endif()
    if(NOT EXISTS "${VITASDK}/arm-vita-eabi/include/wamr/glue.h")
        message(FATAL_ERROR "wamr/glue.h not found: build it with scripts/build-wamr.sh")
    endif()
    # Hand-written QuickJS bindings implementing NetSurf's js.h, plus the
    # JavaScript half of them embedded as a NUL-terminated byte array.
    # The prelude is several files concatenated in this order. It grew past
    # 300 KB as one, which is more than anyone can hold in their head; a
    # self-contained area of the platform belongs in its own file. Order
    # matters only where one file runs code at load time that another
    # defines, so keep prelude.js first, inside natives-open.js and
    # natives-close.js, which make the whole one function (see them).
    set(PRELUDE_PARTS
        vita/js/natives-open.js
        vita/js/url.js
        vita/js/prelude.js
        vita/js/streams-use.js
        vita/js/performance.js
        vita/js/storage.js
        vita/js/subtle.js
        vita/js/lazy.js
        vita/js/geometry.js
        vita/js/nodes.js
        vita/js/svg.js
        vita/js/singletons.js
        vita/js/interfaces.js
        vita/js/natives-close.js)
    # Intl, the largest part, is a unit of its own that runs the first
    # time a page uses it (vita/js/lazy.js): most pages never do, and it
    # was a fifth of the prelude every page paid for.
    set(PRELUDE_INTL_PARTS
        vita/js/natives-open.js
        vita/js/intl_core.js
        vita/js/intl_number.js
        vita/js/intl_names.js
        vita/js/intl_tags.js
        vita/js/intl_list.js
        vita/js/intl_collator.js
        vita/js/intl_segmenter.js
        vita/js/intl_pattern.js
        vita/js/intl_zone.js
        vita/js/intl_calendar.js
        vita/js/intl_range.js
        vita/js/intl.js
        vita/js/natives-close.js)
    # Streams, IndexedDB and WebAssembly are units the same way.
    set(PRELUDE_STREAMS_PARTS vita/js/natives-open.js vita/js/streams.js
        vita/js/natives-close.js)
    set(PRELUDE_IDB_PARTS vita/js/natives-open.js vita/js/idb.js
        vita/js/natives-close.js)
    set(PRELUDE_CACHE_PARTS vita/js/natives-open.js vita/js/cache.js
        vita/js/natives-close.js)
    # text tracks: TextTrack, VTTCue, <track> and WebVTT
    set(PRELUDE_CAPTIONS_PARTS vita/js/natives-open.js vita/js/captions.js
        vita/js/natives-close.js)
    # geolocation, mediaDevices, credentials, wakeLock, speechSynthesis
    set(PRELUDE_DEVICES_PARTS vita/js/natives-open.js vita/js/devices.js
        vita/js/natives-close.js)
    # MathMLElement
    set(PRELUDE_MATHML_PARTS vita/js/natives-open.js vita/js/mathml.js
        vita/js/natives-close.js)
    # the Navigation API, window.navigation
    set(PRELUDE_NAVIGATION_PARTS vita/js/natives-open.js vita/js/navigation.js
        vita/js/natives-close.js)
    # custom properties of a type, CSS.registerProperty
    set(PRELUDE_CSSPROPS_PARTS vita/js/natives-open.js vita/js/cssprops.js
        vita/js/natives-close.js)
    # document.fonts and FontFace
    set(PRELUDE_FONTS_PARTS vita/js/natives-open.js vita/js/fonts.js
        vita/js/natives-close.js)
    # Web Locks, navigator.locks
    set(PRELUDE_LOCKS_PARTS vita/js/natives-open.js vita/js/locks.js
        vita/js/natives-close.js)
    set(PRELUDE_WASM_PARTS vita/js/natives-open.js vita/js/wasm.js
        vita/js/natives-close.js)
    set(PRELUDE_WEBAUDIO_PARTS vita/js/natives-open.js vita/js/webaudio.js
        vita/js/natives-close.js)
    # Encrypted Media Extensions with Clear Key (vita/media/cenc.c decrypts)
    set(PRELUDE_EME_PARTS vita/js/natives-open.js vita/js/eme.js
        vita/js/natives-close.js)
    # XPath 1.0, for document.evaluate
    set(PRELUDE_XPATH_PARTS vita/js/natives-open.js vita/js/xpath.js
        vita/js/natives-close.js)
    # the 2D canvas, drawn by vita/js/canvas.c
    set(PRELUDE_CANVAS_PARTS vita/js/natives-open.js vita/js/canvas.js
        vita/js/natives-close.js)
    # Web Animations, whose frames the browser draws (html/motion.c)
    set(PRELUDE_ANIMATION_PARTS vita/js/natives-open.js vita/js/webanim.js
        vita/js/natives-close.js)
    # the AudioWorkletGlobalScope's own script, run in its own runtime
    set(PRELUDE_WORKLET_PARTS vita/js/worklet.js)
    set(PRELUDE_UNITS PRELUDE PRELUDE_INTL PRELUDE_STREAMS PRELUDE_IDB
        PRELUDE_CACHE PRELUDE_WASM PRELUDE_WEBAUDIO PRELUDE_EME
        PRELUDE_XPATH PRELUDE_CANVAS PRELUDE_ANIMATION PRELUDE_LOCKS
        PRELUDE_MATHML PRELUDE_DEVICES PRELUDE_NAVIGATION PRELUDE_CSSPROPS
        PRELUDE_FONTS
        PRELUDE_CAPTIONS
        PRELUDE_WORKLET)
    foreach(unit ${PRELUDE_UNITS})
        set(${unit}_BYTES "")
        foreach(part ${${unit}_PARTS})
            set(full "${CMAKE_SOURCE_DIR}/${part}")
            set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${full}")
            file(READ "${full}" part_hex HEX)
            string(REGEX REPLACE "([0-9a-f][0-9a-f])" "0x\\1," part_bytes "${part_hex}")
            # a newline between parts, so a file that ends in a comment cannot
            # swallow the first line of the next one
            set(${unit}_BYTES "${${unit}_BYTES}${part_bytes}0x0a,")
            # after each of the prelude's own parts, the time it took, for
            # the log (__vitaPartDone in vita/js/qjs.c)
            get_filename_component(stem "${part}" NAME_WE)
            if(unit STREQUAL "PRELUDE" AND NOT stem MATCHES "^natives-")
                set(mark "${CMAKE_BINARY_DIR}/generated/mark-${stem}.js")
                file(WRITE "${mark}" "NV.__vitaPartDone&&NV.__vitaPartDone('${stem}');\n")
                file(READ "${mark}" mark_hex HEX)
                string(REGEX REPLACE "([0-9a-f][0-9a-f])" "0x\\1," mark_bytes "${mark_hex}")
                set(${unit}_BYTES "${${unit}_BYTES}${mark_bytes}")
            endif()
        endforeach()
    endforeach()
    set(PRELUDE_H "/* generated from the parts of ${PRELUDE_UNITS} */\n")
    foreach(unit ${PRELUDE_UNITS})
        string(TOLOWER "${unit}" array)
        set(PRELUDE_H "${PRELUDE_H}static const unsigned char ${array}_js[] = {${${unit}_BYTES}0x00};\n")
    endforeach()
    file(WRITE "${CMAKE_BINARY_DIR}/generated/prelude_js.h" "${PRELUDE_H}")
    # canvas.c rasterises what a page draws into a <canvas>, which the
    # engine hands over as flattened paths
    # websocket.c runs WebSocket connections on libcurl's ws API
    # intl.c reads the locale data Intl is built on, resources/intl.pak
    # url.c is the URL Standard's parser, which URL is built on
    # ifaces.c gives the interfaces their WebIDL shapes for the prelude
    # xmldoc.c parses XML documents for script, with expat
    # zstream.c is zlib for script's CompressionStream
    # blobfetch.c fetches blob: addresses, the names of script's Blobs
    target_sources(${PROJECT_NAME} PRIVATE vita/js/qjs.c vita/js/qjs_alloc.c
        vita/js/qjs_jit.c
        vita/js/canvas.c vita/js/subtle.c vita/js/wasm.c vita/js/websocket.c
        vita/js/intl.c vita/js/url.c vita/js/ifaces.c vita/js/precompile.c
        vita/js/worklet.c vita/js/xmldoc.c
        vita/js/blobfetch.c vita/js/zstream.c vita/js/timezone.c
        vita/js/precompile_alloc.c
        vita/js/precompile2_alloc.c)
    # audio and video: containers, the system's decoders, the mixer and
    # the player a media element drives (vita/media; codec_native.c is
    # the test harness's)
    target_sources(${PROJECT_NAME} PRIVATE vita/media/mp4.c
        vita/media/audio_demux.c vita/media/demux.c vita/media/h264.c
        vita/media/codec.c vita/media/codec_vita.c vita/media/audio_out.c
        vita/media/bytestore.c vita/media/player.c vita/media/media_fetch.c
        vita/media/mse.c vita/media/cenc.c vita/media/webaudio.c
        vita/media/webm.c vita/media/ogg.c vita/media/yuv.c
        vita/media/codec_soft.c vita/media/avif.c)
    # subtle.c takes Ed25519 and X25519 from Monocypher, which mbedTLS
    # does not have
    target_sources(${PROJECT_NAME} PRIVATE
        deps/monocypher/src/monocypher.c
        deps/monocypher/src/optional/monocypher-ed25519.c)
    target_include_directories(${PROJECT_NAME} PRIVATE
        "${CMAKE_BINARY_DIR}/generated" vita/js vita/media
        deps/monocypher/src deps/monocypher/src/optional
        # WebAssembly: WAMR's interpreter and vita/wasm/glue.h, built by
        # scripts/build-wamr.sh
        "${SYSROOT}/include/wamr"
        # vita/media/codec_soft.c's decoders (scripts/build-av-codecs.sh)
        "${SYSROOT}/include/vitaav")
    # canvas.c draws text with the glyphs the framebuffer frontend's font
    # engine has, so it needs FreeType's headers. NetSurf asks pkg-config
    # for them; here the sysroot is searched directly, because which of
    # the two places they sit in depends on the FreeType build.
    find_path(VITASURF_FREETYPE_INCLUDE ft2build.h
        PATHS "${SYSROOT}/include/freetype2" "${SYSROOT}/include"
        NO_DEFAULT_PATH)
    if(NOT VITASURF_FREETYPE_INCLUDE)
        message(FATAL_ERROR "ft2build.h not found under ${SYSROOT}: install freetype with vdpm")
    endif()
    target_include_directories(${PROJECT_NAME} PRIVATE
        "${VITASURF_FREETYPE_INCLUDE}")
endif()

# a content decryption module the user puts on the card, loaded and
# run through the CDM interface (vita/cdm/api, Chromium's, BSD); the
# host is C++ for the interface's virtual classes alone
target_sources(${PROJECT_NAME} PRIVATE vita/cdm/elf_arm.c
    vita/cdm/glibc_shim.c vita/cdm/cdm_log.c vita/cdm/cdm_trace.c
    vita/cdm/cdm_host.cpp vita/cdm/cdm_eme.cpp vita/cdm/cdm_fetch.c
    vita/cdm/vita_cdm.c vita/cdm/svc_bridge_user.S)
target_include_directories(${PROJECT_NAME} PRIVATE vita/media)
set_source_files_properties(vita/cdm/cdm_host.cpp vita/cdm/cdm_eme.cpp PROPERTIES
    COMPILE_OPTIONS "-std=gnu++17;-fno-exceptions;-fno-rtti")
# Linux's openat, read and close over the Vita's files (vita/linux):
# compiled so that it is known to build here, and not linked, as nothing
# in VitaSurf calls it.
add_library(vitasurf_linux_files OBJECT vita/linux/linux_files.c)
target_compile_options(vitasurf_linux_files PRIVATE
    -std=gnu99 -Wall -Wextra -Werror -Wmissing-prototypes -Wcast-align -O2)
# kubridge (vdpm's kubridge package), a kernel plugin the user installs,
# runs a module too big for a block an application may run code from
# (vita/cdm/elf_arm.c). Its weak stubs leave VitaSurf starting without it,
# a call then returning -1; a toolchain without them builds without it.
set(VITASURF_KUBRIDGE_LIBS "")
if(EXISTS "${SYSROOT}/lib/libkubridge_stub_weak.a")
    list(APPEND VITASURF_KUBRIDGE_LIBS kubridge_stub_weak)
    set_source_files_properties(vita/cdm/elf_arm.c
        vita/cdm/glibc_shim.c
        vita/platform/vita_crash.c PROPERTIES
        COMPILE_DEFINITIONS "VITASURF_KUBRIDGE=1")
    if(EXISTS "${SYSROOT}/lib/libtaihen_stub_weak.a")
        list(APPEND VITASURF_KUBRIDGE_LIBS taihen_stub_weak)
        set_source_files_properties(vita/cdm/glibc_shim.c PROPERTIES
            COMPILE_DEFINITIONS "VITASURF_KUBRIDGE=1;VITASURF_TAIHEN=1")
        message(STATUS "taihen: its weak stubs are linked")
    else()
        message(STATUS "taihen: no weak stubs; raw svc bridge not built")
    endif()
    message(STATUS "kubridge: its weak stubs are linked")
else()
    message(STATUS "kubridge: no weak stubs; a module over 16 MB will not load")
endif()

target_include_directories(${PROJECT_NAME} PRIVATE
    vita/platform
    vita/cdm
    vita/vproc
    vita/surface
    vita/input
    # vita_input.c uses the framebuffer frontend's headers and NetSurf's
    # html box tree.
    ${CMAKE_SOURCE_DIR}/deps/netsurf/frontends
    ${CMAKE_SOURCE_DIR}/deps/netsurf/include
    # vita_file.c uses NetSurf's utils/file.h.
    ${CMAKE_SOURCE_DIR}/deps/netsurf
    ${CMAKE_SOURCE_DIR}/deps/netsurf/include
    # The surface is compiled against libnsfb's internal headers.
    ${NETSURF_LIBNSFB_SRC}/include
    ${NETSURF_LIBNSFB_SRC}/src
)

# -g keeps line tables in the ELF artifact (they are not loadable, so the
# VPK does not grow) so crash offsets resolve to file:line in CI.
target_compile_options(${PROJECT_NAME} PRIVATE
    $<$<COMPILE_LANGUAGE:C>:-std=gnu99> -Wall -Wextra
    $<$<COMPILE_LANGUAGE:C>:-Wmissing-prototypes> -O2 -g
    -ffunction-sections -fdata-sections
)
target_compile_definitions(${PROJECT_NAME} PRIVATE
    VITASURF_HEAP_MB=${VITASURF_HEAP_MB}
    VITASURF_HEAP_RESERVE_MB=${VITASURF_HEAP_RESERVE_MB}
    VITASURF_STACK_KB=${VITASURF_STACK_KB}
    VITASURF_BUILD_ID="${VITASURF_BUILD_ID}"
    VITASURF_BUILD_SHA="${VITASURF_BUILD_SHA}"
    VITASURF_JS_ENGINE="${VITASURF_JS_ENGINE}"
)
if(VITASURF_EXTENDED_MEMORY)
    target_compile_definitions(${PROJECT_NAME} PRIVATE VITASURF_EXTENDED_MEMORY=1)
endif()
if(VITASURF_DEBUG)
    target_compile_definitions(${PROJECT_NAME} PRIVATE VITASURF_DEBUG=1)
endif()

# NetSurf's main() is reached through __wrap_main (vita/platform/vita_main.c).
# libnetsurf.a and libnsfb.a are pulled in whole: NetSurf's object files
# reference each other through operation tables, and libnsfb surfaces
# register themselves with constructors.
# vita-elf-create appends the SCE module data right after the text segment
# and refuses to build when the data segment starts inside that space. The
# gap the linker leaves depends on the text size modulo 64 KB, so some
# builds had a few hundred bytes there. The Vita linker script adds
# __sce_headroom bytes before aligning the data segment ("optional headroom
# for SCE metadata" in the toolchain's patch); 64 KB makes the gap at least
# that in every layout.
target_link_options(${PROJECT_NAME} PRIVATE
    -Wl,--wrap=main
    -Wl,-q
    -Wl,--gc-sections
    # The C runtime reads these two weakly, so --gc-sections is entitled
    # to drop the definitions and leave its own defaults behind. Naming
    # them as link roots keeps them: without this the main thread ran on
    # the 256 KB default stack instead of VITASURF_STACK_KB.
    -Wl,--undefined=sceUserMainThreadStackSize
    -Wl,--undefined=_newlib_heap_size_user
    -Wl,--defsym,__sce_headroom=0x10000
)

set(VITASURF_JS_LIBS)
if(VITASURF_JS_ENGINE STREQUAL "quickjs")
    # quickjs-ng (MIT), built from deps/libquickjs by
    # scripts/build-quickjs.sh; WAMR (Apache-2.0 WITH LLVM-exception),
    # built from deps/wamr by scripts/build-wamr.sh, runs WebAssembly.
    set(VITASURF_JS_LIBS quickjs vitawamr)
endif()

# Image decoders that are only in libnetsurf.a when the toolchain had
# them (see vita/netsurf/Makefile.config). The NetSurf build decides
# with pkg-config and links nothing itself -- the final link is here --
# so the same question is asked again, of the sysroot, and asked of the
# pkg-config file rather than the library, because that is what the
# NetSurf build looked at. Anything else risks linking a library whose
# handler is not there, or worse, the other way round.
set(VITASURF_IMAGE_LIBS "")
if(EXISTS "${SYSROOT}/lib/pkgconfig/libwebp.pc")
    list(APPEND VITASURF_IMAGE_LIBS webp)
    # saving a WebP writes it as a PNG (vita/platform/vita_picture.c)
    set_source_files_properties(vita/platform/vita_picture.c PROPERTIES
        COMPILE_DEFINITIONS VITASURF_HAVE_WEBP)
    # Split out of libwebp in 1.3; older versions have no such library.
    if(EXISTS "${SYSROOT}/lib/libsharpyuv.a")
        list(APPEND VITASURF_IMAGE_LIBS sharpyuv)
    endif()
endif()
if(EXISTS "${SYSROOT}/lib/pkgconfig/libjxl.pc")
    list(APPEND VITASURF_IMAGE_LIBS jxl)
    if(EXISTS "${SYSROOT}/lib/libhwy.a")
        list(APPEND VITASURF_IMAGE_LIBS hwy)
    endif()
    # libjxl is C++; nothing else here is.
    list(APPEND VITASURF_IMAGE_LIBS stdc++)
endif()
# FreeType reads WOFF2 only when it was built against brotli
# (scripts/build-freetype-woff2.sh). Link brotli when that library is
# there, and say which kind of FreeType this build found, because a page
# whose icons are a WOFF2 ligature font draws the ligature names as words
# when they are missing and the fault is not obvious from the screen.
set(VITASURF_FONT_LIBS "")
if(EXISTS "${SYSROOT}/lib/libbrotlidec.a")
    list(APPEND VITASURF_FONT_LIBS brotlidec brotlicommon)
    message(STATUS "web fonts: WOFF, WOFF2 and TrueType")
else()
    message(STATUS "web fonts: WOFF and TrueType only, no brotli for WOFF2 "
                   "(run scripts/build-freetype-woff2.sh)")
endif()
if(VITASURF_IMAGE_LIBS)
    message(STATUS "extra image decoders: ${VITASURF_IMAGE_LIBS}")
else()
    message(STATUS "extra image decoders: none (png, jpeg, gif, bmp and svg only)")
endif()

target_link_libraries(${PROJECT_NAME}
    -Wl,--whole-archive
    ${NETSURF_LIB}
    ${SYSROOT}/lib/libnsfb.a
    -Wl,--no-whole-archive
    -Wl,--start-group
    css dom hubbub parserutils wapcaplet nsutils nsbmp nsgif svgtiny nspsl nslog utf8proc
    ${VITASURF_JS_LIBS}
    # libcurl pulls in zstd and, for HTTP/2, nghttp2
    # (scripts/build-curl-http2.sh); the mbedTLS package is built with
    # pthread mutexes.
    curl nghttp2 mbedtls mbedx509 mbedcrypto zstd expat
    # libvita2d (MIT) puts the page on screen through the GPU so that the
    # system IME dialog can draw over it.
    vita2d png jpeg freetype z bz2 pthread m
    # shapes Hindi, Bengali, Thai and the like (scripts/build-harfbuzz.sh)
    harfbuzz-small
    # Opus, Vorbis, VP8, VP9 and AV1 (scripts/build-av-codecs.sh)
    vitaopus vitavorbis vitavpx vitadav1d
    ${VITASURF_FONT_LIBS}
    ${VITASURF_IMAGE_LIBS}
    ${VITASURF_KUBRIDGE_LIBS}
    -Wl,--end-group
    SceGxm_stub
    SceDisplay_stub
    SceCtrl_stub
    SceTouch_stub
    SceAppUtil_stub
    ScePhotoExport_stub
    ScePower_stub
    SceSysmodule_stub
    ScePvf_stub
    SceNet_stub
    SceNetCtl_stub
    SceCommonDialog_stub
    SceIme_stub
    SceProcessmgr_stub
    SceSysmem_stub
    SceAppMgr_stub
    # the system clipboard (vita/platform/vita_clipboard.c)
    SceClipboard_stub
    # the hardware H.264, AAC and MP3 decoders and the sound output
    # (vita/media)
    SceVideodec_stub
    SceAudiodec_stub
    SceAudio_stub
)

# ---------------------------------------------------------------------------
# SELF and VPK
# ---------------------------------------------------------------------------
vita_create_self(eboot.bin ${PROJECT_NAME} UNSAFE)

# ---------------------------------------------------------------------------
# Kernel-side SVC bridge (vita/cdm/svc_bridge_kernel.c/.S): loaded at run
# time by the CDM test to answer the module's raw Linux syscalls without
# changing its code.  It registers its own SVC exception handler and reads
# its configuration through a private SVC.
# ---------------------------------------------------------------------------
add_executable(vitasurf_cdm_kernel
    vita/cdm/svc_bridge_kernel.c
    vita/cdm/svc_bridge_kernel.S)
set_target_properties(vitasurf_cdm_kernel PROPERTIES LINK_FLAGS "-nostdlib")
target_compile_options(vitasurf_cdm_kernel PRIVATE
    -O2 -Wall -Wextra -fno-builtin -fno-stack-protector
    -fno-optimize-sibling-calls)
target_link_libraries(vitasurf_cdm_kernel PRIVATE
    taihenModuleUtils_stub
    SceThreadmgrForDriver_stub
    SceProcEventForDriver_stub)
vita_create_self(vitasurf_cdm.skprx vitasurf_cdm_kernel
    CONFIG vita/cdm/svc_bridge_kernel.yml UNSAFE)


file(GLOB NETSURF_RESOURCE_FILES "${NETSURF_STAGE}/resources/*")
set(VPK_FILES)
list(APPEND VPK_FILES FILE "${CMAKE_CURRENT_BINARY_DIR}/vitasurf_cdm.skprx"
    vitasurf_cdm.skprx)
# Bundled DejaVu fonts (Bitstream Vera licence, see resources/fonts/LICENSE).
file(GLOB VITASURF_FONT_FILES "${CMAKE_SOURCE_DIR}/resources/fonts/*.ttf")
foreach(font ${VITASURF_FONT_FILES})
    get_filename_component(name "${font}" NAME)
    list(APPEND VPK_FILES FILE "${font}" "resources/fonts/${name}")
endforeach()
foreach(res ${NETSURF_RESOURCE_FILES})
    get_filename_component(name "${res}" NAME)
    list(APPEND VPK_FILES FILE "${res}" "resources/${name}")
endforeach()

vita_create_vpk(${PROJECT_NAME}.vpk ${VITA_TITLEID} eboot.bin
    VERSION ${VITA_VERSION}
    NAME    ${VITA_APP_NAME}
    FILE out/sce_sys/icon0.png                    sce_sys/icon0.png
    FILE out/sce_sys/pic0.png                     sce_sys/pic0.png
    FILE out/sce_sys/livearea/contents/bg.png     sce_sys/livearea/contents/bg.png
    FILE out/sce_sys/livearea/contents/startup.png sce_sys/livearea/contents/startup.png
    FILE sce_sys/livearea/contents/template.xml   sce_sys/livearea/contents/template.xml
    # VitaSurf resources override nothing in NetSurf's set; Choices and the
    # home page are ours, cacert.pem is the Mozilla CA bundle for phase 2.
    FILE resources/Choices                        resources/Choices
    FILE resources/vitasurf.html                  resources/vitasurf.html
    FILE resources/jstest.html                    resources/jstest.html
    FILE resources/anim-light.html                resources/anim-light.html
    FILE resources/anim-heavy.html                resources/anim-heavy.html
    FILE resources/anim-layout.html               resources/anim-layout.html
    FILE resources/cacert.pem                     resources/cacert.pem
    # Intl.NumberFormat's locale data, scripts/gen-intl-numbers.mjs
    FILE resources/intl.pak                       resources/intl.pak
    # ICU's word lists for lines of Thai, Lao, Burmese and Khmer (Unicode
    # License), scripts/gen-script-text.py
    FILE resources/breaks.pak                     resources/breaks.pak
    FILE resources/fonts/LICENSE-scripts          resources/fonts/LICENSE-scripts
    # Noto Color Emoji's pictures (SIL OFL 1.1), scripts/gen-emoji.py
    FILE resources/emoji.pak                      resources/emoji.pak
    FILE resources/fonts/LICENSE-emoji            resources/fonts/LICENSE-emoji
    # what scripts/build-av-codecs.sh and build-harfbuzz.sh link in
    FILE resources/LICENSES-libraries             resources/LICENSES-libraries
    ${VPK_FILES}
)
