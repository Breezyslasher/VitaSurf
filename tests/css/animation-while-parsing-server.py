#!/usr/bin/env python3
"""The page of animation-while-parsing-test.sh, whose second script comes late."""
import http.server
import sys
import time

PAGE = b"""<!DOCTYPE html><html><head><meta charset="utf-8"><style>
@keyframes slide { from { margin-left: 0 } to { margin-left: 100px } }
@keyframes turn { from { stroke-width: 1px } to { stroke-width: 9px } }
#a { animation: slide .5s linear infinite alternate; width: 50px }
#far { margin-top: 3000px } #far circle { animation: turn .5s infinite }
</style></head><body><div id="a">a</div>
<script>
/* laid out for this, with the rest still to come */
var early = document.getElementById('a').offsetWidth;
</script>
<script src="late.js"></script>
<div id="far"><svg width="40" height="40"><circle cx="20" cy="20" r="9" stroke="red"/></svg></div>
<script>
addEventListener('load', function () {
	var seen = {}, n = 0, t = setInterval(function () {
		seen[document.getElementById('a').getBoundingClientRect().left] = 1;
		if (++n < 30) return;
		clearInterval(t);
		n = Object.keys(seen).length;
		console.log((n > 5 && early === 50 ? 'PASS' : 'FAIL') +
			' it moves once the page is there: ' + n + ' places');
	}, 40);
});
</script></body></html>"""


class Handler(http.server.BaseHTTPRequestHandler):
    def do_GET(self):
        body = PAGE
        kind = "text/html"
        if self.path == "/late.js":
            time.sleep(2)
            body = b"window.late = 1;"
            kind = "text/javascript"
        self.send_response(200)
        self.send_header("Content-Type", kind)
        self.send_header("Content-Length", str(len(body)))
        self.end_headers()
        self.wfile.write(body)

    def log_message(self, *args):
        pass


server = http.server.ThreadingHTTPServer(("127.0.0.1", int(sys.argv[1])), Handler)
server.serve_forever()
