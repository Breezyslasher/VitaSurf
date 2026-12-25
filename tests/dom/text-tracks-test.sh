#!/bin/sh
# Text tracks, <track> and WebVTT (VitaSurf), as in Chrome, whose answers
# text-tracks-expected.txt has, and captions drawn over a video.
# Usage: text-tracks-test.sh path/to/nsmonkey
bin=$(cd "$(dirname "${1:?usage: text-tracks-test.sh nsmonkey}")" && pwd)/$(basename "$1")
here=$(cd "$(dirname "$0")" && pwd)
port=$((20000 + $$ % 20000))
out=$(mktemp)
python3 "$here/text-tracks-server.py" $port "$out.mp4" 2>/dev/null &
server=$!
home=$(mktemp -d)
mkdir -p "$home/ux0/data/VitaSurf/storage"
trap 'kill $server; rm -rf "${out:?}" "${out:?}.mp4" "${home:?}"' EXIT
until python3 -c "import socket; socket.create_connection(('127.0.0.1', $port), 1)" 2>/dev/null; do
	sleep 0.2
done
cd "$here/../../deps/netsurf" || exit 1
run() {
	{ echo "WINDOW NEW http://127.0.0.1:$port$1"
	i=0
	until grep -qa "console: tt: $2" "$out" || [ $i -ge 30 ]; do
		sleep 1; i=$((i + 1))
	done
	echo "WINDOW REDRAW 0"; sleep 1
	echo QUIT; } | NO_PROXY='*' no_proxy='*' VITASURF_WIN_SIZE=960x544 HOME="$home" \
		VITASURF_ROOT="$here/../.." VITASURF_PLOT_STYLE=1 \
		timeout 60 "$bin" --enable_javascript=1 > "$out" 2>&1
}
bad=0
check() {
	if [ "$1" = 0 ]; then
		printf 'text-tracks: PASS %.90s\n' "$2"
	else
		printf 'text-tracks: FAIL %s\n' "$2"; bad=1
	fi
}
run / done
while IFS= read -r want; do
	grep -qaF "console: $want" "$out"; check $? "$want"
done < "$here/text-tracks-expected.txt"
run /film ready
for text in 'Top & centre' 'Second' 'CC'; do
	grep -qa "PLOT TEXT .* STR $text\$" "$out"; check $? "drawn: $text"
done
exit $bad
