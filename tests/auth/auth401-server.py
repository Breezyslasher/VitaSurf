#!/usr/bin/env python3
"""A 401 the browser can answer (a Basic challenge) asks for a login; one
it cannot (no challenge, or another scheme) is shown as its own page, as
Chrome shows it (VitaSurf, fetch_curl_header_deliver in curl.c).

  python3 tests/auth/auth401-server.py [port]

/none     401 with no WWW-Authenticate: its page, titled "own-401"
/bearer   401 with WWW-Authenticate: Bearer: its page, titled "own-401"
/basic    401 with WWW-Authenticate: Basic realm="r": the login prompt
/frame    a page with /none in an iframe; the frame's document reads its
          page (the frame's title, logged by the parent)
"""
import sys
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer

PAGE = b'<!DOCTYPE html><title>own-401</title><p>signed out</p>'
FRAME = b'''<!DOCTYPE html><title>frame</title>
<iframe id=f src="/none"></iframe><script>
document.getElementById('f').onload = function () {
  var t = '';
  try { t = this.contentDocument.title; } catch (e) { t = 'threw ' + e.name; }
  console.log('auth401: frame title ' + t);
};
</script>'''


class H(BaseHTTPRequestHandler):
    def do_GET(self):
        p = self.path
        if p == '/frame':
            self.send_response(200)
            self.send_header('Content-Type', 'text/html')
            self.send_header('Content-Length', str(len(FRAME)))
            self.end_headers()
            self.wfile.write(FRAME)
            return
        self.send_response(401)
        if p == '/bearer':
            self.send_header('WWW-Authenticate', 'Bearer')
        elif p == '/basic':
            self.send_header('WWW-Authenticate', 'Basic realm="r"')
        self.send_header('Content-Type', 'text/html')
        self.send_header('Content-Length', str(len(PAGE)))
        self.end_headers()
        self.wfile.write(PAGE)

    def log_message(self, *a):
        pass


ThreadingHTTPServer(('127.0.0.1', int(sys.argv[1]) if len(sys.argv) > 1 else 8796), H).serve_forever()
