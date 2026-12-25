#!/bin/sh
# The pages of measured/ (VitaSurf), with text measured by the bundled DejaVu
# Sans, where the harness has every character as wide as its size. Each ends
# with a line that says "done".
# Usage: measured-test.sh path/to/nsmonkey
bin=$(cd "$(dirname "${1:?usage: measured-test.sh nsmonkey}")" && pwd)/$(basename "$1")
here=$(cd "$(dirname "$0")" && pwd)
root=$(cd "$here/../.." && pwd)
font=$(find "$root/resources" "$root/deps/netsurf" /usr/share/fonts -name DejaVuSans.ttf 2>/dev/null | head -1)
[ -n "$font" ] || { echo "measured-test: no DejaVuSans.ttf"; exit 1; }
out=$(mktemp)
trap 'rm -f "${out:?}"' EXIT
cd "$root/deps/netsurf" || exit 1
bad=0
for page in "$here"/measured/*.html; do
	name=$(basename "$page" .html)
	: > "$out"
	{ echo "WINDOW NEW file://$page"
	i=0
	until grep -qa "$name: done" "$out" || [ $i -ge 30 ]; do
		sleep 1; i=$((i + 1))
	done
	echo QUIT; } | VITASURF_ROOT="$root" VITASURF_WIN_SIZE=960x544 \
		VITASURF_MONKEY_FONT="$(dirname "$font")" \
		timeout 50 "$bin" --enable_javascript=1 > "$out" 2>&1
	grep -ao 'console: \(PASS\|FAIL\).*' "$out" |
		sed "s/^console: /$name: /" | cut -c1-150
	grep -qa 'console: PASS' "$out" && grep -qa "$name: done" "$out" &&
		! grep -qa 'console: FAIL' "$out" || bad=1
done
exit $bad
