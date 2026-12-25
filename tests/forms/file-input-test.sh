#!/bin/sh
# <input type=file> (VitaSurf): a tap on it, on its label or on a button of
# the page's that clicks it asks the user for files, the page is told and can
# read them, and a form sends them. The harness has the user choose what
# VITASURF_FILES names, and says on its output what it was asked.
# Usage: tests/forms/file-input-test.sh path/to/nsmonkey
bin=$(cd "$(dirname "${1:?usage: file-input-test.sh nsmonkey}")" && pwd)/$(basename "$1")
here=$(cd "$(dirname "$0")" && pwd)
dir=$(mktemp -d) || exit 1
port=$((20000 + $$ % 20000))
python3 - "$here/file-input.html" $port > "$dir/sent" 2>/dev/null <<'P' &
import http.server, re, sys
page = open(sys.argv[1], 'rb').read()
class H(http.server.BaseHTTPRequestHandler):
    def reply(self, body):
        self.send_response(200)
        self.send_header('Content-Type', 'text/html')
        self.send_header('Content-Length', str(len(body)))
        self.end_headers()
        self.wfile.write(body)
    def do_GET(self):
        self.reply(page if self.path == '/' else b'')
    def do_POST(self):
        body = self.rfile.read(int(self.headers['Content-Length']))
        b = re.search('boundary=(.*)', self.headers['Content-Type']).group(1)
        for part in body.split(b'--' + b.encode())[1:-1]:
            print(part.strip(b'\r\n').replace(b'\r\n', b'|'), flush=True)
        self.reply(b'<script>console.log("sent")</script>')
http.server.HTTPServer(('127.0.0.1', int(sys.argv[2])), H).serve_forever()
P
server=$!
trap 'kill $server; rm -rf "${dir:?}"' EXIT
until python3 -c "import socket; socket.create_connection(('127.0.0.1', $port), 1)" 2>/dev/null; do
	sleep 0.2
done
printf 'some \303\251 text' > "$dir/a b.txt"
printf '\211PNG\000\377x' > "$dir/two.png"
cd "$here/../../deps/netsurf" || exit 1
tap() { # y
	echo "WINDOW DRAG WIN 0 DOWN X 150 Y $1 TOUCH"
	echo "WINDOW DRAG WIN 0 CLICK X 150 Y $1 TOUCH"; sleep "${2:-1}"
}
run() { # the files chosen, then what is tapped
	files=$1; shift
	{ echo "WINDOW NEW http://127.0.0.1:$port/"; sleep 2
	  for y in "$@"; do tap "$y"; done
	  echo QUIT; } |
		NO_PROXY='*' no_proxy='*' VITASURF_WIN_SIZE=960x544 \
		VITASURF_FILES="$files" timeout 40 "$bin" \
		--enable_javascript=1 2>&1
}
bad=0
has() { # name, a line there must be
	if printf "%s\n" "$out" | grep -qF "$2"; then echo "file input: PASS $1"
	else echo "file input: FAIL $1"; bad=1; fi
}
out=$(run "$dir/a b.txt" 15)
has "none without a touch: showPicker" "showPicker NotAllowedError"
has "nor click" "File chooser dialog can only be shown with a user activation."
[ "$(echo "$out" | grep -c PICKER)" = 1 ] || { echo "file input: FAIL asked once"; bad=1; }
has "a tap asks for what it accepts" "PICKER [image/*,.txt] 0"
has "input" 'one input true true ["C:\\fakepath\\a b.txt",[["a b.txt",12,"text/plain",true]]]'
has "change" 'one change true true ["C:\\fakepath\\a b.txt",[["a b.txt",12,"text/plain",true]]]'
has "read" 'one holds "some é text"'
out=$(run "$dir/a b.txt
$dir/two.png" 65 165)
has "a hidden one that takes several, through a button" "PICKER [] 1"
has "both" 'many change true true ["C:\\fakepath\\a b.txt",[["a b.txt",12,"text/plain",true],["two.png",7,"image/png",true]]]'
out=$(cat "$dir/sent")
has "none sent as none" "name=\"one\"; filename=\"\"|Content-Type: application/octet-stream'"
has "text sent" "name=\"many\"; filename=\"a b.txt\"|Content-Type: text/plain||some \\xc3\\xa9 text"
has "bytes sent" "name=\"many\"; filename=\"two.png\"|Content-Type: image/png||\\x89PNG\\x00\\xffx"
out=$(run "" 115)
has "a label asks" "PICKER [image/*,.txt] 0"
has "given up" 'one cancel true true ["",[]]'
exit $bad
