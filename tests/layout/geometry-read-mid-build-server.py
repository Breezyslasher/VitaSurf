#!/usr/bin/env python3
"""A script that finishes while the boxes are being built and reads the
page's geometry (VitaSurf).

    python3 -I tests/layout/geometry-read-mid-build-server.py [port]

Load http://127.0.0.1:PORT/ and read the console. The page has some
20,000 elements, so its boxes are built a few at a time from the
scheduler, the fetches pumped between them, and a sheet held back so the
build begins once it has come. Async scripts arrive at a spread of times
around then and each reads offsetHeight and getBoundingClientRect: one
that finished inside the pump of the build had the build finished from
inside itself, its context freed under the run still using it, and
YouTube's watch page crashed so in build 985 (box_construct_element_after
reading the page through the freed context). Every line must say PASS
and the harness must not crash; under AddressSanitizer the build before
reports a heap-use-after-free in convert_xml_to_box. ?n= sets the number
of elements.
"""
import sys
import time
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
from urllib.parse import urlparse, parse_qs

DELAYS = [150, 200, 250, 300, 350, 400, 450, 500, 600, 700, 800, 1000]


def page(n):
    out = ['<!DOCTYPE html><html><head><meta charset="utf-8">'
           '<title>Geometry read mid build</title>'
           '<link rel="stylesheet" href="/s.css">']
    for d in DELAYS:
        out.append('<script async src="/a.js?d=%d"></script>' % d)
    out.append('</head><body><div id="top">top</div>')
    for i in range(n):
        out.append('<div class="c%d"><span>item %d</span></div>' % (i % 7, i))
    out.append('<div id="end">end</div>'
               '<script>addEventListener("load", function () {'
               'setTimeout(function () {'
               'var e = document.getElementById("end");'
               'console.log("geometry-mid-build: the page has its boxes" +'
               ' (e.getBoundingClientRect().height > 0 ? " PASS" :'
               ' " FAIL"));}, 0);});</script></body></html>')
    return ''.join(out).encode()


class H(BaseHTTPRequestHandler):
    def log_message(self, *a):
        pass

    def send(self, body, ctype):
        self.send_response(200)
        self.send_header('Content-Type', ctype)
        self.send_header('Content-Length', str(len(body)))
        self.send_header('Cache-Control', 'no-store')
        self.end_headers()
        self.wfile.write(body)

    def do_GET(self):
        u = urlparse(self.path)
        q = parse_qs(u.query)
        if u.path == '/s.css':
            time.sleep(0.15)
            self.send(b'.c1{color:red}.c3 span{padding:1px}', 'text/css')
        elif u.path == '/a.js':
            d = int(q.get('d', ['0'])[0])
            time.sleep(d / 1000.0)
            self.send(('var h = document.body.offsetHeight,'
                       ' r = document.getElementById("top")'
                       '.getBoundingClientRect();'
                       'console.log("geometry-mid-build: a read at %d ms'
                       ' gave a number" + (typeof h === "number" &&'
                       ' typeof r.height === "number" ? " PASS" : " FAIL"));'
                       % d).encode(), 'text/javascript')
        else:
            n = int(q.get('n', ['20000'])[0])
            self.send(page(n), 'text/html; charset=utf-8')


port = int(sys.argv[1]) if len(sys.argv) > 1 else 8797
ThreadingHTTPServer(('127.0.0.1', port), H).serve_forever()
