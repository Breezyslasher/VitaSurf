#!/bin/sh
# Taps on the shapes of an inline svg, and on links inside one (VitaSurf).
# Usage: tests/images/svg-tap-test.sh path/to/nsmonkey
here=$(cd "$(dirname "$0")" && pwd)
bin=$(cd "$(dirname "${1:?usage: svg-tap-test.sh nsmonkey}")" && pwd)/$(basename "$1")
cd "$here/../../deps/netsurf" || exit 1
tap() { echo "WINDOW CLICK WIN 0 X $1 Y $2 BUTTON LEFT KIND SINGLE"; sleep 1; }
out=$({
	echo "WINDOW NEW file://$here/svg-tap.html"
	sleep 3
	tap 50 50
	tap 150 150
	tap 250 50
	tap 350 50
	tap 250 150
	echo QUIT
} | timeout 40 "$bin" --enable_javascript=1 2>&1 | sed -n 's/.*svg-tap: //p')
want='ready
group hears bar
bar 
svg 
region #x
other #y
svg #y'
if [ "$out" = "$want" ]; then echo "PASS the taps are the shapes'"; exit 0; fi
echo "FAIL got:"; echo "$out"; exit 1
