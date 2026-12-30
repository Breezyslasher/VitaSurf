# CLAUDE.md

This file is read at the start of every session, so it holds rules and an
index, not history. What was found, changed and measured goes in the commit
message and, where a later change needs to know it, in the note for its topic
under `docs/notes/`. Read the note before working on a topic. Keep this file
under 20 KB.

## Project

VitaSurf is a PS Vita port of the NetSurf web browser. It uses NetSurf's framebuffer frontend with a Vita-specific libnsfb surface, and QuickJS (quickjs-ng) with bindings and a JavaScript prelude of its own.

Goal: usable browsing of as many websites as possible, including script-heavy sites and web apps, at 960x544 with buttons and touch, with every page loaded and usable in under 20 seconds on real hardware. A site that does not work, or takes longer, is a bug to fix by making the browser faster or more correct, never by tailoring it to that site.

License: NetSurf is GPLv2, so this project is GPLv2. Every added library must be GPLv2-compatible (QuickJS is MIT, which is fine).

## Notes by topic (`docs/notes/`)

| Note | Read it before touching |
|---|---|
| `platform.md` | clocks, the heap and its checks, file buffering, Linux file calls (`vita/vproc`) |
| `quickjs.md` | the engine: interpreter fast paths, lazy functions, test262, newer features |
| `compiler.md` | the parser and bytecode passes, regular expressions, strings, shapes |
| `parser-and-scripts.md` | HTML parsing, `document.write`, script elements, timers, compile threads, the main loop, bodies and messages |
| `navigation.md` | page lifetime, freezing, script realms, link targets, windows, Content-Security-Policy, runtimes and their frees |
| `network.md` | curl, HTTP/2 slots, the network thread, DNS, cookies, user agent, request headers, viewport |
| `storage-and-caches.md` | localStorage, the Cache API, the fetch and content caches |
| `dom.md` | hidden natives, interface objects, nodes, collections, selectors in C, window objects, URL, geometry |
| `forms-and-editing.md` | form controls, named access, input types, contenteditable |
| `shadow-dom.md` | shadow trees and their style sheets |
| `css.md` | libcss values and gaps, inline styles, computed style, selection |
| `animation.md` | transitions, CSS animations, Web Animations, their frames |
| `layout.md` | tables, containment, flex, grid, block margins, baselines, units, MathML |
| `rendering.md` | scrollbars, shadows, borders, redraw areas, building and restyling in place |
| `images.md` | decoding, SVG's DOM and drawing, canvas, blob: addresses, lazy and responsive images |
| `fonts.md` | web fonts, FreeType, icon ligatures |
| `media.md` | video, audio, Media Source, Web Audio, Clear Key |
| `cdm.md` | the content decryption module test and fetcher |
| `intl.md` | Intl units, the data pack and its generators |
| `webassembly.md` | WAMR |
| `input.md` | DOM input events, touch, the Start menu, Settings, saved images, Cloudflare checks |
| `site-test.md` | the site test, and seeing a page drawn in the harness |

## Platform constraints

- CPU: 32-bit ARMv7 (Cortex-A9, NEON, no divide instruction). Toolchain prefix `arm-vita-eabi-`; the compiler defines `__vita__`.
- Memory is the main constraint. Treat any unbounded cache or buffer as a bug: everything a page or server can size needs a cap.
- JavaScript is interpreted unless the user turns the experimental JIT on in Settings, so it gets faster by doing less work (`quickjs.md`).
- Screen: 960x544. Front touch reports 1920x1088, so divide by 2.
- `app0:` is read-only. All writable data goes under `ux0:data/VitaSurf/`.
- Open a file of any size with `vita_fopen_buffered`, or give it a buffer with `setvbuf` before the first call: each request to the card costs about a quarter of a millisecond.

## Vita gotchas

- `size_t` is 32 bits. Check a multiplication of page-, file- or server-given sizes before allocating; the 64-bit harness cannot see one wrap. `tests/media/run.sh` runs its test as 32-bit ARM too.
- `time_t` is 32 bits, ending in 2038: clamp a time worked out from a server's or page's duration.
- Never use `%zu` or 64-bit format specifiers: they print garbage. Use `%d` or `%u` with casts.
- ARMv7 needs stricter alignment than x86, and the Vita build has `-Werror=cast-align`. Prefer two `uint32_t` to one `uint64_t` in a struct reached by a cast.
- The framebuffer frontend is compiled with `-Dnsframebuffer -Dsmall`, so no variable in NetSurf code may be named `small`.
- The Vita's GCC is newer than most hosts': a string that fills a `char` array with no room for its NUL is an error.
- TITLE_ID is `VSRF00001`: 4 uppercase letters and 5 digits, or installation fails at 95-97%.
- IME is fragile. Call `sceCommonDialogSetConfigParam()` before showing dialogs, keep IME buffers static, and regression-test IME changes on hardware.
- Suspend drops network connections: fail in-flight fetches cleanly and allow retry.
- Vita3K can pass things that fail on hardware. Hardware results are the source of truth.

## Repository layout

```
CMakeLists.txt   final link, SELF creation, VPK packaging; the prelude's parts
scripts/         builds, patch tools, generators
deps/            git submodules (NetSurf and its libraries, QuickJS, WAMR)
patches/         every change to upstream code, as NNNN-<submodule>-<name>.patch
vita/surface     the libnsfb surface: screen, GPU video, touch sampling
vita/input       buttons, touch gestures, IME, menus, settings, site test
vita/platform    SceNet, DNS, memory, paths, logging, blocklist
vita/js          QuickJS bindings (qjs.c) and the prelude (prelude.js, nodes.js, units)
vita/media       demuxers, codecs, player, Media Source, Web Audio
vita/cdm         content decryption module loader and fetcher
vita/vproc       virtual filesystem behind the Linux file calls
resources/       NetSurf resources, cacert.pem, Choices, font, Intl pack
tests/           test pages, servers and native tests; tests/harness builds nsmonkey
docs/            benchmarks (newest run first; older in benchmarks-history.md) and the notes above
```

