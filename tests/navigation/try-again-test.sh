#!/bin/sh
# "Try again" on the page that says a site did not answer opens the site
# (VitaSurf): it opened that page again, its answer lost on the way through
# script. The server is started once the first load has failed.
# Usage: tests/navigation/try-again-test.sh path/to/nsmonkey
bin=$(cd "$(dirname "${1:?usage: try-again-test.sh nsmonkey}")" && pwd)/$(basename "$1")
here=$(cd "$(dirname "$0")" && pwd)
port=$((20000 + $$ % 20000))
dir=$(mktemp -d)
echo '<!DOCTYPE html><title>It is up</title>' > "$dir/page.html"
trap 'kill $(cat "$dir/pid" 2>/dev/null) 2>/dev/null; rm -rf "${dir:?}"' EXIT
cd "$here/../../deps/netsurf" || exit 1
{ echo "WINDOW NEW http://127.0.0.1:$port/page.html"; sleep 2
  python3 -m http.server --directory "$dir" --bind 127.0.0.1 $port > /dev/null 2>&1 &
  echo $! > "$dir/pid"; sleep 2
  # the button is to the right of "Back to previous page", over any
  # difference in fonts
  for x in 700 720 740 760; do
	echo "WINDOW CLICK WIN 0 X $x Y 220 BUTTON LEFT KIND SINGLE"; sleep 0.5
  done
  sleep 1; echo QUIT; } | NO_PROXY='*' no_proxy='*' VITASURF_WIN_SIZE=960x544 \
	timeout 30 "$bin" --enable_javascript=1 > "$dir/out" 2>&1
if grep -qa "TITLE WIN 0 STR Error" "$dir/out" &&
		grep -qa "TITLE WIN 0 STR It is up" "$dir/out"; then
	echo "try again: PASS"
else
	echo "try again: FAIL"
	grep -a "TITLE\|SET_URL" "$dir/out"
	exit 1
fi
