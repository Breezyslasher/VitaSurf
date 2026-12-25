#!/bin/bash
# What the browser takes a page's fields for, to keep a login or an entry of
# them or to offer one, and how it fills them (VitaSurf; __vitaField and
# __vitaFill in the prelude); see logins-server.py.
# Usage: tests/input/logins-page-test.sh path/to/nsmonkey
bin=$(cd "$(dirname "${1:?usage: logins-page-test.sh nsmonkey}")" && pwd)/$(basename "$1")
here=$(cd "$(dirname "$0")" && pwd)
port=$((20000 + $$ % 20000)); o=http://127.0.0.1:$port
python3 "$here/logins-server.py" $port 2>/dev/null &
server=$!
out=$(mktemp)
trap 'kill $server; rm -f "${out:?}"' EXIT
until python3 -c "import socket; socket.create_connection(('127.0.0.1', $port), 1)" 2>/dev/null; do
	sleep 0.2
done
cd "$here/../../deps/netsurf" || exit 1
# the field, the one form left or none, and what it is
cases="p1 f1 password|$o|ann|secret||asks
u1 f1 user|$o|ann|secret||asks
other f1 |$o||||asks
plain f2 |$o|hi|||
off f2 user|$o||||
mail f4 user|$o|me@x.example||email|
first f5 entry|$o|Ann||given-name|
zip f5 entry|$o|1234||postal-code|
code f5 |$o|99|||
card f5 |$o|4111|||
q f5 |$o|cats|||
again f6 password|$o|bob|is||asks
n7 f7 password|$o|bob|fresh||asks
p8 f8 password|$o|kim|pw||asks"
{ echo "WINDOW NEW"; sleep 0.3
  while read -r id form want; do
	echo "WINDOW GO 0 $o/?focus=$id&only=$form"; sleep 0.8
	echo "WINDOW FIELD WIN 0"; sleep 0.1
  done <<< "$cases"
  echo "WINDOW GO 0 $o/?focus=p1&only=f1"; sleep 0.8
  echo "WINDOW FIELD WIN 0 zoe n3w"; sleep 0.2; echo "WINDOW EXEC WIN 0 said()"; sleep 0.3
  echo QUIT; } | NO_PROXY='*' no_proxy='*' VITASURF_WIN_SIZE=960x544 \
	timeout 60 "$bin" --enable_javascript=1 > "$out" 2>&1
code=$?; bad=0
while read -r id form want && IFS= read -r got <&3; do
	if [ "$got" = "$want" ]; then echo "logins: PASS $id"
	else echo "logins: FAIL $id: $got, not $want"; bad=1; fi
done 3< <(grep -a "WINDOW FIELD" "$out" | sed 's/^[^|]*|//') <<< "$cases
fill f1 password|$o|zoe|n3w||asks"
heard=$(grep -a "LG heard" "$out" | sed 's/.*heard: //')
if [ $code = 0 ] && [ "$heard" = "u1=zoe,change u1 true,p1=n3w,change p1 true" ]; then
	echo "logins: PASS the page hears of what is filled"
else
	echo "logins: FAIL the page heard: $heard (exit $code)"; bad=1
fi
exit $bad
