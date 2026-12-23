#!/usr/bin/env python3
"""The page of private-test.sh: it says what it finds kept for it, keeps
something of its own, and counts its timer's runs. /late answers after three
seconds with a cookie, by when the session that asked is over."""
import http.server, socketserver, sys, time

PAGE = b"""<!DOCTYPE html><title>private</title><script>
document.write('<link rel=stylesheet href="/kept-' + location.search.slice(1) + '">');
</script><script>
var me = location.search.slice(1), ticks = 0;
setInterval(function(){ ticks++; }, 50);
function idb(value, done){
 var r = indexedDB.open('p', 1);
 r.onupgradeneeded = function(){ r.result.createObjectStore('s'); };
 r.onsuccess = function(){
  var s = r.result.transaction('s', 'readwrite').objectStore('s'), g = s.get('k');
  g.onsuccess = function(){ if (value) s.put(value, 'k'); done(g.result); };
 };
}
function say(what){
 idb(null, function(v){
  console.log('PV ' + me + ' ' + what + ': ' + [document.cookie.split('; ').sort().join('+'),
   localStorage.k, sessionStorage.k, v].join(','));
 });
}
idb(null, function(v){
 console.log('PV ' + me + ' found: ' + [document.cookie.split('; ').sort().join('+'), localStorage.k, sessionStorage.k, v].join(','));
 if (me === 'look') return;
 document.cookie = 'c=' + me + '; max-age=600'; localStorage.k = me; sessionStorage.k = me;
 idb(me, function(){ if (me === 'private') fetch('/late'); });
});
</script>"""


class H(http.server.BaseHTTPRequestHandler):
    protocol_version = "HTTP/1.1"

    def do_GET(self):
        late = self.path == "/late"
        if late:
            time.sleep(3)
        body = b"late" if late else PAGE
        if self.path.startswith("/kept-"):
            # one the disc cache takes
            body = b"/* kept for a year */" * 200
            self.send_response(200)
            self.send_header("Content-Type", "text/css")
            self.send_header("Cache-Control", "max-age=31536000")
            self.send_header("Content-Length", str(len(body)))
            self.end_headers()
            self.wfile.write(body)
            return
        if self.path == "/favicon.ico":
            self.send_error(404)
            return
        self.send_response(200)
        self.send_header("Content-Type", "text/plain" if late else "text/html")
        self.send_header("Set-Cookie", "late=1; Max-Age=600" if late else
                         "s=%s; Max-Age=600" % (self.path.split("?")[-1] or "x"))
        self.send_header("Content-Length", str(len(body)))
        self.end_headers()
        self.wfile.write(body)

    def log_message(self, *a):
        pass


class S(socketserver.ThreadingMixIn, http.server.HTTPServer):
    daemon_threads = True


S(("127.0.0.1", int(sys.argv[1])), H).serve_forever()
