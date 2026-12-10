#!/usr/bin/env python3
r"""An <img>'s load and error events (object.c, html_object_img_event,
VitaSurf).

    python3 -I tests/images/img-events-server.py 8771

Then open http://127.0.0.1:8771/ . Every line should read PASS, as in
Chrome, then "img-events: done". The page has images parsed with an
onload attribute, made by script, one answered 404, one answered as
HTML, one whose src is changed after it loaded, and a change that has
the page's boxes built again after they loaded, which must not send load
a second time.
"""
import sys, time
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer

PORT = int(sys.argv[1]) if len(sys.argv) > 1 else 8771

GIF = (b'GIF89a\x01\x00\x01\x00\x80\x00\x00\x00\x00\x00\xff\xff\xff!'
       b'\xf9\x04\x01\x00\x00\x00\x00,\x00\x00\x00\x00\x01\x00\x01\x00'
       b'\x00\x02\x02D\x01\x00;')

PAGE = r'''<!DOCTYPE html><meta charset="utf-8"><title>img events</title>
<style>body { margin: 0 } .big { font-size: 30px } img { width: 4px; height: 4px }</style>
<body><div id=wrap>
<img id=parsed src="/g/parsed" onload="seen.push('parsed:' + event.type + ':' + (this === event.target))">
</div><script>
var seen = [], bubbled = 0, captured = 0;
document.body.addEventListener('load', function () { bubbled++; });
document.addEventListener('load', function (e) { if (e.target.tagName === 'IMG') captured++; }, true);
function t(label, got, want) { console.log('img-events: ' + label + (got === want ? ' PASS' : ' FAIL ' + got + ' want ' + want)); }
function make(id, src) {
  var i = document.createElement('img'); i.id = id;
  i.addEventListener('load', function (e) { seen.push(id + ':load:' + e.isTrusted + ':' + e.bubbles + ':' + e.cancelable); });
  i.addEventListener('error', function (e) { seen.push(id + ':error:' + e.isTrusted); });
  i.src = src; document.getElementById('wrap').appendChild(i); return i;
}
var made = make('made', '/g/made'), missing = make('missing', '/404'), html = make('html', '/html');
var swap = make('swap', '/g/swap1');
function when(test, then) { var start = Date.now();
  (function poll() { if (test() || Date.now() - start > 8000) then(); else setTimeout(poll, 100); })(); }
function heard(p) { return seen.some(function (s) { return s.indexOf(p) === 0; }); }
addEventListener('load', function () { when(function () {
  return heard('parsed:') && heard('made:') && heard('missing:') && heard('html:') && heard('swap:'); }, function () {
  t('a parsed image with onload', seen.indexOf('parsed:load:true') >= 0, true);
  t('an image made by script', seen.indexOf('made:load:true:false:false') >= 0, true);
  t('a 404 sends error', seen.indexOf('missing:error:true') >= 0, true);
  t('an answer that is no image sends error', seen.indexOf('html:error:true') >= 0, true);
  t('load does not bubble', bubbled, 0);
  t('a capturing listener hears each', captured >= 3, true);
  var before = seen.length;
  swap.src = '/g/swap2';
  document.getElementById('wrap').className = 'big';
  document.body.appendChild(document.createElement('table'));
  when(function () { return seen.slice(before).some(function (s) { return s.indexOf('swap:') === 0; }); }, function () { setTimeout(function () {
    var after = seen.slice(before);
    t('a new src sends load again', after.indexOf('swap:load:true:false:false') >= 0, true);
    t('boxes built again send no second load', after.filter(function (s) { return s.indexOf('made:') === 0 || s.indexOf('parsed:') === 0; }).length, 0);
    t('each image heard of once', seen.filter(function (s) { return s.indexOf('missing:') === 0; }).length, 1);
    console.log('img-events: done');
  }, 1000); });
}); });
</script>'''


class H(BaseHTTPRequestHandler):
    def log_message(self, *a):
        pass

    def do_GET(self):
        if self.path == '/':
            body, ctype, code = PAGE.encode(), 'text/html', 200
        elif self.path.startswith('/g/'):
            time.sleep(0.05)
            body, ctype, code = GIF, 'image/gif', 200
        elif self.path == '/html':
            body, ctype, code = b'<p>not a picture', 'text/html', 200
        else:
            body, ctype, code = b'missing', 'text/plain', 404
        self.send_response(code)
        self.send_header('Content-Type', ctype)
        self.send_header('Content-Length', str(len(body)))
        self.send_header('Cache-Control', 'no-store')
        self.end_headers()
        self.wfile.write(body)


ThreadingHTTPServer(('127.0.0.1', PORT), H).serve_forever()
