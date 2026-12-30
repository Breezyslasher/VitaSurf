#!/bin/sh
# The user agent as "Ask for mobile sites" is switched while the browser runs:
# each page and each script's request after it sends the name that page's
# script reads (VitaSurf, fetch_curl_set_options). It was the first page's
# until a restart. accounts.google.com, whose terms refuse another browser's
# name, is told this browser's own whatever the option says; the server stands
# in for it as a proxy.
# Usage: tests/headers/user-agent-switch-test.sh path/to/nsmonkey
bin=$(cd "$(dirname "${1:?usage: user-agent-switch-test.sh nsmonkey}")" && pwd)/$(basename "$1")
port=$((20000 + $$ % 20000))
out=$(mktemp); home=$(mktemp -d)
cat > "$home/server.py" <<'PY'
import sys
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer

PAGE = b"""<!doctype html><script>
var sent = %s;
fetch('/ua').then(function (r) { return r.text(); }).then(function (t) {
  var me = navigator.userAgent;
  console.log('UA ' + location.search.slice(1) + ' ' +
    (/Chrome/.test(me) ? 'mobile' : 'own') + ' page ' +
    (sent === me ? 'same' : 'differs') + ' fetch ' +
    (t === me ? 'same' : 'differs'));
});
</script>"""

class H(BaseHTTPRequestHandler):
    def log_message(self, *a):
        pass
    def do_GET(self):
        import json
        ua = self.headers.get('User-Agent', '')
        if self.path.endswith('/ua'):
            kind, body = 'text/plain', ua.encode()
        else:
            kind, body = 'text/html', PAGE % json.dumps(ua).encode()
        self.send_response(200)
        self.send_header('Content-Type', kind)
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
{ echo "WINDOW NEW http://127.0.0.1:$port/?first"; sleep 2
  echo "OPTIONS --request_mobile_sites=1"
  echo "WINDOW GO 0 http://127.0.0.1:$port/?on"; sleep 2
  echo "OPTIONS --request_mobile_sites=0"
  echo "WINDOW GO 0 http://127.0.0.1:$port/?off"; sleep 2
  echo QUIT; } | HOME="$home" NO_PROXY='*' no_proxy='*' \
	timeout 40 "$bin" --enable_javascript=1 > "$out" 2>&1
code=$?
{ echo "WINDOW NEW http://example.test/?other"; sleep 2
  echo "WINDOW GO 0 http://accounts.google.com/?named"; sleep 2
  echo QUIT; } | env -u NO_PROXY -u no_proxy HOME="$home" \
	http_proxy="http://127.0.0.1:$port" timeout 40 "$bin" \
	--enable_javascript=1 --request_mobile_sites=1 >> "$out" 2>&1
want='first own page same fetch same
on mobile page same fetch same
off own page same fetch same
other mobile page same fetch same
named own page same fetch same'
got=$(grep -a "console: UA " "$out" | sed 's/.*console: UA //')
if [ $code = 0 ] && [ "$got" = "$want" ]; then
	echo "user agent switched: PASS"; exit 0
fi
echo "user agent switched: FAIL (exit $code)"
echo "$got"
exit 1
