#!/bin/sh
# A picture whose address answers once is asked for once (VitaSurf): hidden or
# shown, put in while the page is parsed, its boxes made in between, or after.
# Every answer is Chrome's; see once-server.py.
# Usage: tests/images/once-test.sh path/to/nsmonkey
bin=$(cd "$(dirname "${1:?usage: once-test.sh nsmonkey}")" && pwd)/$(basename "$1")
here=$(cd "$(dirname "$0")" && pwd)
port=$((20000 + $$ % 20000))
python3 "$here/once-server.py" $port 2>/dev/null &
server=$!
out=$(mktemp)
trap 'kill $server; rm -f "${out:?}"' EXIT
until python3 -c "import socket; socket.create_connection(('127.0.0.1', $port), 1)" 2>/dev/null; do
	sleep 0.2
done
cd "$here/../../deps/netsurf" || exit 1
{ echo "WINDOW NEW http://127.0.0.1:$port/"; sleep 5; echo QUIT; } | NO_PROXY='*' no_proxy='*' \
	VITASURF_WIN_SIZE=960x544 timeout 60 "$bin" --enable_javascript=1 > "$out" 2>&1
bad=0
for n in parse-hidden parse-none parse-shown parse-slow mid-hidden mid-slow \
		later-hidden later-none later-shown later-slow; do
	if grep -qa "ONCE $n: load 2x3" "$out" && grep -qa "ONCE asked:.*$n=1\b" "$out"; then
		echo "once: PASS $n"
	else
		echo "once: FAIL $n: $(grep -a "ONCE $n\|ONCE asked" "$out" | sed 's/.*ONCE //' | tr '\n' ' ')"; bad=1
	fi
done
grep -qa "ONCE load" "$out" || { echo "once: FAIL the page's load"; bad=1; }
exit $bad
