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
timeout 60 "$out/stop-test" || exit 1

# the scripts of oom-test, some 300 to 3000 runs each, with a checker of memory
san="-O1 -g -w -fsanitize=address"
for f in quickjs libregexp libunicode dtoa; do
	${CC:-gcc} $san -D_GNU_SOURCE ${CFLAGS} -c "$js/$f.c" \
		-o "$out/$f.o" &
done
wait
${CC:-gcc} $san -I"$js" ${CFLAGS} "$here/oom-test.c" "$out/quickjs.o" \
	"$out/libregexp.o" "$out/libunicode.o" "$out/dtoa.o" \
	-o "$out/oom-test" -lm -lpthread || exit 1
for part in "0 2" "3 3" "4 6" "7 10"; do
	(timeout 600 "$out/oom-test" $part || echo "FAIL oom-test $part") \
		> "$out/oom${part%% *}.txt" 2>&1 &
done
wait
cat "$out"/oom*.txt
! grep -q "FAIL\|ERROR" "$out"/oom*.txt
