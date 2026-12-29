#!/bin/sh
# What has the focus as the user presses, and when (press-focus.html): on
# the press, before its release, unless the page prevents mousedown or
# pointerdown. What is expected is what Chrome gives, but for the
# selectionchange it sends as a press moves the caret.
# Usage: press-focus-test.sh path/to/nsmonkey
bin=$(cd "$(dirname "${1:?usage: press-focus-test.sh nsmonkey}")" && pwd)/$(basename "$1")
page=$(cd "$(dirname "$0")" && pwd)/press-focus.html
cd "$(dirname "$page")/../../deps/netsurf" || exit 1
press() { echo "WINDOW DRAG WIN 0 DOWN X 50 Y $2 MOUSE"; sleep 0.1
	echo "WINDOW DRAG WIN 0 CLICK X 50 Y $2 MOUSE"; sleep 0.2
	echo "WINDOW EXEC WIN 0 told('$1')"; sleep 0.1; }
out=$({ echo "WINDOW NEW file://$page"; sleep 1.2
	press a 20; press prevented 70; press field 120; press nothing 170
	press inside 220; press field-again 120
	echo "WINDOW TYPE WIN 0 x"; sleep 0.3; echo "WINDOW EXEC WIN 0 told('typed')"
	sleep 0.2; echo QUIT; } | timeout 40 "$bin" --enable_javascript=1 2>&1 |
	sed -n 's/.*console: press //p')
bad=0
while IFS= read -r want; do
	if echo "$out" | grep -qxF "$want"; then echo "PASS $want"; else
		echo "FAIL $want"; echo "$out" | grep "^${want%%:*}:"; bad=1; fi
done <<'W'
a: pointerdown:a mousedown:a focus:a mouseup:a click:a | a
prevented: pointerdown:b mousedown:b mouseup:b click:b | a
field: pointerdown:c mousedown:c blur:a focus:c mouseup:c click:c | c
nothing: pointerdown:d mousedown:d blur:c mouseup:d click:d | body
inside: pointerdown:f click:f | body
field-again: pointerdown:c mousedown:c focus:c mouseup:c click:c | c
typed: input:c selectionchange:c | c
W
exit $bad
