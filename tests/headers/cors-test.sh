#!/bin/sh
# How what a page names is asked for (cors-server.py), and that a secure
# request carries no User-Agent Client Hint: Chrome sends three, Firefox
# and Safari none, and one alone had been VitaSurf's own.
# Usage: cors-test.sh path/to/nsmonkey
bin=$(cd "$(dirname "${1:?usage: cors-test.sh nsmonkey}")" && pwd)/$(basename "$1")
here=$(cd "$(dirname "$0")" && pwd)
port=$((20000 + $$ % 6000 * 3))
tmp=$(mktemp -d)
python3 "$here/cors-server.py" $port > "$tmp/said" 2>/dev/null &
server=$!
openssl req -x509 -newkey rsa:2048 -nodes -days 2 -subj /CN=localhost \
	-addext subjectAltName=DNS:localhost -keyout "$tmp/key" \
	-out "$tmp/cert" 2>/dev/null
python3 - $((port + 2)) "$tmp" > "$tmp/secure" 2>/dev/null <<'P' &
import http.server, ssl, sys

class H(http.server.BaseHTTPRequestHandler):
    def log_message(self, *a):
        pass

    def do_GET(self):
        print("GET", [k.lower() for k in self.headers], flush=True)
        self.send_response(200)
        self.send_header("Content-Length", "2")
        self.end_headers()
        self.wfile.write(b"ok")

s = http.server.ThreadingHTTPServer(("127.0.0.1", int(sys.argv[1])), H)
c = ssl.SSLContext(ssl.PROTOCOL_TLS_SERVER)
c.load_cert_chain(sys.argv[2] + "/cert", sys.argv[2] + "/key")
s.socket = c.wrap_socket(s.socket, server_side=True)
s.serve_forever()
P
secure=$!
trap 'kill $server $secure; rm -rf "${tmp:?}"' EXIT
for p in $port $((port + 2)); do
	until python3 -c "import socket; socket.create_connection(('127.0.0.1', $p), 1)" 2>/dev/null; do
		sleep 0.2
	done
done
cd "$here/../../deps/netsurf" || exit 1
export NO_PROXY='*' no_proxy='*'
{ echo "WINDOW NEW http://localhost:$port/"; sleep 5
	echo "WINDOW GO 0 https://localhost:$((port + 2))/"; sleep 2; echo QUIT; } |
	timeout 60 "$bin" --enable_javascript=1 --ca_bundle="$tmp/cert" \
	> "$tmp/out" 2>&1
grep -E '^(PASS|FAIL)' "$tmp/said"
bad=0
[ "$(grep -c ^PASS "$tmp/said")" = 18 ] || bad=1
if ! grep -q "^GET.*sec-fetch-mode" "$tmp/secure"; then
	echo "FAIL the secure page was not asked for"; bad=1
elif grep -q "sec-ch-ua" "$tmp/secure"; then
	echo "FAIL a client hint went alone"; bad=1
else
	echo "PASS no client hint"
fi
exit $bad
