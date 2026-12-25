#!/bin/sh
# Content-Security-Policy (VitaSurf): what a page may load and run under each
# of csp-server.py's policies, as in Chrome, whose answers csp-expected.txt
# has. Chrome tells of a second, blank address when the refused base element
# of "no base" goes away; that is left out.
# Usage: csp-test.sh path/to/nsmonkey
bin=$(cd "$(dirname "${1:?usage: csp-test.sh nsmonkey}")" && pwd)/$(basename "$1")
here=$(cd "$(dirname "$0")" && pwd)
port=$((20000 + $$ % 20000))
python3 "$here/csp-server.py" $port 2>/dev/null &
server=$!
out=$(mktemp)
trap 'kill $server; rm -f "${out:?}"' EXIT
until python3 -c "import socket; socket.create_connection(('127.0.0.1', $port), 1)" 2>/dev/null; do
	sleep 0.2
done
cd "$here/../../deps/netsurf" || exit 1
one() {
	local page=$1 i
	: > "$out.$page"
	{ echo "WINDOW NEW http://127.0.0.1:$port/$page"
	i=0
	until grep -qa 'console: csp.*: done' "$out.$page" || [ $i -ge 120 ]; do
		sleep 1; i=$((i + 1))
	done
	echo QUIT; } | NO_PROXY='*' no_proxy='*' VITASURF_WIN_SIZE=960x544 \
		timeout 150 "$bin" --enable_javascript=1 > "$out.$page" 2>&1
}
# each waits on the server and its own timers, so together
pids=""
for page in all more apart; do
	one "$page" &
	pids="$pids $!"
done
# shellcheck disable=SC2086
wait $pids
cat "$out.all" "$out.more" "$out.apart" > "$out"
rm -f "${out:?}.all" "${out:?}.more" "${out:?}.apart"
bad=0
while IFS= read -r want; do
	if grep -qaF "console: $want" "$out"; then
		printf 'csp: PASS %.90s\n' "${want#csp}"
	else
		bad=1
		printf 'csp: FAIL wanted %s\n' "$want" >> "$out.bad"
	fi
done < "$here/csp-expected.txt"
# last, where a report of the end of this shows them
if [ $bad = 1 ]; then
	cat "$out.bad"; rm -f "${out:?}.bad"
	echo "what it said:"
	grep -a 'console: csp' "$out" | sed 's/.*console: //' |
		grep -vxFf "$here/csp-expected.txt" | cut -c1-400
fi
exit $bad
