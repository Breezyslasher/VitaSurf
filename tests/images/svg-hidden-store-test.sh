#!/bin/sh
# A hidden <svg> that a page keeps its icons in is filled, changed and emptied
# after the page was drawn: the drawings that name what is in it change, and the
# page is not built again for them (VitaSurf).
# Usage: tests/images/svg-hidden-store-test.sh path/to/nsmonkey
here=$(cd "$(dirname "$0")" && pwd)
bin=$(cd "$(dirname "${1:?usage: svg-hidden-store-test.sh nsmonkey}")" && pwd)/$(basename "$1")
cd "$here/../../deps/netsurf" || exit 1
out=$({
	echo "WINDOW NEW"
	echo "WINDOW GO 0 file://$here/svg-hidden-store.html"
	sleep 4
	echo "WINDOW REDRAW 0"
	sleep 1
	echo QUIT
} | VITASURF_PLOT_STYLE=1 timeout 30 "$bin" --enable_javascript=1 2>&1)
echo "$out" | grep -q 'svg-hidden-store: changed' || { echo "FAIL the page did not run"; exit 1; }
last=$(echo "$out" | awk '/REDRAW WIN.*START/{buf=""} {buf=buf $0 "\n"} END{printf "%s", buf}')
fails=0
# where a path starts across the page, and its fill (BGR; none where nothing is)
check() {
	got=$(echo "$last" | awk -v x="$2" '/PLOT STYLE/{f=substr($4,3)}
		/PATHDATA/{if(int($4/20)*20==x){print f;exit}}')
	if [ "$got" = "$3" ]; then echo "PASS $1"; else
		echo "FAIL $1: got '$got' want '$3'"; fails=1; fi
}
check "an icon put in" 0 332211
check "an icon's part given another colour" 20 665544
check "an icon taken out" 40 ""
check "a gradient put in" 60 0000ff
check "a gradient put in that a rule names" 80 00ff00
check "a drawing of its own" 100 0c0b0a
if echo "$out" | grep -q "layout rebuilt"; then
	echo "FAIL the page was built again"; fails=1
else
	echo "PASS the page was not built again"
fi
exit $fails
