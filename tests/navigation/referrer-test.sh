#!/bin/sh
# document.referrer, of a page gone to and of frames however they were made:
# what Chrome says for each. It had been empty everywhere.
# Usage: tests/navigation/referrer-test.sh [NSMONKEY]
root=$(cd "$(dirname "$0")/../.." && pwd)
ns="${1:-$root/deps/netsurf/nsmonkey}"
tmp=$(mktemp -d) || exit 1
trap 'kill $srv 2> /dev/null; rm -rf "${tmp:?}"' EXIT
cat > "$tmp/server.py" << 'END'
import http.server
PAGE = '''<!DOCTYPE html><body><iframe src="/f?html"></iframe><script>
function add(f) { var i = document.createElement("iframe"); f(i); document.body.appendChild(i); return i; }
console.log("RF top " + location.search + " [" + document.referrer + "]");
add(function (i) { i.src = "/f?set"; });
add(function (i) {}).contentWindow.location.href = "/f?location";
var b = add(function (i) {});
console.log("RF blank [" + b.contentDocument.referrer + "]");
console.log("RF made [" + document.implementation.createHTMLDocument("").referrer + "]");
document.referrer = "mine";
console.log("RF written to [" + document.referrer + "] " + ("referrer" in Document.prototype));
onload = function () {
    var w = add(function (i) {});
    w.contentDocument.write('<iframe src="/f?written"></iframe>');
    w.contentDocument.close();
    add(function (i) { i.srcdoc = '<script>console.log("RF srcdoc [" + document.referrer + "]")<\\/script><iframe src="/f?insrcdoc"></iframe>'; });
    if (location.search === "?x=1") setTimeout(function () { location.href = "/a?x=2"; }, 1500);
    else setTimeout(function () { console.log("RF DONE"); }, 1500);
};
</script>'''
FRAME = '<script>console.log("RF " + location.search + " [" + document.referrer + "]")</script>'
class Handler(http.server.BaseHTTPRequestHandler):
    def do_GET(self):
        body = {'/a': PAGE, '/f': FRAME}.get(self.path.split('?')[0], '').encode()
        self.send_response(200 if body else 404)
        self.send_header('Content-Type', 'text/html')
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
(cd "$root/deps/netsurf" && {
	echo "WINDOW NEW $at/a?x=1"
	i=0
	while [ $i -lt 25 ] && ! grep -q "RF DONE" "$tmp/out" 2> /dev/null; do
		sleep 1; i=$((i + 1))
	done
	echo QUIT
} | HOME="$tmp" NO_PROXY='*' no_proxy='*' VITASURF_ROOT="$root" \
	timeout 40 "$ns" --enable_javascript=1 > "$tmp/out" 2>&1)
grep -ao "RF .*\[.*" "$tmp/out" | sort > "$tmp/got"
for x in 1 2; do
	for k in html set location written insrcdoc; do
		echo "RF ?$k [$at/a?x=$x]"
	done
	echo "RF blank [$at/a?x=$x]"
	echo "RF srcdoc [$at/]"
	echo "RF made []"
done > "$tmp/want"
echo "RF top ?x=1 []" >> "$tmp/want"
echo "RF top ?x=2 [$at/a?x=1]" >> "$tmp/want"
echo "RF written to [] true" >> "$tmp/want"
echo "RF written to [$at/a?x=1] true" >> "$tmp/want"
sort -o "$tmp/want" "$tmp/want"
if diff "$tmp/want" "$tmp/got"; then
	echo "PASS each page says where it was gone to from"
else
	echo "FAIL"
	exit 1
fi
