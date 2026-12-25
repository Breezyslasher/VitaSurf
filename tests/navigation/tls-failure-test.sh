#!/bin/sh
# Requests whose TLS handshake fails (VitaSurf): each must say so, as Chrome's
# do. A script's request and a video never did, and the page's close then ended
# a fetch that had gone. See tls-failure-server.py.
# Usage: tls-failure-test.sh path/to/nsmonkey
bin=$(cd "$(dirname "${1:?usage: tls-failure-test.sh nsmonkey}")" && pwd)/$(basename "$1")
here=$(cd "$(dirname "$0")" && pwd)
port=$((20000 + $$ % 20000))
python3 -I "$here/tls-failure-server.py" $port 2>/dev/null &
server=$!
out=$(mktemp)
trap 'kill $server; rm -f "${out:?}"' EXIT
until python3 -c "import socket; socket.create_connection(('127.0.0.1', $port), 1)" 2>/dev/null; do
	sleep 0.2
done
cd "$here/../../deps/netsurf" || exit 1
{ echo "WINDOW NEW http://127.0.0.1:$port/"; sleep 5
  echo "WINDOW GO 0 about:blank"; sleep 1; echo QUIT; sleep 1; } |
	NO_PROXY='*' no_proxy='*' MALLOC_PERTURB_=85 \
	timeout 60 "$bin" --enable_javascript=1 > "$out" 2>&1
ended=$?
bad=0
while IFS= read -r want; do
	if grep -qaF "console: $want" "$out"; then
		printf 'tls-failure: PASS %s\n' "$want"
	else
		printf 'tls-failure: FAIL %s\n' "$want"; bad=1
	fi
done <<'W'
tls: fetch: TypeError
tls: request: error, state 4, status 0
tls: request: ended
tls: image: error
tls: script: error
tls: video: error 4
W
if [ $ended = 0 ]; then
	echo 'tls-failure: PASS the page closed'
else
	echo "tls-failure: FAIL the browser ended with $ended"; bad=1
fi
exit $bad
