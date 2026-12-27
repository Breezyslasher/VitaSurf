<p align="center">
  <img src="docs/images/logo.png" width="480" alt="VitaSurf">
</p>

# VitaSurf

A web browser for the PlayStation Vita, ported from
[NetSurf](https://www.netsurf-browser.org/). It runs JavaScript-heavy sites
and web apps at 960x544, used with the buttons and the touch screen.

VitaSurf is in **alpha**: expect some sites to render wrongly, load slowly or
crash the browser.

[Download](https://github.com/Breezyslasher/VitaSurf/releases) |
[Install](#install) | [Controls](#controls) | [Building](#building)

## Install

You need a PS Vita that can run homebrew (HENkaku or Ensō) and has
[VitaShell](https://github.com/TheOfficialFloW/VitaShell). In the console's
settings, under HENkaku Settings, turn on **Enable Unsafe Homebrew**: the
browser needs it.

1. Download the `.vpk` of the newest release from the
   [releases page](https://github.com/Breezyslasher/VitaSurf/releases).
   Releases are marked as pre-releases while the project is in alpha.
2. Copy it to the console over USB or FTP.
3. Open it in VitaShell and confirm the installation.

A release can be some way behind the source.

## Controls

| Input | Action |
|---|---|
| D-pad | Move focus between links and form fields |
| Cross (Circle on Japanese consoles) | Activate the focused element, or click at the pointer |
| Circle (Cross on Japanese consoles) | Stop loading, drop focus, close the keyboard |
| Left stick | Scroll |
| Right stick | Move the pointer |
| L / R | Back / forward |
| Triangle | Enter a web address or search terms |
| Square | Reload |
| Select | Toggle pointer mode |
| Start | Menu: bookmarks, history, downloads, windows, files, zoom and settings |
| Front touch | Tap to click, drag to scroll, pinch to zoom, hold text to select and copy it, hold a link or an image for what to do with it |
| Select + Start | Quit |

## Features

**Browsing**

- Touch and button controls, with pinch zoom and large menus.
- Several windows, bookmarks, history, downloads and a file browser.
- Page zoom, dark mode for sites that offer it, and saving images to the
  Photos app.
- Ad and tracker blocking, which can be switched off in Settings.

**Web platform**

- HTTP and HTTPS through libcurl and mbedTLS, with HTTP/2 and a bundled CA
  file.
- JavaScript on quickjs-ng with hand-written DOM bindings: fetch and
  XMLHttpRequest, WebSocket, Workers, iframes, shadow DOM, native Intl,
  `crypto.subtle`, and WebAssembly on WAMR's interpreter.
- CSS flexbox, grid, custom properties, transforms, filters, gradients,
  animations, `@container`, `@layer`, `:has()` and web fonts.
- MathML, and Hindi, Bengali, Thai, Chinese, Japanese and Korean text.
- Audio and video through the console's own decoders (MP4, MP3, AAC, WAV),
  including Media Source Extensions, and WebM and Ogg (VP8, VP9, Opus,
  Vorbis) on the processor.

**Known limits**

- Scripts are interpreted, so script-heavy pages are slow. An experimental
  JIT can be switched on in Settings; it helps scripts that work mostly on
  numbers.
- DRM-protected video does not play.
- Some large news and shop sites are slow or do not finish loading.

Load times measured against Sony's own browser are in
[docs/benchmarks.md](docs/benchmarks.md).

## Cloudflare checks

Sites behind Cloudflare's browser check can be handed to a
[FlareSolverr](https://github.com/FlareSolverr/FlareSolverr) server on your
network: put its URL (for example `http://192.168.1.20:8191/v1`) in
`ux0:data/VitaSurf/flaresolverr`. Without it, a check that does not pass
asks you to retry or go back.

## Reporting a problem

[Open an issue](https://github.com/Breezyslasher/VitaSurf/issues) with what
you did, what you expected and the log, `ux0:data/VitaSurf/log.txt`. The logs
of the two runs before it are kept beside it. A log lists the addresses you
visited, so read it before you attach it.

With the [kubridge](https://github.com/bythos14/kubridge) plugin installed, a
crash is also recorded in `ux0:data/VitaSurf/crash.txt`. The browser runs
without it.

## Building

Requires [VitaSDK](https://vitasdk.org/) with `VITASDK` set, plus `make`,
`pkg-config`, `perl`, `gperf`, `flex`, `bison`, `cmake`, `rsvg-convert` (librsvg,
for the icons in `assets/`), `pngquant` and host zlib and
libpng development packages. `.github/workflows/build.yml` is the reference.

    vdpm zlib bzip2 libpng libjpeg-turbo freetype zstd mbedtls curl-mbedtls expat libvita2d libwebp
    git submodule update --init --recursive
    for s in freetype-woff2 harfbuzz av-codecs libjpeg-simd curl-http2 quickjs wamr \
             deps netsurf; do
        ./scripts/build-$s.sh
    done
    cmake -B build -DCMAKE_TOOLCHAIN_FILE=$VITASDK/share/vita.toolchain.cmake
    cmake --build build

The result is `build/VitaSurf.vpk`. `VITASURF_DEBUG=1` for
`build-netsurf.sh` with `-DVITASURF_DEBUG=ON` for CMake gives verbose
logging; `VITASURF_NATIVE=1` builds the libraries for the host into
`out/native` to test the scripts.

## Debugging on the device

The log is `ux0:data/VitaSurf/log.txt`. Empty files in `ux0:data/VitaSurf/`
switch on extras: `verbose` for NetSurf's verbose logging, `dumplayout` to
log the first boxes of each page.

## Layout

    CMakeLists.txt        final link, SELF creation, VPK packaging
    scripts/              dependency, NetSurf and patch scripts
    deps/                 NetSurf and its libraries as git submodules
    patches/              every change to upstream code
    vita/surface/         libnsfb surface: display and input polling
    vita/input/           focus, scrolling, buttons, IME
    vita/platform/        paths, logging, networking, heap, entry point
    vita/js/              QuickJS bindings and the JavaScript prelude
    vita/vproc/           virtual filesystem behind the Linux file calls
    vita/netsurf/         NetSurf Makefile.config for the Vita
    resources/            default Choices, home page, CA bundle, fonts
    sce_sys/              LiveArea assets

## License

GPLv2, like NetSurf: see [LICENSE](LICENSE). Every change to upstream code is
a patch in `patches/`, and `CLAUDE.md` holds the development plan and the
platform notes every change has to respect.
