#!/usr/bin/env python3
# Serves make-recovery.py's files for the fetcher's test: recovery.json,
# and the zip behind a redirect (/go/NAME -> /files/NAME) with range
# requests; the first whole request for the zip is cut off part way, so
# the fetcher must resume.
#   recovery-server.py PORT DIR [hard]
# hard: the redirect has a page of its own, the zip's first two requests are
# answered 503 with a page, and ranges are not known: a request for the rest
# gets a 200 and the whole file.
import os, re, sys
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer

PORT, DIR = int(sys.argv[1]), sys.argv[2]
HARD = sys.argv[3:4] == ['hard']
cut = [True]
busy = [2 if HARD else 0]
PAGE = b'<html><body>' + b'not the image ' * 5000 + b'</body></html>'


class H(BaseHTTPRequestHandler):
    def log_message(self, *a):
        sys.stderr.write('server: ' + (a[0] % a[1:]) + '\n')

    def do_GET(self):
        p = self.path
        if p == '/recovery.json':
            return self.send(os.path.join(DIR, 'recovery.json'), 'application/json')
        if p.startswith('/go/'):
            self.send_response(302)
            self.send_header('Location', '/files/' + p[4:])
            self.send_header('Content-Length', str(len(PAGE) if HARD else 0))
            self.end_headers()
            if HARD:
                self.wfile.write(PAGE)
            return
        if p.startswith('/files/') and busy[0] > 0:
            busy[0] -= 1
            self.send_response(503)
            self.send_header('Content-Length', str(len(PAGE)))
            self.end_headers()
            self.wfile.write(PAGE)
            return
        if p.startswith('/files/') and '/' not in p[7:]:
            return self.send(os.path.join(DIR, p[7:]), 'application/zip')
        self.send_response(404)
        self.send_header('Content-Length', '0')
        self.end_headers()

    def send(self, path, ctype):
        if not os.path.exists(path):
            self.send_response(404)
            self.send_header('Content-Length', '0')
            self.end_headers()
            return
        data = open(path, 'rb').read()
        m = re.match(r'bytes=(\d+)-', self.headers.get('Range') or '')
        first = m is None
        if HARD:
            m = None
        start = int(m.group(1)) if m else 0
        self.send_response(206 if m else 200)
        if m:
            self.send_header('Content-Range', 'bytes %d-%d/%d' % (start, len(data) - 1, len(data)))
        self.send_header('Content-Length', str(len(data) - start))
        self.send_header('Content-Type', ctype)
        self.end_headers()
        body = data[start:]
        if ctype == 'application/zip' and first and cut[0]:
            cut[0] = False
            self.wfile.write(body[:len(body) * 2 // 5])
            self.wfile.flush()
            self.close_connection = True
            self.connection.shutdown(2)
            return
        self.wfile.write(body)


ThreadingHTTPServer(('127.0.0.1', PORT), H).serve_forever()
