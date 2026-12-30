#!/usr/bin/env python3
"""What history.pushState and replaceState let a page call itself.

    python3 tests/navigation/state-server.py 8005

then load http://localhost:8005/a/b?q, which says PASS or FAIL on its
console; the values are Chrome's and Firefox's.
"""
import http.server, sys

PORT = int(sys.argv[1]) if len(sys.argv) > 1 else 8005
PAGE = b"""<!doctype html><title>state</title><div id=d>x</div>
<script>
function is(name, got, want) {
  got = JSON.stringify(got); want = JSON.stringify(want);
  console.log((got === want ? 'PASS ' : 'FAIL ') + name +
    (got === want ? '' : ' got ' + got + ' want ' + want));
}
function err(f) { try { f(); return 'none'; } catch (e) { return e.name; } }
var start = location.href, n = history.length, port = location.port;
for (var u of ['http://other.example/', 'https://localhost:' + port + '/', 'http://localhost:1/',
    'http://127.0.0.1:' + port + '/', '//other.example/x', 'http://me@localhost:' + port + '/',
    'http://:pw@localhost:' + port + '/', 'about:blank', 'data:text/html,x', 'javascript:1', 'http://['])
  for (var m of ['pushState', 'replaceState'])
    is(m + ' ' + u.replace(port, 'PORT'), [err(() => history[m]({}, '', u)), location.href === start, history.length === n, history.state],
      ['SecurityError', true, true, null]);
is('the origin is as it was', [location.origin, document.URL === start], [location.origin, true]);
is('of its own origin', (() => { history.pushState({a: 1}, '', '/c?d#e'); return [location.pathname + location.search + location.hash, history.state, history.length - n]; })(),
  ['/c?d#e', {a: 1}, 1]);
is('with its own address whole', err(() => history.replaceState(null, '', location.origin + '/w')), 'none');
is('relative', (() => { history.replaceState(1, '', 'x/y'); return [location.pathname, history.state]; })(), ['/x/y', 1]);
var b = document.createElement('base'); b.href = '/base/'; document.head.append(b);
is('relative to the base', (() => { history.replaceState(1, '', 'z'); return location.pathname; })(), '/base/z');
b.remove();
var a = document.createElement('a'); a.setAttribute('href', 'x');
is('a link is relative to the new address', [a.pathname, document.baseURI === location.href], ['/base/x', true]);
is('a state is cloned', (() => { var o = {d: new Date(5), m: new Map([[1, 2]]), u: undefined}; o.o = o; history.replaceState(o, '');
  var s = history.state; return [s !== o, s.d instanceof Date, s.m.get(1), 'u' in s, s.o === s]; })(), [true, true, 2, true, true]);
is('what cannot be', [err(() => history.pushState(() => {}, '')), history.length - n], ['DataCloneError', 1]);
is('out of view', [document.elementFromPoint(-1, 5), document.elementFromPoint(5, -1), document.elementFromPoint(innerWidth + 9, 5),
  document.elementFromPoint(12, 12).id], [null, null, null, 'd']);
console.log('DONE');
</script>"""


class Handler(http.server.BaseHTTPRequestHandler):
    def log_message(self, *args):
        pass

    def do_GET(self):
        self.send_response(200)
        self.send_header("Content-Type", "text/html")
        self.send_header("Content-Length", str(len(PAGE)))
        self.end_headers()
        self.wfile.write(PAGE)


http.server.ThreadingHTTPServer(("127.0.0.1", PORT), Handler).serve_forever()
