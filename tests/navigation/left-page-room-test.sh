#!/bin/sh
# The page being left goes before a large script of the next is compiled when
# little of the heap is free, and stays until the next is drawn when there is
# room (VitaSurf; left-page-room-server.py).
# Usage: left-page-room-test.sh path/to/nsmonkey
bin=$(cd "$(dirname "${1:?usage: left-page-room-test.sh nsmonkey}")" && pwd)/$(basename "$1")
here=$(cd "$(dirname "$0")" && pwd)
port=$((20000 + $$ % 20000))
work=$(mktemp -d)
python3 -I "$here/left-page-room-server.py" $port 2>/dev/null &
server=$!
trap 'kill $server; rm -rf "${work:?}"' EXIT
until python3 -c "import socket; socket.create_connection(('127.0.0.1', $port), 1)" 2>/dev/null; do
	sleep 0.2
done
cd "$here/../../deps/netsurf" || exit 1
# wait_for FILE PATTERN TIMES
wait_for() {
	n=0
	until [ "$(grep -ca "$2" "$1")" -ge "$3" ] || [ $n -ge 150 ]; do
		sleep 0.2; n=$((n + 1))
	done
}
# run NAME FREE-KB: the page, the next, and each again
run() {
	mkdir -p "$work/$1/ux0/data/VitaSurf/storage"
	f="$work/$1.txt"
	: > "$f"
	{ echo "WINDOW NEW http://127.0.0.1:$port/old"
	wait_for "$f" "left-page-room: old shown" 1
	echo "WINDOW GO 0 http://127.0.0.1:$port/new"
	wait_for "$f" "left-page-room: new has" 1
	echo "WINDOW GO 0 http://127.0.0.1:$port/old2"
	wait_for "$f" "left-page-room: old shown" 2
	echo "WINDOW GO 0 http://127.0.0.1:$port/new2"
	wait_for "$f" "left-page-room: new has" 2
	echo QUIT; } | VITASURF_HEAP_FREE_KB=$2 NO_PROXY='*' no_proxy='*' HOME="$work/$1" \
		VITASURF_ROOT="$here/../.." timeout 80 "$bin" --enable_javascript=1 > "$f" 2>&1
}
run short 60000 &
one=$!
run room 200000 &
wait $one $!
bad=0
check() { # NAME WHAT WANTED GOT
	if [ "$3" = "$4" ]; then echo "PASS $1: $2"; else echo "FAIL $1: $2: $4, not $3"; bad=1; fi
}
for k in short room; do
	f="$work/$k.txt"
	check $k "the next page's script ran and it was laid out, twice" "2 2" \
		"$(grep -ca 'left-page-room: big ran 20000' "$f") $(grep -caE 'left-page-room: new has [1-9]' "$f")"
	check $k "the page came back" 2 "$(grep -ca 'left-page-room: old shown' "$f")"
done
# which came first: the old page closed, or the script run
first=$(grep -aoE '/old2? closed after|big ran' "$work/short.txt" | tr '\n' ' ')
check short "the page left closed before the script ran" "/old closed after big ran /old2 closed after big ran " "$first"
first=$(grep -aoE '/old2? closed after|big ran' "$work/room.txt" | tr '\n' ' ')
check room "and after it with room to spare" "big ran /old closed after big ran /old2 closed after " "$first"
exit $bad
