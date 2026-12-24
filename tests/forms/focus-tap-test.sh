#!/bin/sh
# Taps and script move the focus (VitaSurf): each event once, the caret with
# it, and a tap on nothing that takes the focus leaves the page with none.
# As in Chrome.
# Usage: tests/forms/focus-tap-test.sh path/to/nsmonkey
bin=$(cd "$(dirname "${1:?usage: focus-tap-test.sh nsmonkey}")" && pwd)/$(basename "$1")
page=$(mktemp --suffix=.html)
trap 'rm -f "${page:?}"' EXIT
cat > "$page" <<'P'
<!DOCTYPE html><style>body{margin:0}</style><input id=a value=x style="width:300px"><button id=e style="width:90px">x</button><div id=n style="height:200px">nothing</div>
<script>
var h = [];
['focus', 'blur', 'focusin', 'focusout'].forEach(function (t) {
  document.addEventListener(t, function (e) { h.push(t + ':' + (e.target.id || e.target.nodeName)); }, true); });
function say() { console.log('say ' + h.join(' ') + ' | ' + (document.activeElement.id || document.activeElement.nodeName)); h = []; }
</script>
P
cd "$(dirname "$0")/../../deps/netsurf" || exit 1
tap() { echo "WINDOW DRAG WIN 0 CLICK X $1 Y $2 TOUCH"; sleep 0.5; echo "WINDOW EXEC WIN 0 say()"; sleep 0.3; }
run() { echo "WINDOW EXEC WIN 0 $1;say()"; sleep 0.4; }
out=$({ echo "WINDOW NEW file://$page"; sleep 2; echo "WINDOW EXEC WIN 0 say()"; sleep 0.3
	tap 30 10; tap 100 100; tap 30 10; tap 340 10; run 'a.focus()'; run 'e.focus()'
	run 'a.focus()'; run 'a.blur()'; echo QUIT; } |
	VITASURF_WIN_SIZE=960x544 timeout 40 "$bin" --enable_javascript=1 2>&1 |
	grep -aoE 'say .*|PLACE_CARET|REMOVE_CARET' | sed '1,/^say/d')
want='PLACE_CARET
say focus:a focusin:a | a
REMOVE_CARET
say blur:a focusout:a | BODY
PLACE_CARET
say focus:a focusin:a | a
REMOVE_CARET
say blur:a focusout:a focus:e focusin:e | e
PLACE_CARET
say blur:e focusout:e focus:a focusin:a | a
REMOVE_CARET
say blur:a focusout:a focus:e focusin:e | e
PLACE_CARET
say blur:e focusout:e focus:a focusin:a | a
REMOVE_CARET
say blur:a focusout:a | BODY'
if [ "$out" = "$want" ]; then echo PASS; else echo "FAIL: got"; echo "$out"; exit 1; fi
