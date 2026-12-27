#!/bin/sh
# curl put on a thread of its own and back on the main one between pages, as
# Settings may do while the browser runs (VitaSurf, fetch_curl_net_follow):
# VITASURF_NET_FLIP changes it at each chance there is. Every page and all it
# fetches still come, over connections kept across the change.
# Usage: tests/net/net-thread-switch-test.sh path/to/nsmonkey
bin=$(cd "$(dirname "${1:?usage: net-thread-switch-test.sh nsmonkey}")" && pwd)/$(basename "$1")
port=$((20000 + $$ % 20000))
out=$(mktemp); home=$(mktemp -d)
cat > "$home/server.py" <<'PY'
import sys
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer

PAGE = b"""<!doctype html><script>
var n = location.search.slice(1), all = [];
for (var i = 0; i < 12; i++) all.push(fetch('/part?' + i).then(r => r.text()));
Promise.all(all).then(function (t) {
  console.log('NT ' + n + ' ' + t.filter((x, i) => x.length === 5000 * i + 1).length);
});
</script>"""

class H(BaseHTTPRequestHandler):
    protocol_version = 'HTTP/1.1'
    def log_message(self, *a):
        pass
    def do_GET(self):
        path, _, q = self.path.partition('?')
        body = PAGE if path == '/' else b'x' * (5000 * int(q or 0) + 1)
        self.send_response(200)
        self.send_header('Content-Type', 'text/html' if path == '/' else 'text/plain')
        self.send_header('Content-Length', str(len(body)))
        self.send_header('Cache-Control', 'no-store')
        self.end_headers()
        self.wfile.write(body)

ThreadingHTTPServer(('127.0.0.1', int(sys.argv[1])), H).serve_forever()
PY
python3 "$home/server.py" $port > /dev/null 2>&1 &
server=$!
trap 'kill $server; rm -rf "${out:?}" "${home:?}"' EXIT
until python3 -c "import socket; socket.create_connection(('127.0.0.1', $port), 1)" 2>/dev/null; do
	sleep 0.2
done
cd "$(dirname "$0")/../../deps/netsurf" || exit 1
{ echo "WINDOW NEW http://127.0.0.1:$port/?1"; sleep "${STEP:-1.5}"
  for i in 2 3 4 5 6; do echo "WINDOW GO 0 http://127.0.0.1:$port/?$i"; sleep "${STEP:-1.5}"; done
  echo QUIT; } | HOME="$home" NO_PROXY='*' no_proxy='*' VITASURF_NET_FLIP=1 \
	timeout "${LIMIT:-60}" ${VALGRIND:-} "$bin" -v --enable_javascript=1 > "$out" 2>&1
code=$?
pages=$(grep -a "console: NT " "$out" | grep -c " 12$")
threads=$(grep -ac "curl runs on a thread of its own" "$out")
if [ $code = 0 ] && [ "$pages" = 6 ] && [ "$threads" -ge 3 ]; then
	echo "network thread switched: PASS ($threads threads made)"; exit 0
fi
echo "network thread switched: FAIL (exit $code, $pages of 6 pages whole, $threads threads made)"
exit 1
