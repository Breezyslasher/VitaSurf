#!/bin/sh
# QuickJS by itself, on the build machine (VitaSurf).
# Usage: tests/js/run.sh
here=$(cd "$(dirname "$0")" && pwd)
js="$here/../../deps/libquickjs"
out=$(mktemp -d) || exit 1
trap 'rm -rf "${out:?}"' EXIT
for f in quickjs libregexp libunicode dtoa; do
	${CC:-gcc} -O1 -w -D_GNU_SOURCE ${CFLAGS} -c "$js/$f.c" \
		-o "$out/$f.o" &
done
${CC:-gcc} -O1 -Wall -I"$js" ${CFLAGS} -c "$here/stop-test.c" \
	-o "$out/stop.o" || exit 1
wait
${CC:-gcc} ${CFLAGS} "$out"/*.o -o "$out/stop-test" -lm -lpthread || exit 1
timeout 60 "$out/stop-test"
