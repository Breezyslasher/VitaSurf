#!/bin/sh
# What moved and has been taken out of the page is no part of its next frames
# (VitaSurf): a list that is filled again and again would leave no room for
# what is there. Usage: removed-elements-test.sh path/to/nsmonkey
bin=$(cd "$(dirname "${1:?usage: removed-elements-test.sh nsmonkey}")" && pwd)/$(basename "$1")
page=$(mktemp --suffix=.html)
trap 'rm -f "${page:?}"' EXIT
cat > "$page" <<'P'
<!DOCTYPE html><style>@keyframes o{from{opacity:0}to{opacity:1}}@keyframes w{from{width:10px}to{width:90px}}.a{animation:o 1s infinite;height:10px;background:red}.w{animation:w 1s infinite;height:5px}</style><body><div id=p><div class=a><b class=w style="display:block">x</b></div><div class=a style="color:red">y</div><div class=w>z</div></div><div class=a id=q>k</div><script>
onload=function(){var n=0;setInterval(function(){var p=document.getElementById('p');n++;if(n%4==1){p.children[0].remove()}if(n%4==2){var d=document.createElement('div');d.className='a';d.innerHTML='<b class=w style="display:block;margin:1px">x</b>';p.insertBefore(d,p.firstChild)}if(n%4==3){p.replaceChildren(p.lastChild,document.getElementById('q'))}if(n%4==0){p.innerHTML='<div class=a>u</div><div class=w style="margin:2px">v</div><div class=a id=q>k</div>'}},37)}
</script>
P
cd "$(dirname "$0")/../../deps/netsurf" || exit 1
most=$({ echo "WINDOW NEW file://$page"; sleep 14; echo QUIT; } |
	timeout 60 "$bin" --enable_javascript=1 2>&1 |
	sed -n 's/.*anim: .* a second), \([0-9]*\) elements a frame.*/\1/p' |
	sort -n | tail -1)
if [ -n "$most" ] && [ "$most" -le 8 ]; then
	echo "PASS $most elements a frame"
else
	echo "FAIL ${most:-no} elements a frame, not a few"; exit 1
fi
