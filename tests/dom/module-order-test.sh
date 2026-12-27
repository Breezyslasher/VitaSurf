#!/bin/sh
# Deferred modules run in order, each once what it imports is here, and what
# they import is asked for as they come (VitaSurf).
# Usage: module-order-test.sh path/to/nsmonkey
bin=$(cd "$(dirname "${1:?usage: module-order-test.sh nsmonkey}")" && pwd)/$(basename "$1")
here=$(cd "$(dirname "$0")" && pwd)
port=$((20000 + $$ % 20000))
out=$(mktemp)
python3 -I "$here/module-order-server.py" $port 2>/dev/null &
server=$!
home=$(mktemp -d)
mkdir -p "$home/ux0/data/VitaSurf/storage"
trap 'kill $server; rm -rf "${out:?}" "${home:?}"' EXIT
until python3 -c "import socket; socket.create_connection(('127.0.0.1', $port), 1)" 2>/dev/null; do
	sleep 0.2
done
cd "$here/../../deps/netsurf" || exit 1
{ echo "WINDOW NEW http://127.0.0.1:$port/"
i=0
until grep -qa "console: module-order: done" "$out" || [ $i -ge 30 ]; do
	sleep 1; i=$((i + 1))
done
echo QUIT; } | NO_PROXY='*' no_proxy='*' VITASURF_WIN_SIZE=960x544 HOME="$home" \
	VITASURF_ROOT="$here/../.." timeout 60 "$bin" --enable_javascript=1 > "$out" 2>&1
grep -a "console: \(PASS\|FAIL\)" "$out" | sed 's/.*console: /module-order: /'
[ "$(grep -ca 'console: PASS' "$out")" = 2 ]
