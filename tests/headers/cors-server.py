#!/usr/bin/env python3
"""How what a page names is asked for: Sec-Fetch-Mode, Origin and cookies.

    python3 tests/headers/cors-server.py 8003

then load http://localhost:8003/, which sets a cookie and names files of its
own and, on the port after it, of another origin of the same site, whose
cookies are the same. The server prints a PASS or FAIL line for each of the
cases below as the page asks for /done, and DONE after them; the values are
Chrome's.
"""
import http.server, sys, threading

PORT = int(sys.argv[1]) if len(sys.argv) > 1 else 8003
OWN = "http://localhost:%d" % PORT
OTHER = "http://localhost:%d" % (PORT + 1)
# the path: mode, whether it says its origin, Cache-Control, Pragma; the
# cookie goes with every one but NO_COOKIE's
WANT = {
    "/plain.js": ("no-cors", False, None, None),
    "/cross.js": ("cors", True, None, None),
    "/module.js": ("cors", True, None, None),
    "/dep.js": ("cors", True, None, None),
    "/plain.css": ("no-cors", False, None, None),
    "/cross.css": ("cors", True, None, None),
    "/plain.png": ("no-cors", False, None, None),
    "/cross.png": ("cors", True, None, None),
    "/font.woff2": ("cors", True, None, None),
    "/other-plain.js": ("no-cors", False, None, None),
    "/other-cross.js": ("cors", True, None, None),
    "/other-with.js": ("cors", True, None, None),
    "/other-module.js": ("cors", True, None, None),
    "/any": ("cors", False, None, None),
    "/no-store": ("cors", False, "no-cache", "no-cache"),
    "/reload": ("cors", False, "no-cache", "no-cache"),
    "/no-cache": ("cors", False, "max-age=0", None),
    "/own": ("cors", False, "max-age=7", "no-cache"),
}
NO_COOKIE = ("/other-cross.js", "/other-module.js")
PAGE = ("""<!doctype html><title>cors</title>
<link rel=stylesheet href=/plain.css>
<link rel=stylesheet href=/cross.css crossorigin>
<script src=/plain.js></script><script src=/cross.js crossorigin></script>
<script type=module src=/module.js></script>
<script src=OTHER/other-plain.js></script>
<script src=OTHER/other-cross.js crossorigin></script>
<script src=OTHER/other-with.js crossorigin=use-credentials></script>
<script type=module src=OTHER/other-module.js></script>
<style>@font-face{font-family:F;src:url(/font.woff2)}p{font-family:F}</style>
<p>text<img src=/plain.png width=5 height=5>
<img src=/cross.png crossorigin width=5 height=5>
<script>
fetch('/any').then(() => fetch('/no-store', {cache: 'no-store'}))
 .then(() => fetch('/reload', {cache: 'reload'}))
 .then(() => fetch('/no-cache', {cache: 'no-cache'}))
 .then(() => fetch('/own', {cache: 'no-store',
  headers: {'Cache-Control': 'max-age=7'}}))
 .then(() => setTimeout(() => fetch('/done'), 1500));
</script>""").replace("OTHER", OTHER)
seen = {}


def check():
    for path, (mode, origin, control, pragma) in WANT.items():
        h = seen.get(path)
        got = h and (h.get("sec-fetch-mode"), h.get("origin"),
                     h.get("cache-control"), h.get("pragma"),
                     "a=1" in (h.get("cookie") or ""))
        want = (mode, OWN if origin else None, control, pragma,
                path not in NO_COOKIE)
        print("%s %s %s" % ("PASS" if got == want else "FAIL", path,
                            got), flush=True)
    print("DONE", flush=True)


class Handler(http.server.BaseHTTPRequestHandler):
    def log_message(self, *args):
        pass

    def do_GET(self):
        path, ctype, body = self.path, "text/plain", b""
        if path in WANT:
            seen[path] = self.headers
        if path == "/":
            ctype, body = "text/html", PAGE.encode()
        elif path == "/module.js":
            ctype, body = "text/javascript", b"import '/dep.js';"
        elif path.endswith(".js"):
            ctype = "text/javascript"
        elif path.endswith(".css"):
            ctype = "text/css"
        elif path == "/done":
            check()
        self.send_response(200)
        self.send_header("Content-Type", ctype)
        self.send_header("Content-Length", str(len(body)))
        self.send_header("Cache-Control", "no-store")
        self.send_header("Access-Control-Allow-Origin", OWN)
        self.send_header("Access-Control-Allow-Credentials", "true")
        if path == "/":
            self.send_header("Set-Cookie", "a=1")
        self.end_headers()
        self.wfile.write(body)


other = http.server.ThreadingHTTPServer(("127.0.0.1", PORT + 1), Handler)
threading.Thread(target=other.serve_forever, daemon=True).start()
http.server.ThreadingHTTPServer(("127.0.0.1", PORT), Handler).serve_forever()
