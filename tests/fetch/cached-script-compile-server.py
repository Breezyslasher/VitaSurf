#!/usr/bin/env python3
"""A page with one large script a browser may keep: loaded again, the script
comes from the cache, and is compiled on a compile thread as it was when it was
fetched, or is read compiled from the card, never compiled as its element runs
it. The page before its script waits a little, as one behind a style sheet does.
/busy runs script all the while, as a page playing a video does.

Usage: cached-script-compile-server.py PORT    (cached-script-compile-test.sh)
"""
import sys
import time
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer

BIG = ('var parts=[];\n' + ''.join(
    'parts.push(function(a,b){var c=a*%d+b;for(var i=0;i<3;i++)c+=i*%d;'
    'return c>%d?{n:c,s:"part %d"}:[c,b];});\n' % (i, i + 1, i * 7, i)
    for i in range(2600)) + 'window.BIG=parts.length;\n').encode()


class Page(BaseHTTPRequestHandler):
    protocol_version = 'HTTP/1.1'

    def do_GET(self):
        kind, keep = 'text/html', False
        if self.path.startswith('/big.js'):
            kind, body, keep = 'text/javascript', BIG, True
        elif self.path.startswith('/slow.css'):
            time.sleep(1.5)
            kind, body = 'text/css', b'p{color:red}'
        else:
            busy = 'setInterval(function(){},50);' \
                if self.path.startswith('/busy') else ''
            body = ('<!DOCTYPE html><title>t</title>'
                    '<link rel=stylesheet href=/slow.css?%s>'
                    '<script src=/big.js></script><script>%s'
                    'console.log("cached-script: ran "+BIG+" at "'
                    '+location.pathname);</script>'
                    % (self.path[1:], busy)).encode()
        self.send_response(200)
        self.send_header('Content-Type', kind)
        self.send_header('Content-Length', str(len(body)))
        self.send_header('Cache-Control',
                         'max-age=3600' if keep else 'no-store')
        self.end_headers()
        self.wfile.write(body)

    def log_message(self, *args):
        pass


ThreadingHTTPServer(('127.0.0.1', int(sys.argv[1])), Page).serve_forever()
