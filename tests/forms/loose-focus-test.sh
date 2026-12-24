#!/bin/sh
# focus() on a field in no form, on a page with no form (VitaSurf): it had no
# caret, as the field was looked for among the forms' controls.
# Usage: tests/forms/loose-focus-test.sh path/to/nsmonkey
bin=$(cd "$(dirname "${1:?usage: loose-focus-test.sh nsmonkey}")" && pwd)/$(basename "$1")
page=$(mktemp --suffix=.html)
trap 'rm -f "$page"' EXIT
cat > "$page" <<'P'
<!doctype html><input id="i" value="text"><button>b</button><select><option>s</select>
<script>onload = function () { setTimeout(function () { i.focus(); console.log('active ' + document.activeElement.id); }, 300); };</script>
P
cd "$(dirname "$0")/../../deps/netsurf" || exit 1
out=$({ echo "WINDOW NEW file://$page"; sleep 2; echo QUIT; } |
	timeout 30 "$bin" --enable_javascript=1 2>&1 | grep -oE 'active i|PLACE_CARET')
want=$(printf 'PLACE_CARET\nactive i')
[ "$(printf '%s\n' "$out" | sort -u)" = "$(printf '%s\n' "$want" | sort -u)" ] && echo PASS || { echo "FAIL: got $out"; exit 1; }
