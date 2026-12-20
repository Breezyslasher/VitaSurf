#!/bin/sh
# A paint-only restyle through a :has() or a sibling selector draws again
# what took a new style, not the whole page (VitaSurf).
# Usage: tests/layout/restyle-redraw-area-test.sh path/to/nsmonkey
here=$(cd "$(dirname "$0")" && pwd)
bin=$(cd "$(dirname "${1:?usage: restyle-redraw-area-test.sh nsmonkey}")" && pwd)/$(basename "$1")
cd "$here/../../deps/netsurf" || exit 1
out=$({
	echo "WINDOW NEW"
	echo "WINDOW GO 0 file://$here/restyle-redraw-area.html"
	sleep 3
	echo QUIT
} | timeout 30 "$bin" --enable_javascript=1 2>&1)
# the area invalidated after each step: X Y WIDTH HEIGHT
area() {
	echo "$out" | sed -n "/STEP $1/,/STEP/p" |
		grep -m1 'INVALIDATE_AREA' | sed -E 's/.* X (-?[0-9]+) Y (-?[0-9]+) WIDTH ([0-9]+) HEIGHT ([0-9]+).*/\1 \2 \3 \4/'
}
want() {
	a=$(area "$1")
	set -- "$1" $a "$2" "$3" "$4" "$5"
	if [ $# -lt 9 ]; then echo "FAIL $1: nothing drawn again"; return; fi
	if [ "$2" -le "$6" ] && [ "$3" -le "$7" ] &&
	   [ $(($2 + $4)) -ge "$8" ] && [ $(($3 + $5)) -ge "$9" ] &&
	   ! { [ "$3" -le 0 ] && [ "$5" -ge 1300 ]; }; then
		echo "PASS $1: drawn again $2,$3 $4x$5"
	else
		echo "FAIL $1: drawn again $2,$3 $4x$5, wanted to cover $6,$7-$8,$9 and not the whole page"
	fi
}
# #card at 0,700 200x50; #a at 0,750 and #b at 0,1370, each 100x20
want has 0 700 200 750
want sibling 0 750 100 1390
