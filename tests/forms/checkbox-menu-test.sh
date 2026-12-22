#!/bin/sh
# A menu a checkbox opens with :checked ~ #menu and no script (VitaSurf):
# a tap on the box shows the red block and a tap on its label hides it.
# Usage: checkbox-menu-test.sh nsmonkey
#
# Must print "0 1 0", then "0 1 1" with JavaScript off, where a label does
# nothing: how many times the block is drawn before a tap, after a tap on
# the box, and after a tap on the label.
here=$(cd "$(dirname "$0")" && pwd)
bin=$(cd "$(dirname "${1:?usage: checkbox-menu-test.sh nsmonkey}")" && pwd)/$(basename "$1")
cd "$here/../../deps/netsurf" || exit 1
for js in 1 0; do
	{
		echo "WINDOW NEW"
		echo "WINDOW GO 0 file://$here/checkbox-menu.html"
		sleep 2
		echo "WINDOW REDRAW 0"; sleep 0.3
		echo "WINDOW DRAG WIN 0 DOWN X 10 Y 10 TOUCH"
		echo "WINDOW DRAG WIN 0 CLICK X 10 Y 10 TOUCH"; sleep 0.7
		echo "WINDOW REDRAW 0"; sleep 0.3
		echo "WINDOW DRAG WIN 0 DOWN X 120 Y 10 TOUCH"
		echo "WINDOW DRAG WIN 0 CLICK X 120 Y 10 TOUCH"; sleep 0.7
		echo "WINDOW REDRAW 0"; sleep 0.3
		echo QUIT
	} | timeout 30 "$bin" --enable_javascript=$js 2>&1 |
		awk '/^WINDOW REDRAW .* START/ { c = 0 }
			/^PLOT RECT X0 0 Y0 50 X1 50 Y1 80/ { c++ }
			/^WINDOW REDRAW .* STOP/ { printf "%s%d", sep, c; sep = " " }
			END { print "" }'
done
