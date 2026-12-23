#!/bin/sh
# What a page being left is told, whether the user is asked first, and what
# its storage is to the next page and to other pages (VitaSurf); see
# leave-server.py. Usage: leave-test.sh path/to/nsmonkey
bin=$(cd "$(dirname "${1:?usage: leave-test.sh nsmonkey}")" && pwd)/$(basename "$1")
here=$(cd "$(dirname "$0")" && pwd)
port=$((20000 + $$ % 20000))
python3 "$here/leave-server.py" $port 2>/dev/null &
server=$!
out=$(mktemp)
home=$(mktemp -d)
mkdir -p "$home/ux0/data/VitaSurf/storage"
trap 'kill $server; rm -f "${out:?}"; rm -rf "${home:?}"' EXIT
until python3 -c "import socket; socket.create_connection(('127.0.0.1', $port), 1)" 2>/dev/null; do
	sleep 0.2
done
cd "$here/../../deps/netsurf" || exit 1
root=$(cd ../.. && pwd)
{ echo "WINDOW NEW http://127.0.0.1:$port/a"; sleep 9
  echo "WINDOW GO 0 http://127.0.0.1:$port/unused"; sleep 2
  echo "WINDOW CLICK WIN 0 X 50 Y 50 BUTTON LEFT KIND SINGLE"; sleep 4
  echo QUIT; } |
	HOME="$home" VITASURF_ROOT="$root" NO_PROXY='*' no_proxy='*' \
	VITASURF_WIN_SIZE=960x544 VITASURF_DIALOGS="$(printf 'cancel\nok')" \
	timeout 60 "$bin" --enable_javascript=1 2>&1 |
	grep -ao 'console: leave: .*\|^DIALOG.*' | sed 's/^console: //' > "$out"
bad=0
while IFS= read -r want; do
	if grep -qxF "$want" "$out"; then
		printf 'leave: PASS %.80s\n' "${want#leave: }"
	else
		printf 'leave: FAIL wanted %s\n' "$want"; bad=1
	fi
done <<'W'
leave: link: top:beforeunload,visible,document,cancelable top:pagehide(false,PageTransitionEvent),visible,document,cancelable top:visibilitychange,hidden,true,true frame:beforeunload,visible,document,cancelable frame:pagehide(false,PageTransitionEvent),visible,document,cancelable frame:visibilitychange,hidden,true,true inner:beforeunload,visible,document,cancelable inner:pagehide(false,PageTransitionEvent),visible,document,cancelable inner:visibilitychange,hidden,true,true
leave: pageshow: PageTransitionEvent false complete
leave: session kept: from a
leave: reload: b:beforeunload,visible,document,cancelable b:pagehide(false,PageTransitionEvent),visible,document,cancelable b:visibilitychange,hidden,true,true
leave: session after a reload: from a 3
leave: session there: 0 0
leave: replace: b:beforeunload,visible,document,cancelable b:pagehide(false,PageTransitionEvent),visible,document,cancelable b:visibilitychange,hidden,true,true
leave: session back: from a undefined
leave: storage events here: none
leave: in the frame: one,,1,/back,local one,1,,/back,local two,,2,/back,session
leave: the frame has it: 2 undefined
leave: and this page the frame's: frame
leave: too much: QuotaExceededError null
leave: storage under a base: undefined undefined from a
leave: fetch under a base: TypeError
DIALOG 1 [Leave this page? Changes you made may not be saved.] []
leave: stayed
leave: left
W
# a page nobody has used does not get to ask, and one that has asks twice:
# the first time the user stays
n=$(grep -c '^DIALOG' "$out")
if [ "$n" -ne 2 ] || ! grep -q 'asked an unused page' "$out"; then
	printf 'leave: FAIL the user was asked %d times, not 2\n' "$n"; bad=1
fi
[ $bad -eq 0 ] || cat "$out"
exit $bad
