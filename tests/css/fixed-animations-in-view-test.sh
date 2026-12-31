#!/bin/sh
# A page that fixes what holds it, for a dialog, does not animate what is out
# of the window in it (VitaSurf): the log counts the elements of each frame.
# Usage: fixed-animations-in-view-test.sh path/to/nsmonkey
bin=$(cd "$(dirname "${1:?usage: fixed-animations-in-view-test.sh nsmonkey}")" && pwd)/$(basename "$1")
here=$(cd "$(dirname "$0")" && pwd)
out=$(mktemp)
trap 'rm -f "${out:?}"' EXIT
cd "$here/../../deps/netsurf" || exit 1
{ echo "WINDOW NEW file://$here/fixed-animations-in-view.html"
	sleep 12
	echo QUIT; } |
	VITASURF_WIN_SIZE=960x544 timeout 60 "$bin" --enable_javascript=1 \
	> "$out" 2>&1
bad=0
# the last count is of a time when the page had long been scrolled
line=$(grep -a 'anim: .* elements a frame' "$out" | tail -1)
each=$(echo "$line" | sed 's/.*), \([0-9]*\) elements a frame.*/\1/')
if ! grep -qa 'console: PASS scrolled to 4000' "$out"; then
	echo "FAIL the page is scrolled"; bad=1
fi
# those out of view have one frame a second
if [ "${each:-0}" -ge 2 ] && [ "$each" -le 3 ]; then
	echo "PASS a frame is of the two in the window"
else
	echo "FAIL a frame is of the two in the window: $line"; bad=1
fi
exit $bad
