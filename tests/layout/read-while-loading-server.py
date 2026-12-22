#!/usr/bin/env python3
r"""A geometry read while the page is still fetching (VitaSurf).

    python3 -I tests/layout/read-while-loading-server.py 8014

/ has an image that takes four seconds to come. Half a second after
DOMContentLoaded, with the boxes built and the image still out, a script
fills a scroll box with forty rows, reads its scrollHeight and scrolls it
to the end, as Audiobookshelf's log view does. The read waited for the
page to finish loading and answered from the last layout, the empty box,
so it stayed at the top. Expected: every line PASS, as Chrome gives.
"""
import http.server, socketserver, sys, time, base64

PORT = int(sys.argv[1]) if len(sys.argv) > 1 else 8014
PNG = base64.b64decode(
    'iVBORw0KGgoAAAANSUhEUgAAAAEAAAABCAYAAAAfFcSJAAAADUlEQVR42mNk+M9QDwADhgGAWjR9awAAAABJRU5ErkJggg==')
PAGE = b'''<!DOCTYPE html><meta charset="utf-8"><title>read while loading</title>
<style>body{margin:0} #box{height:100px;overflow-y:auto} #box p{margin:0;height:20px;line-height:20px}</style>
<div id=box></div><img src="/slow.png" width=10 height=10>
<script>
function t(label, got, want) {
  console.log('read-while-loading: ' + label + (got === want ? ' PASS' : ' FAIL ' + got + ' want ' + want));
}
document.addEventListener('DOMContentLoaded', function () {
  setTimeout(function () {
    var box = document.getElementById('box'), html = '';
    for (var i = 0; i < 40; i++) html += '<p>row ' + i + '</p>';
    box.innerHTML = html;
    t('the image is still out', document.querySelector('img').complete, false);
    t('scrollHeight', box.scrollHeight, 800);
    box.scrollTop = box.scrollHeight - box.clientHeight;
    t('scrolled to the end', box.scrollTop, 700);
    console.log('read-while-loading: done');
  }, 500);
});
</script>'''


class H(http.server.BaseHTTPRequestHandler):
    protocol_version = 'HTTP/1.1'

    def log_message(self, *a):
        pass

    def do_GET(self):
        if self.path.startswith('/slow'):
            time.sleep(4)
            body, ctype = PNG, 'image/png'
        else:
            body, ctype = PAGE, 'text/html; charset=utf-8'
        self.send_response(200)
        self.send_header('Content-Type', ctype)
        self.send_header('Content-Length', str(len(body)))
        self.send_header('Cache-Control', 'no-store')
        self.end_headers()
        self.wfile.write(body)


class S(socketserver.ThreadingMixIn, http.server.HTTPServer):
    daemon_threads = True
    allow_reuse_address = True


S(('127.0.0.1', PORT), H).serve_forever()
