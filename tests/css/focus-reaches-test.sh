#!/bin/sh
# A change of :focus high in a large page restyles what its rules reach, and
# does not build the page again (VitaSurf).
# Usage: tests/css/focus-reaches-test.sh path/to/nsmonkey
here=$(cd "$(dirname "$0")" && pwd)
bin=$(cd "$(dirname "${1:?usage: focus-reaches-test.sh nsmonkey}")" && pwd)/$(basename "$1")
cd "$here/../../deps/netsurf" || exit 1
out=$({
	echo "WINDOW NEW file://$here/focus-reaches.html"
	sleep 4
	echo QUIT
} | timeout 30 "$bin" --enable_javascript=1 2>&1)
fails=0
if echo "$out" | grep 'console: ' | grep -q FAIL ||
		! echo "$out" | grep -q 'console: PASS none again'; then
	echo "FAIL the page: see tests/css/focus-reaches.html"; fails=1
else
	echo "PASS what each change of focus reaches"
fi
if echo "$out" | grep -q 'a change of :focus laid the page out again'; then
	echo "FAIL the page was built again for a focus"; fails=1
else
	echo "PASS the page is not built again for a focus"
fi
exit $fails
