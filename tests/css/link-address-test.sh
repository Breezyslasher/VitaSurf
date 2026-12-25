#!/bin/sh
# A LINK given another address, or none, or a rel or an address late
# (VitaSurf); the answers are Chrome's. See link-address-server.py.
# Usage: link-address-test.sh path/to/nsmonkey
bin=$(cd "$(dirname "${1:?usage: link-address-test.sh nsmonkey}")" && pwd)/$(basename "$1")
here=$(cd "$(dirname "$0")" && pwd)
port=$((20000 + $$ % 20000))
python3 "$here/link-address-server.py" $port 2>/dev/null &
server=$!
out=$(mktemp)
trap 'kill $server; rm -f "${out:?}"' EXIT
until python3 -c "import socket; socket.create_connection(('127.0.0.1', $port), 1)" 2>/dev/null; do
	sleep 0.2
done
cd "$here/../../deps/netsurf" || exit 1
{ echo "WINDOW NEW http://127.0.0.1:$port/"
	# the page says when it is done
	n=0
	while [ $n -lt 80 ] && ! grep -qa ': done' "$out"; do sleep 0.5; n=$((n + 1)); done
	echo QUIT; } |
	NO_PROXY='*' no_proxy='*' timeout 60 "$bin" --enable_javascript=1 \
	> "$out" 2>&1
bad=0
while IFS= read -r want; do
	if grep -qaF "console: $want" "$out"; then
		printf 'PASS %s\n' "$want"
	else
		printf 'FAIL %s\n' "$want"; bad=1
	fi
done <<'W'
href: first rgb(1, 0, 0) sheet 1/a.css n 1
href: b set rgb(1, 0, 0) sheet 1/a.css n 1
href: b load rgb(2, 0, 0) sheet 1/b.css n 1
href: slow set rgb(2, 0, 0) sheet 1/b.css n 1
href: slow waits rgb(2, 0, 0) sheet 1/b.css n 1
href: slow load rgb(3, 0, 0) sheet 1/slow.css n 1
href: same set rgb(3, 0, 0) sheet 1/slow.css n 1
href: same no event rgb(3, 0, 0) sheet 1/slow.css n 1
href: gone error rgb(0, 0, 0) sheet 0/gone.css n 1
href: a load rgb(1, 0, 0) sheet 1/a.css n 1
href: twice load rgb(2, 0, 0) sheet 1/b.css n 1
href: twice after rgb(2, 0, 0) sheet 1/b.css n 1
href: no href rgb(0, 0, 0) sheet null n 0
href: no href later rgb(0, 0, 0) sheet null n 0
href: back load rgb(1, 0, 0) sheet 1/a.css n 1
href: rel x rgb(0, 0, 0) sheet null n 0
href: rel x later rgb(0, 0, 0) sheet null n 0
href: rel load rgb(1, 0, 0) sheet 1/a.css n 1
href: late load rgb(2, 0, 0) sheet 1/b.css n 2
href: late2 load rgb(3, 0, 0) sheet 1/slow.css n 3
href: late3 load rgb(1, 0, 0) sheet 1/a.css n 4
href: removed rgb(3, 0, 0) sheet null n 3
href: again load rgb(1, 0, 0) sheet 1/a.css n 4
href: done
W
[ $bad = 0 ] || grep -a 'console:' "$out"
exit $bad
