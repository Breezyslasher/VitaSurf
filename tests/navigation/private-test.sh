#!/bin/sh
# Private browsing: neither session finds anything of the other's, the windows
# there were wait for it to end, and nothing of it is left (VitaSurf); see
# private-server.py.
# Usage: tests/navigation/private-test.sh path/to/nsmonkey
bin=$(cd "$(dirname "${1:?usage: private-test.sh nsmonkey}")" && pwd)/$(basename "$1")
here=$(cd "$(dirname "$0")" && pwd)
port=$((20000 + $$ % 20000))
python3 "$here/private-server.py" $port 2>/dev/null &
server=$!
out=$(mktemp); home=$(mktemp -d)
trap 'kill $server; rm -rf "${out:?}" "${home:?}"' EXIT
until python3 -c "import socket; socket.create_connection(('127.0.0.1', $port), 1)" 2>/dev/null; do
	sleep 0.2
done
mkdir -p "$home/disc"
cd "$here/../../deps/netsurf" || exit 1
u=http://127.0.0.1:$port/
{ echo "WINDOW NEW $u?normal"; sleep 2
  echo "WINDOW PRIVATE ON"
  echo "WINDOW EXEC WIN 0 ticks=0"; sleep 0.2
  echo "WINDOW NEW $u?private"; sleep 2
  echo "WINDOW EXEC WIN 1 say('kept')"; sleep 0.5
  echo "WINDOW GO 1 $u?look"; sleep 1
  echo "WINDOW EXEC WIN 0 console.log('PV waited: '+(ticks<4)+','+document.cookie)"; sleep 0.3
  echo "WINDOW PRIVATE OFF"; sleep 2.5
  echo "WINDOW EXEC WIN 0 console.log('PV went on: '+(ticks>4))"; sleep 0.2
  echo "WINDOW EXEC WIN 0 say('kept')"; sleep 0.5
  echo "WINDOW PRIVATE ON"; echo "WINDOW NEW $u?look"; sleep 1.5
  echo "WINDOW PRIVATE OFF"; sleep 0.5
  echo QUIT; } | HOME="$home" HARNESS_CACHE=1 NO_PROXY='*' no_proxy='*' VITASURF_WIN_SIZE=960x544 \
	timeout 60 "$bin" --enable_javascript=1 --disc_cache_size=33554432 \
	--disc_cache_path="$home/disc" > "$out" 2>&1
code=$?
grep -a "console: PV" "$out" | sed 's/.*console: PV //' > "$out.got"
cat > "$out.want" <<W
normal found: s=normal,,,
private found: s=private,,,
private kept: c=private+s=private,private,private,private
look found: c=private+s=look,private,private,private
waited: true,
went on: true
normal kept: c=normal+s=normal,normal,normal,normal
look found: s=look,,,
W
# what is on the disc is the other session's alone
disc="$(grep -rlaF "/kept-normal" "$home/disc" | wc -l) $(grep -rlaF "/kept-private" "$home/disc" | wc -l)"
case "$disc" in "0 "*|*" "[1-9]*) echo "on the disc: $disc"; code="disc" ;; esac
if [ $code = 0 ] && diff "$out.want" "$out.got"; then
	echo "private browsing: PASS"; bad=0
else
	echo "private browsing: FAIL (exit $code)"; bad=1
fi
rm -f "$out.want" "$out.got"
exit $bad
