#!/bin/sh
# Back and forward through what a page puts in the history, and out of it
# (VitaSurf). Usage: tests/navigation/history-test.sh path/to/nsmonkey
here=$(cd "$(dirname "$0")" && pwd)
bin=$(cd "$(dirname "${1:?usage: history-test.sh nsmonkey}")" && pwd)/$(basename "$1")
cd "$here/../../deps/netsurf" || exit 1
fails=0
tap() { echo "WINDOW CLICK WIN 0 X 50 Y $1 BUTTON LEFT KIND SINGLE"; sleep 1; }
frag=25 push=75 back=125 out=175 on=225 reload=275 replace=325
go() { echo "WINDOW GO 0 file://$here/history.html$1"; sleep 2; }
step() { echo "WINDOW $1 WIN 0"; sleep 1; }
# what, the commands, what the page should say
check() {
	got=$({ echo "WINDOW NEW file://$here/history.html?first"; sleep 3
		$2; echo QUIT; } | timeout 60 "$bin" --enable_javascript=1 2>&1 |
		sed -n 's/.*history: //p' | tail -n +2)
	if [ "$got" = "$3" ]; then echo "PASS $1"; else
		echo "FAIL $1: got:"; echo "$got"; fails=1; fi
}
one() { go ?b; tap $frag; step BACK; step FORWARD; step BACK; step BACK; }
check "back from a fragment, then from the page" one 'loaded history.html?b null
popstate history.html?b#two null
hashchange history.html?b#two null
popstate history.html?b null
hashchange history.html?b null
popstate history.html?b#two null
hashchange history.html?b#two null
popstate history.html?b null
hashchange history.html?b null
loaded history.html?first null'
two() { go ?b; tap $push; step BACK; tap $push; tap $out; }
check "back from what a page pushed, and history.go past it" two 'loaded history.html?b null
pushed history.html?pushed {"n":1}
popstate history.html?b null
pushed history.html?pushed {"n":1}
loaded history.html?first null'
three() { go ?b; tap $back; step FORWARD; }
check "history.back() on a page's first entry leaves it" three 'loaded history.html?b null
loaded history.html?first null
loaded history.html?b null'
four() { go ?idle; step BACK; }
check "back passes over an entry the user never used" four 'loaded history.html?idle null
loaded history.html?first null'
five() { tap $on; sleep 1; step BACK; }
check "a page that sent itself on is not gone back to" five 'on
loaded history.html?arrived null
loaded history.html?first null'
six() { go ?b; tap $replace; sleep 1; step BACK; }
check "location.replace takes the page's place" six 'loaded history.html?b null
loaded history.html?replaced null
loaded history.html?first null'
seven() { go "?b#two"; echo "WINDOW RELOAD 0"; sleep 2; tap $reload; sleep 1; }
check "a reload keeps the fragment" seven 'loaded history.html?b#two null
loaded history.html?b#two null
loaded history.html?b#two null'
exit $fails
