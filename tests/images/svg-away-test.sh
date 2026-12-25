#!/bin/sh
# A graphic below the view that a script changes for every frame is made
# again about once a second, one in view at once, and both end as they were
# left (VitaSurf). Usage: tests/images/svg-away-test.sh path/to/nsmonkey
here=$(cd "$(dirname "$0")" && pwd)
bin=$(cd "$(dirname "${1:?usage: svg-away-test.sh nsmonkey}")" && pwd)/$(basename "$1")
cd "$here/../../deps/netsurf" || exit 1
out=$({
	echo "WINDOW NEW file://$here/svg-away.html"
	sleep 7
	# as high as the page, so that both are drawn
	echo "WINDOW REDRAW 0 0 0 960 3400"
	sleep 1
	echo QUIT
} | VITASURF_PLOT_STYLE=1 timeout 40 "$bin" --enable_javascript=1 2>&1)
echo "$out" | grep -q 'svg-away: done' || { echo "FAIL the page did not run"; exit 1; }
fails=0
# a graphic made again is an object of the page that has loaded
made=$(echo "$out" | sed '1,/STR Done/d; /svg-away: done/,$d' | grep -c 'STR Done')
if [ "$made" -le 8 ]; then echo "PASS made again $made times out of view"; else
	echo "FAIL made again $made times out of view, of 60 changes"; fails=1; fi
# colours are blue first here
for c in 0000aa 00aa00; do
	if echo "$out" | grep 'PLOT STYLE' | grep -q "$c"; then
		echo "PASS the last colour is drawn: $c"
	else echo "FAIL not drawn: $c"; fails=1; fi
done
exit $fails
