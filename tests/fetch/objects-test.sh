#!/bin/sh
# The objects of the Fetch standard and XMLHttpRequest (VitaSurf): objects.html,
# which has Chrome's answers, over HTTP.
# Usage: objects-test.sh path/to/nsmonkey
bin=$(cd "$(dirname "${1:?usage: objects-test.sh nsmonkey}")" && pwd)/$(basename "$1")
here=$(cd "$(dirname "$0")" && pwd)
port=$((20000 + $$ % 20000))
python3 -m http.server -d "$here" -b 127.0.0.1 $port > /dev/null 2>&1 &
server=$!
out=$(mktemp)
trap 'kill $server; rm -f "${out:?}"' EXIT
until python3 -c "import socket; socket.create_connection(('127.0.0.1', $port), 1)" 2>/dev/null; do
	sleep 0.2
done
cd "$here/../../deps/netsurf" || exit 1
{ echo "WINDOW NEW http://127.0.0.1:$port/objects.html"; sleep 5; echo QUIT; } |
	NO_PROXY='*' no_proxy='*' VITASURF_WIN_SIZE=960x3000 \
	timeout 60 "$bin" --enable_javascript=1 > "$out" 2>&1
grep -aoE 'console: (PASS|FAIL) .*' "$out" | sed 's/^console: /objects: /'
[ "$(grep -ac 'console: PASS' "$out")" -ge 76 ] &&
	! grep -aq 'console: FAIL' "$out"
