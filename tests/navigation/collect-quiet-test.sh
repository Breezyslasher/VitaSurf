#!/bin/sh
# What a closed frame left is collected once its page's script pauses for a
# second, not between two pieces of its work (VitaSurf, heap_collect_cb in
# vita/js/qjs.c). Usage: collect-quiet-test.sh path/to/nsmonkey
bin=$(cd "$(dirname "${1:?usage: collect-quiet-test.sh nsmonkey}")" && pwd)/$(basename "$1")
here=$(cd "$(dirname "$0")" && pwd)
out=$(mktemp)
trap 'rm -f "${out:?}"' EXIT
cd "$here/../../deps/netsurf" || exit 1
root=$(cd ../.. && pwd)
{ echo "WINDOW NEW file://$here/collect-quiet.html"
  n=0
  until grep -q 'collected what' "$out" || [ $n = 200 ]; do
	sleep 0.1
	n=$((n + 1))
  done
  # and no other after the first
  sleep 1
  echo QUIT; } |
	VITASURF_ROOT="$root" timeout 60 "$bin" --enable_javascript=1 2>&1 |
	grep --line-buffered -ao 'quiet: .*\|collected what 1 closed' > "$out"
got=$(tr '\n' '|' < "$out")
want='quiet: frame closed|quiet: work done|collected what 1 closed|'
if [ "$got" = "$want" ]; then
	echo "PASS collected once the page paused"
else
	echo "FAIL $got"
	exit 1
fi
