#!/bin/sh
# A clamped block laid out narrow and then wide draws no ellipsis
# (VitaSurf). Usage: tests/layout/line-clamp-relayout-test.sh path/to/nsmonkey
here=$(cd "$(dirname "$0")" && pwd)
bin=$(cd "$(dirname "${1:?usage: line-clamp-relayout-test.sh nsmonkey}")" && pwd)/$(basename "$1")
cd "$here/../../deps/netsurf" || exit 1
out=$({
	echo "WINDOW NEW"
	echo "WINDOW GO 0 file://$here/line-clamp-relayout.html"
	sleep 3
	echo "WINDOW REDRAW 0"
	sleep 1
	echo QUIT
} | VITASURF_PLOT_STYLE=1 VITASURF_MONKEY_FONT=${2:-/usr/share/fonts/truetype/dejavu} \
	timeout 30 "$bin" --enable_javascript=1 2>&1)
echo "$out" | grep -q 'line-clamp-relayout: wide' || { echo "FAIL the page did not run"; exit 1; }
# the last redraw, after the block went wide
last=$(echo "$out" | awk '/REDRAW WIN.*START/{buf=""} {buf=buf $0 "\n"} END{printf "%s", buf}')
if echo "$last" | grep -q 'PLOT TEXT.*…'; then
	echo "FAIL an ellipsis is drawn in the wide block"; exit 1
fi
echo "$last" | grep -q 'PLOT TEXT.*Band' || { echo "FAIL the text is not drawn"; exit 1; }
echo "PASS no ellipsis once the block fits"
