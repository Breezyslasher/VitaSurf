#!/bin/bash
# Pictures fetched for a layout made during the parse (VitaSurf):
#
#     tests/layout/parse-layout-images-test.sh path/to/nsmonkey
#
# A script the parser runs reads a height, which lays out what is parsed so
# far and asks for its pictures. They hold neither the deferred scripts nor
# DOMContentLoaded, and the page still loads when the last of them is what
# it waited for: apple.com's load never ended on the Vita.
set -u
NSMONKEY=${1:?path to nsmonkey}
ROOT=$(cd "$(dirname "$0")/../.." && pwd)
DIR=$(mktemp -d)
SERVER=
trap '[ -n "$SERVER" ] && kill "$SERVER" 2>/dev/null; rm -rf "$DIR"' EXIT

cat > "$DIR/server.py" <<'PY'
import base64, http.server, sys, time
PNG = base64.b64decode('iVBORw0KGgoAAAANSUhEUgAAAAEAAAABCAYAAAAfFcSJAAAADUlEQVR42mNk+M9QDwADhgGAWjR9awAAAABJRU5ErkJggg==')
PAGE = b'''<!DOCTYPE html><meta charset="utf-8"><title>images of an early layout</title>
<script>
var t0 = performance.now(), slow = false;
function t(label, ok) { console.log((ok ? 'PASS ' : 'FAIL ') + label); }
document.addEventListener('DOMContentLoaded', function () { t('DOMContentLoaded before the pictures', !slow); });
addEventListener('load', function () { t('load after the pictures', slow); console.log('loaded'); });
</script>
<script defer src="/defer.js"></script>
<div id=a><img width=20 height=20 src="/slow1.png" onload="slow = true"><img src="/slow2.png"></div>
<script>t('a height during the parse', document.getElementById('a').offsetHeight > 0);</script>
<p>the rest</p>'''


class H(http.server.BaseHTTPRequestHandler):
    def log_message(self, *a):
        pass

    def do_GET(self):
        if self.path.startswith('/slow'):
            time.sleep(1.5)
            body, ctype = PNG, 'image/png'
        elif self.path == '/defer.js':
            body, ctype = b"t('the deferred script before the pictures', !slow);", 'text/javascript'
        else:
            body, ctype = PAGE, 'text/html; charset=utf-8'
        self.send_response(200)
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
		[ "$(grep -ac 'console: PASS' "$DIR/out")" = 4 ]; then
	echo "PASS pictures of an early layout"
	exit 0
fi
grep -a "ssert\|\[0x" "$DIR/out" | head -20; echo "FAIL pictures of an early layout"
exit 1
