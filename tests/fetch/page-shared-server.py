#!/usr/bin/env python3
"""One fetch for each address a page asks for again (VitaSurf).

    python3 -I tests/fetch/page-shared-server.py [port]

Load http://127.0.0.1:PORT/ and read the console. The page uses one icon
as the background of sixty links, shows one picture in eight <img>
elements, names one style sheet twice and one script twice, and then
asks for one address twice with fetch() and posts to one address twice.
Each request is counted by the server, and /count gives the counts.

With the cache off, as the site test runs, NetSurf had fetched each of
them once a use: Wikipedia's external-link icon 329 times in one load.
A browser fetches a page's subresource once a document whatever its
cache says (Blink's ResourceFetcher), but leaves fetch() and
XMLHttpRequest, which may ask for a fresh answer, to fetch each time,
and a POST is always a request of its own. Each line must say PASS; the
answers are Chrome's with its cache disabled in developer tools.
"""
import sys
import threading
import time
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer

COUNTS = {}
LOCK = threading.Lock()

ICON = (b'<svg xmlns="http://www.w3.org/2000/svg" width="10" height="10">'
        b'<rect width="10" height="10" fill="#36c"/></svg>')

PAGE = '''<!DOCTYPE html><html><head><meta charset="utf-8">
<title>Shared fetches</title>
<link rel="stylesheet" href="/sheet.css">
<link rel="stylesheet" href="/sheet.css">
<style>a.ext { background: url(/icon.svg) right center no-repeat;
  padding-right: 12px; }</style>
<script src="/script.js"></script>
<script src="/script.js"></script>
</head><body>
%s
%s
<script>
function check(what, got, want) {
  console.log('page-shared: ' + (got === want ? 'PASS ' : 'FAIL ') + what +
    ': ' + got + (got === want ? '' : ', want ' + want));
}
check('the script ran for each element', window.scriptRuns, 2);
window.addEventListener('load', function () {
  fetch('/data?x=1').then(function () { return fetch('/data?x=1'); })
  .then(function () {
    return fetch('/post', { method: 'POST', body: 'a' });
  }).then(function () {
    return fetch('/post', { method: 'POST', body: 'a' });
  }).then(function () {
    return fetch('/count?' + Date.now());
  }).then(function (r) { return r.json(); }).then(function (c) {
    check('the icon was fetched once', c['/icon.svg'] || 0, 1);
    check('the picture was fetched once', c['/picture.svg'] || 0, 1);
    check('the sheet was fetched once', c['/sheet.css'] || 0, 1);
    check('the script was fetched once', c['/script.js'] || 0, 1);
    check('fetch() asked twice', c['/data'] || 0, 2);
    check('two posts', c['/post'] || 0, 2);
    console.log('page-shared: done');
  });
});
</script>
</body></html>
''' % (
    '\n'.join('<p><a class="ext" href="/x%d">link %d</a></p>' % (i, i)
              for i in range(60)),
    '\n'.join('<img src="/picture.svg" width="20" height="20">'
              for i in range(8)))


class Handler(BaseHTTPRequestHandler):
    protocol_version = 'HTTP/1.1'

    def log_message(self, *args):
        pass

    def answer(self, body, ctype, delay=0):
        path = self.path.split('?')[0]
        with LOCK:
            COUNTS[path] = COUNTS.get(path, 0) + 1
        if delay:
            time.sleep(delay)
        self.send_response(200)
        self.send_header('Content-Type', ctype)
        self.send_header('Content-Length', str(len(body)))
        self.send_header('Cache-Control', 'max-age=3600')
        self.end_headers()
        self.wfile.write(body)

    def do_GET(self):
        path = self.path.split('?')[0]
        if path == '/':
            with LOCK:
                COUNTS.clear()
            self.answer(PAGE.encode(), 'text/html; charset=utf-8')
        elif path == '/icon.svg' or path == '/picture.svg':
            self.answer(ICON, 'image/svg+xml', 0.2)
        elif path == '/sheet.css':
            self.answer(b'p { margin: 2px 0 }', 'text/css', 0.1)
        elif path == '/script.js':
            self.answer(b'window.scriptRuns = (window.scriptRuns || 0) + 1;',
                        'text/javascript', 0.1)
        elif path == '/data':
            self.answer(b'{}', 'application/json')
        elif path == '/count':
            with LOCK:
                body = repr(COUNTS).replace("'", '"').encode()
            self.send_response(200)
            self.send_header('Content-Type', 'application/json')
            self.send_header('Content-Length', str(len(body)))
            self.send_header('Cache-Control', 'no-store')
            self.end_headers()
            self.wfile.write(body)
        else:
            self.answer(b'', 'text/plain')

    def do_POST(self):
        n = int(self.headers.get('Content-Length') or 0)
        self.rfile.read(n)
        self.answer(b'{}', 'application/json')


if __name__ == '__main__':
    port = int(sys.argv[1]) if len(sys.argv) > 1 else 8093
    ThreadingHTTPServer(('127.0.0.1', port), Handler).serve_forever()