## Build

- Requires VITASDK with `$VITASDK` set and the vdpm packages that `scripts/build-deps.sh` lists. CI (`.github/workflows/build.yml`) is the reference for the order:

```
./scripts/build-freetype-woff2.sh   # vdpm's FreeType refuses WOFF2
./scripts/build-harfbuzz.sh         # shapes Hindi, Bengali, Thai
./scripts/build-av-codecs.sh        # Opus, Vorbis, VP8, VP9, AV1
./scripts/build-libjpeg-simd.sh     # vdpm's libjpeg has no NEON
./scripts/build-curl-http2.sh       # vdpm's curl has no HTTP/2
./scripts/build-quickjs.sh
./scripts/build-wamr.sh
./scripts/build-deps.sh
./scripts/build-netsurf.sh
cmake -B build -DCMAKE_TOOLCHAIN_FILE=$VITASDK/share/vita.toolchain.cmake
cmake --build build
```

- NetSurf and its libraries use NetSurf's make-based `buildsystem`, not CMake; CMake only links and packages. Vita settings for NetSurf go in `vita/netsurf/Makefile.config`, never in NetSurf's Makefiles.
- A new prelude part or unit is listed in `CMakeLists.txt`; a new unit also needs a row in `lazy.js` and a slot in `HEAP_TEMPLATES` (`qjs.c`).

## Test

- `tests/harness/build.sh` builds `deps/netsurf/nsmonkey`, NetSurf's monkey frontend with VitaSurf's bindings, for the build machine. `tests/run.sh` runs the self-checking pages and the native tests with it; `tests/run.sh PAGE...` runs just those pages. See `tests/README.md`.
- A test page prints `PASS` or `FAIL` lines on the console. Where a browser's behaviour is the point, its expected values are Chrome's, taken from Chrome and not from memory.
- A fix comes with a page or native test that the build before fails.
- For memory errors, run under valgrind or AddressSanitizer. For a race, ThreadSanitizer.

## Working rules

- NetSurf code is C99. Match NetSurf's style inside its tree and write Vita glue code in C.
- Keep upstream changes minimal. The submodules' working trees are deliberately dirty: record each change with `scripts/make-patch.sh <submodule> <number> <name>`, and never commit a submodule.
- Put all translation of paths to `app0:` and `ux0:` in `vita/platform/`.
- Never let curl look a name up: `vita_resolve` does it and hands curl the address (`CURLOPT_RESOLVE`).
- Do not add threads without a measured need, and set their stack sizes explicitly. What another thread may still read must outlive the object it came from.
- The prelude is one function's scope: two top-level functions of one name replace each other silently. Natives are `NV.__vita*` (`scripts/check-natives.py`). Nothing of the browser's own may be visible to a page, and logging must not run page code.
- What the prelude does costs every frame's realm: measure an addition, and make a rarely used API a unit.
- Every switch is a flag in `enum vita_flag` and a row in `vita/input/vita_settings.c`, never a file the user must make by hand.
- Cross and Circle mean confirm and cancel: code uses `VITA_KEY_CONFIRM` and `VITA_KEY_CANCEL`, and shown text `VITA_CONFIRM_NAME` and `VITA_CANCEL_NAME`, since some consoles swap them.
- Do not claim to be another browser to a site unless the user switched it on, and do not work around a site's or a module's protection.
- Log to `ux0:data/VitaSurf/log.txt`. Keep logging cheap; no cookie, header or body values.
- When reporting that something works, say whether it was tested natively, on Vita3K or on real hardware.
- Commit messages: short, imperative mood.

## Default controls

| Input | Action |
|---|---|
| D-pad | Move focus between links and form fields, scrolling a box around one into view |
| Left stick | Scroll (the box around the focused element, else the one under the pointer or the screen's centre, first) |
| Cross | Activate focused element; in pointer mode press at the pointer, held to drag with the right stick |
| Circle | Close dialog or menu |
| L / R | Back (at its start, out of a window a page opened) / forward |
| Triangle | Open URL bar (IME) |
| Square | Reload |
| Select | Toggle pointer mode (right stick moves a pointer) |
| Start | Menu: bookmarks, history, windows (a private one too), settings |
| Front touch | Tap to click, drag to scroll with a fling, hold on text to select and copy it, on a link or an image for what to do with it, or for the page's own context menu, pinch to zoom, or drag a slider the page lets a finger move |

## Phases

Phases 1 to 7 (boot, networking, input, JavaScript, persistence, QuickJS, polish) are done; each had to work on real hardware before the next. Next, after the load-time goal: WebGL 1, which is OpenGL ES 2.0 and so within the GPU. It needs a runtime shader compiler (`libshacccg.suprx`, which users extract from their own console, or vitaGL's translator), and a WebGL canvas must reach the screen without a GPU readback every frame. WebGL 2 is beyond this GPU.

## CI and releases

- GitHub Actions: the VPK is built in the `vitasdk/vitasdk` Docker image on every push and attached to tagged releases; a second job builds the harness and runs the tests.
- Release notes: no emojis or icons anywhere, including headers, tables, and bullets.
