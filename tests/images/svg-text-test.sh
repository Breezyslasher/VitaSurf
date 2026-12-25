#!/bin/sh
# Text in a graphic is drawn where, and as, Chrome draws it (VitaSurf).
# Usage: tests/images/svg-text-test.sh path/to/nsmonkey [fonts]
# The places are getStartPositionOfChar()'s in Chrome, to a pixel.
here=$(cd "$(dirname "$0")" && pwd)
bin=$(cd "$(dirname "${1:?usage: svg-text-test.sh nsmonkey}")" && pwd)/$(basename "$1")
cd "$here/../../deps/netsurf" || exit 1
out=$({
	echo "WINDOW NEW"
	echo "WINDOW GO 0 file://$here/svg-text.html"
	sleep 3
	echo "WINDOW REDRAW 0"
	sleep 1
	echo QUIT
} | VITASURF_PLOT_STYLE=1 VITASURF_MONKEY_FONT=${2:-/usr/share/fonts/truetype/dejavu} \
	timeout 30 "$bin" --enable_javascript=1 2>&1)
fails=0
# text, x, y, colour (BGR, its top byte inverted alpha), points, weight
check() {
	got=$(echo "$out" | awk -v want="$1" '/PLOT FONT/{f=$4" "$6+0" "$8}
		/PLOT TEXT/{x=$4;y=$6;t=$0;sub(/.*STR /,"",t);
		if(t==want){print x" "y" "f;exit}}')
	set -- "$1" "$2" "$3" "$4 $5 $6"
	if echo "$got" | awk -v x="$2" -v y="$3" -v f="$4" '
		{dx=$1-x;dy=$2-y;ok=dx*dx<=1.6&&dy*dy<=1.6&&($3" "$4" "$5)==f}
		END{exit !ok}'; then
		echo "PASS $1"
	else
		echo "FAIL $1: got '$got' want '$2 $3 $4'"; fails=1
	fi
}
# dominant-baseline: central moves these from Chrome's 20, 40 and 60
check "axis" 71.9 24.8 00555555 10.5 400
check "rule" 72.9 44.8 00555555 10.5 400
check "big" 64.5 66.9 00555555 15 700
check "middle" 157.2 20 00000000 9 400
check " bold" 198.2 20 00008000 9 700
check " x" 231.9 20 00000000 9 400
check "two words" 169.3 40 00000000 9 400
check "down" 183.8 60.5 00000000 9 400
check "line one" 10 116.8 00000000 10.5 400
check "line two" 10 133.6 00000000 10.5 400
check "cd" 50 160 00000000 10.5 400
check "b" 30 160 00000000 10.5 400
check "c" 32.5 184 00000000 10.5 400
check "scaled" 210 114 00000000 8.25 400
# text with a line is drawn as its letters' outline, on the same place
if echo "$out" | awk '/PLOT PATHDATA/{ok=0;for(i=4;i<=NF;i++){if($i+0==0&&$i!="0.0"){c=0;continue}
		c++;if(c%2){if($i<199||$i>262){ok=-9;break}}
		else if($i<127||$i>141){ok=-9;break}else ok++}
		if(ok>40)found=1}END{exit !found}'; then
	echo "PASS unfilled"
else
	echo "FAIL unfilled: no outline of it"; fails=1
fi
check "half" 200 180 7f000000 10.5 400
for t in hidden gone; do
	if echo "$out" | grep -q "PLOT TEXT.*STR $t"; then
		echo "FAIL $t is drawn"; fails=1
	else
		echo "PASS $t is not drawn"
	fi
done
if echo "$out" | grep -q "EVENODD"; then
	echo "PASS fill-rule from a rule"
else
	echo "FAIL fill-rule from a rule"; fails=1
fi
exit $fails
