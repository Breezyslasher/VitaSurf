#!/bin/sh
# Typing into editing hosts (VitaSurf): taps on four contenteditable
# divs, each answered by the keyboard's text (WINDOW EDITTEXT).
# Usage: tests/forms/edit-test.sh path/to/nsmonkey
#
# Must print, in order:
#   a focus, active a; a beforeinput insertText "hello world" true true
#     ranges 1; a input insertText "hello world" "hello world"
#   a again: its text, now plain, offered and replaced by "x\ny":
#     insertText "x", insertParagraph, insertText "y", the host "x<br>y"
#   b: its text offered and replaced: insertText "new" "new"
#   c: rich text, nothing offered: "!" put at its end
#   d: beforeinput cancelled: nothing changes, and no input
#   html "x<br>y" "new" "<b>rich</b> text!" ""
here=$(cd "$(dirname "$0")" && pwd)
bin=$(cd "$(dirname "${1:?usage: edit-test.sh nsmonkey}")" && pwd)/$(basename "$1")
tap() { echo "WINDOW DRAG WIN 0 DOWN X $1 Y $2 TOUCH"; echo "WINDOW DRAG WIN 0 CLICK X $1 Y $2 TOUCH"; sleep 0.5; }
cd "$here/../../deps/netsurf" || exit 1
{
	echo "WINDOW NEW"
	echo "WINDOW GO 0 file://$here/edit.html"
	sleep 2
	tap 50 15; echo "WINDOW EDITTEXT WIN 0 hello world"; sleep 0.5
	tap 50 15; printf '%s\n' 'WINDOW EDITTEXT WIN 0 x\ny'; sleep 0.5
	tap 50 47; echo "WINDOW EDITTEXT WIN 0 new"; sleep 0.5
	tap 50 79; echo "WINDOW EDITTEXT WIN 0 !"; sleep 0.5
	tap 50 111; echo "WINDOW EDITTEXT WIN 0 nope"; sleep 0.5
	echo "WINDOW EXEC WIN 0 show()"; sleep 0.5
	echo QUIT
} | timeout 40 "$bin" --enable_javascript=1 2>&1 | grep -oE 'edit: .*|EDITTEXT .*'
