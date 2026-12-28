#!/bin/sh
# A script from the cache is compiled on a compile thread, and one compiled is
# written to the card and read from there (VitaSurf;
# cached-script-compile-server.py). The first run asks for the second page
# before the script is written, the second after. The third has the files the
# second wrote and no index of them: what the index does not name is not asked
# of the card.
# Usage: cached-script-compile-test.sh path/to/nsmonkey
bin=$(cd "$(dirname "${1:?usage: cached-script-compile-test.sh nsmonkey}")" && pwd)/$(basename "$1")
here=$(cd "$(dirname "$0")" && pwd)
port=$((20000 + $$ % 20000))
work=$(mktemp -d)
python3 -I "$here/cached-script-compile-server.py" $port 2>/dev/null &
server=$!
trap 'kill $server; rm -rf "${work:?}"' EXIT
until python3 -c "import socket; socket.create_connection(('127.0.0.1', $port), 1)" 2>/dev/null; do
	sleep 0.2
done
cd "$here/../../deps/netsurf" || exit 1
# wait_for FILE PATTERN SECONDS
wait_for() {
	n=0
	until grep -qa "$2" "$1" || [ $n -ge $(($3 * 5)) ]; do
		sleep 0.2; n=$((n + 1))
	done
}
# run NAME PATTERN-BEFORE-THE-SECOND-PAGE
run() {
	mkdir -p "$work/$1/ux0/data/VitaSurf/storage" "$work/$1/ux0/data/VitaSurf/jscache"
	: > "$work/$1.txt"
	{ echo "WINDOW NEW http://127.0.0.1:$port/$1"
	wait_for "$work/$1.txt" "$2" 20
	echo "WINDOW GO 0 http://127.0.0.1:$port/two"
	wait_for "$work/$1.txt" "ran 2600 at /two" 20
	echo QUIT; } | HARNESS_CACHE=1 NO_PROXY='*' no_proxy='*' HOME="$work/$1" \
		VITASURF_ROOT="$here/../.." timeout 60 "$bin" --enable_javascript=1 > "$work/$1.txt" 2>&1
	grep -a "qjs: script .*/big.js" "$work/$1.txt" | tail -1 > "$work/$1.last"
}
run one "ran 2600 at /one" &
one=$!
run saved "wrote 6[0-9][0-9] KB of script" &
wait $one $!
mkdir -p "$work/unlisted/ux0/data/VitaSurf/jscache"
cp "$work"/saved/ux0/data/VitaSurf/jscache/*.bc "$work/unlisted/ux0/data/VitaSurf/jscache/"
run unlisted "ran 2600 at /unlisted"
bad=0
if grep -q "compiled by compile thread" "$work/one.last"; then
	echo "PASS a script from the cache is compiled on a compile thread"
else
	echo "FAIL a script from the cache: $(cat "$work/one.last")"; bad=1
fi
if grep -q "read from cache" "$work/saved.last"; then
	echo "PASS once written to the card it is read from there"
else
	echo "FAIL once written: $(cat "$work/saved.last")"; bad=1
fi
if grep -q "cache entry" "$work/unlisted.txt"; then
	echo "FAIL one the index does not name was asked for"; bad=1
else
	echo "PASS one the index does not name is not asked for"
fi
exit $bad
