# Tests

```
tests/harness/build.sh      build the harness, deps/netsurf/nsmonkey
tests/run.sh                the native tests, then every self-checking page
tests/run.sh native         the native tests alone
tests/run.sh PAGE...        just those pages, with what they print
```

The harness is NetSurf's monkey frontend with VitaSurf's JavaScript bindings,
prelude and media code, built for the machine it runs on. It draws nothing: it
reads commands on its standard input (`WINDOW NEW`, `WINDOW GO 0 URL`,
`WINDOW DRAG`, `WINDOW EXEC`, `QUIT`) and prints what the browser asks of its
window, and the page's console, on its standard output.
`tests/harness/build.sh` says which packages it needs; the first run also builds
NetSurf's libraries, QuickJS and WAMR for the machine into `out/native`.

Makefile.config in `vita/netsurf` builds the framebuffer frontend for the Vita
and nothing else; the harness has one of its own, `tests/harness/Makefile.config`.
Both are copied over `deps/netsurf/Makefile.config` by their build scripts.

What the harness is not: the Vita. It is 64-bit, its libraries are the
machine's (OpenSSL, libavcodec) but for mbedTLS's cryptography, version 3 as
vdpm's is (`scripts/build-mbedcrypto-native.sh`), and nothing in
`vita/surface`, `vita/input` or `vita/platform` is in it, but for what
`tests/harness/stubs.c` stands in for. `tests/surface` runs the surface by itself
over a stub SDK.

## Kinds of test

- `*.html` with `PASS` and `FAIL` lines: run by `tests/run.sh`. Many hold the
  answers Chrome gave (`WANT`); set it to `null` and the page prints its own.
  `tests/harness/expected.txt` names those that cannot pass in the harness.
- `tests/bench/*.html`: timings, printed on the console.
- `*-test.sh NSMONKEY`: a page driven by commands, or one from a server of its
  own; each says what it must print and exits so. `tests/run.sh commands` runs them.
- `*-server.py PORT`: a server with pages of its own to open, for what a file
  cannot show (headers, redirects, slow answers); each says how to run it.
- `paint/*.html`: the colours on top at points of the page, which
  `tests/paint/run.py` works out from what the harness is asked to fill.
- `run.sh` in `media`, `surface`, `net`, `linux`, `cdm`, `font`, `jit`: native tests of C code,
  under AddressSanitizer and as 32-bit ARM where those are installed.

## Environment

| Variable | |
|---|---|
| `VITASURF_ROOT` | what `app0:` is: the repository, for the Intl pack |
| `HOME` | `$HOME/ux0` is `ux0:` |
| `HARNESS_CACHE` | set, turns the fetch cache on |
| `VITASURF_HEAP_FREE_KB` | pretend the heap is that short |
| `VITASURF_WIN_SIZE` | the window's size, `960x544` for the Vita's |

`tests/harness/slow-clock.c`, preloaded, makes the harness take the paths a machine some times slower
takes, where the time budgets decide between them. A page that is quick or right here and not on the
Vita is worth a run with it at 6, and under valgrind, before it is looked for on hardware.
