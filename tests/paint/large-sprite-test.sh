#!/bin/sh
# A <use> of a drawing in a file of a megabyte and more, as a site with every
# icon it has in one file asks for (VitaSurf).
# Usage: tests/paint/large-sprite-test.sh path/to/nsmonkey
here=$(cd "$(dirname "$0")" && pwd)
NSMONKEY=$(cd "$(dirname "${1:?usage: large-sprite-test.sh nsmonkey}")" && pwd)/$(basename "$1")
export NSMONKEY
dir=$(mktemp -d) || exit 1
trap 'rm -r "$dir"' EXIT
python3 - "$dir" <<'PY'
import sys
d = sys.argv[1]
with open(d + '/icons.svg', 'w') as f:
    f.write('<svg xmlns="http://www.w3.org/2000/svg">')
    for i in range(300):
        f.write('<symbol id="filler-%d" viewBox="0 0 10 10"><path d="M0 0%s"/>'
                '</symbol>' % (i, ' L9 9>\'' * 600))
    f.write('<symbol id="last" viewBox="0 0 10 10"><path fill="currentColor"'
            ' d="M0 0h10v10H0z"/></symbol></svg>')
with open(d + '/page.html', 'w') as f:
    f.write('<!doctype html><!-- painted: 30,30=#0088cc 100,30=#ffffff -->'
            '<style>body{margin:0}svg{position:absolute;left:10px;top:10px;'
            'color:#08c}</style><svg width=50 height=50>'
            '<use href="icons.svg#last"/></svg>')
PY
[ "$(wc -c < "$dir/icons.svg")" -gt 1200000 ] || { echo "FAIL the file is small"; exit 1; }
python3 "$here/run.py" "$dir/page.html"
