#!/bin/sh
# What a page hears as the pointer moves with no button down (VitaSurf).
# Usage: tests/input/hover-test.sh path/to/nsmonkey
here=$(cd "$(dirname "$0")" && pwd)
bin=$(cd "$(dirname "${1:?usage: hover-test.sh nsmonkey}")" && pwd)/$(basename "$1")
cd "$here/../../deps/netsurf" || exit 1
to() { echo "WINDOW MOVE WIN 0 X $1 Y $2"; sleep 1; }
got=$({
	echo "WINDOW NEW file://$here/hover.html"
	sleep 3
	to 250 300; to 30 30; to 60 60; to 70 65; to 160 60; to 350 50; to 250 300
	echo QUIT
} | timeout 40 "$bin" --enable_javascript=1 2>&1 | sed -n 's/.*hover: //p')
want='ready
pointerover menu<html pointerenter menu<html! mouseover menu<html mouseenter menu<html! pointermove menu<null@30,30 mousemove menu<null@30,30
pointerout menu<item pointerover item<menu pointerenter item<menu! mouseout menu<item mouseover item<menu mouseenter item<menu! pointermove item<null@60,60 mousemove item<null@60,60
pointermove item<null@70,65 mousemove item<null@70,65
pointerout item<open pointerleave item<open! pointerover open<item pointerenter open<item! mouseout item<open mouseleave item<open! mouseover open<item mouseenter open<item! pointermove open<null@160,60 mousemove open<null@160,60
pointerout open<other pointerleave open<other! pointerleave menu<other! pointerover other<open pointerenter other<open! mouseout open<other mouseleave open<other! mouseleave menu<other! mouseover other<open mouseenter other<open! pointermove other<null@350,50 mousemove other<null@350,50
pointerout other<html pointerleave other<html! mouseout other<html mouseleave other<html!'
if [ "$got" = "$want" ]; then echo "PASS as Chrome has it"; exit 0; fi
echo "FAIL got:"; echo "$got"; exit 1
