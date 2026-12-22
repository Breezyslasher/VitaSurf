#!/usr/bin/env python3
"""Scripts waiting for the compile threads from the scheduler (VitaSurf).

    python3 -I tests/fetch/compile-wait-server.py [port]

Run the harness with VITASURF_PRECOMPILE_DELAY_MS=400 (each compile on a
compile thread begins 400 ms late, as slow against the network as the
Vita's are) and load http://127.0.0.1:PORT/, then read the console. A
script whose compile a thread is running when it arrives waits for it
from the scheduler, where js_exec had held the page's thread or compiled
it a second time there (script_compile_pending in script.c): a
parser-blocking script, which keeps the parser paused meanwhile and so
the scripts after it in order; a deferred script, which holds the end of
the parse, DOMContentLoaded and the deferred scripts after it; and an
async script. A timer set before the first large script counts how often
it ran while the scripts waited, which a held thread did not let it.
The log says "script: ... waited N ms for a compile thread" for each.
Each line must say PASS; the order is the HTML standard's, as Chrome
runs it.
"""
import sys
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer


def big(name, n):
    body = "\n".join("function %s_f%d(x){var a=x*%d,b=a+%d;"
                     "return b>%d?a-b:b-a;}" % (name, i, i, i, i)
                     for i in range(n))
    return (body + "\nout.push('%s');\nticksAt['%s'] = ticks;\n"
            % (name, name))


FILES = {
    "/sync1.js": big("sync1", 2000),
    "/sync2.js": big("sync2", 2000),
    "/defer1.js": big("defer1", 2000),
    "/defer2.js": "out.push('defer2');\n",
    "/async1.js": big("async1", 2000),
}

PAGE = '''<!DOCTYPE html><html><head><meta charset="utf-8">
<title>Compile waits</title>
<script>
var out = [], ticksAt = {}, ticks = 0;
(function tick() { ticks++; setTimeout(tick, 5); })();
document.addEventListener('DOMContentLoaded', function () {
  out.push('dcl'); });
window.addEventListener('load', function () {
  out.push('load');
  function check(name, ok) {
    console.log((ok ? 'PASS ' : 'FAIL ') + name);
  }
  var order = out.filter(function (x) { return x !== 'async1'; });
  check('parser and deferred order ' + order.join(','),
        order.join(',') ===
        'sync1,inline1,sync2,inline2,defer1,defer2,dcl,load');
  check('async ran before load',
        out.indexOf('async1') >= 0 &&
        out.indexOf('async1') < out.indexOf('load'));
  check('inline2 saw the paragraph before it, not after',
        window.seenBefore === true && window.seenAfter === false);
  check('defer1 saw the whole document', window.deferSawEnd === true);
  console.log('INFO the timer ran ' + ticks + ' times before load ' +
              '(with the delay, some 180; the page held, a handful)');
  console.log('DONE ' + out.join(','));
});
</script>
<script src="/sync1.js"></script>
<script>out.push('inline1');</script>
<script src="/defer1.js" defer></script>
<script src="/defer2.js" defer></script>
<script src="/async1.js" async></script>
</head><body>
<p id="before">before</p>
<script src="/sync2.js"></script>
<script>
out.push('inline2');
window.seenBefore = !!document.getElementById('before');
window.seenAfter = !!document.getElementById('after');
</script>
<p id="after">after</p>
<p id="end">end</p>
<script>
document.addEventListener('DOMContentLoaded', function () {});
</script>
</body></html>
'''

# defer1 looks for the last paragraph when it runs
FILES["/defer1.js"] = FILES["/defer1.js"].replace(
    "out.push('defer1');",
    "out.push('defer1');\nwindow.deferSawEnd = "
    "!!document.getElementById('end');")


class Handler(BaseHTTPRequestHandler):
    def log_message(self, *a):
        pass

    def do_GET(self):
        path = self.path.split("?")[0]
        if path == "/":
            body, ctype = PAGE.encode(), "text/html; charset=utf-8"
        elif path in FILES:
            body, ctype = FILES[path].encode(), "text/javascript"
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
    port = int(sys.argv[1]) if len(sys.argv) > 1 else 8830
    ThreadingHTTPServer(("127.0.0.1", port), Handler).serve_forever()
