#!/bin/sh
# What a page hears of the keyboard and the pointer (VitaSurf). A text the
# keyboard on the screen gives comes whole, as a phone's does, where a key had
# been made up for each character; a key has the number Chrome's has, where
# Enter had 0; what keypress refuses is not typed; and a page that takes long
# over the pointer's moves hears of fewer, and of the last. Every answer about
# keys is Chrome's.
# Usage: tests/input/typing-test.sh path/to/nsmonkey
bin=$(cd "$(dirname "${1:?usage: typing-test.sh nsmonkey}")" && pwd)/$(basename "$1")
page=$(mktemp --suffix=.html)
trap 'rm -f "${page:?}"' EXIT
cat > "$page" <<'P'
<!doctype html><style>input{width:200px;height:20px}#m{position:absolute;left:0;top:200px;width:500px;height:200px}</style>
<input id=a><input id=b type=password><input id=c maxlength=5><input id=d><form id=f onsubmit="L.push('submit');return false"><input id=e></form><div id=m></div>
<script>
var L=[],moves=[];
['keydown','keypress','beforeinput','input','keyup'].forEach(function(t){document.addEventListener(t,function(e){
 L.push(t+' '+(e.key!==undefined?[e.key,e.code,e.keyCode,e.which,e.charCode]:[e.inputType,e.data])+(e.isTrusted?'':' untrusted'));})});
d.onkeypress=function(e){return /\d/.test(e.key)};
m.onmousemove=function(e){var t=performance.now();while(performance.now()-t<60);moves.push(e.clientX)};
m.onmousedown=function(e){moves.push('down')};
function say(k){L.forEach(function(l){console.log('say '+l)});L=[];if(k)console.log('say '+k+' ['+document.getElementById(k).value+']')}
</script>
P
cd "$(dirname "$0")/../../deps/netsurf" || exit 1
out=$({ echo "WINDOW NEW file://$page"; sleep 1.5
	on() { echo "WINDOW EXEC WIN 0 document.getElementById('$1').focus()"; sleep 0.2; }
	told() { sleep "$2"; echo "WINDOW EXEC WIN 0 say('$1')"; sleep 0.1; }
	on a; echo "WINDOW TYPE WIN 0 someone@example.com"; told a 0.3
	on b; echo "WINDOW TYPE WIN 0 Secret12"; told b 0.3
	on c; echo "WINDOW TYPE WIN 0 AB12CD"; sleep 0.5
	echo "WINDOW EXEC WIN 0 L=L.filter(function(l){return /^input/.test(l)})"; told c 0.1
	on d; for k in 97 55; do echo "WINDOW KEY WIN 0 $k"; done; told d 0.2
	on a; for k in 27 8 28 46 64; do echo "WINDOW KEY WIN 0 $k"; done; sleep 0.3
	echo "WINDOW EXEC WIN 0 L=L.filter(function(l){return /^keydown/.test(l)})"; told a 0.1
	on e; echo "WINDOW KEY WIN 0 13"; told e 0.3
	i=10; while [ $i -le 400 ]; do echo "WINDOW MOVE WIN 0 X $i Y 300"; i=$((i + 5)); done; sleep 1
	echo "WINDOW EXEC WIN 0 console.log('say moves '+(moves.length<20)+' '+moves[moves.length-1]);moves=[]"; sleep 0.2
	for i in 50 60 70; do echo "WINDOW MOVE WIN 0 X $i Y 300"; done
	echo "WINDOW CLICK WIN 0 X 70 Y 300 BUTTON LEFT KIND SINGLE"; sleep 0.5
	echo "WINDOW EXEC WIN 0 console.log('say before the press '+moves[moves.indexOf('down')-1])"; sleep 0.2
	echo QUIT; } | VITASURF_WIN_SIZE=960x544 timeout 40 "$bin" --enable_javascript=1 2>&1 |
	sed -n 's/.*console: say //p')
want=$(cat <<'W'
keydown Unidentified,,229,229,0
beforeinput insertText,someone@example.com
input insertText,someone@example.com
keyup Unidentified,,229,229,0
a [someone@example.com]
keydown Unidentified,,229,229,0
beforeinput insertText,Secret12
input insertText,Secret12
keyup Unidentified,,229,229,0
b [Secret12]
input insertText,A
input insertText,B
input insertText,1
input insertText,2
input insertText,C
c [AB12C]
keydown a,KeyA,65,65,0
keypress a,KeyA,97,97,97
keyup a,KeyA,65,65,0
keydown 7,Digit7,55,55,0
keypress 7,Digit7,55,55,55
beforeinput insertText,7
input insertText,7
keyup 7,Digit7,55,55,0
d [7]
keydown Escape,Escape,27,27,0
keydown Backspace,Backspace,8,8,0
keydown ArrowLeft,ArrowLeft,37,37,0
keydown .,Period,190,190,0
keydown @,Digit2,50,50,0
a [someone@example.c.@o]
keydown Enter,Enter,13,13,0
keypress Enter,Enter,13,13,13
submit
keyup Enter,Enter,13,13,0
e []
moves true 400
before the press 70
W
)
if [ "$out" = "$want" ]; then
	echo "typing and the pointer: PASS"
else
	echo "typing and the pointer: FAIL"
	printf '%s\n' "$want" > "$page.want"; printf '%s\n' "$out" | diff "$page.want" -
	rm -f "$page.want"
	exit 1
fi
