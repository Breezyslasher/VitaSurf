#!/usr/bin/env python3
"""Pages whose first script waits for a style sheet: script-order-test.sh."""
import socketserver
import sys
import time
from http.server import BaseHTTPRequestHandler, HTTPServer

HEAD = '<!DOCTYPE html><html><head><meta charset=utf-8>'
# each script says its name; the number after a dash is how late it is
PAGES = {
    'sheet-late': HEAD + '<link rel=stylesheet href=c-3><script src=a-1></script>'
        '<script src=b></script></head><body><script src=d></script>',
    'script-late': HEAD + '<link rel=stylesheet href=c><script src=a-3></script>'
        '<script src=b></script></head><body><script src=d></script>',
    'inline-after': HEAD + '<link rel=stylesheet href=c-2><script src=a-2></script>'
        '<script>console.log("inline")</script><script src=b></script></head><body>',
    'in-body': HEAD + '<link rel=stylesheet href=c-2></head><body>'
        '<script src=a-3></script><p id=p>text</p><script>console.log("p " + !!document.getElementById("p"))</script>',
    'not-found': HEAD + '<link rel=stylesheet href=c-2>'
        '<script src=none onerror="console.log(\'error\')"></script><script src=b></script></head><body>',
    'async-first': HEAD + '<link rel=stylesheet href=c-2><script async src=a-4></script>'
        '<script src=b-1></script><script src=d></script></head><body>',
    'defer-first': HEAD + '<link rel=stylesheet href=c-2><script defer src=a></script>'
        '<script src=b-1></script><script src=d></script></head><body>',
    'puts-one-in': HEAD + '<link rel=stylesheet href=c-2><script src=puts></script>'
        '<script src=b></script></head><body><script src=d></script>',
}


class Handler(BaseHTTPRequestHandler):
    protocol_version = 'HTTP/1.1'

    def log_message(self, *args):
        pass

    def do_GET(self):
        name = self.path.lstrip('/')
        status, kind = 200, 'text/javascript'
        base, _, late = name.partition('-')
        if name in PAGES:
            body, kind = PAGES[name], 'text/html'
        else:
            if late.isdigit():
                time.sleep(int(late) / 10)
            body = 'console.log("%s")' % base
            if base == 'c':
                body, kind = 'body { color: red }', 'text/css'
            elif base == 'puts':
                body = ('console.log("puts");var s=document.createElement("script");'
                        's.src="e-6";document.head.appendChild(s)')
            elif base == 'none':
                status = 404
        body = body.encode()
        self.send_response(status)
        self.send_header('Content-Type', kind)
        self.send_header('Content-Length', str(len(body)))
        self.end_headers()
        self.wfile.write(body)


class Server(socketserver.ThreadingMixIn, HTTPServer):
    daemon_threads = True


Server(('127.0.0.1', int(sys.argv[1])), Handler).serve_forever()
