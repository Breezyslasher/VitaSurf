#!/bin/sh
# Build and run fbtk-test.c. Needs the harness built once (out/native and the
# monkey frontend's generated headers). Usage: tests/input/fbtk-test.sh
set -e
cd "$(dirname "$0")/../.."
fb=deps/netsurf/frontends/framebuffer
out=$(mktemp -d)
trap 'rm -rf "$out"' EXIT
# a surface puts itself on libnsfb's list as the program starts, so nothing
# asks the linker for the one wanted
(cd "$out" && ar x "$OLDPWD/out/native/lib/libnsfb.a" src_surface_ram.o)
# a variable nothing was put in holds a pattern (GCC 12 and later)
fill=-ftrivial-auto-var-init=pattern
gcc $fill -E -x c /dev/null -o /dev/null 2>/dev/null || fill=
gcc -g -w $fill -fsanitize=address -std=gnu99 -Dnsframebuffer -Iout/native/include \
	-Ideps/netsurf -Ideps/netsurf/include -Ideps/netsurf/frontends \
	-Ideps/netsurf/build/Linux-monkey tests/input/fbtk-test.c \
	$fb/fbtk/event.c $fb/fbtk/fbtk.c $fb/fbtk/text.c $fb/fbtk/window.c \
	$fb/fbtk/fill.c $fb/fbtk/user.c "$out/src_surface_ram.o" \
	out/native/lib/libnsfb.a -o "$out/t"
"$out/t"
