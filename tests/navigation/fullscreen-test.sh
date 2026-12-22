#!/bin/sh
# An element shown full screen from a tap (VitaSurf): fullscreen.html, every
# answer of which is Chrome's.
# Usage: tests/navigation/fullscreen-test.sh path/to/nsmonkey
bin=$(cd "$(dirname "${1:?usage: fullscreen-test.sh nsmonkey}")" && pwd)/$(basename "$1")
here=$(cd "$(dirname "$0")" && pwd)
cd "$here/../../deps/netsurf" || exit 1
out=$({ echo "WINDOW NEW file://$here/fullscreen.html"; sleep 2
	echo "WINDOW CLICK WIN 0 X 30 Y 30 BUTTON LEFT KIND SINGLE"; sleep 2
	echo QUIT; } | VITASURF_WIN_SIZE=960x544 timeout 30 "$bin" \
	--enable_javascript=1 2>&1 | grep -a 'PASS\|FAIL\|console: done' |
	sed 's/^.*console: //')
echo "$out"
case "$out" in
*FAIL*) exit 1 ;;
*done*) exit 0 ;;
*)	echo "FAIL it did not finish"; exit 1 ;;
esac
