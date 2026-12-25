#!/bin/sh
# An <object> whose file is missing (VitaSurf): the server's page about it is
# not shown, as in Chrome. Usage: object-missing-test.sh path/to/nsmonkey
bin=$(cd "$(dirname "${1:?usage: object-missing-test.sh nsmonkey}")" && pwd)/$(basename "$1")
here=$(cd "$(dirname "$0")" && pwd)
port=$((20000 + $$ % 20000))
python3 -I - $port 2>/dev/null <<'P' &
import sys
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
PAGE = b'''<!DOCTYPE html><object id="o" data="/gone"></object>
<object id="p" data="/there"></object><script>
onload = function () { setTimeout(function () {
  ['o', 'p'].forEach(function (i) {
    var r = document.getElementById(i).getBoundingClientRect();
    console.log('object: ' + i + ' ' + (r.width > 100));
  }); }, 500); };</script>'''
WIDE = b'<!DOCTYPE html><div style="width:400px;height:200px">a page</div>'
class S(BaseHTTPRequestHandler):
    def do_GET(self):
        body = PAGE if self.path == '/' else WIDE
        self.send_response(404 if self.path == '/gone' else 200)
        self.send_header('Content-Type', 'text/html')
        self.send_header('Content-Length', str(len(body)))
        self.end_headers()
        self.wfile.write(body)
ThreadingHTTPServer(('127.0.0.1', int(sys.argv[1])), S).serve_forever()
P
server=$!
out=$(mktemp)
trap 'kill $server; rm -f "${out:?}"' EXIT
until python3 -c "import socket; socket.create_connection(('127.0.0.1', $port), 1)" 2>/dev/null; do
	sleep 0.2
done
cd "$here/../../deps/netsurf" || exit 1
{ echo "WINDOW NEW http://127.0.0.1:$port/"; sleep 3; echo QUIT; } |
	NO_PROXY='*' no_proxy='*' timeout 60 "$bin" --enable_javascript=1 > "$out" 2>&1
bad=0
for want in 'object: o false' 'object: p true'; do
	if grep -qaF "console: $want" "$out"; then
		echo "object-missing: PASS $want"
	else
		echo "object-missing: FAIL $want"; bad=1
	fi
done
exit $bad
