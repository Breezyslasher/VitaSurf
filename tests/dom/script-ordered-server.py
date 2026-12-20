#!/usr/bin/env python3
"""Scripts a page inserts with async set to false run in order (VitaSurf).

    python3 -I tests/dom/script-ordered-server.py [port]

Load http://127.0.0.1:PORT/ in the harness and read the console: each
line must say PASS, as in Chrome. The HTML standard puts a script a
page's script inserts, with a src, no async attribute and its force
async cleared (the async IDL attribute set to false), on the list of
scripts that will execute in order as soon as possible: each runs once
it and every one inserted before it have arrived, a failed one hearing
error and letting the next go; any other inserted script runs as soon
as it is here, and none holds the parser or DOMContentLoaded, only the
window's load. The async IDL attribute is true for a script made by
createElement (its force async) and false for the parser's without the
attribute. Every inserted script had run as it arrived, YouTube's
module loader running a module before the one its class extends, and
one inserted during the parse had been made parser-blocking.
"""
import sys
import time
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
from urllib.parse import urlparse, parse_qs

PAGE = '''<!DOCTYPE html><html><head><meta charset="utf-8">
<title>Ordered inserted scripts</title>
<script>
var out = [], errs = [];
function check(name, ok) { console.log((ok ? 'PASS ' : 'FAIL ') + name); }
function ins(name, ms, ordered, extra) {
  var s = document.createElement('script');
  if (ordered) s.async = false;
  if (extra) extra(s);
  s.src = '/s?n=' + name + '&ms=' + ms;
  s.onerror = function () { errs.push(name); out.push('error:' + name); };
  document.head.appendChild(s);
  return s;
}
var made = document.createElement('script');
check('createElement script async is true', made.async === true);
made.async = false;
check('async set false reads false', made.async === false &&
      !made.hasAttribute('async'));
made.async = true;
check('async set true makes the attribute',
      made.getAttribute('async') === '' && made.async === true);
check('parser script without async reads false',
      document.currentScript.async === false);
ins('a1', 600, true);
ins('b1', 0, false);
ins('a2', 0, true);
ins('b2', 400, false, function (s) { s.setAttribute('async', ''); });
ins('a3', 300, true);
ins('m1', 500, true, function (s) { s.type = 'module'; });
ins('m2', 0, true, function (s) { s.type = 'module'; });
document.addEventListener('DOMContentLoaded', function () {
  out.push('dcl'); });
window.addEventListener('load', function () {
  out.push('load');
  var a = out.filter(function (x) { return /^a\\d$/.test(x); });
  check('inserted with async false run in order: ' + a.join(','),
        a.join(',') === 'a1,a2,a3');
  var m = out.filter(function (x) { return /^m\\d$/.test(x); });
  check('modules so inserted run in order: ' + m.join(','),
        m.join(',') === 'm1,m2');
  check('DOMContentLoaded did not wait for them',
        out.indexOf('dcl') < out.indexOf('a1'));
  check('one left async ran before the slow ordered one',
        out.indexOf('b1') >= 0 && out.indexOf('b1') < out.indexOf('a1'));
  check('load waited for all of them',
        ['a1', 'a2', 'a3', 'b1', 'b2', 'm1', 'm2'].every(function (n) {
          return out.indexOf(n) >= 0 && out.indexOf(n) < out.indexOf('load');
        }));
  ins('c1', 500, true);
  ins('c404', 0, true);
  ins('c2', 0, true);
  setTimeout(function () {
    var c = out.filter(function (x) { return /^(c\\d|error:c)/.test(x); });
    check('after load, in order past one that failed: ' + c.join(','),
          c.join(',') === 'c1,error:c404,c2');
    console.log('DONE ' + out.join(','));
  }, 1500);
});
</script>
</head><body><p id="end">end</p></body></html>
'''


class Handler(BaseHTTPRequestHandler):
    def log_message(self, *a):
        pass

    def do_GET(self):
        u = urlparse(self.path)
        if u.path == "/":
            body, ctype = PAGE.encode(), "text/html; charset=utf-8"
        elif u.path == "/s":
            q = parse_qs(u.query)
            name = q.get("n", ["x"])[0]
            ms = int(q.get("ms", ["0"])[0])
            time.sleep(ms / 1000.0)
            if "404" in name:
                self.send_response(404)
                self.send_header("Content-Length", "0")
                self.end_headers()
                return
            body = ("out.push(%r);\n" % name).encode()
            ctype = "text/javascript"
        else:
            self.send_response(404)
            self.end_headers()
            return
        self.send_response(200)
        self.send_header("Content-Type", ctype)
        self.send_header("Content-Length", str(len(body)))
        self.send_header("Cache-Control", "no-store")
        self.end_headers()
        self.wfile.write(body)


if __name__ == "__main__":
    port = int(sys.argv[1]) if len(sys.argv) > 1 else 8831
    ThreadingHTTPServer(("127.0.0.1", port), Handler).serve_forever()
