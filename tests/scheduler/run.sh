#!/bin/sh
# The framebuffer frontend's scheduler (VitaSurf), natively under the
# sanitizers; see schedule-test.c.
here=$(cd "$(dirname "$0")" && pwd)
out=$(mktemp)
trap 'rm -f "${out:?}"' EXIT
cd "$here/../../deps/netsurf" || exit 1
${CC:-gcc} -std=c99 -D_DEFAULT_SOURCE -D__vita__ -g \
	-fsanitize=address,undefined -fno-sanitize-recover=undefined \
	-I. -Iinclude -Ifrontends -I../../out/native/include -o "$out" \
	"$here/schedule-test.c" frontends/framebuffer/schedule.c && "$out"
