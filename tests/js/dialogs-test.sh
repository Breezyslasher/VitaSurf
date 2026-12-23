#!/bin/sh
# A page's alert, confirm and prompt ask the user, script waits for the
# answer, and a page that keeps asking can be stopped (VitaSurf). The harness
# answers from VITASURF_DIALOGS and says on its output what it was asked.
# Usage: tests/js/dialogs-test.sh path/to/nsmonkey
bin=$(cd "$(dirname "${1:?usage: dialogs-test.sh nsmonkey}")" && pwd)/$(basename "$1")
here=$(cd "$(dirname "$0")" && pwd)
dir=$(mktemp -d) || exit 1
trap 'rm -rf "${dir:?}"' EXIT
cat > "$dir/p.html" <<'P'
<!DOCTYPE html><script>
var r=[];
r.push(alert('a\r\nb'));
r.push(confirm('sure?'),confirm());
r.push(prompt('name','me'),prompt('name'),prompt('gone'));
console.log('answers '+JSON.stringify(r));
setTimeout(function(){
	var n=0;
	while(n<50&&confirm('again '+n))n++;
	console.log('stopped after '+n+', then '+confirm('no more')+' '+prompt('nor this'));
},3500);
</script>
P
cd "$here/../../deps/netsurf" || exit 1
out=$({ echo "WINDOW NEW file://$dir/p.html"; sleep 6; echo QUIT; } |
	VITASURF_DIALOGS="ok
ok
cancel
=you é
=
cancel
ok
ok
ok
ok
ok
ok
cancel" timeout 30 "$bin" --enable_javascript=1 2>&1)
bad=0
has() { # name, a line there must be
	if echo "$out" | grep -qF "$2"; then echo "dialogs: PASS $1"
	else echo "dialogs: FAIL $1"; bad=1; fi
}
has "alert's words, its lines as one kind" "DIALOG 0 [a"
has "confirm's" "DIALOG 1 [sure?] []"
has "prompt's words and its text to begin with" "DIALOG 2 [name] [me]"
has "the answers" 'answers [null,true,false,"you é","",null]'
has "a page that keeps asking" "DIALOG 1 [This page keeps opening messages."
has "is stopped" "stopped after 6, then false null"
[ $bad = 0 ] || echo "$out" | grep "DIALOG\|answers\|stopped"
exit $bad
