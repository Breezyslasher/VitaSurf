#!/usr/bin/env python3
"""An inline STYLE that comes in pieces is parsed once (VitaSurf).

    python3 -I tests/css/inline-style-pieces-server.py [port]

Load http://127.0.0.1:PORT/ and read the console. The page holds a
STYLE of some 900 KB of rules, with SVG pictures written into it, sent a piece at a time with a pause
between, as cnn.com's 2.7 MB STYLE came to the Vita in build 984's log:
the parser adds the text of each piece to the STYLE as it comes, and
each addition had the whole sheet parsed again, six times there. The
STYLE's parse now waits until the parser has gone past it. A script
then appends a STYLE to the end of the body while the parse is under
way, and another changes the text of the page's STYLE once it has
loaded; both must apply. Each line must say PASS, every value Chrome's.
In the harness the page's STYLE is parsed once
(html_css_process_modified_style, counted with gdb's dprintf), where the
build before parsed it once a piece, seven times.
"""
import sys
import time
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer

N = 12000
PIECES = 6


def rules():
    out = []
    for i in range(N):
        out.append(".r%d{width:%dpx;margin-left:%dpx}\n"
                   % (i, i % 97 + 1, i % 13))
        if i % 50 == 0:
            # an SVG picture written into the sheet, as cnn.com's are:
            # the parser hands on a STYLE's text at each '<'
            out.append(".s%d{background-image:url(\"data:image/svg+xml,"
                       "<svg xmlns='http://www.w3.org/2000/svg'><path "
                       "d='M0 0h1'/></svg>\")}\n" % i)
    out.append("#last{width:123px}\n")
    return "".join(out)


RULES = rules()

HEAD = '''<!DOCTYPE html><html><head><meta charset="utf-8">
<title>Inline style in pieces</title>
<style id="big">'''

TAIL = '''</style></head><body>
<div id="first" class="r5"></div>
<div id="last"></div>
<div id="late"></div>
<script>
function t(label, got, want) {
  console.log('inline-style-pieces: ' + label +
              (got === want ? ' PASS' : ' FAIL ' + got + ' want ' + want));
}
var s = document.createElement('style');
s.textContent = '#late { width: 77px }';
document.body.appendChild(s);
addEventListener('load', function () {
  setTimeout(function () {
    t('a rule from the first piece', document.getElementById('first')
      .getBoundingClientRect().width, 6);
    t('a rule from the last piece', document.getElementById('last')
      .getBoundingClientRect().width, 123);
    t('a STYLE a script appended while the page was parsed',
      document.getElementById('late').getBoundingClientRect().width, 77);
    document.getElementById('big').textContent += '#last{width:45px}';
    setTimeout(function () {
      t('the STYLE changed once the page has loaded', document
        .getElementById('last').getBoundingClientRect().width, 45);
    }, 300);
  }, 0);
});
</script>
</body></html>
'''


class H(BaseHTTPRequestHandler):
    def log_message(self, *a):
        pass

    def do_GET(self):
        self.send_response(200)
        self.send_header('Content-Type', 'text/html; charset=utf-8')
        self.send_header('Cache-Control', 'no-store')
        self.end_headers()
        body = RULES.encode()
        self.wfile.write(HEAD.encode())
        self.wfile.flush()
        step = (len(body) + PIECES - 1) // PIECES
        for at in range(0, len(body), step):
            self.wfile.write(body[at:at + step])
            self.wfile.flush()
            time.sleep(1.2)
        self.wfile.write(TAIL.encode())


port = int(sys.argv[1]) if len(sys.argv) > 1 else 8799
ThreadingHTTPServer(('127.0.0.1', port), H).serve_forever()
