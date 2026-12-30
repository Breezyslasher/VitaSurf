#!/bin/sh
# A page being left is not styled again while the next one loads, and is if
# it stays after all (VitaSurf); see left-style-server.py.
# Usage: tests/navigation/left-style-test.sh path/to/nsmonkey
bin=$(cd "$(dirname "${1:?usage: left-style-test.sh nsmonkey}")" && pwd)/$(basename "$1")
here=$(cd "$(dirname "$0")" && pwd)
port=$((20000 + $$ % 20000))
python3 "$here/left-style-server.py" $port 2>/dev/null &
server=$!
out=$(mktemp)
trap 'kill $server; rm -f "${out:?}"' EXIT
until python3 -c "import socket; socket.create_connection(('127.0.0.1', $port), 1)" 2>/dev/null; do
	sleep 0.2
done
cd "$here/../../deps/netsurf" || exit 1
u=http://127.0.0.1:$port
# $1: what is done two seconds into the load of /slow
run() {
	{ echo "WINDOW NEW $u/a"; sleep 1.5
	  echo "WINDOW EXEC WIN 0 tell('before'); go()"; sleep 0.2
	  echo "WINDOW GO 0 $u/slow"; sleep 2
	  [ "$1" = stop ] && { echo "WINDOW STOP 0"; sleep 1.5
		echo "WINDOW EXEC WIN 0 tell('stayed')"; }
	  [ "$1" = go ] && sleep 3
	  echo QUIT; } | NO_PROXY='*' no_proxy='*' VITASURF_WIN_SIZE=960x544 \
		timeout 40 "$bin" --enable_javascript=1 > "$out" 2>&1 ||
		echo "exit $?"
	grep -a "console: LS" "$out" | sed 's/.*console: LS //'
	echo "$1: styled $(grep -ac "joined or left the cascade" "$out") times"
}
got=$(run go; run stop)
want='before: 40
go: styled 0 times
before: 40
stayed: 100
stop: styled 1 times'
if [ "$got" = "$want" ]; then
	echo "a page being left is not styled: PASS"
else
	echo "a page being left is not styled: FAIL"
	echo "$got"
	exit 1
fi
