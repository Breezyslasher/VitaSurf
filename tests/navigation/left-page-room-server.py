#!/usr/bin/env python3
"""A page with a frame, a focused field, a timer and memory of its own, left for
one with a large script: with little of the heap free, the page being left goes
before that script is compiled, where it stayed until the next was drawn.

Usage: left-page-room-server.py PORT    (left-page-room-test.sh)
"""
import sys
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer

BIG = (''.join('var v%d=function(a){return a+%d};\n' % (i, i)
               for i in range(20000)) + 'window.BIG=v19999(1);\n').encode()
OLD = b'''<!DOCTYPE html><title>old</title><input id=i autofocus value=abc>
<iframe src=/frame></iframe><p>select me</p><script>
var hold=[];for(var i=0;i<200000;i++)hold.push({a:i,b:'x'+i});
document.getElementById('i').focus();
getSelection().selectAllChildren(document.querySelector('p'));
setInterval(function(){hold.push(1)},20);
addEventListener('pageshow',function(){console.log('left-page-room: old shown')});
</script>'''
NEW = b'''<!DOCTYPE html><title>new</title><script src=/big.js></script>
<body><p id=p>new page</p><script>
console.log('left-page-room: big ran '+BIG);
onload=function(){console.log('left-page-room: '+document.title+' has '
 +document.getElementById('p').getBoundingClientRect().height+' px')};
</script>'''


class Page(BaseHTTPRequestHandler):
    protocol_version = 'HTTP/1.1'

    def do_GET(self):
        kind = 'text/html'
        if self.path == '/big.js':
            kind, body = 'text/javascript', BIG
        elif self.path == '/frame':
            body = b'<p>frame</p><script>setInterval(function(){},20)</script>'
        else:
            body = NEW if self.path.startswith('/new') else OLD
        self.send_response(200)
        self.send_header('Content-Type', kind)
        self.send_header('Content-Length', str(len(body)))
        self.end_headers()
        self.wfile.write(body)

    def log_message(self, *args):
        pass


ThreadingHTTPServer(('127.0.0.1', int(sys.argv[1])), Page).serve_forever()
