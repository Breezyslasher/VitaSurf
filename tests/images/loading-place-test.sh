#!/bin/bash
# The place of a picture that is still loading (VitaSurf):
#
#     tests/images/loading-place-test.sh path/to/nsmonkey
#
# It has the size its style gives it, by the ratio of its width and height
# attributes, no alt text, and the page does not move when it comes. One that
# fails shows its alt text. The sizes are Chrome's.
set -u
NSMONKEY=${1:?path to nsmonkey}
ROOT=$(cd "$(dirname "$0")/../.." && pwd)
DIR=$(mktemp -d)
SERVER=
trap '[ -n "$SERVER" ] && kill "$SERVER" 2>/dev/null; rm -rf "$DIR"' EXIT

cat > "$DIR/server.py" <<'PY'
import base64, http.server, sys, time
SVG = b'<svg xmlns="http://www.w3.org/2000/svg" width="600" height="200"/>'
PAGE = b'''<!DOCTYPE html><meta charset="utf-8"><title>pictures loading</title>
<style>body { margin: 0 } div { width: 250px }</style>
<div><img src="/slow?1" width=300 height=100 style="max-width: 100%; height: auto"></div>
<div><img src="/slow?2" width=300 height=100 alt="some words" style="display: block; width: 100%; height: auto"></div>
<div style="display: flex"><img src="/slow?3" width=300 height=100 style="max-width: 100%; height: auto"></div>
<div><img src="/slow?4" style="aspect-ratio: 2; width: 100%"></div>
<div><img src="/slow?5" style="width: 100%"></div>
<div><img src="/slow?6" alt="alt words"></div>
<div><img src="/slow?7" width=40 height=20 alt="alt words"></div>
<div><img src="/none?1" width=30 height=10></div>
<div id=gone><img src="/none?2" width=300 height=100 alt="gone" style="width: 100%; height: auto"></div>
<script>
function sizes(n) {
  return [].slice.call(document.images, 0, n).map(function (i) {
    var r = i.getBoundingClientRect();
    return Math.round(r.width) + 'x' + Math.round(r.height);
  }).join(' ');
}
function t(label, got, want) {
  console.log(got == want ? 'PASS ' + label : 'FAIL ' + label + ': ' + got + ', wants ' + want);
}
setTimeout(function () {
  t('while they load', sizes(9), '250x83 250x83 250x83 250x125 250x0 0x0 40x20 30x10 250x83');
}, 500);
addEventListener('load', function () {
  t('once they have', sizes(8), '250x83 250x83 250x83 250x125 250x83 600x200 40x20 30x10');
  t('alt text in place of one that failed', document.getElementById('gone').offsetHeight < 30, true);
  console.log('loaded');
});
</script>'''


class H(http.server.BaseHTTPRequestHandler):
    def log_message(self, *a):
        pass

    def do_GET(self):
        if self.path.startswith('/slow'):
            time.sleep(2)
            body, ctype = SVG, 'image/svg+xml'
        elif self.path.startswith('/none'):
            time.sleep(2)
            body, ctype = b'', 'text/plain'
        else:
            body, ctype = PAGE, 'text/html; charset=utf-8'
        self.send_response(404 if self.path.startswith('/none') else 200)
        self.send_header('Content-Type', ctype)
        self.send_header('Content-Length', str(len(body)))
        self.send_header('Cache-Control', 'no-store')
        self.end_headers()
        self.wfile.write(body)


s = http.server.ThreadingHTTPServer(('127.0.0.1', 0), H)
print(s.server_port, flush=True)
s.serve_forever()
PY
python3 -I "$DIR/server.py" > "$DIR/port" & SERVER=$!
for i in 1 2 3 4 5 6 7 8 9 10; do [ -s "$DIR/port" ] && break; sleep 0.3; done
PORT=$(cat "$DIR/port")
cd "$(dirname "$NSMONKEY")" || exit 1
{ echo "WINDOW NEW http://127.0.0.1:$PORT/"; sleep 5; echo QUIT; } |
	no_proxy=127.0.0.1 VITASURF_ROOT="$ROOT" VITASURF_WIN_SIZE=960x544 \
	timeout 20 "$NSMONKEY" --enable_javascript=1 > "$DIR/out" 2>&1
grep -a "console: " "$DIR/out" | sed 's/^.*console: //'
if grep -aq "console: loaded" "$DIR/out" &&
		[ "$(grep -ac 'console: PASS' "$DIR/out")" = 3 ]; then
	echo "PASS pictures loading"
	exit 0
fi
grep -a "ssert\|\[0x" "$DIR/out" | head -20; echo "FAIL pictures loading"
exit 1
