#!/bin/bash
# A tap on a disabled control does nothing and is heard by no one, whether
# it is disabled itself or by a fieldset round it, but not in its legend.
# Usage: tests/forms/disabled-controls-test.sh path/to/nsmonkey
bin=$(realpath "${1:?usage: disabled-controls-test.sh nsmonkey}")
cd "$(dirname "$0")/../../deps/netsurf" || exit 1
page=$(mktemp --suffix=.html)
cat > "$page" <<'P'
<!doctype html><style>body{margin:0}input,button,fieldset,legend{position:absolute;margin:0;width:40px;height:40px;padding:0;border:0;top:0}</style>
<input type=checkbox id=a style="left:0"><input type=checkbox id=b disabled style="left:50px">
<fieldset disabled style="left:100px;width:200px"><legend><input type=checkbox id=c style="left:0"></legend><input type=checkbox id=d style="left:50px"><button id=e type=button style="left:100px"><span>button</span></button></fieldset>
<button id=f style="left:300px" disabled>off</button><button id=g style="left:350px">on</button>
<script>var got=[];document.addEventListener('click',function(e){got.push((e.target.closest('button,input')||e.target).id);});
setTimeout(function(){console.log('GOT '+'abcd'.split('').map(function(i){return i+(document.getElementById(i).checked?1:0);}).join(' ')+' clicks '+got.join('')+
 ' '+['b','c','d','e'].map(function(i){return document.getElementById(i).matches(':disabled')?'off':'on';}).join(' '));},4000);</script>
P
out=$({ echo "WINDOW NEW file://$page"; sleep 1.5
	for x in 20 70 120 170 220 320 370; do
		echo "WINDOW CLICK WIN 0 X $x Y 20 BUTTON LEFT KIND SINGLE"; sleep 0.2
	done
	sleep 3; echo QUIT; } | NO_PROXY='*' VITASURF_WIN_SIZE=960x544 \
	"$bin" --enable_javascript=1 2>&1 | grep -a -o 'GOT .*')
rm -f "$page"
want='GOT a1 b0 c1 d0 clicks acg off on off off'
if [ "$out" = "$want" ]; then echo "PASS disabled-controls"; else echo "FAIL $out, not $want"; exit 1; fi
