#!/bin/sh
# The pointer on a button a page's script answers (VitaSurf): the status bar
# had said that it can not be activated, and it can.
# Usage: tests/input/button-status-test.sh path/to/nsmonkey
bin=$(cd "$(dirname "${1:?usage: button-status-test.sh nsmonkey}")" && pwd)/$(basename "$1")
page=$(mktemp --suffix=.html)
trap 'rm -f "${page:?}"' EXIT
echo '<!doctype html><body style="margin:0"><button type=button onclick="console.log(1+1)" style="display:block;width:200px;height:60px">Next</button><input type=button value=Other style="display:block;width:200px;height:60px">' > "$page"
cd "$(dirname "$0")/../../deps/netsurf" || exit 1
out=$({ echo "WINDOW NEW file://$page"; sleep 1.2
	for y in 30 90; do echo "WINDOW MOVE WIN 0 X 100 Y $y"; sleep 0.2; done
	echo "WINDOW CLICK WIN 0 X 100 Y 30 BUTTON LEFT KIND SINGLE"; sleep 0.4
	echo QUIT; } | VITASURF_WIN_SIZE=960x544 timeout 20 "$bin" --enable_javascript=1 2>&1)
if printf '%s\n' "$out" | grep -q 'console: 2$' &&
		! printf '%s\n' "$out" | grep -qi 'can *not be activated'; then
	echo "a button's status: PASS"
else
	echo "a button's status: FAIL"
	printf '%s\n' "$out" | grep -i "activated\|console:"
	exit 1
fi
