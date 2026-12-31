#!/bin/sh
# A paint-only restyle through a :has() or a sibling selector draws again
# what took a new style, not the whole page, and a wide box only its own
# rows, a transformed one where its old and new transforms put it, and an
# absolutely positioned box laid out alone where it was and is, and in a
# large one only the boxes that changed (VitaSurf).
# Usage: tests/layout/restyle-redraw-area-test.sh path/to/nsmonkey
here=$(cd "$(dirname "$0")" && pwd)
bin=$(cd "$(dirname "${1:?usage: restyle-redraw-area-test.sh nsmonkey}")" && pwd)/$(basename "$1")
cd "$here/../../deps/netsurf" || exit 1
out=$({
	echo "WINDOW NEW"
	echo "WINDOW GO 0 file://$here/restyle-redraw-area.html"
	sleep 5
	echo QUIT
} | timeout 30 "$bin" --enable_javascript=1 2>&1)
# the area invalidated after each step, every piece of it that was asked
# for together: X Y WIDTH HEIGHT, or ALL
area() {
	echo "$out" | sed -n "/STEP $1\$/,/STEP/p" | awk '
		/INVALIDATE_AREA/ {
			if (/ALL/) { all = 1; next }
			for (i = 1; i < NF; i++) v[$i] = $(i + 1)
			x = v["X"] + 0; y = v["Y"] + 0
			r = x + v["WIDTH"]; b = y + v["HEIGHT"]
			if (!n++) { x0 = x; y0 = y; x1 = r; y1 = b }
			if (x < x0) x0 = x; if (y < y0) y0 = y
			if (r > x1) x1 = r; if (b > y1) y1 = b
		}
		END { if (all) print "ALL"
			else if (n) print x0, y0, x1 - x0, y1 - y0 }'
}
# want STEP X0 Y0 X1 Y1 [MAXH]: the area covers X0,Y0-X1,Y1, is not the
# whole page and, given MAXH, is no taller than that
want() {
	a=$(area "$1")
	case "$a" in *ALL*)
		echo "FAIL $1: the whole window drawn again"; return;;
	esac
	maxh=${6:-100000}
	set -- "$1" $a "$2" "$3" "$4" "$5"
	if [ $# -lt 9 ]; then echo "FAIL $1: nothing drawn again"; return; fi
	if [ "$2" -le "$6" ] && [ "$3" -le "$7" ] &&
	   [ $(($2 + $4)) -ge "$8" ] && [ $(($3 + $5)) -ge "$9" ] &&
	   [ "$5" -le "$maxh" ] &&
	   ! { [ "$3" -le 0 ] && [ "$5" -ge 1300 ]; }; then
		echo "PASS $1: drawn again $2,$3 $4x$5"
	else
		echo "FAIL $1: drawn again $2,$3 $4x$5, wanted to cover $6,$7-$8,$9 and not the whole page${maxh:+ (at most $maxh high)}"
	fi
}
# #card at 0,700 200x50; #a at 0,750 and #b at 0,1370, each 100x20
want has 0 700 200 750
want sibling 0 750 100 1390
# #bar at 20,1590 900x4
want bar 20 1590 920 1594 40
# #scaled at 20,1694 900x4, scaled along x to 180 and then 720
want scaled 20 1694 740 1698 40
# #turned at 300,1898 200x20, turned a quarter about its centre: 390,1808
# to 410,2008
want turned 300 1808 500 2008 260
# #inner at 100,2138 20x10, inside #outer (200x40, scaled 2 about its
# centre): drawn at 0,2118 40x20, inside 0,2118-400,2198
want inner 0 2118 40 2138 200
# #clock at 50,2400 200x30, absolutely positioned, its text changed: laid
# out alone and drawn again there, not the whole window
want clock 50 2400 250 2430 100
# and made 80 wide with new text: where it was is drawn again too
want shrunk 50 2400 250 2430 100
# a clock and a progress bar in a static row at the foot of an overlay
# of 700x390 at 0,2600 laid out alone: the row and the bar, not the
# overlay
want tick 0 2950 30 2990 60
want fill 70 2946 350 2950 60
