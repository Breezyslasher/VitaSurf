#!/bin/sh
# An empty address names nothing: a server counts how often a page with one in
# each of these is asked for, which is once. Chrome's answer to each is the same.
# Usage: tests/dom/empty-addresses-test.sh [NSMONKEY]
root=$(cd "$(dirname "$0")/../.." && pwd)
ns="${1:-$root/deps/netsurf/nsmonkey}"
tmp=$(mktemp -d) || exit 1
trap 'kill $srv 2> /dev/null; rm -rf "${tmp:?}"' EXIT
cat > "$tmp/server.py" << 'END'
import http.server, sys
ADDRESSES = [
    '<link rel="modulepreload" href="">', '<link rel="preload" as="script" href="">',
    '<link rel="preload" as="style" href="">', '<link rel="stylesheet" href="">',
    '<link rel="icon" href="">', '<script src=""></script>',
    '<script type="module" src=""></script>', '<img src="">', '<img src=" ">',
    '<body background="">', '<video poster=" "></video>',
    '<script>new Image().src = ""</script>', '<iframe src=""></iframe>', '<object data=""></object>',
]
PAGE = '<!DOCTYPE html><title>x</title><p>text</p>' + '\n'.join(ADDRESSES)
asked = 0
class Handler(http.server.BaseHTTPRequestHandler):
    def do_GET(self):
        global asked
        body = PAGE.encode()
        if self.path == '/page':
            asked += 1
        elif self.path == '/asked':
            body = str(asked).encode()
        else:
            body = b''
        self.send_response(200 if body else 404)
        self.send_header('Content-Type', 'text/html')
        self.send_header('Cache-Control', 'no-store')
        self.send_header('Content-Length', str(len(body)))
        self.end_headers()
        self.wfile.write(body)
    def log_message(self, *args):
        pass
server = http.server.ThreadingHTTPServer(('127.0.0.1', 0), Handler)
print(server.server_address[1], flush=True)
server.serve_forever()
END
python3 -I "$tmp/server.py" > "$tmp/port" &
srv=$!
while [ ! -s "$tmp/port" ]; do sleep 0.1; done
at="http://127.0.0.1:$(cat "$tmp/port")"
(cd "$root/deps/netsurf" && { echo "WINDOW NEW $at/page"; sleep 4; echo QUIT; } |
	HOME="$tmp" NO_PROXY='*' no_proxy='*' VITASURF_ROOT="$root" \
	timeout 30 "$ns" --enable_javascript=1 > "$tmp/out" 2>&1)
n=$(curl -s --noproxy '*' "$at/asked")
if [ "$n" = 1 ]; then
	echo "PASS a page with empty addresses is asked for once"
else
	echo "FAIL a page with empty addresses is asked for $n times"
	exit 1
fi
