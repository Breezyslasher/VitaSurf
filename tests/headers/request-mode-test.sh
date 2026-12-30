#!/bin/sh
# What a request says of itself when a page gives its mode, and who asked for
# the page's icon (VitaSurf, fetch_metadata_headers): a "same-origin" request
# said "cors", and an icon that the user had asked for it, with no Referer.
# Usage: tests/headers/request-mode-test.sh path/to/nsmonkey
bin=$(cd "$(dirname "${1:?usage: request-mode-test.sh nsmonkey}")" && pwd)/$(basename "$1")
port=$((20000 + $$ % 20000))
out=$(mktemp); home=$(mktemp -d)
cat > "$home/server.py" <<'PY'
import os, sys
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer

PAGE = b"""<!doctype html><link rel=icon href=/icon.png><script>
fetch('/default');
fetch('/own', {mode: 'same-origin'});
fetch('/post', {mode: 'same-origin', method: 'POST', body: 'a'});
fetch(new Request('/request', {mode: 'same-origin'}));
fetch('/none', {mode: 'no-cors'});
</script>"""

class H(BaseHTTPRequestHandler):
    def log_message(self, *a):
        pass
    def do_GET(self):
        self.rfile.read(int(self.headers.get('Content-Length', 0)))
        h = self.headers
        # one write, as several are answered at once
        os.write(1, ('HDR %s %s %s %s %s\n' % (self.path, h.get('Sec-Fetch-Site'),
                 h.get('Sec-Fetch-Mode'), h.get('Sec-Fetch-Dest'),
                 'referer' if h.get('Referer') else 'none')).encode())
        body = PAGE if self.path == '/' else b'x'
        self.send_response(200)
        self.send_header('Content-Type', 'text/html' if self.path == '/' else 'text/plain')
        self.send_header('Content-Length', str(len(body)))
        self.end_headers()
        self.wfile.write(body)
    do_POST = do_GET

ThreadingHTTPServer(('127.0.0.1', int(sys.argv[1])), H).serve_forever()
PY
python3 "$home/server.py" $port > "$out" 2>/dev/null &
server=$!
trap 'kill $server; rm -rf "${out:?}" "${home:?}"' EXIT
until python3 -c "import socket; socket.create_connection(('127.0.0.1', $port), 1)" 2>/dev/null; do
	sleep 0.2
done
cd "$(dirname "$0")/../../deps/netsurf" || exit 1
{ echo "WINDOW NEW http://127.0.0.1:$port/"; sleep 4; echo QUIT; } |
	HOME="$home" NO_PROXY='*' no_proxy='*' \
	timeout 40 "$bin" --enable_javascript=1 > /dev/null 2>&1
code=$?
want='HDR / none navigate document none
HDR /default same-origin cors empty referer
HDR /icon.png same-origin no-cors image referer
HDR /none same-origin no-cors empty referer
HDR /own same-origin same-origin empty referer
HDR /post same-origin same-origin empty referer
HDR /request same-origin same-origin empty referer'
got=$(LC_ALL=C sort -u "$out")
if [ $code = 0 ] && [ "$got" = "$want" ]; then
	echo "request mode: PASS"; exit 0
fi
echo "request mode: FAIL (exit $code)"
echo "$got"
exit 1
