#!/usr/bin/env python3
"""Pictures whose address answers once, for once-test.sh: a second request is
refused, as a one-time token's is. The page puts them in with script, hidden and
shown, while it is parsed and after."""
import collections, http.server, socketserver, sys, threading, time, zlib, struct

asked = collections.Counter()
lock = threading.Lock()


def png():
    def chunk(t, d):
        return struct.pack(">I", len(d)) + t + d + struct.pack(">I", zlib.crc32(t + d))
    return (b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">IIBBBBB", 2, 3, 8, 2, 0, 0, 0)) +
            chunk(b"IDAT", zlib.compress((b"\0" + b"\xff\0\0" * 2) * 3)) + chunk(b"IEND", b""))


PAGE = b"""<!DOCTYPE html><meta charset=utf-8><title>once</title>
<div id=h style="display:none"></div><div id=s></div><script>
var left = 0;
function put(name, where, wait, css){
 left++;
 setTimeout(function(){
  var i = document.createElement('img');
  function end(e){
   console.log('ONCE ' + name + ': ' + e.type + ' ' + i.naturalWidth + 'x' + i.naturalHeight);
   if (--left === 0) fetch('/count').then(function(r){ return r.text(); }).then(function(t){ console.log('ONCE asked: ' + t); });
  }
  i.onload = i.onerror = end;
  if (css) i.style.cssText = css;
  i.src = '/' + name;
  where.appendChild(i);
 }, wait);
}
function now(name, where, css){
 var i = document.createElement('img');
 left++;
 i.onload = i.onerror = function(e){ console.log('ONCE ' + name + ': ' + e.type + ' ' + i.naturalWidth + 'x' + i.naturalHeight); left--; };
 if (css) i.style.cssText = css;
 i.src = '/' + name;
 where.appendChild(i);
}
now('parse-hidden', h); now('parse-none', s, 'display:none'); now('parse-shown', s); now('parse-slow', h);
/* boxes made for this, and made again for the page */
document.body.offsetWidth;
addEventListener('load', function(){ console.log('ONCE load'); });
put('later-hidden', h, 1500); put('later-none', s, 1600, 'display:none'); put('later-shown', s, 1700); put('later-slow', h, 1800);
</script><p>text<script src="/js"></script><p>more"""


class H(http.server.BaseHTTPRequestHandler):
    protocol_version = "HTTP/1.1"

    def do_GET(self):
        name = self.path[1:]
        kind, code = "text/html", 200
        if name == "":
            body = PAGE
        elif name == "count":
            with lock:
                body = " ".join("%s=%d" % kv for kv in sorted(asked.items())).encode()
        elif "-" in name:
            with lock:
                asked[name] += 1
                first = asked[name] == 1
            if name.endswith("slow"):
                time.sleep(0.8)
            kind, code, body = ("image/png", 200, png()) if first else ("text/plain", 403, b"once")
        elif name == "js":
            time.sleep(0.4)
            kind, body = "text/javascript", b"document.body.offsetWidth; now('mid-hidden', h); now('mid-slow', h); document.body.offsetHeight"
        else:
            code, body = 404, b""
        self.send_response(code)
        self.send_header("Content-Type", kind)
        self.send_header("Cache-Control", "no-store")
        self.send_header("Content-Length", str(len(body)))
        self.end_headers()
        try:
            self.wfile.write(body)
        except ConnectionError:
            pass

    def log_message(self, *a):
        pass


class S(socketserver.ThreadingMixIn, http.server.HTTPServer):
    daemon_threads = True


S(("127.0.0.1", int(sys.argv[1])), H).serve_forever()
