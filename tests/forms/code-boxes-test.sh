#!/bin/sh
# A code typed whole on the keyboard on the screen goes in the boxes of one
# digit each a page has for it (VitaSurf), however the page moves the focus on:
# as it hears of the digit, a little later, or by the key itself. All of it
# had gone in the first, whose maxlength was not kept and which took the focus
# back. And what a page hears of typing. Every answer is Chrome's, typed to by
# Playwright.
# Usage: tests/forms/code-boxes-test.sh path/to/nsmonkey
bin=$(cd "$(dirname "${1:?usage: code-boxes-test.sh nsmonkey}")" && pwd)/$(basename "$1")
page=$(mktemp --suffix=.html)
trap 'rm -f "${page:?}"' EXIT
cat > "$page" <<'P'
<!doctype html><style>input,textarea{width:60px;height:20px}#o input{width:30px}</style><div id=o></div>
<input id=a maxlength=4><input id=b maxlength=4 value="toolong"><input id=c type=password maxlength=3><textarea id=d maxlength=5></textarea><input id=e type=number maxlength=2><input id=f maxlength=0><input id=g maxlength=x><input id=h maxlength=3 readonly><input id=i maxlength=3><input id=j><input id=k>
<script>
var H={sync:function(b,i){b[i].oninput=function(){if(this.value&&b[i+1])b[i+1].focus()}},
timer:function(b,i){b[i].oninput=function(){if(this.value)setTimeout(function(){b[i+1]&&b[i+1].focus()},0)}},
micro:function(b,i){b[i].oninput=function(){Promise.resolve().then(function(){b[i+1]&&b[i+1].focus()})}},
frame:function(b,i){b[i].oninput=function(){requestAnimationFrame(function(){b[i+1]&&b[i+1].focus()})}},
down:function(b,i){b[i].onkeydown=function(e){if(/^\d$/.test(e.key)){e.preventDefault();this.value=e.key;b[i+1]&&b[i+1].focus()}}},
up:function(b,i){b[i].onkeyup=function(e){if(this.value.length==1&&b[i+1])b[i+1].focus()}},
last:function(b,i){b[i].oninput=function(){this.value=this.value.slice(-1);var n=b[i+1];setTimeout(function(){n&&n.focus()},10)}},
plain:function(){}},B={},L=[];
Object.keys(H).forEach(function(k){var d=document.createElement('div');B[k]=[];
 for(var i=0;i<6;i++){var e=document.createElement('input');if(k!='last')e.maxLength=1;e.id=k+i;d.appendChild(e);B[k].push(e)}
 o.appendChild(d);B[k].forEach(function(_,i){H[k](B[k],i)})});
['keydown','keypress','beforeinput','input','keyup'].forEach(function(t){[i,j].forEach(function(f){f.addEventListener(t,function(e){
 L.push(f==i?t+' '+this.value:t+' '+[e.key,e.code,e.keyCode,e.which,e.inputType,e.data,e.cancelable])})})});
k.addEventListener('beforeinput',function(e){if(e.data=='3')e.preventDefault()});
function show(k){console.log('say '+k+' '+(B[k]?B[k].map(function(e){return e.value||'_'}).join(' '):'['+document.getElementById(k).value+']'));}
function heard(){L.forEach(function(l){console.log('say '+l)});L=[]}
</script>
P
cd "$(dirname "$0")/../../deps/netsurf" || exit 1
out=$({ echo "WINDOW NEW file://$page"; sleep 1.5
	for k in sync timer micro frame down up last plain; do
		echo "WINDOW EXEC WIN 0 document.getElementById('${k}0').focus()"; sleep 0.2
		echo "WINDOW TYPE WIN 0 123456"; sleep 0.6
		echo "WINDOW EXEC WIN 0 show('$k')"; sleep 0.1
	done
	for k in a b c d e f g h i k; do
		echo "WINDOW EXEC WIN 0 document.getElementById('$k').focus();L=[]"; sleep 0.2
		echo "WINDOW TYPE WIN 0 123456"; sleep 0.4
		echo "WINDOW EXEC WIN 0 show('$k');if('$k'=='i')heard()"; sleep 0.1
	done
	echo "WINDOW EXEC WIN 0 j.focus()"; sleep 0.2
	echo "WINDOW TYPE WIN 0 a"; sleep 0.2
	echo "WINDOW EXEC WIN 0 heard()"; sleep 0.3
	echo QUIT; } | VITASURF_WIN_SIZE=960x544 timeout 40 "$bin" --enable_javascript=1 2>&1 |
	sed -n 's/.*console: say //p')
want=$(cat <<'W'
sync 1 2 3 4 5 6
timer 1 2 3 4 5 6
micro 1 2 3 4 5 6
frame 1 2 3 4 5 6
down 1 2 3 4 5 6
up 1 2 3 4 5 6
last 1 2 3 4 5 6
plain 1 _ _ _ _ _
a [1234]
b [1234]
c [123]
d [12345]
e [123456]
f []
g [123456]
h []
i [123]
W
for n in ,1 1,12 12,123; do d=${n#*,}; d=${d#"${d%?}"}
	printf '%s\n' "keydown ${n%,*}" "keypress ${n%,*}" "beforeinput ${n%,*}" "input ${n#*,}" "keyup ${n#*,}"; done
for n in 4 5 6; do printf '%s\n' 'keydown 123' 'keypress 123' 'beforeinput 123' 'keyup 123'; done
cat <<'W'
k [12456]
keydown a,KeyA,65,65,,,true
keypress a,KeyA,97,97,,,true
beforeinput ,,,0,insertText,a,true
input ,,,0,insertText,a,false
keyup a,KeyA,65,65,,,true
W
)
bad=0
n=1
while [ $n -le "$(echo "$want" | wc -l)" ]; do
	g=$(echo "$out" | sed -n "${n}p"); w=$(echo "$want" | sed -n "${n}p")
	if [ "$g" = "$w" ]; then echo "PASS $w"; else echo "FAIL $g, Chrome: $w"; bad=1; fi
	n=$((n + 1))
done
exit $bad
