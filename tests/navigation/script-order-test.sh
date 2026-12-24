#!/bin/sh
# Scripts of a page in their order when the first of them waits for a style
# sheet (VitaSurf): it had been taken for one a script put in, and ran after
# those behind it. The answers are Chrome's. See script-order-server.py.
# Usage: script-order-test.sh path/to/nsmonkey
bin=$(cd "$(dirname "${1:?usage: script-order-test.sh nsmonkey}")" && pwd)/$(basename "$1")
here=$(cd "$(dirname "$0")" && pwd)
port=$((20000 + $$ % 20000))
python3 "$here/script-order-server.py" $port 2>/dev/null &
server=$!
trap 'kill $server' EXIT
until python3 -c "import socket; socket.create_connection(('127.0.0.1', $port), 1)" 2>/dev/null; do
	sleep 0.2
done
cd "$here/../../deps/netsurf" || exit 1
bad=0
while read -r page want; do
	got=$({ echo "WINDOW NEW http://127.0.0.1:$port/$page"; sleep 3; echo QUIT; } |
		NO_PROXY='*' no_proxy='*' timeout 40 "$bin" --enable_javascript=1 2>&1 |
		grep -a 'console: ' | sed 's/.*console: //' | tr '\n' ' ' | sed 's/ $//')
	if [ "$got" = "$want" ]; then
		echo "script-order: PASS $page"
	else
		echo "script-order: FAIL $page: $got, not $want"; bad=1
	fi
done <<'W'
sheet-late a b d
script-late a b d
inline-after a inline b
in-body a p true
not-found error b
async-first b d a
defer-first b d a
puts-one-in puts b d e
W
exit $bad
