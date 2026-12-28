#!/bin/sh
# A batch of changes restyled in place is finished when what is left of it is
# less than building the page again, however long it has taken (VitaSurf): it
# was given up once it had taken as long as a rebuild, at the 94th of 95
# changes on weather.com. The page is run to see how long the batch takes
# here, and again as if a rebuild took four fifths of that, and a quarter.
# Usage: tests/dom/restyle-nearly-done-test.sh path/to/nsmonkey
here=$(cd "$(dirname "$0")" && pwd)
bin=$(cd "$(dirname "${1:?usage: restyle-nearly-done-test.sh nsmonkey}")" && pwd)/$(basename "$1")
cd "$here/../../deps/netsurf" || exit 1
run() {
	{ echo "WINDOW NEW file://$here/restyle-nearly-done.html"; sleep 3; echo QUIT; } |
		env "$1" timeout 30 "$bin" --enable_javascript=1 2>&1 |
		grep -a "60 attribute\|nearly-done: "
}
fails=1
# a busy machine may take much longer the second time
for try in 1 2 3 4; do
	took=
	for i in 1 2; do
		first=$(run VITASURF_NO_RESTYLE_CAP=1)
		ms=$(echo "$first" | sed -n 's/.*60 attribute and text changes put on the page in \([0-9]*\) ms.*/\1/p')
		[ -n "$ms" ] && [ "$ms" -ge 20 ] || { echo "FAIL the batch was not timed: $first"; exit 1; }
		[ -n "$took" ] && [ "$took" -lt "$ms" ] || took=$ms
	done
	out=$(run VITASURF_RESTYLE_CAP_MS=$((took * 8 / 10)))
	if echo "$out" | grep -q "changes put on the page" &&
	   echo "$out" | grep -q "nearly-done: 3px"; then
		fails=0
		break
	fi
done
if [ $fails = 0 ]; then
	echo "PASS one a little longer than a rebuild is finished"
else
	echo "FAIL one of $took ms was given up: $out"
fi
out=$(run VITASURF_RESTYLE_CAP_MS=$((took / 4)))
if echo "$out" | grep -q "need the layout rebuilt" &&
   echo "$out" | grep -q "nearly-done: 3px"; then
	echo "PASS one four times a rebuild is given up"
else
	echo "FAIL one of $took ms was not given up: $out"; fails=1
fi
exit $fails
