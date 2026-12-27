#!/bin/sh
# Cookies with odd names, values and spaces set by script and read back, over a
# page of a server as a file has no cookies: what odd/index.html says, against
# odd/want.txt, which is what Chrome says (VitaSurf, urldb_parse_cookie).
# Usage: tests/cookies/odd-cookies-test.sh path/to/nsmonkey
bin=$(cd "$(dirname "${1:?usage: odd-cookies-test.sh nsmonkey}")" && pwd)/$(basename "$1")
here=$(cd "$(dirname "$0")" && pwd)
port=$((20000 + $$ % 20000))
python3 -m http.server -d "$here/odd" --bind 127.0.0.1 $port > /dev/null 2>&1 &
server=$!
out=$(mktemp); home=$(mktemp -d)
trap 'kill $server; rm -rf "${out:?}" "${home:?}"' EXIT
until python3 -c "import socket; socket.create_connection(('127.0.0.1', $port), 1)" 2>/dev/null; do
	sleep 0.2
done
cd "$here/../../deps/netsurf" || exit 1
{ echo "WINDOW NEW http://127.0.0.1:$port/"; sleep 3; echo QUIT; } | HOME="$home" NO_PROXY='*' no_proxy='*' \
	timeout 40 "$bin" --enable_javascript=1 > "$out" 2>&1
code=$?
grep -a "console: OC " "$out" | sed 's/.*console: OC //' > "$out.got"
if [ $code = 0 ] && diff "$here/odd/want.txt" "$out.got"; then
	echo "odd cookies: PASS"; bad=0
else
	echo "odd cookies: FAIL (exit $code)"; bad=1
fi
rm -f "$out.got"
exit $bad
