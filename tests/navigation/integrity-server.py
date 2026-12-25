#!/usr/bin/env python3
"""
Pages whose scripts, sheets and fetches have an integrity (VitaSurf), for
integrity-test.sh: python3 integrity-server.py PORT. The one page prints on
the console what came of each. Expected: Chrome's answers.
"""
import base64
import hashlib
import http.server
import json
import sys

PORT = int(sys.argv[1])
JS, CSS = 'ran(document.currentScript.id);', 'x-%s{width:7px}'


def h(bits, text):
    return 'sha%d-%s' % (bits, base64.b64encode(
        hashlib.new('sha%d' % bits, text.encode()).digest()).decode())


OK, BAD = h(256, JS), h(256, 'another')
THERE = 'http://localhost:%d' % PORT
# name, integrity, other attributes, origin
SCRIPTS = [
    ('none', '', '', ''),
    ('right', OK, '', ''),
    ('wrong', BAD, '', ''),
    ('right 384', h(384, JS), '', ''),
    ('right 512', h(512, JS), '', ''),
    ('one of two', BAD + ' ' + OK, '', ''),
    ('the stronger wrong', OK + ' ' + h(512, 'x'), '', ''),
    ('the stronger right', BAD + ' ' + h(512, JS), '', ''),
    ('not a hash', 'md5-abcd what', '', ''),
    ('options', OK + '?what', '', ''),
    ('wrong, async', BAD, 'async', ''),
    ('wrong, defer', BAD, 'defer', ''),
    ('right, defer', OK, 'defer', ''),
    ('wrong, module', h(256, 'm'), 'type=module', ''),
    ('there, none', '', '', THERE),
    ('there, right', OK, '', THERE),
    ('there, right, crossorigin', OK, 'crossorigin', THERE),
    ('there, wrong, crossorigin', BAD, 'crossorigin', THERE),
]


def page():
    out = ['<!doctype html><meta charset=utf-8><title>Integrity</title><script>'
           'var R={};function ran(n){R[n]="ran";}'
           'function no(e){R[e.id||e.title]="error";}</script><body>']
    for name, sri, rest, origin in SCRIPTS:
        out.append('<script id="%s" integrity="%s" %s src="%s/a.js" onerror="no(this)"></script>'
                   % (name, sri, rest, origin))
    for name, sri in ('right', h(256, CSS % 'right')), ('wrong', BAD):
        out.append('<link rel=stylesheet title="" id="sheet %s" integrity="%s" href="/%s.css" '
                   'onload="R[this.id]=\'loaded\'" onerror="no(this)"><x-%s id="x-%s" '
                   'style="display:block"></x-%s>' % (name, sri, name, name, name, name))
    out.append('''<script>
function sum(){['right','wrong'].forEach(function(n){R['width, '+n]=getComputedStyle(document.getElementById('x-'+n)).width=='7px';});
 for(var k in R)console.log('integrity: '+k+': '+R[k]);console.log('integrity: done');}
onload=function(){
 var s=document.createElement('script');s.id='put in';s.integrity=%s;s.src='/a.js';s.onerror=function(){no(s);};document.body.appendChild(s);
 function f(n,u,o){return fetch(u,o).then(function(r){return r.text();}).then(function(t){R['fetch '+n]=t.length;},function(e){R['fetch '+n]=e.name;});}
 Promise.all([f('right','/a.js',{integrity:%s}),f('wrong','/a.js',{integrity:%s}),
  f('a Request',new Request('/a.js',{integrity:%s}))]).then(function(){setTimeout(sum,500);});};
</script>''' % (json.dumps(BAD), json.dumps(OK), json.dumps(BAD), json.dumps(BAD)))
    return '\n'.join(out)


class Handler(http.server.BaseHTTPRequestHandler):
    protocol_version = 'HTTP/1.1'

    def log_message(self, *a):
        pass

    def do_GET(self):
        path = self.path
        if path == '/':
            kind, body = 'text/html', page()
        elif path.endswith('.css'):
            kind, body = 'text/css', CSS % path[1:-4]
        else:
            kind, body = 'text/javascript', JS
        body = body.encode()
        self.send_response(200)
        self.send_header('Content-Type', kind)
        self.send_header('Content-Length', str(len(body)))
        self.send_header('Access-Control-Allow-Origin', '*')
        self.end_headers()
        self.wfile.write(body)


http.server.ThreadingHTTPServer(('127.0.0.1', PORT), Handler).serve_forever()
