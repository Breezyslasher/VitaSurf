#!/bin/sh
# Tap a link under a hidden overlay (VitaSurf).
# Usage: tests/layout/hidden-overlay-hit-test.sh path/to/nsmonkey
here=$(cd "$(dirname "$0")" && pwd)
bin=$(cd "$(dirname "${1:?usage: hidden-overlay-hit-test.sh nsmonkey}")" && pwd)/$(basename "$1")
cd "$here/../../deps/netsurf" || exit 1
out=$({
	echo "WINDOW NEW"
	echo "WINDOW GO 0 file://$here/hidden-overlay-hit.html"
	sleep 3
	echo "WINDOW DRAG WIN 0 DOWN X 60 Y 40 TOUCH"
	echo "WINDOW DRAG WIN 0 CLICK X 60 Y 40 TOUCH"
	sleep 2
	echo QUIT
} | timeout 30 "$bin" --enable_javascript=1 2>&1)
echo "$out" | grep -oE 'hidden-overlay-hit: .*'
echo "$out" | grep -q 'hidden-overlay-hit: TAP' || echo "FAIL the tap did not reach the link"
