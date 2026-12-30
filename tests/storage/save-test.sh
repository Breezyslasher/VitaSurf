#!/bin/sh
# What a page saves is there for the page after it and for the browser's next
# run, however soon it is left: a compile thread writes it (save.html).
# Usage: save-test.sh path/to/nsmonkey
bin=$(cd "$(dirname "${1:?usage: save-test.sh nsmonkey}")" && pwd)/$(basename "$1")
here=$(cd "$(dirname "$0")" && pwd)
home=$(mktemp -d)
mkdir -p "$home/ux0/data/VitaSurf/storage"
trap 'rm -rf "$home"' EXIT
cd "$here/../../deps/netsurf" || exit 1
run() {
	{ echo "WINDOW NEW"; for step in "$@"; do
		echo "WINDOW GO 0 file://$here/save.html?$step"; sleep 1.5
	done; echo QUIT; } | HOME="$home" timeout 40 "$bin" \
		--enable_javascript=1 2>&1 | tee -a "$home/log" |
		sed -n 's/.*console: \(PASS\|FAIL\)/\1/p'
}
out=$(run write read1 more; run read2 write; run read1)
echo "$out"
grep -q 'by a compile thread, and failed' "$home/log" && echo "FAIL a write"
[ "$(echo "$out" | grep -c ^PASS)" = 3 ] && ! echo "$out" | grep -q ^FAIL
