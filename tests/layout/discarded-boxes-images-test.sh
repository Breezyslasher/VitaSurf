#!/bin/bash
# Pictures of boxes built in place and then let go (VitaSurf):
#
#     tests/layout/discarded-boxes-images-test.sh path/to/nsmonkey
#
# An element whose boxes cannot be put in place has them thrown away and the
# page built again, which waits for the page to load; a picture asked for
# meanwhile arrives for a thrown-away box. Its parent had been a stand-in on
# the stack of the function that gave up: nytimes.com crashed the Vita so.
# Run it with NSRUN="valgrind --error-exitcode=9" to see a read of it.
set -u
NSMONKEY=${1:?path to nsmonkey}
ROOT=$(cd "$(dirname "$0")/../.." && pwd)
DIR=$(mktemp -d)
SERVER=
trap '[ -n "$SERVER" ] && kill "$SERVER" 2>/dev/null; rm -rf "$DIR"' EXIT

cat > "$DIR/server.py" <<'PY'
import base64, http.server, time
PNG = base64.b64decode('iVBORw0KGgoAAAANSUhEUgAAAAEAAAABCAYAAAAfFcSJAAAADUlEQVR42mNk+M9QDwADhgGAWjR9awAAAABJRU5ErkJggg==')
PAGE = b'''<!DOCTYPE html><meta charset="utf-8"><title>let go</title>
<style>.f { float: left } .c { display: table-column } .k::before { counter-increment: k; content: counter(k) }</style>
<p id=p>text <span id=s>in <b id=b>a</b></span> line</p><div id=d>words<div>block</div></div>
<img src="/slow3.png?hold" width=9 height=9>
<script>
function img(n) { return '<img src="/slow1.png?' + n + '" width=7 height=7><img src="/slow1.png?' + n + 'b">'; }
var adds = [
  function (n) { var e = document.createElement('i'); e.innerHTML = '<b class=f>' + img(n) + '</b>'; s.appendChild(e); },
  function (n) { var e = document.createElement('i'); e.innerHTML = 'x<div>' + img(n) + '</div>y'; s.insertBefore(e, b); },
  function (n) { var e = document.createElement('div'); e.className = 'k'; e.innerHTML = img(n); d.insertBefore(e, d.firstChild); },
  function (n) { var e = document.createElement('i'); e.innerHTML = '<div>' + img(n) + '</div>'; d.insertBefore(e, d.lastChild); },
  function (n) { var e = document.createElement('table'); e.innerHTML = '<td>' + img(n); d.insertBefore(e, d.firstChild); }
];
var i = 0;
setTimeout(function go() {
  if (i < adds.length * 2) { adds[i % adds.length](i); document.body.offsetHeight; i++; setTimeout(go, 60); }
}, 100);
addEventListener('load', function () { setTimeout(function () { console.log('PASS loaded, ' + document.images.length + ' pictures'); }, 300); });
</script>'''
class H(http.server.BaseHTTPRequestHandler):
    protocol_version = 'HTTP/1.1'
    def log_message(self, *a): pass
    def do_GET(self):
        body, kind = (PAGE, 'text/html') if self.path == '/' else (PNG, 'image/png')
        if self.path.startswith('/slow'): time.sleep(int(self.path[5]) * 0.9)
        self.send_response(200)
        self.send_header('Content-Type', kind)
        self.send_header('Content-Length', str(len(body)))
        self.end_headers()
        self.wfile.write(body)
s = http.server.ThreadingHTTPServer(('127.0.0.1', 0), H)
print(s.server_address[1], flush=True)
s.serve_forever()
PY
python3 "$DIR/server.py" > "$DIR/port" 2>/dev/null &
SERVER=$!
for _ in $(seq 50); do [ -s "$DIR/port" ] && break; sleep 0.1; done
PORT=$(cat "$DIR/port")
cd "$ROOT/deps/netsurf" || exit 1
{ echo "WINDOW NEW http://127.0.0.1:$PORT/"; sleep "${SECS:-6}"; echo QUIT; } |
    VITASURF_ROOT="$ROOT" ${NSRUN:-} "$NSMONKEY" --enable_javascript=1 \
    > "$DIR/out" 2>&1
status=${PIPESTATUS[1]}
grep -a "console: " "$DIR/out" | sed 's/^.*console: //'
[ -n "${NSRUN:-}" ] && grep -a -A12 "Invalid\|ERROR SUMMARY\|^#" "$DIR/out" | grep -v "filepath\|memmove\|memcpy" | head -60
if [ "$status" -ne 0 ] || ! grep -aq "console: PASS" "$DIR/out"; then
    grep -a "ssert\|corrupt\|double free" "$DIR/out" | head -3
    echo "FAIL status $status"
    exit 1
fi
