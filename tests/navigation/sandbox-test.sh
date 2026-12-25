#!/bin/sh
# Sandboxed, srcdoc, blob: and blank frames, and the cookies a page's requests
# carry (VitaSurf), as in Chrome, whose answers sandbox-expected.txt has.
# Usage: sandbox-test.sh path/to/nsmonkey
bin=$(cd "$(dirname "${1:?usage: sandbox-test.sh nsmonkey}")" && pwd)/$(basename "$1")
here=$(cd "$(dirname "$0")" && pwd)
port=$((20000 + $$ % 20000))
python3 "$here/sandbox-server.py" $port 2>/dev/null &
server=$!
out=$(mktemp)
home=$(mktemp -d)
mkdir -p "$home/ux0/data/VitaSurf/storage"
trap 'kill $server; rm -rf "${out:?}" "${home:?}"' EXIT
until python3 -c "import socket; socket.create_connection(('127.0.0.1', $port), 1)" 2>/dev/null; do
	sleep 0.2
done
cd "$here/../../deps/netsurf" || exit 1
{ echo "WINDOW NEW http://127.0.0.1:$port/"
i=0
until grep -qa 'console: sandbox: done' "$out" || [ $i -ge 90 ]; do
	sleep 1; i=$((i + 1))
done
echo QUIT; } | NO_PROXY='*' no_proxy='*' VITASURF_WIN_SIZE=960x544 HOME="$home" \
	VITASURF_ROOT="$here/../.." \
	timeout 120 "$bin" --enable_javascript=1 > "$out" 2>&1
bad=0
while IFS= read -r want; do
	if grep -qaF "console: $want" "$out"; then
		printf 'sandbox: PASS %.90s\n' "${want#sandbox: }"
	else
		printf 'sandbox: FAIL wanted %s\n' "$want"; bad=1
	fi
done < "$here/sandbox-expected.txt"
exit $bad
