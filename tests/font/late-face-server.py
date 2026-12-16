#!/usr/bin/env python3
r"""Text laid out before its web font arrives (VitaSurf).

    python3 -I tests/font/late-face-server.py 8013

/ sets two runs of text in a family whose face is answered a second and
a half after it is asked for, after the page has been laid out in the
fallback: a 16 pixel word, and an icon's name in a column flex item, as
Audiobookshelf's side rail has them. tests/font/late-face-test.sh runs it
with the harness, MONKEY_WEBFONTS=1 making it take the face and measure
text in that family at half the fallback's width. Each run must take its
new width once the face is in: the text had kept the width it was first
measured at, so an icon font's ligature was measured as its name in the
fallback, and drawn at the start of a box wider than its rail.
"""
import http.server, socketserver, sys, time

PORT = int(sys.argv[1]) if len(sys.argv) > 1 else 8013
FACE = b'\0' * 20000
PAGE = b'''<!DOCTYPE html><meta charset="utf-8"><title>late face</title>
<style>@font-face{font-family:LateIcon;src:url(/late.woff2) format("woff2")}
body{margin:0} .rail{width:80px;overflow:hidden}
a{display:flex;flex-direction:column;align-items:center;width:80px}
.icon{font:24px/24px LateIcon,sans-serif}
.word{font:16px/20px LateIcon,sans-serif}</style>
<div class=rail><a><span class=icon id=i>view_column</span><span>Series</span></a></div>
<p><span class=word id=w>abcdefgh</span></p>
<script>
function box(id) { return document.getElementById(id).getBoundingClientRect(); }
function t(label, got, want) {
  console.log('late-face: ' + label + (got === want ? ' PASS' : ' FAIL ' + got + ' want ' + want));
}
setTimeout(function () {
  t('the word in the fallback', box('w').width, 96);
}, 300);
setTimeout(function () {
  t('the word in the face', box('w').width, 48);
  t('the icon in the face', box('i').width, 99);
  t('the icon centred in its rail', box('i').left, -9);
  console.log('late-face: done');
}, 4000);
</script>'''


class H(http.server.BaseHTTPRequestHandler):
    protocol_version = 'HTTP/1.1'

    def log_message(self, *a):
        pass

    def do_GET(self):
        if self.path.startswith('/late'):
            time.sleep(1.5)
            body, ctype = FACE, 'font/woff2'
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
