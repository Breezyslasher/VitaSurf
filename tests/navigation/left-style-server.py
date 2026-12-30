#!/usr/bin/env python3
"""The pages of left-style-test.sh: /a, whose go() adds a style sheet the
server keeps half a second, and /slow, which answers after four."""
import http.server
import socketserver
import sys
import time

A = b'''<!DOCTYPE html><title>A</title>
<style>p { height: 20px; margin: 0 }</style>
<div id=x><p class=late>one<p class=late>two</div>
<script>
function go() {
  var l = document.createElement('link');
  l.rel = 'stylesheet';
  l.href = '/late.css';
  document.head.appendChild(l);
}
function tell(when) {
  console.log('LS ' + when + ': ' + document.getElementById('x').offsetHeight);
}
</script>'''


class H(http.server.BaseHTTPRequestHandler):
    def log_message(self, *a):
        pass

    def do_GET(self):
        kind, body = 'text/html', A
        if self.path == '/late.css':
            time.sleep(0.5)
            kind, body = 'text/css', b'.late { height: 50px }'
        elif self.path == '/slow':
            time.sleep(4)
            body = b'<!DOCTYPE html><title>Slow</title><p>slow page'
        try:
            self.send_response(200)
            self.send_header('Content-Type', kind)
            self.send_header('Cache-Control', 'no-store')
            self.send_header('Content-Length', str(len(body)))
            self.end_headers()
            self.wfile.write(body)
        except OSError:
            pass


class S(socketserver.ThreadingMixIn, http.server.HTTPServer):
    daemon_threads = True
    allow_reuse_address = True


S(('127.0.0.1', int(sys.argv[1])), H).serve_forever()
