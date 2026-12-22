#!/bin/sh
# line-height: normal from the font's metrics (VitaSurf), with DejaVu.
# Usage: tests/font/line-height-normal-test.sh path/to/nsmonkey [fontdir]
here=$(cd "$(dirname "$0")" && pwd)
bin=$(cd "$(dirname "${1:?usage: line-height-normal-test.sh nsmonkey}")" && pwd)/$(basename "$1")
cd "$here/../../deps/netsurf" || exit 1
{
	echo "WINDOW NEW"
	echo "WINDOW GO 0 file://$here/line-height-normal.html"
	sleep 3
	echo QUIT
} | VITASURF_MONKEY_FONT=${2:-/usr/share/fonts/truetype/dejavu} timeout 30 \
	"$bin" --enable_javascript=1 2>&1 | grep -oE 'line-height-normal: .*'
