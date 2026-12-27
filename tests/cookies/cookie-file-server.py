#!/usr/bin/env python3
"""/set gives cookies whose values are awkward to keep in a file, /get says
what came back; each request's Cookie is printed. See cookie-file-test.sh."""
import http.server
import sys

COOKIES = ['a_first=1', 'b_empty=', 'c_after=2', 'd_quoted="x y"', 'e_eq=p=q',
           'f_name_only', 'g_java=x=y/z; Version=1', 'h_last=3']


class Handler(http.server.BaseHTTPRequestHandler):
    def do_GET(self):
        body = b'<title>cookies</title><link rel="icon" href="data:,">'
        self.send_response(200)
        self.send_header('Content-Type', 'text/html')
        if self.path == '/set':
            for c in COOKIES:
                self.send_header('Set-Cookie', c + '; Max-Age=90000; Path=/')
        self.send_header('Content-Length', str(len(body)))
        self.end_headers()
        self.wfile.write(body)
        if self.path in ('/set', '/get'):
            print(self.path, self.headers.get('Cookie'), flush=True)

    def log_message(self, *args):
        pass


http.server.ThreadingHTTPServer(('127.0.0.1', int(sys.argv[1])),
                                Handler).serve_forever()
