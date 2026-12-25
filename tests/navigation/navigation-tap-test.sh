#!/bin/sh
# The user's links, and back and forward, on a page that routes by the
# Navigation API (VitaSurf): it takes one over, refuses one and lets one be.
# Usage: tests/navigation/navigation-tap-test.sh path/to/nsmonkey
here=$(cd "$(dirname "$0")" && pwd)
bin=$(cd "$(dirname "${1:?usage: navigation-tap-test.sh nsmonkey}")" && pwd)/$(basename "$1")
cd "$here/../../deps/netsurf" || exit 1
tap() { echo "WINDOW CLICK WIN 0 X 10 Y $1 BUTTON LEFT KIND SINGLE"; sleep 1; }
got=$({ echo "WINDOW NEW file://$here/navigation-tap.html"; sleep 3
	tap 20; tap 60; tap 100
	echo "WINDOW BACK WIN 0"; sleep 1; echo "WINDOW BACK WIN 0"; sleep 1
	tap 140; sleep 2; echo QUIT; } |
	timeout 60 "$bin" --enable_javascript=1 2>&1 | sed -n 's/.*navtap: //p')
want='loaded navigation-tap.html
push navigation-tap.html?one true false A
handler navigation-tap.html?one
success navigation-tap.html?one 1
push navigation-tap.html?no true false A
error AbortError navigation-tap.html?one
push navigation-tap.html?one#here true true A
success navigation-tap.html?one#here 2
traverse navigation-tap.html?one true true 
handler navigation-tap.html?one
success navigation-tap.html?one 1
traverse navigation-tap.html true false 
success navigation-tap.html 0
push navigation-tap.html?plain true false A
loaded navigation-tap.html?plain'
if [ "$got" = "$want" ]; then echo "PASS a page's own navigation"; else
	echo "FAIL a page's own navigation: got:"; echo "$got"; exit 1; fi
