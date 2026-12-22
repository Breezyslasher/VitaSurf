#!/usr/bin/env python3
r"""The window's load waits for the document's images (html.c,
html_load_or_wait and html_load_task, VitaSurf).

    python3 -I tests/images/load-waits-server.py 8772

Then open http://127.0.0.1:8772/ . Every line should read PASS, as the
HTML standard has it, then "load-waits: done". The page has an image answered after a
second, a CSS background answered after a second and an async script
answered after a second, all of which the HTML standard has the
document's load wait for, and a lazy image far below the screen
answered after four seconds, which it does not wait for. The server
prints each path asked for, with the time. At the
window's load the slow image is in, laid out at its size, and its own
load was heard first; NetSurf had fired the window's load as soon as
the boxes were built, the image still 0 by 0.
"""
import struct, sys, time, zlib
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer

PORT = int(sys.argv[1]) if len(sys.argv) > 1 else 8772
T0 = time.time()


def png(w, h):
    raw = b''.join(b'\x00' + b'\x80\x40\x20' * w for _ in range(h))

    def chunk(kind, data):
        c = kind + data
        return (struct.pack('>I', len(data)) + c +
                struct.pack('>I', zlib.crc32(c) & 0xffffffff))
    return (b'\x89PNG\r\n\x1a\n' +
            chunk(b'IHDR', struct.pack('>IIBBBBB', w, h, 8, 2, 0, 0, 0)) +
            chunk(b'IDAT', zlib.compress(raw)) + chunk(b'IEND', b''))


PAGE = r'''<!DOCTYPE html><meta charset="utf-8"><title>load waits</title>
<style>body { margin: 0 } #bg { width: 10px; height: 10px; background: url(/slow-bg.png) }
#far { margin-top: 9000px }</style>
<body><p><img id=slow src="/slow.png"><span id=after>x</span></p>
<div id=bg></div>
<script>
var t0 = Date.now(), order = [];
function t(label, got, want) { console.log('load-waits: ' + label + (got === want ? ' PASS' : ' FAIL ' + got + ' want ' + want)); }
document.getElementById('slow').addEventListener('load', function () { order.push('img'); });
addEventListener('load', function () {
  order.push('window');
  var img = document.getElementById('slow'), took = Date.now() - t0;
  t('the image is complete', img.complete, true);
  t('its natural width', img.naturalWidth, 30);
  t('it is laid out at its size', img.offsetWidth + 'x' + img.offsetHeight, '30x20');
  t('what follows it moved along', document.getElementById('after').offsetLeft, 30);
  t('its own load came first', order.join(','), 'img,window');
  t('the async script ran first', window.asyncRan === true, true);
  t('the readyState', document.readyState, 'complete');
  t('waited for the slow fetches', took >= 900, true);
  t('did not wait for the lazy image', took < 3500, true);
  console.log('load-waits: took ' + took + ' ms');
  console.log('load-waits: done');
});
</script>
<script async src="/slow.js"></script>
<img id=far loading=lazy src="/lazy.png">
'''


class H(BaseHTTPRequestHandler):
    def log_message(self, *a):
        pass

    def do_GET(self):
        sys.stderr.write('%6.2f %s\n' % (time.time() - T0, self.path))
        if self.path == '/':
            body, ctype = PAGE.encode(), 'text/html'
        elif self.path == '/slow.png':
            time.sleep(1)
            body, ctype = png(30, 20), 'image/png'
        elif self.path == '/slow-bg.png':
            time.sleep(1)
            body, ctype = png(4, 4), 'image/png'
        elif self.path == '/slow.js':
            time.sleep(1)
            body, ctype = b'window.asyncRan = true;', 'text/javascript'
        elif self.path == '/lazy.png':
            time.sleep(4)
            body, ctype = png(4, 4), 'image/png'
        else:
            self.send_response(404)
            self.send_header('Content-Length', '0')
            self.end_headers()
            return
        self.send_response(200)
        self.send_header('Content-Type', ctype)
        self.send_header('Content-Length', str(len(body)))
        self.send_header('Cache-Control', 'no-store')
        self.end_headers()
        self.wfile.write(body)


ThreadingHTTPServer(('127.0.0.1', PORT), H).serve_forever()
