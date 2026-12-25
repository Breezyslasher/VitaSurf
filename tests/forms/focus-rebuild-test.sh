#!/bin/sh
# A page is built again while a text field has the focus (VitaSurf): what is
# put in beside the field shows, and the field keeps its focus, its caret and
# what was typed, with no focus or blur event. No rebuild was made then:
# naver.com, which focuses its search field as it loads, stayed at its first
# few boxes.
# Usage: tests/forms/focus-rebuild-test.sh path/to/nsmonkey
bin=$(cd "$(dirname "${1:?usage: focus-rebuild-test.sh nsmonkey}")" && pwd)/$(basename "$1")
page=$(mktemp --suffix=.html)
trap 'rm -f "${page:?}"' EXIT
cat > "$page" <<'P'
<!doctype html><style>body{margin:0}</style><input id="i" value="text of the field" style="width:300px"><div id="d">below</div>
<script>
var heard = [];
['focus', 'blur', 'input'].forEach(function (t) {
  i.addEventListener(t, function () { heard.push(t); }); });
function say(n) { console.log('say ' + n + ' ' + document.activeElement.id + ' ' + d.offsetTop + ' ' + heard + ' ' + i.value); heard = []; }
function above() { document.body.insertAdjacentHTML('afterbegin', '<div style="height:200px">above</div>'); }
</script>
P
cd "$(dirname "$0")/../../deps/netsurf" || exit 1
out=$({ echo "WINDOW NEW file://$page"; sleep 2
	echo "WINDOW DRAG WIN 0 DOWN X 40 Y 10 TOUCH"
	echo "WINDOW DRAG WIN 0 CLICK X 40 Y 10 TOUCH"; sleep 0.5
	echo "WINDOW EXEC WIN 0 say(1)"; sleep 0.3
	echo "WINDOW EXEC WIN 0 above()"; sleep 1.5
	echo "WINDOW EXEC WIN 0 say(2)"; sleep 0.3
	echo "WINDOW TYPE WIN 0 typed"; sleep 0.5
	echo "WINDOW EXEC WIN 0 above()"; sleep 1.5
	echo "WINDOW EXEC WIN 0 say(3)"; sleep 0.3
	echo "WINDOW EXEC WIN 0 i.style.display='none';above()"; sleep 1.5
	echo QUIT; } | VITASURF_WIN_SIZE=960x544 timeout 40 "$bin" --enable_javascript=1 2>&1 |
	grep -aoE 'say [0-9].*|PLACE_CARET.*|REMOVE_CARET')
bad=0
ok() { if [ "$2" = "$3" ]; then echo "PASS $1"; else echo "FAIL $1: $2, not $3"; bad=1; fi; }
top=$(echo "$out" | sed -n 's/^say 1 i \([0-9]*\) .*/\1/p')
ok 'a tap focuses it' "$(echo "$out" | grep '^say 1')" "say 1 i $top focus text of the field"
ok 'what is put in shows, with no event' "$(echo "$out" | grep '^say 2')" "say 2 i $((top + 200))  text of the field"
ok 'and once more, after typing' "$(echo "$out" | grep '^say 3' | sed 's/input,//g')" "say 3 i $((top + 400)) input typed"
# where the caret is: the tap's place, 200 lower, then after what was typed
at() { echo "$out" | sed -n "/^$1/,/^$2/p" | sed -n 's/.*X \(-*[0-9]*\) Y \([0-9]*\) .*/\1 \2/p' | tail -1; }
first=$(echo "$out" | sed -n '1,/^say 1/p' | sed -n 's/.*X \([0-9]*\) Y \([0-9]*\) .*/\1 \2/p' | tail -1)
ok 'the caret stays' "$(at 'say 1' 'say 2')" "${first% *} $((${first#* } + 200))"
typed=$(echo "$out" | sed -n '/^say 2/,/^say 3/p' | sed -n 's/.*X \([0-9]*\) Y \([0-9]*\) .*/\1 \2/p')
ok 'the caret stays after what was typed' "$(echo "$typed" | tail -1)" \
	"$(echo "$typed" | grep " $((${first#* } + 200))\$" | tail -1 | cut -d' ' -f1) $((${first#* } + 400))"
ok 'a field hidden loses it' "$(echo "$out" | sed '1,/^say 3/d' | head -1)" REMOVE_CARET
exit $bad
