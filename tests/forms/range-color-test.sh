#!/bin/sh
# A slider pressed, dragged, released and clicked, a disabled one left
# alone, and a colour input given a colour through the frontend's dialog
# (VitaSurf). Usage: tests/forms/range-color-test.sh path/to/nsmonkey
#
# Must print, in order (each event trusted and bubbling):
#   r input 100   (pressed at its right end)
#   r input 50    (dragged to its middle)
#   r change 50   (released)
#   r input 0, r change 0   (a click at its left end)
#   values 0 50 #000000     (the disabled one kept its middle)
#   c input #663399, c change #663399   (rebeccapurple given)
#   values 0 50 #663399
#   r input 75, r change 75   (a finger's tap three quarters along)
#   r input 25, r change 25   (the pointer's click a quarter along)
here=$(cd "$(dirname "$0")" && pwd)
bin=$(cd "$(dirname "${1:?usage: range-color-test.sh nsmonkey}")" && pwd)/$(basename "$1")
cd "$here/../../deps/netsurf" || exit 1
{
	echo "WINDOW NEW"
	echo "WINDOW GO 0 file://$here/range-color.html"
	sleep 2
	echo "WINDOW DRAG WIN 0 DOWN X 190 Y 10 MOUSE"; sleep 0.3
	echo "WINDOW DRAG WIN 0 MOVE X 100 Y 10 MOUSE"; sleep 0.3
	echo "WINDOW DRAG WIN 0 UP X 100 Y 10 MOUSE"; sleep 0.3
	echo "WINDOW CLICK WIN 0 X 10 Y 10 BUTTON LEFT KIND SINGLE"; sleep 0.3
	echo "WINDOW DRAG WIN 0 DOWN X 190 Y 30 MOUSE"; sleep 0.3
	echo "WINDOW DRAG WIN 0 UP X 190 Y 30 MOUSE"; sleep 0.3
	echo "WINDOW EXEC WIN 0 show()"; sleep 0.3
	echo "WINDOW CLICK WIN 0 X 20 Y 50 BUTTON LEFT KIND SINGLE"; sleep 0.5
	echo "WINDOW GADGETTEXT WIN 0 rebeccapurple"; sleep 0.5
	echo "WINDOW EXEC WIN 0 show()"; sleep 0.5
	echo "WINDOW DRAG WIN 0 DOWN X 145 Y 10 TOUCH"
	echo "WINDOW DRAG WIN 0 CLICK X 145 Y 10 TOUCH"; sleep 0.5
	echo "WINDOW DRAG WIN 0 DOWN X 55 Y 10 MOUSE"
	echo "WINDOW DRAG WIN 0 CLICK X 55 Y 10 MOUSE"; sleep 0.5
	echo QUIT
} | timeout 40 "$bin" --enable_javascript=1 2>&1 | grep -oE 'rc: .*|GADGET_OPEN.*|GADGETTEXT .*'
