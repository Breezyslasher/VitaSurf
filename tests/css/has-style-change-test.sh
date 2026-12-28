#!/bin/sh
# A style attribute a :has() asks about restyles the elements such a :has()
# was tried on, and not every ancestor of each element whose style changes
# (VitaSurf; html_restyle_has in html.c).
# Usage: has-style-change-test.sh path/to/nsmonkey
bin=$(cd "$(dirname "${1:?usage: has-style-change-test.sh nsmonkey}")" && pwd)/$(basename "$1")
here=$(cd "$(dirname "$0")" && pwd)
work=$(mktemp -d)
trap 'rm -rf "${work:?}"' EXIT
mkdir -p "$work/ux0/data/VitaSurf/storage"
cat > "$work/page.html" <<'P'
<!DOCTYPE html><title>has</title><style>
.vol{width:50px;height:20px}.vol:has(> .mute[style*="display: none"]){width:10px}
.deep:has(.mute[style*="color: red"]){height:77px}
.mark:has(+ .after[style*="top"]){width:33px}
</style><body><div class=deep id=d><div><div><div><div><div><div><div>
<div class=vol id=v><button class=mute id=m>m</button></div><div class=bar id=b style="width:5px">b</div>
<div class=mark id=k>k</div><div class=after id=a>a</div><div id=late><i class=mute id=m2>x</i></div>
</div></div></div></div></div></div></div></div><script>
var out=[];
function is(n,g,w){console.log('has-style: '+(g===w?'PASS ':'FAIL ')+n+(g===w?'':': '+g+', not '+w));}
function next(fs){if(!fs.length){console.log('has-style: end');return;}fs[0]();setTimeout(function(){next(fs.slice(1));},80);}
onload=function(){setTimeout(function(){next([
function(){is('before',[v.offsetWidth,d.offsetHeight!==77,k.offsetWidth!==33].join(),'50,true,true');console.log('has-style: bar');b.style.width='6px';},
function(){is('the bar',b.offsetWidth,6);b.style.width='7px';},
function(){console.log('has-style: bar done');m.style.display='none';is('its parent, a child hidden',v.offsetWidth,10);},
function(){m.style.display='';is('and shown again',v.offsetWidth,50);m.style.color='red';is('an ancestor far up',d.offsetHeight,77);},
function(){m.style.color='';is('and back',d.offsetHeight!==77,true);a.style.top='1px';is('the element before',k.offsetWidth,33);},
function(){a.style.top='';is('and back',k.offsetWidth!==33,true);late.className='vol';is('a class that makes one a subject',late.offsetWidth,50);
 m2.style.display='none';is('then asked too',late.offsetWidth,10);}
]);},300);};
</script>
P
cd "$here/../../deps/netsurf" || exit 1
f="$work/out.txt"
: > "$f"
{ echo "WINDOW NEW file://$work/page.html"
n=0
until grep -qa "has-style: end" "$f" || [ $n -ge 100 ]; do
	sleep 0.2; n=$((n + 1))
done
echo QUIT; } | HOME="$work" VITASURF_ROOT="$here/../.." timeout 40 "$bin" --enable_javascript=1 > "$f" 2>&1
bad=0
grep -ao "has-style: [PF]A[SI][SL].*" "$f" | cut -c12-
[ "$(grep -ca 'has-style: PASS' "$f")" = 10 ] || { echo "FAIL not all of the 10 passed"; bad=1; }
most=$(sed -n '/has-style: bar$/,/has-style: bar done/p' "$f" | grep -ao '[0-9]* elements selected again' | sort -rn | head -1 | cut -d' ' -f1)
if [ -n "$most" ] && [ "$most" -le 5 ]; then
	echo "PASS a style no :has() is about selects only its element ($most)"
else
	echo "FAIL a style no :has() is about selects only its element: ${most:-no word of it}"; bad=1
fi
exit $bad
