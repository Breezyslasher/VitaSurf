#!/bin/sh
# The rules of LINKs' sheets of the page's origin and of another
# (VitaSurf); the answers are Chrome's. See linked-rules-server.py.
# Usage: linked-rules-test.sh path/to/nsmonkey
bin=$(cd "$(dirname "${1:?usage: linked-rules-test.sh nsmonkey}")" && pwd)/$(basename "$1")
here=$(cd "$(dirname "$0")" && pwd)
port=$((20000 + $$ % 20000))
python3 "$here/linked-rules-server.py" $port 2>/dev/null &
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
	while [ $n -lt 40 ] && ! grep -qa ': done' "$out"; do sleep 0.5; n=$((n + 1)); done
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
rules: own: 2
rules: other: SecurityError: Failed to read the 'cssRules' property from 'CSSStyleSheet': Cannot access rules
rules: other rules: SecurityError: Failed to read the 'rules' property from 'CSSStyleSheet': Cannot access rules
rules: other insert: SecurityError: Failed to execute 'insertRule' on 'CSSStyleSheet': Cannot access StyleSheet to insertRule
rules: other delete: SecurityError: Failed to execute 'deleteRule' on 'CSSStyleSheet': Cannot access StyleSheet to deleteRule
rules: not asked for with CORS: SecurityError: Failed to read the 'cssRules' property from 'CSSStyleSheet': Cannot access rules
rules: with CORS: 1
rules: not found: 0
rules: imported: 2
rules: imported of the other: SecurityError: Failed to read the 'cssRules' property from 'CSSStyleSheet': Cannot access rules
rules: not there yet: null of 6
rules: there: 3 of 7
rules: another: false 2
rules: done
W
[ $bad = 0 ] || grep -a 'console:' "$out"
exit $bad
