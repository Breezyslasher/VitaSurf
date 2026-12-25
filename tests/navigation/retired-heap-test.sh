#!/bin/sh
# When the heap runs short in a script, what the page before left is freed while
# it runs, not only once it ends (VitaSurf); see
# collect-after-load-server.py. Usage: retired-heap-test.sh path/to/nsmonkey
bin=$(cd "$(dirname "${1:?usage: retired-heap-test.sh nsmonkey}")" && pwd)/$(basename "$1")
here=$(cd "$(dirname "$0")" && pwd)
port=$((20000 + $$ % 20000))
python3 "$here/collect-after-load-server.py" $port > /dev/null 2>&1 &
server=$!
out=$(mktemp)
short=$out.short
trap 'kill $server; rm -f "${out:?}" "${short:?}"' EXIT
until python3 -c "import socket; socket.create_connection(('127.0.0.1', $port), 1)" 2>/dev/null; do
	sleep 0.2
done
cd "$here/../../deps/netsurf" || exit 1
root=$(cd ../.. && pwd)
{ echo "WINDOW NEW http://127.0.0.1:$port/big"; sleep 2
  echo "WINDOW GO 0 http://127.0.0.1:$port/long"
  n=0
  until grep -q 'long begins' "$out" || [ $n = 150 ]; do
	sleep 0.1
	n=$((n + 1))
  done
  touch "$short"; sleep 4
  echo QUIT; } |
	VITASURF_ROOT="$root" NO_PROXY='*' no_proxy='*' \
	VITASURF_HEAP_SHORT_FILE="$short" \
	timeout 60 "$bin" --enable_javascript=1 2>&1 |
	grep --line-buffered -ao 'collect: .*\|freed the runtime' > "$out"
got=$(tr '\n' '|' < "$out")
want='collect: big made|collect: long begins|freed the runtime|collect: long ends|'
if [ "$got" = "$want" ]; then
	echo "PASS freed while the script ran"
else
	echo "FAIL $got"
	exit 1
fi
