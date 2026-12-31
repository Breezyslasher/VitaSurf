#!/bin/sh
# What is animated while the page is still parsed waits for it (VitaSurf).
# See animation-while-parsing-server.py.
# Usage: animation-while-parsing-test.sh path/to/nsmonkey
bin=$(cd "$(dirname "${1:?usage: animation-while-parsing-test.sh nsmonkey}")" && pwd)/$(basename "$1")
here=$(cd "$(dirname "$0")" && pwd)
port=$((20000 + ($$ + 7000) % 20000))
python3 "$here/animation-while-parsing-server.py" $port 2>/dev/null &
server=$!
out=$(mktemp)
trap 'kill $server; rm -f "${out:?}"' EXIT
until python3 -c "import socket; socket.create_connection(('127.0.0.1', $port), 1)" 2>/dev/null; do
	sleep 0.2
done
cd "$here/../../deps/netsurf" || exit 1
{ echo "WINDOW NEW http://127.0.0.1:$port/"
	sleep 7
	echo QUIT; } |
	NO_PROXY='*' no_proxy='*' timeout 60 "$bin" --enable_javascript=1 \
	> "$out" 2>&1
bad=0
if grep -qa 'console: PASS it moves once the page is there' "$out"; then
	echo "PASS an animation runs once the page is there"
else
	echo "FAIL an animation runs once the page is there"; bad=1
fi
if grep -qa 'anim: .*page built again' "$out"; then
	echo "FAIL a frame had the page built again"; bad=1
else
	echo "PASS no frame has the page built again"
fi
exit $bad
