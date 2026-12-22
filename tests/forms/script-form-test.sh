#!/bin/sh
# A script's form typed into and submitted by taps (VitaSurf).
# Usage: tests/forms/script-form-test.sh path/to/nsmonkey
here=$(cd "$(dirname "$0")" && pwd)
bin=$(cd "$(dirname "${1:?usage: script-form-test.sh nsmonkey}")" && pwd)/$(basename "$1")
tap() { echo "WINDOW DRAG WIN 0 DOWN X $1 Y $2 TOUCH"; echo "WINDOW DRAG WIN 0 CLICK X $1 Y $2 TOUCH"; sleep 0.5; }
cd "$here/../../deps/netsurf" || exit 1
{
	echo "WINDOW NEW"
	echo "WINDOW GO 0 file://$here/script-form.html"
	sleep 2
	tap 200 55; echo "WINDOW TYPE WIN 0 tester"; sleep 1
	echo "WINDOW EXEC WIN 0 check()"; sleep 0.5
	tap 200 105; echo "WINDOW TYPE WIN 0 testpass123"; sleep 0.5
	tap 200 155
	sleep 2
	echo QUIT
} | timeout 40 "$bin" --enable_javascript=1 2>&1 | grep -oE 'script-form: .*'
