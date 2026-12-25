#!/bin/sh
# X-Frame-Options and a policy's frame-ancestors (VitaSurf): which pages show
# in a frame, as in Chrome, whose answers these are; see
# frame-options-server.py. Usage: frame-options-test.sh path/to/nsmonkey
bin=$(cd "$(dirname "${1:?usage: frame-options-test.sh nsmonkey}")" && pwd)/$(basename "$1")
here=$(cd "$(dirname "$0")" && pwd)
port=$((20000 + $$ % 20000))
python3 "$here/frame-options-server.py" $port 2>/dev/null &
server=$!
out=$(mktemp)
trap 'kill $server; rm -f "${out:?}"' EXIT
until python3 -c "import socket; socket.create_connection(('127.0.0.1', $port), 1)" 2>/dev/null; do
	sleep 0.2
done
cd "$here/../../deps/netsurf" || exit 1
{ echo "WINDOW NEW http://127.0.0.1:$port/"; sleep 9; echo QUIT; } |
	NO_PROXY='*' no_proxy='*' VITASURF_WIN_SIZE=960x3000 \
	timeout 60 "$bin" --enable_javascript=1 > "$out" 2>&1
bad=0
while IFS= read -r want; do
	if grep -qaF "console: $want" "$out" &&
			! grep -qaF "console: $want, no load" "$out"; then
		printf 'frame options: PASS %s\n' "$want"
	else
		printf 'frame options: FAIL %s\n' "$want"; bad=1
	fi
done <<'W'
nothing said: shown
deny: refused
deny, small: refused
sameorigin, it is: shown
sameorigin, it is not: refused
allow-from is no rule: shown
a word of none: shown
two that agree: shown
two that do not: refused
two headers: refused
policy 'none': refused
policy of nothing: refused
policy 'self', it is: shown
policy 'self', it is not: refused
policy names it: shown
policy names it with no scheme: shown
policy names it at any port: shown
policy names another port: refused
policy names it with no port: refused
policy of a scheme: shown
policy of another scheme: refused
policy of anything: shown
policy of another host: refused
policy wins: shown
policy of other things: refused
two policies: refused
two in one: refused
the first of a policy counts: shown
deep: refused
done
W
exit $bad
