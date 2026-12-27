#!/bin/sh
# Cookies kept in the file from one run of the browser to the next: one with an
# empty value comes back with the rest, as in Chrome, and a damaged line costs
# its own cookie alone (VitaSurf, urldb_load_cookies).
# Usage: tests/cookies/cookie-file-test.sh path/to/nsmonkey
bin=$(cd "$(dirname "${1:?usage: cookie-file-test.sh nsmonkey}")" && pwd)/$(basename "$1")
here=$(cd "$(dirname "$0")" && pwd)
port=$((20000 + $$ % 20000))
home=$(mktemp -d)
python3 "$here/cookie-file-server.py" $port > "$home/said" 2>&1 &
server=$!
trap 'kill $server; rm -rf "${home:?}"' EXIT
until python3 -c "import socket; socket.create_connection(('127.0.0.1', $port), 1)" 2>/dev/null; do
	sleep 0.2
done
cd "$here/../../deps/netsurf" || exit 1
visit() {
	{ echo "WINDOW NEW http://127.0.0.1:$port/$1"; sleep 2; echo QUIT; } |
		HOME="$home" NO_PROXY='*' no_proxy='*' timeout 40 "$bin" \
		--cookie_file="$home/jar" --cookie_jar="$home/jar" > "$home/$1.log" 2>&1
}
bad=0
check() {
	got=$(tail -n 1 "$home/said")
	if [ "$got" = "$2" ]; then echo "PASS $1"
	else echo "FAIL $1: $got"; bad=1; fi
}
want='/get a_first=1; b_empty=; c_after=2; d_quoted="x y"; e_eq=p=q; f_name_only; g_java=x=y/z; h_last=3'
visit set
visit get
check "every cookie comes back" "$want"
# between two good lines: one cut short, one for a host with no address, one
# with an address that is none, one with no tabs
{ sed -n '/^Version/q;p' "$home/jar"; grep '^Version' "$home/jar"
  grep "a_first" "$home/jar"
  printf '0\t127.0.0.1\t0\t/\t1\t0\n'
  grep "a_first" "$home/jar" | sed 's/a_first/x/; s/http\thttp[^\t]*/unused\tunused/'
  grep "a_first" "$home/jar" | sed 's/a_first/y/; s/http\thttp[^\t]*/http\t::::/'
  echo "nonsense"
  grep "127.0.0.1" "$home/jar" | grep -v "a_first"; } > "$home/jar2"
mv "$home/jar2" "$home/jar"
visit get
check "damaged lines cost no others" "$want"
exit $bad
