#!/usr/bin/env python3
"""Transfers keep moving while a long script holds what they bring (VitaSurf).

    python3 -I tests/fetch/held-limit-server.py [port]

Load http://127.0.0.1:PORT/?MODE and read the console, for each MODE:
timer, job (a promise job a timer queues), fetch (a fetch()'s answer)
and xhr (an XMLHttpRequest's load). The page asks for six files of 2 MB,
which take the six connections a host has, and then six small ones,
which wait for a slot; then the loop of four seconds runs, entered as
the mode says (fetch and xhr ask for /tick first, answered after
300 ms). The large files arrive during the loop, so they can only come
through the pump that lets transfers read their sockets while script
runs, and the small ones can only be asked for once a large one has
ended there and given up its slot.

NetSurf held at most 2 MB of what came in while script ran, and a pump
at that limit did nothing, so nothing ended and the small requests
reached the server only after the loop: Twitch's fetches waited up to
6.5 s for slots that were free in build 899's log. A fetch's or an
XHR's answer was then handed to the page from inside curl's poll, where
the pump does nothing, so the same 8.1 s of promise jobs after Twitch's
fetch callback held every transfer still again in build 901's log.
Each line must say PASS; Chrome, whose network does not wait for script, asks for the
small files during the loop too.
"""
import sys
import threading
import time
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer

ARRIVED = {}
LOCK = threading.Lock()
BIG = 2 * 1024 * 1024

PAGE = '''<!DOCTYPE html><html><head><meta charset="utf-8">
<title>Held transfers</title></head><body><p>held transfers</p>
<script>
function check(what, ok, detail) {
  console.log('held-limit: ' + (ok ? 'PASS ' : 'FAIL ') + what +
    (detail ? ' (' + detail + ')' : ''));
}
var sizes = [], loop0 = 0, loop1 = 0;
var all = [];
var mode = location.search.slice(1) || 'timer';
function busy() {
  loop0 = Date.now();
  while (Date.now() - loop0 < 4000) { }
  loop1 = Date.now();
}
// asked for first, so that it has a slot before the large files
if (mode === 'fetch') {
  fetch('/tick').then(function (r) { return r.text(); }).then(busy);
} else if (mode === 'xhr') {
  var xx = new XMLHttpRequest();
  xx.open('GET', '/tick');
  xx.onload = busy;
  xx.send();
}
for (var i = 0; i < 6; i++) {
  all.push(fetch('/big?' + i).then(function (r) { return r.arrayBuffer(); })
    .then(function (b) { sizes.push(b.byteLength); }));
}
for (var j = 0; j < 6; j++) {
  all.push(fetch('/small?' + j).then(function (r) { return r.text(); }));
}
if (mode === 'timer') {
  setTimeout(busy, 300);
} else if (mode === 'job') {
  setTimeout(function () { Promise.resolve().then(busy); }, 300);
}
Promise.all(all).then(function () {
  return fetch('/arrived?' + Date.now());
}).then(function (r) { return r.json(); }).then(function (a) {
  var during = 0, i;
  for (i = 0; i < 6; i++) {
    var t = a['/small?' + i];
    if (t >= loop0 && t < loop1) during++;
  }
  check('the large files came whole',
    sizes.length === 6 && sizes.every(function (n) { return n === %d; }),
    sizes.join(' '));
  check('the loop ran', loop1 - loop0 >= 4000, (loop1 - loop0) + ' ms');
  check('the small files were asked for during the loop', during === 6,
    during + ' of 6');
  console.log('held-limit: done');
});
</script>
</body></html>
''' % BIG


class Handler(BaseHTTPRequestHandler):
    protocol_version = 'HTTP/1.1'

    def log_message(self, *args):
        pass

    def send(self, body, ctype):
        self.send_response(200)
        self.send_header('Content-Type', ctype)
        self.send_header('Content-Length', str(len(body)))
        self.send_header('Cache-Control', 'no-store')
        self.end_headers()
        self.wfile.write(body)

    def do_GET(self):
        path = self.path.split('?')[0]
        now = int(time.time() * 1000)
        if path == '/':
            with LOCK:
                ARRIVED.clear()
            self.send(PAGE.encode(), 'text/html; charset=utf-8')
        elif path == '/big':
            # arrives once the loop has begun
            time.sleep(0.8)
            self.send(b'x' * BIG, 'application/octet-stream')
        elif path == '/small':
            with LOCK:
                ARRIVED[self.path] = now
            self.send(b'small', 'text/plain')
        elif path == '/tick':
            time.sleep(0.3)
            self.send(b'tick', 'text/plain')
        elif path == '/arrived':
            with LOCK:
                body = repr(ARRIVED).replace("'", '"').encode()
            self.send(body, 'application/json')
        else:
            self.send_response(404)
            self.send_header('Content-Length', '0')
            self.end_headers()


def main():
    port = int(sys.argv[1]) if len(sys.argv) > 1 else 8094
    ThreadingHTTPServer(('127.0.0.1', port), Handler).serve_forever()


if __name__ == '__main__':
    main()
