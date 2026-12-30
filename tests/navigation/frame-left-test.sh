#!/bin/sh
# A large page that removes small frames is not held for a collection of all it
# has after each, but a small page's large frames are collected as they go, and
# with the heap short any are (VitaSurf; heap_collect_cb in vita/js/qjs.c).
# Usage: frame-left-test.sh path/to/nsmonkey
bin=$(cd "$(dirname "${1:?usage: frame-left-test.sh nsmonkey}")" && pwd)/$(basename "$1")
here=$(cd "$(dirname "$0")" && pwd)
work=$(mktemp -d)
trap 'rm -rf "${work:?}"' EXIT
cat > "$work/page.html" <<'P'
<!DOCTYPE html><title>frames</title><script>
var heavy=location.hash==='#heavy',hold=[],n=0;
for(var i=0;i<(heavy?20000:400000);i++)hold.push({a:i,b:'x'+i});
/* a heavy one leaves 6 MB or so that only a collection finds */
var src='<script>window.k=[];'+(heavy?'for(var i=0;i<40000;i++){var o={i:i,s:"n"+i};o.me=o;k.push(o);}':'')+'k.push(window)<\/script>';
function turn(){
 var f=document.createElement('iframe');
 f.onload=function(){setTimeout(function(){f.remove();n++;
  if(n<12)setTimeout(turn,250);
  else setTimeout(function(){console.log('frame-left: '+n+' went, '+hold.length+' kept');},300);},30);};
 f.srcdoc=src;document.body.appendChild(f);}
onload=function(){setTimeout(turn,300);};
</script><body><p>page</p>
P
cd "$here/../../deps/netsurf" || exit 1
run() { # NAME FREE-KB HASH
	mkdir -p "$work/$1/ux0/data/VitaSurf/storage"
	f="$work/$1.txt"
	: > "$f"
	{ echo "WINDOW NEW file://$work/page.html$3"
	n=0
	until grep -qa "frame-left: 12 went" "$f" || [ $n -ge 200 ]; do
		sleep 0.2; n=$((n + 1))
	done
	echo QUIT; } | VITASURF_HEAP_FREE_KB=$2 HOME="$work/$1" \
		VITASURF_ROOT="$here/../.." timeout 60 "$bin" --enable_javascript=1 > "$f" 2>&1
}
run large 200000 "" &
one=$!
run heavy 200000 "#heavy" &
two=$!
run short 30000 "" &
wait $one $two $!
bad=0
check() { # WHAT WANTED GOT
	if [ "$2" = "$3" ]; then echo "PASS $1"; else echo "FAIL $1: $3, not $2"; bad=1; fi
}
between() { # WHAT LOW HIGH GOT
	if [ "$4" -ge "$2" ] && [ "$4" -le "$3" ]; then echo "PASS $1 ($4)"; else echo "FAIL $1: $4, not $2 to $3"; bad=1; fi
}
# for them, or the runtime's own meanwhile
collections() { grep -caE "collected what .* left in|collected with the runtime's own" "$work/$1.txt"; }
check "large: the page went on" 1 "$(grep -ca 'frame-left: 12 went, 400000 kept' "$work/large.txt")"
check "heavy: the page went on" 1 "$(grep -ca 'frame-left: 12 went, 20000 kept' "$work/heavy.txt")"
check "short: the page went on" 1 "$(grep -ca 'frame-left: 12 went, 400000 kept' "$work/short.txt")"
between "large: few collections for the 12 frames that left" 0 3 "$(collections large)"
# the runtime's own collection may have three at once, as its heap grows
between "heavy: they are collected as they go" 4 12 "$(collections heavy)"
between "short: so are they with the heap short" 6 12 "$(collections short)"
exit $bad
