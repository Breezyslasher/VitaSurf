#!/usr/bin/env python3
"""A style sheet parsed as it comes (VitaSurf).

    python3 -I tests/css/progressive-parse-server.py [port]

Load http://127.0.0.1:PORT/ and read the console. The page's sheet, some
220 KB, is sent a few kilobytes at a time with a pause between, so it is
handed to libcss in many pieces and each run of whole top-level rules is
parsed as it comes (css_stylesheet_set_progressive, stylesheet_scan in
libcss's stylesheet.c), where all of it waited for the last piece. The
sheet has what could end a rule early for a scanner that did not know
CSS: braces in comments, in strings, in an unquoted url() and escaped in
a class name, nested rules, @media and @supports blocks, and a comment
or string cut across pieces. /?whole sends the same sheet at once, which
is parsed at the end as before. Each line must say PASS, with every value
Chrome's; where the pieces took 100 ms or more, as on the Vita, the log
says "css: N KB of ... parsed as it came".
"""
import random
import sys
import time
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer

N = 4000


def sheet():
    out = ["@charset \"utf-8\";\n:root{--w:3px}\n"]
    for i in range(N):
        k = i % 8
        if k == 0:
            out.append("/* a comment with } and { in it, %d */\n"
                       ".c%d{width:%dpx}\n" % (i, i, i % 97 + 1))
        elif k == 1:
            out.append(".c%d::after{content:\"}{ %d\"}.c%d{width:%dpx}\n"
                       % (i, i, i, i % 97 + 1))
        elif k == 2:
            out.append(".c%d{background-image:url(data:image/svg+xml;"
                       "utf8,a{b}c);width:%dpx}\n" % (i, i % 97 + 1))
        elif k == 3:
            out.append(".c%d{color:red;& .in{width:%dpx}}"
                       ".c%d{width:%dpx}\n"
                       % (i, i % 89 + 2, i, i % 97 + 1))
        elif k == 4:
            out.append("@media (min-width:1px){.c%d{width:%dpx}}\n"
                       % (i, i % 97 + 1))
        elif k == 5:
            out.append("@supports (display:grid){@media screen{"
                       ".c%d{width:%dpx}}}\n" % (i, i % 97 + 1))
        elif k == 6:
            out.append(".e\\{%d{width:9px}.c%d{width:%dpx}\n"
                       % (i, i, i % 97 + 1))
        else:
            out.append(".c%d[data-x='}']{width:1px}.c%d{width:%dpx;"
                       "height:calc(var(--w) * 2)}\n"
                       % (i, i, i % 97 + 1))
    return "".join(out).encode()


SHEET = sheet()

PAGE = '''<!DOCTYPE html><html><head><meta charset="utf-8">
<title>Progressive parse</title>
<link rel="stylesheet" href="/s.css%s">
</head><body>
<div id="box"></div>
<script>
var N = %d, box = document.getElementById('box'), bad = [], checked = 0;
for (var i = 0; i < N; i += 7) {
  var d = document.createElement('div');
  d.className = 'c' + i;
  box.appendChild(d);
}
var e = document.createElement('div');
e.className = 'e{6';
box.appendChild(e);
var nest = document.createElement('div');
nest.className = 'c3';
nest.innerHTML = '<div class="in"></div>';
box.appendChild(nest);
function check(name, ok) { console.log((ok ? 'PASS ' : 'FAIL ') + name); }
window.addEventListener('load', function () {
  var kids = box.children;
  for (var k = 0; k < kids.length - 2; k++) {
    var i = k * 7, want = (i %% 97 + 1) + 'px';
    var got = getComputedStyle(kids[k]).width;
    checked++;
    if (got !== want && bad.length < 5)
      bad.push('.c' + i + ' ' + got + ' not ' + want);
  }
  check('every rule took (' + checked + ' checked) ' + bad.join('; '),
        bad.length === 0);
  check('an escaped brace in a class name',
        getComputedStyle(e).width === '9px');
  check('a nested rule', getComputedStyle(nest.firstChild).width ===
        '5px');
  check('a custom property', getComputedStyle(kids[1]).height ===
        '6px');
});
</script>
</body></html>
'''


class Handler(BaseHTTPRequestHandler):
    protocol_version = "HTTP/1.1"

    def log_message(self, *a):
        pass

    def do_GET(self):
        path, _, query = self.path.partition("?")
        if path == "/":
            body = (PAGE % ("?whole" if query == "whole" else "", N)).encode()
            self.send_response(200)
            self.send_header("Content-Type", "text/html; charset=utf-8")
            self.send_header("Content-Length", str(len(body)))
            self.end_headers()
            self.wfile.write(body)
            return
        if path != "/s.css":
            self.send_response(404)
            self.send_header("Content-Length", "0")
            self.end_headers()
            return
        self.send_response(200)
        self.send_header("Content-Type", "text/css")
        self.send_header("Content-Length", str(len(SHEET)))
        self.send_header("Cache-Control", "no-store")
        self.end_headers()
        if query == "whole":
            self.wfile.write(SHEET)
            return
        rnd = random.Random(7)
        i = 0
        while i < len(SHEET):
            n = rnd.randint(1000, 9000)
            self.wfile.write(SHEET[i:i + n])
            self.wfile.flush()
            i += n
            time.sleep(0.02)


if __name__ == "__main__":
    port = int(sys.argv[1]) if len(sys.argv) > 1 else 8832
    ThreadingHTTPServer(("127.0.0.1", port), Handler).serve_forever()
