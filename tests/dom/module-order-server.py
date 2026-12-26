#!/usr/bin/env python3
"""Deferred modules in order, their imports asked for as they come (VitaSurf).

    python3 -I tests/dom/module-order-server.py [port]

The page's first module imports a chain of two, each 300 ms coming; the
module, the inline ones and the deferred script after it run after it, in
order, and DOMContentLoaded after them all. The page itself is 2.5 seconds
coming, by which time all three are here: what a module imports is asked for
as it comes and not when it runs. One import is not there, which holds up
nothing. The answers are Chrome's.
"""
import sys
import threading
import time
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer

HEAD = '''<!DOCTYPE html><html><head><meta charset="utf-8">
<title>Module order</title>
<script>
window.order = [];
document.addEventListener('DOMContentLoaded', function () { order.push('dcl'); });
</script>
<script type="module" src="/first.js"></script>
<script type="module" src="/broken.js"></script>
<script type="module">order.push('inline ' + App.name);</script>
<script type="module">import {b} from '/b.js'; order.push('inline two ' + b);</script>
<script defer src="/classic.js"></script>
<script type="module" src="/last.js"></script>
</head><body><p>modules</p>
'''
TAIL = '''<script>
order.push('parsed');
window.onload = function () {
  setTimeout(function () {
    var x = new XMLHttpRequest(), out = [], i;
    function ok(name, got, want) {
      out.push((got === want ? 'PASS ' : 'FAIL ') + name +
               (got === want ? '' : ': got ' + got + ', want ' + want));
    }
    ok('the order', order.join(', '), 'parsed, a, first, inline app, ' +
       'b, inline two 2, classic, last, dcl');
    x.open('GET', '/asked', false);
    x.send();
    ok('imports asked for before the page was here', x.responseText,
       'a yes, deep yes');
    for (i = 0; i < out.length; i++) console.log(out[i]);
    console.log('module-order: done');
  }, 300);
};
</script></body></html>
'''
FILES = {
    '/first.js': "import {a} from './a.js'; window.App = {name: a};"
                 " order.push('first');",
    '/a.js': "import {deep} from './deep.js'; order.push('a');"
             " export const a = deep;",
    '/deep.js': "export const deep = 'app';",
    '/b.js': "order.push('b'); export const b = 2;",
    '/broken.js': "import {no} from './missing.js'; order.push('broken');",
    '/classic.js': "order.push('classic');",
    '/last.js': "order.push('last');",
}
SLOW = ('/a.js', '/deep.js')
asked = {}
start = [0.0]
lock = threading.Lock()


class Handler(BaseHTTPRequestHandler):
    def do_GET(self):
        path = self.path.split('?')[0]
        with lock:
            asked.setdefault(path, time.time() - start[0])
        if path == '/':
            asked.clear()
            start[0] = time.time()
            self.send_response(200)
            self.send_header('Content-Type', 'text/html; charset=utf-8')
            self.send_header('Content-Length', str(len(HEAD) + len(TAIL)))
            self.end_headers()
            self.wfile.write(HEAD.encode())
            self.wfile.flush()
            time.sleep(2.5)
            self.wfile.write(TAIL.encode())
            return
        if path == '/asked':
            body = 'a %s, deep %s' % tuple(
                'yes' if asked.get(p, 9) < 2.4 else 'no' for p in SLOW)
            kind = 'text/plain'
        elif path in FILES:
            if path in SLOW:
                time.sleep(0.3)
            body, kind = FILES[path], 'text/javascript'
        else:
            self.send_error(404)
            return
        self.send_response(200)
        self.send_header('Content-Type', kind)
        self.send_header('Content-Length', str(len(body)))
        self.send_header('Cache-Control', 'no-store')
        self.end_headers()
        self.wfile.write(body.encode())

    def log_message(self, *args):
        pass


if __name__ == '__main__':
    ThreadingHTTPServer(('127.0.0.1', int(sys.argv[1]) if len(sys.argv) > 1
                         else 8947), Handler).serve_forever()
