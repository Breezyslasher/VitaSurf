#!/bin/sh
# An inline put before the inline content of a positioned, a fixed or an
# inline-block span goes into its line, without the page being built again
# (VitaSurf; box_show_in_inline in box_construct.c).
# Usage: inline-front-test.sh path/to/nsmonkey
bin=$(cd "$(dirname "${1:?usage: inline-front-test.sh nsmonkey}")" && pwd)/$(basename "$1")
here=$(cd "$(dirname "$0")" && pwd)
work=$(mktemp -d)
trap 'rm -rf "${work:?}"' EXIT
mkdir -p "$work/ux0/data/VitaSurf/storage"
cat > "$work/page.html" <<'P'
<!DOCTYPE html><title>front</title><body><p>one</p><script>
var S=['position:absolute;top:-999px','position:fixed;left:0;top:0','display:inline-block'],T=S.map(function(c){
 var t=document.createElement('span');t.style.cssText=c;t.innerHTML='<span>b</span> tail';
 document.body.insertBefore(t,document.body.firstChild);return t;}),n=0,was;
function put(){
 if(n===12){console.log('inline-front: grew '+T.map(function(t,i){return t.offsetWidth>was[i]+100;}).join());return;}
 var s=document.createElement('span');s.textContent='word ';T[n%3].insertBefore(s,T[n%3].firstChild);n++;
 setTimeout(put,60);}
onload=function(){setTimeout(function(){was=T.map(function(t){return t.offsetWidth;});
 console.log('inline-front: begins');put();},400);};
</script><p>two</p>
P
cd "$here/../../deps/netsurf" || exit 1
f="$work/out.txt"
: > "$f"
{ echo "WINDOW NEW file://$work/page.html"
n=0
until grep -qa "inline-front: grew" "$f" || [ $n -ge 100 ]; do
	sleep 0.2; n=$((n + 1))
done
echo QUIT; } | HOME="$work" VITASURF_ROOT="$here/../.." timeout 40 "$bin" --enable_javascript=1 > "$f" 2>&1
bad=0
check() { # WHAT WANTED GOT
	if [ "$2" = "$3" ]; then echo "PASS $1"; else echo "FAIL $1: $3, not $2"; bad=1; fi
}
check "the words are there" 1 "$(grep -ca 'inline-front: grew true,true,true' "$f")"
check "the page was not built again" 0 "$(sed -n '/inline-front: begins/,$p' "$f" | grep -ca 'layout rebuilt after script')"
exit $bad
