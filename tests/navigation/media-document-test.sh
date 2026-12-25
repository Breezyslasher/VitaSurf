#!/bin/sh
# A video opened by itself is a page with a player in it, from a server or
# the card, and what a server says is to be saved is saved (VitaSurf).
# Usage: tests/navigation/media-document-test.sh path/to/nsmonkey
# Needs ffmpeg for its two second video.
bin=$(cd "$(dirname "${1:?usage: media-document-test.sh nsmonkey}")" && pwd)/$(basename "$1")
here=$(cd "$(dirname "$0")" && pwd)
dir=$(mktemp -d) || exit 1
trap 'kill $srv 2>/dev/null; rm -rf "${dir:?}"' EXIT
ffmpeg -loglevel error -y -f lavfi -i testsrc2=size=320x180:rate=15 -f lavfi \
	-i sine=frequency=440 -t 2 -c:v libx264 -profile:v main -pix_fmt yuv420p \
	-c:a aac -movflags +faststart "$dir/v.mp4" || exit 1
# more than a player reads ahead: none of it is for the page
head -c 9000000 /dev/urandom >> "$dir/v.mp4"
port=$((20000 + $$ % 20000))
cat > "$dir/server.py" <<'P'
import http.server, os, re, sys
D = os.path.dirname(os.path.abspath(__file__))
class H(http.server.BaseHTTPRequestHandler):
    protocol_version = 'HTTP/1.1'
    def log_message(self, *a): pass
    def do_GET(self):
        code, extra, body = 200, [], b'<p>saved</p>'
        kind = 'text/html'
        if self.path in ('/v.mp4', '/save.mp4'):
            body, kind = open(D + '/v.mp4', 'rb').read(), 'video/mp4'
            m = re.match(r'bytes=(\d+)-', self.headers.get('Range', ''))
            if m:
                at = int(m.group(1))
                extra = [('Content-Range', 'bytes %d-%d/%d' % (at, len(body) - 1, len(body)))]
                code, body = 206, body[at:]
        if self.path.startswith('/save'):
            extra.append(('Content-Disposition', 'attachment; filename=x'))
        self.send_response(code)
        for k, v in extra + [('Content-Type', kind), ('Content-Length', str(len(body)))]:
            self.send_header(k, v)
        self.end_headers()
        try: self.wfile.write(body)
        except OSError: pass
http.server.ThreadingHTTPServer(('127.0.0.1', int(sys.argv[1])), H).serve_forever()
P
python3 -I "$dir/server.py" $port & srv=$!
sleep 1
cd "$here/../../deps/netsurf" || exit 1
bad=0
try() { # name, address, what its output must have
	out=$({ echo "WINDOW NEW $2"; sleep 2.5
		echo "WINDOW EXEC WIN 0 var v=document.querySelector('video');console.log(v?'player '+v.videoWidth+' '+(v.duration>1.9)+' '+(v.currentTime>0.5)+' '+document.body.childNodes.length:'no player')"
		sleep 0.5; echo QUIT; } | NO_PROXY='*' VITASURF_NOCACHE=1 \
		timeout 30 "$bin" --enable_javascript=1 2>&1)
	if echo "$out" | grep -q "$3"; then echo "media-document: PASS $1"
	else echo "media-document: FAIL $1"; bad=1
		echo "$out" | grep "player\|DOWNLOAD" ; fi
}
# the player, and the script asked of the page
try "a video from a server" "http://127.0.0.1:$port/v.mp4" "player 320 true true 2$"
try "a video on the card" "file://$dir/v.mp4" "player 320 true true 2$"
try "a video to be saved" "http://127.0.0.1:$port/save.mp4" "DOWNLOAD"
try "a page to be saved" "http://127.0.0.1:$port/save.html" "DOWNLOAD"
exit $bad
