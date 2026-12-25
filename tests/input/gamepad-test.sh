#!/usr/bin/env bash
# The Gamepad API over the console's buttons: a page is told when the user
# gives them to it, reads them as they are held, and is told when they go.
# gamepad.html says what it sees.
set -euo pipefail
HERE="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
ROOT="$(cd "$HERE/../.." && pwd)"
NSMONKEY="${1:-${NSMONKEY:-$ROOT/deps/netsurf/nsmonkey}}"
WORK=$(mktemp -d)
trap 'rm -rf "${WORK:?}"' EXIT
pad="$WORK/pad"

{
    echo "WINDOW NEW file://$HERE/gamepad.html"; sleep 2
    echo "0 0 0 0 0" > "$pad"; sleep 0.6
    echo "4097 -127 0 64 127" > "$WORK/new"; mv "$WORK/new" "$pad"; sleep 0.6
    rm "$pad"; sleep 0.6
    echo QUIT
} | (cd "$ROOT/deps/netsurf" && VITASURF_PAD="$pad" NO_PROXY='*' \
     timeout 60 "$NSMONKEY" --enable_javascript=1 2>&1) > "$WORK/out" || true

bad=0
while IFS= read -r want; do
    if grep -aqF "PAD $want" "$WORK/out"; then
        echo "PASS: $want"
    else
        echo "FAIL: not said: $want"; bad=1
    fi
done <<'W'
list 4 true null
interfaces Gamepad,GamepadButton,GamepadEvent true null
made TypeError
came PlayStation Vita (STANDARD GAMEPAD)|0|standard|true|17|4|GamepadEvent|true|true|0|number
frame 0
held  axes 0.00,0.00,0.00,0.00
held 0=1,12=1 axes -1.00,0.00,0.50,1.00
went false none
W
[ $bad = 0 ] || grep -a "PAD\|TypeError\|rror:" "$WORK/out" | head -20
exit $bad
