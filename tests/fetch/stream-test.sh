#!/bin/sh
# Answers a page reads as they come, by fetch and XMLHttpRequest (VitaSurf); the
# lines are Chrome's. See stream-server.py.
# Usage: stream-test.sh path/to/nsmonkey
bin=$(cd "$(dirname "${1:?usage: stream-test.sh nsmonkey}")" && pwd)/$(basename "$1")
here=$(cd "$(dirname "$0")" && pwd)
port=$((20000 + $$ % 20000))
python3 "$here/stream-server.py" $port 2>/dev/null &
server=$!
out=$(mktemp)
trap 'kill $server; rm -f "${out:?}"' EXIT
until python3 -c "import socket; socket.create_connection(('127.0.0.1', $port), 1)" 2>/dev/null; do
	sleep 0.2
done
cd "$here/../../deps/netsurf" || exit 1
{ echo "WINDOW NEW http://127.0.0.1:$port/"; sleep 12; echo QUIT; } |
	NO_PROXY='*' no_proxy='*' VITASURF_WIN_SIZE=960x3000 \
	timeout 60 "$bin" --enable_javascript=1 > "$out" 2>&1
bad=0
while IFS= read -r want; do
	if grep -qaF "console: $want" "$out"; then
		printf '%s: PASS\n' "$want"
	else
		printf '%s: FAIL\n' "$want"; bad=1
	fi
done <<'W'
stream: headers first true 200 Fine false
stream: first piece true line 0
stream: all of it true true 40 true
stream: text true line%200%20%E9%0Aline%201%20%E9%0Aline%202%20%E9%0A
stream: clone true true 18
stream: clone, one streamed 20 20
stream: decoded line%200%20%E9%0Aline%201%20%E9%0A
stream: aborted AbortError true
stream: aborted text AbortError
stream: cancelled true
stream: cut TypeError
stream: big 12582912
stream: xhr headers 200 Fine true
stream: xhr part true true
stream: xhr all true line%200%20%E9%0Aline%201%20%E9%0Aline%202%20%E9%0A 2,3,4
stream: waiting
stream: xhr aborted 0 0 true
stream: gone 4
stream: done
W
exit $bad
