#!/bin/sh
# What is drawn again after a change covers everything the change altered,
# and is not the whole window each time (VitaSurf): see redraw-areas-check.py.
# Usage: tests/layout/redraw-areas-test.sh path/to/nsmonkey
exec python3 "$(dirname "$0")/redraw-areas-check.py" \
	"${1:?usage: redraw-areas-test.sh nsmonkey}"
