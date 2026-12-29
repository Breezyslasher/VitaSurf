#!/bin/sh
# What performance says a page has loaded (resource-server.py).
# Usage: resource-test.sh path/to/nsmonkey
bin=$(cd "$(dirname "${1:?usage: resource-test.sh nsmonkey}")" && pwd)/$(basename "$1")
here=$(cd "$(dirname "$0")" && pwd)
port=$((20000 + $$ % 20000))
python3 "$here/resource-server.py" $port 2>/dev/null &
server=$!
trap 'kill $server' EXIT
until python3 -c "import socket; socket.create_connection(('127.0.0.1', $port), 1)" 2>/dev/null; do
	sleep 0.2
done
cd "$here/../../deps/netsurf" || exit 1
out=$({ echo "WINDOW NEW http://localhost:$port/"; sleep 4; echo QUIT; } |
	NO_PROXY='*' no_proxy='*' timeout 40 "$bin" --enable_javascript=1 2>&1 |
	sed -n 's/.*console: \(PASS\|FAIL\|DONE\)/\1/p')
echo "$out"
[ "$(echo "$out" | grep -c ^PASS)" = 14 ]
