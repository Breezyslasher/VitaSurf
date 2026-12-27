#!/bin/sh
# WebP is asked for by name only of a picture whose address names a PNG
# (VitaSurf): see fetch_names_png in content/fetch.c.
# Usage: image-accept-test.sh path/to/nsmonkey
bin=$(cd "$(dirname "${1:?usage: image-accept-test.sh nsmonkey}")" && pwd)/$(basename "$1")
here=$(cd "$(dirname "$0")" && pwd)
port=$((20000 + $$ % 20000))
seen=$(mktemp)
home=$(mktemp -d)
mkdir -p "$home/ux0/data/VitaSurf/storage"
python3 - $port > "$seen" <<'P' &
import http.server, os, sys
SRC = ['/a.png', '/A.PNG?w=9', '/get?url=%2Fb.png&w=9', '/get/b.png/9',
       '/c.jpg', '/d', '/pngs/e', '/x.pngs', '/f.webp']
PAGE = ('<!doctype html>' + ''.join('<img src="%s">' % s for s in SRC)).encode()
class H(http.server.BaseHTTPRequestHandler):
    def do_GET(self):
        # in one piece: each request has a thread of its own
        os.write(1, ('%s %s\n' % (self.path, 'webp' if 'image/webp' in
                 self.headers.get('Accept', '') else 'plain')).encode())
        self.send_response(200 if self.path == '/' else 404)
        self.send_header('Content-Type', 'text/html')
        body = PAGE if self.path == '/' else b''
        self.send_header('Content-Length', str(len(body)))
        self.end_headers()
        self.wfile.write(body)
    def log_message(self, *a): pass
http.server.ThreadingHTTPServer(('127.0.0.1', int(sys.argv[1])), H).serve_forever()
P
server=$!
trap 'kill $server; rm -rf "${seen:?}" "${home:?}"' EXIT
until python3 -c "import socket; socket.create_connection(('127.0.0.1', $port), 1)" 2>/dev/null; do
	sleep 0.2
done
cd "$here/../../deps/netsurf" || exit 1
{ echo "WINDOW NEW http://127.0.0.1:$port/"
i=0
until [ "$(grep -v favicon "$seen" | sort -u | wc -l)" -ge 10 ] || [ $i -ge 20 ]; do
	sleep 1; i=$((i + 1))
done
echo QUIT; } | NO_PROXY='*' no_proxy='*' HOME="$home" VITASURF_ROOT="$here/../.." \
	timeout 40 "$bin" --enable_javascript=1 > /dev/null 2>&1
bad=0
while read -r path want; do
	if grep -qxF "$path $want" "$seen"; then
		echo "image-accept: PASS $path $want"
	else
		echo "image-accept: FAIL $path is not $want"; bad=1
	fi
done <<'W'
/ plain
/a.png webp
/A.PNG?w=9 webp
/get?url=%2Fb.png&w=9 webp
/get/b.png/9 webp
/c.jpg plain
/d plain
/pngs/e plain
/x.pngs plain
/f.webp plain
W
exit $bad
