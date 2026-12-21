#!/usr/bin/env python3
"""Modules compiled on the compile threads (VitaSurf).

    python3 -I tests/fetch/precompiled-modules-server.py [port]

Load http://127.0.0.1:PORT/ and read the console. A compile thread takes
every script fetch that ends with a 2xx answer, and one that will not
compile as a classic script is compiled as a module, its imports left
for the page to load as it reads the bytecode back (precompile.c,
precompiled_module in qjs.c). The page preloads two modules of some
30 KB, the second importing the first; runs a module script that imports
the second, one whose own element names the second, a module with
neither import nor export (compiled on the thread as a classic script,
which a module must not take), one that will not compile at all, and,
after a second, a module that imports one still arriving. The second
module holds a string that reads as an import, from "react-router", in
text, and the first a template that writes an import statement, as
Medium's router does (`import * as x from "${m}";`), which reading the
text for imports takes for an import of ${m} that no fetch can give, so
that no module importing it was taken from the threads; a graph is walked
by what the thread's compile found each module imports
(precompile_module_imports). The log says
"qjs: module N KB compiled by compile thread" for those taken. Each line
must say PASS; the answers are Chrome's.
"""
import sys
import time
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer

PAD_F = "\n".join("export function f%d(x){return x*%d+%d;}" % (i, i, i)
                  for i in range(700))
PAD_G = PAD_F.replace("export function f", "export function g")
PAD_H = "\n".join("function h%d(x){return x+%d;}" % (i, i)
                  for i in range(900))

FILES = {
    "/m1.js": "export const base = 41;\n" +
              "export const gen = (m) => `import * as x from \"${m}\";`;\n" +
              PAD_F +
              "\nexport function hello(){return 'm1:' + (base + 1);}\n",
    "/m2.js": "import {hello, base} from './m1.js';\n" + PAD_G +
              "\nexport function hi(){return hello() + ' m2:' + base;}\n" +
              "globalThis.m2runs = (globalThis.m2runs || 0) + 1;\n" +
              "globalThis.m2text = 'use it from \"react-router\" instead';\n",
    "/plain.js": PAD_H + "\nglobalThis.plainThis = (this === undefined);\n",
    "/bad.js": "import {hello} from './m1.js';\n" + PAD_H +
               "\nexport const y = ;\n",
    "/late.js": "import {hi} from './slow.js';\n" + PAD_G +
                "\nglobalThis.lateAnswer = hi();\n",
    "/slow.js": "import {hi as h} from './m2.js';\n" + PAD_F +
                "\nexport function hi(){return 'slow ' + h();}\n",
}

PAGE = '''<!DOCTYPE html><html><head><meta charset="utf-8">
<title>Precompiled modules</title>
<link rel="modulepreload" href="/m1.js">
<link rel="modulepreload" href="/m2.js">
<script>
var out = [], errors = [];
window.addEventListener('error', function (e) { errors.push(e.message); });
function ok(name, got, want) {
  var same = got === want;
  out.push((same ? 'PASS ' : 'FAIL ') + name +
           (same ? '' : ': got ' + got + ', want ' + want));
}
</script>
</head><body><p>modules</p>
<script type="module">
import {hi, g3} from '/m2.js';
import {f5} from '/m1.js';
window.first = hi() + ' ' + g3(2) + ' ' + f5(2);
</script>
<script type="module" src="/m2.js"></script>
<script type="module" src="/plain.js"></script>
<script type="module" src="/bad.js"></script>
<script>
setTimeout(function () {
  var s = document.createElement('script');
  s.type = 'module';
  s.src = '/late.js';
  document.body.appendChild(s);
}, 1000);
setTimeout(function () {
  ok('a module script importing a preloaded module', window.first,
     'm1:42 m2:41 9 15');
  ok('a module runs once however it is reached', window.m2runs, 1);
  ok('a module without imports or exports runs as a module',
     window.plainThis, true);
  ok('its declarations stay in its scope', typeof window.h1, 'undefined');
  ok('one that does not compile reports an error, once', errors.length, 1);
  ok('an import still arriving is waited for', window.lateAnswer,
     'slow m1:42 m2:41');
  for (var i = 0; i < out.length; i++)
    console.log('precompiled-modules: ' + out[i]);
}, 4000);
</script>
</body></html>
'''


class Handler(BaseHTTPRequestHandler):
    def do_GET(self):
        path = self.path.split("?")[0]
        if path == "/":
            body = PAGE.encode()
            ctype = "text/html; charset=utf-8"
        elif path in FILES:
            if path == "/slow.js":
                time.sleep(1.5)
            body = FILES[path].encode()
            ctype = "text/javascript"
        else:
            self.send_error(404)
            return
        self.send_response(200)
        self.send_header("Content-Type", ctype)
        self.send_header("Content-Length", str(len(body)))
        self.send_header("Cache-Control", "no-store")
        self.end_headers()
        self.wfile.write(body)

    def log_message(self, *args):
        pass


if __name__ == "__main__":
    port = int(sys.argv[1]) if len(sys.argv) > 1 else 8940
    ThreadingHTTPServer(("127.0.0.1", port), Handler).serve_forever()
