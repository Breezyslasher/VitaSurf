#!/bin/sh
# QuickJS's machine code against its interpreter (VitaSurf): each script here
# has to print the same with it off, on, and on for everything. For 32-bit
# ARM, so it needs arm-linux-gnueabihf-gcc and qemu-arm, or says it skipped.
# Usage: tests/jit/run.sh [SCRIPT...]
here=$(cd "$(dirname "$0")" && pwd)
js="$here/../../deps/libquickjs"
if ! command -v arm-linux-gnueabihf-gcc > /dev/null ||
   ! command -v qemu-arm > /dev/null; then
	echo "== machine code: skipped, no cross compiler or qemu-arm"
	exit 0
fi
out=$(mktemp -d) || exit 1
trap 'rm -rf "${out:?}"' EXIT
for f in quickjs libregexp libunicode dtoa; do
	arm-linux-gnueabihf-gcc -mcpu=cortex-a9 -mfpu=neon -marm -O2 -w \
		-D_GNU_SOURCE ${JIT_FLAGS} -c "$js/$f.c" -o "$out/$f.o" &
done
arm-linux-gnueabihf-gcc -mcpu=cortex-a9 -mfpu=neon -marm -O2 -Wall -I"$js" \
	-c "$here/jit-test.c" -o "$out/test.o" || exit 1
wait
arm-linux-gnueabihf-gcc -static "$out"/*.o -o "$out/jit-test" -lm -lpthread ||
	exit 1
[ $# -gt 0 ] || set -- "$here"/*.js
bad=0
for s in "$@"; do
	n=$(basename "$s")
	for t in 0 2 60 3; do
		# the last with room for so little that it goes again and again
		[ $t = 3 ] && room=65536 || room=786432
		JIT_ROOM=$room MALLOC_PERTURB_=165 qemu-arm -cpu cortex-a9 "$out/jit-test" \
			$t "$s" > "$out/$t.txt" 2> "$out/$t.err"
		echo "status $?" >> "$out/$t.txt"
		[ -z "$VERBOSE" ] || cat "$out/$t.err"
	done
	for t in 2 60 3; do
		if cmp -s "$out/0.txt" "$out/$t.txt"; then
			echo "PASS $n, compiled after $t"
		else
			echo "FAIL $n, compiled after $t"
			diff "$out/0.txt" "$out/$t.txt" | cut -c1-300 | head -8
			bad=1
		fi
	done
done
exit $bad
