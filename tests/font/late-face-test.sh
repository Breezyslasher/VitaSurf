#!/bin/sh
# Text laid out before its web font arrives is measured again (VitaSurf).
# Usage: tests/font/late-face-test.sh path/to/nsmonkey [port]
here=$(cd "$(dirname "$0")" && pwd)
bin=$(cd "$(dirname "${1:?usage: late-face-test.sh nsmonkey [port]}")" && pwd)/$(basename "$1")
port=${2:-8013}
python3 -I "$here/late-face-server.py" "$port" &
server=$!
trap 'kill "$server"' EXIT
sleep 1
cd "$here/../../deps/netsurf" || exit 1
{
	echo "WINDOW NEW"
	echo "WINDOW GO 0 http://127.0.0.1:$port/"
	sleep 6
	echo QUIT
} | MONKEY_WEBFONTS=1 NO_PROXY='*' VITASURF_NOCACHE=1 timeout 40 \
	"$bin" --enable_javascript=1 2>&1 | grep -oE 'late-face: .*'
