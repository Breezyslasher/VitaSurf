#!/bin/sh
# What is blurred is kept from one redraw to the next, and is not kept once
# what is in it has changed (VitaSurf).
# Usage: tests/paint/blurred-again-test.sh path/to/nsmonkey
here=$(cd "$(dirname "$0")" && pwd)
bin=$(cd "$(dirname "${1:?usage: blurred-again-test.sh nsmonkey}")" && pwd)/$(basename "$1")
dir=$(mktemp -d)
trap 'rm -rf "$dir"' EXIT
page() {
	cat <<P
<!DOCTYPE html><style>body{margin:0;background:#fff}.f{filter:blur(8px);position:absolute}
#a{left:40px;top:40px;width:300px;height:200px}#a div{height:100%;background:linear-gradient(90deg,#c00,#08f)}
#b{left:500px;top:60px;width:200px;height:120px;border-radius:30px;background:linear-gradient($1,#0a4,#fc0)}</style>
<div class=f id=a><div style="margin-left:$2px"></div></div><div class=f id=b></div>
P
}
page 90deg 0 > "$dir/one.html"
page 0deg 90 > "$dir/two.html"
{ cat "$dir/one.html"; cat <<P
<script>setTimeout(function(){document.querySelector('#a div').style.marginLeft='90px';
document.getElementById('b').style.backgroundImage='linear-gradient(0deg,#0a4,#fc0)';},4000)</script>
P
} > "$dir/changes.html"
cd "$here/../../deps/netsurf" || exit 1
# a page's redraws, the last of which is the picture kept
draw() {
	{
		echo "WINDOW NEW file://$dir/$1.html"
		sleep 2
		echo "WINDOW REDRAW 0"
		echo "WINDOW REDRAW 0"
		[ "$3" = early ] || sleep 5
		echo "WINDOW REDRAW 0"
		sleep 1
		echo QUIT
	} | VITASURF_PLOT_STYLE=1 VITASURF_PLOT_PAINT="$dir/$2.ppm" \
		VITASURF_WIN_SIZE=960x544 HOME="$dir" \
		timeout 40 "$bin" --enable_javascript=1 > /dev/null 2>&1
}
draw one one early & draw two two early & draw changes before early &
draw changes after late & wait
fails=0
say() { if [ "$2" = "$3" ]; then echo "PASS $1"; else echo "FAIL $1"; fails=1; fi; }
same() { cmp -s "$dir/$1.ppm" "$dir/$2.ppm" && echo same || echo other; }
[ -s "$dir/one.ppm" ] || { echo "FAIL nothing drawn"; exit 1; }
say "drawn again, as it was" "$(same one before)" same
say "the two differ" "$(same one two)" other
say "changed, as it is" "$(same two after)" same
exit $fails
