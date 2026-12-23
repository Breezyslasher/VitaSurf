#!/bin/sh
# window.open: the opened window and its opener see of each other what they do
# in Chrome (VitaSurf), whose answers these are; see window-open-server.py.
# Usage: tests/navigation/window-open-test.sh path/to/nsmonkey
bin=$(cd "$(dirname "${1:?usage: window-open-test.sh nsmonkey}")" && pwd)/$(basename "$1")
here=$(cd "$(dirname "$0")" && pwd)
port=$((20000 + $$ % 20000))
python3 "$here/window-open-server.py" $port 2>/dev/null &
server=$!
out=$(mktemp)
trap 'kill $server; rm -f "${out:?}"' EXIT
until python3 -c "import socket; socket.create_connection(('127.0.0.1', $port), 1)" 2>/dev/null; do
	sleep 0.2
done
cd "$here/../../deps/netsurf" || exit 1
{ echo "WINDOW NEW http://127.0.0.1:$port/"; sleep 2
  echo "WINDOW DRAG WIN 0 DOWN X 100 Y 100 TOUCH"
  echo "WINDOW DRAG WIN 0 CLICK X 100 Y 100 TOUCH"; sleep 12
  echo QUIT; } | NO_PROXY='*' no_proxy='*' VITASURF_WIN_SIZE=960x544 \
	timeout 60 "$bin" --enable_javascript=1 > "$out" 2>&1
bad=0
while IFS= read -r want; do
	if grep -qaF "console: $want" "$out"; then
		printf 'window.open: PASS %s\n' "${want%%: [\[\"tf]*}"
	else
		printf 'window.open: FAIL %s\n' "$want"; bad=1
	fi
done <<W
untouched: true
own: [null,false,""]
opened: ["object",false,false,true]
same: message: ["hello from login",true,true]
same: reached: ["popup",1,true,"login","/same",true]
same: closed itself: [true,["bye",7,true,"opener"]]
other: message: ["from afar",true,true]
other: kept out: ["!SecurityError","!SecurityError",false,0,"!SecurityError"]
other: answered: [{"to":"you"},"http://127.0.0.1:$port",true,"!SecurityError"]
other: closed from here: true
named: one: [true,"?2"]
bounced back: ["?token=1&n=again","?token=1&n=again"]
written: "written by hand"
a bad address: "!SyntaxError"
itself: true
done
W
grep -aE 'SIGSEGV|SIGABRT|Assertion' "$out" && bad=1
exit $bad
