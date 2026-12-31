#!/bin/sh
# A variable of the root's that changes has only what reads it, or declares
# it, selected again, not the whole page, and one that nothing reads draws
# nothing (VitaSurf). Usage: tests/css/variables-change-test.sh nsmonkey
here=$(cd "$(dirname "$0")" && pwd)
bin=$(cd "$(dirname "${1:?usage: variables-change-test.sh nsmonkey}")" && pwd)/$(basename "$1")
cd "$here/../../deps/netsurf" || exit 1
out=$({
	echo "WINDOW NEW file://$here/variables-change.html"
	sleep 4
	echo QUIT
} | timeout 30 "$bin" --enable_javascript=1 2>&1)
fails=0
if echo "$out" | grep 'console: ' | grep -q FAIL ||
		! echo "$out" | grep -q 'console: PASS and what was taken'; then
	echo "FAIL the page: see tests/css/variables-change.html"; fails=1
fi
# the root's style attribute is changed twice before it is taken off: to a
# variable that is read, then to one that is not
set -- $(echo "$out" | sed -n 's/.*style on <HTML>; \([0-9]*\) elements selected again.*/\1/p')
if [ "${1:-99}" -le 16 ] && [ "${2:-99}" -le 8 ]; then
	echo "PASS $1 and $2 of 27 elements selected again"
else
	echo "FAIL ${1:-none} and ${2:-none} of 27 elements selected again"; fails=1
fi
if echo "$out" | grep -q '(nothing to draw): style on <HTML>'; then
	echo "PASS one that nothing reads draws nothing"
else
	echo "FAIL one that nothing reads draws nothing"; fails=1
fi
exit $fails
