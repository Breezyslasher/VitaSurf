#!/bin/sh
# Subresource Integrity (VitaSurf): scripts, sheets and fetches whose bytes are
# not what their hash says; the answers are Chrome's. See
# integrity-server.py. Usage: integrity-test.sh path/to/nsmonkey
bin=$(cd "$(dirname "${1:?usage: integrity-test.sh nsmonkey}")" && pwd)/$(basename "$1")
here=$(cd "$(dirname "$0")" && pwd)
port=$((20000 + $$ % 20000))
python3 "$here/integrity-server.py" $port 2>/dev/null &
server=$!
out=$(mktemp)
trap 'kill $server; rm -f "${out:?}"' EXIT
until python3 -c "import socket; socket.create_connection(('127.0.0.1', $port), 1)" 2>/dev/null; do
	sleep 0.2
done
cd "$here/../../deps/netsurf" || exit 1
{ echo "WINDOW NEW http://127.0.0.1:$port/"; sleep 5; echo QUIT; } |
	NO_PROXY='*' no_proxy='*' VITASURF_WIN_SIZE=960x3000 \
	timeout 60 "$bin" --enable_javascript=1 > "$out" 2>&1
bad=0
while IFS= read -r want; do
	if grep -qaF "console: $want" "$out"; then
		printf 'integrity: PASS %s\n' "$want"
	else
		printf 'integrity: FAIL %s\n' "$want"; bad=1
	fi
done <<'W'
integrity: none: ran
integrity: right: ran
integrity: wrong: error
integrity: right 384: ran
integrity: right 512: ran
integrity: one of two: ran
integrity: the stronger wrong: error
integrity: the stronger right: ran
integrity: not a hash: ran
integrity: options: ran
integrity: there, none: ran
integrity: there, right: error
integrity: there, right, crossorigin: ran
integrity: wrong, async: error
integrity: there, wrong, crossorigin: error
integrity: sheet right: loaded
integrity: sheet wrong: error
integrity: wrong, defer: error
integrity: right, defer: ran
integrity: wrong, module: error
integrity: fetch wrong: TypeError
integrity: fetch right: 31
integrity: fetch a Request: TypeError
integrity: put in: error
integrity: width, right: true
integrity: width, wrong: false
integrity: done
W
exit $bad
