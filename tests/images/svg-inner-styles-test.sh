#!/bin/sh
# The page's rules, and later changes, style what is inside an <svg>
# (VitaSurf). Usage: tests/images/svg-inner-styles-test.sh path/to/nsmonkey
here=$(cd "$(dirname "$0")" && pwd)
bin=$(cd "$(dirname "${1:?usage: svg-inner-styles-test.sh nsmonkey}")" && pwd)/$(basename "$1")
cd "$here/../../deps/netsurf" || exit 1
out=$({
	echo "WINDOW NEW"
	echo "WINDOW GO 0 file://$here/svg-inner-styles.html"
	sleep 4
	echo "WINDOW REDRAW 0"
	sleep 1
	echo QUIT
} | VITASURF_PLOT_STYLE=1 timeout 30 "$bin" --enable_javascript=1 2>&1)
echo "$out" | grep -q 'svg-inner-styles: changed' || { echo "FAIL the page did not run"; exit 1; }
last=$(echo "$out" | awk '/REDRAW WIN.*START/{buf=""} {buf=buf $0 "\n"} END{printf "%s", buf}')
fails=0
# the path's name, its fill and stroke (BGR; - for none)
check() {
	got=$(echo "$last" | awk -v n="$1" '/PLOT STYLE/{f=($6>0?substr($4,3):"-")" "($10>0?substr($8,3):"-")}
		/PATHDATA/{split($0,a," L ");split(a[2],b," ");split(a[3],c," ");
		if(int(c[2]-b[2]+90.5)==n&&int(c[1]-b[1]+1.5)==n){print f;exit}}')
	if [ "$got" = "$2 $3" ]; then echo "PASS path $1"; else
		echo "FAIL path $1: got '$got' want '$2 $3'"; fails=1; fi
}
check 1 0000ff -
check 2 - ff0000
check 3 0c0b0a -
[ -z "$(echo "$last" | grep "L 4.0 4.0")" ] && echo "PASS path 4 is not displayed" || { echo "FAIL path 4 is drawn"; fails=1; }
check 5 060504 -
check 6 00ff00 -
check 7 0f0e0d -
check 8 030201 -
check 9 131211 -
check 10 030201 -
check 11 030201 161514
exit $fails
