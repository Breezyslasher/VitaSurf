#!/usr/bin/env python3
r"""A page whose https: requests meet a server that breaks off the TLS
handshake (see tls-failure-test.sh).

    python3 -I tls-failure-server.py PORT

serves the page on PORT and answers a connection on PORT + 1 with bytes that
are no TLS record, then closes it.
"""
import socket, sys, threading
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer

PORT = int(sys.argv[1])

PAGE = b"""<!DOCTYPE html><meta charset="utf-8"><title>TLS failure</title>
<body><script>
var at = 'https://127.0.0.1:%d/';
fetch(at + 'fetch').then(function(){ console.log('tls: fetch: answered'); },
  function(e){ console.log('tls: fetch: ' + e.name); });
var x = new XMLHttpRequest();
x.onerror = function(){
  console.log('tls: request: error, state ' + x.readyState + ', status ' + x.status);
};
x.onloadend = function(){ console.log('tls: request: ended'); };
x.open('GET', at + 'request');
x.send();
var i = new Image();
i.onerror = function(){ console.log('tls: image: error'); };
i.src = at + 'image.png';
var s = document.createElement('script');
s.onerror = function(){ console.log('tls: script: error'); };
s.src = at + 'script.js';
document.body.appendChild(s);
var v = document.createElement('video');
v.onerror = function(){ console.log('tls: video: error ' + v.error.code); };
v.src = at + 'video.mp4';
</script>
""" % (PORT + 1)


class Page(BaseHTTPRequestHandler):
    def do_GET(self):
        self.send_response(200)
        self.send_header('Content-Type', 'text/html')
        self.send_header('Content-Length', str(len(PAGE)))
        self.end_headers()
        self.wfile.write(PAGE)


def broken():
    s = socket.create_server(('127.0.0.1', PORT + 1))
    while True:
        c, _ = s.accept()
        try:
            c.recv(4096)
            c.sendall(b'this is no TLS record\r\n')
        except OSError:
            pass
        c.close()


threading.Thread(target=broken, daemon=True).start()
ThreadingHTTPServer(('127.0.0.1', PORT), Page).serve_forever()
