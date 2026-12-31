#!/bin/sh
# measured-twice.html with a clock that makes one layout of it cost more than
# a script may spend on layouts for its reads: the first few are made all the
# same, and a loop of them is still stopped.
# Usage: tests/dom/measured-twice-test.sh [NSMONKEY]
root=$(cd "$(dirname "$0")/../.." && pwd)
ns="${1:-$root/deps/netsurf/nsmonkey}"
tmp=$(mktemp -d) || exit 1
trap 'rm -rf "${tmp:?}"' EXIT
cc -shared -fPIC -O2 -o "$tmp/slow.so" "$root/tests/harness/slow-clock.c" -ldl || exit 1
out=$(cd "$root/deps/netsurf" && {
	echo "WINDOW NEW file://$root/tests/dom/measured-twice.html"
	i=0
	while [ $i -lt 25 ] && ! grep -q LAYOUTS "$tmp/out" 2> /dev/null; do
		sleep 1; i=$((i + 1))
	done
	echo QUIT
} | HOME="$tmp" SLOW="${SLOW:-60}" LD_PRELOAD="$tmp/slow.so" VITASURF_ROOT="$root" \
	timeout 40 "$ns" --enable_javascript=1 > "$tmp/out" 2>&1
	grep -ao "PASS.*\|FAIL.*\|LAYOUTS.*" "$tmp/out")
echo "$out"
n=$(echo "$out" | sed -n 's/^LAYOUTS //p')
case "$out" in *PASS*) ;; *) exit 1 ;; esac
[ "${n:-99}" -lt 20 ] || { echo "FAIL a loop laid the page out $n times"; exit 1; }
