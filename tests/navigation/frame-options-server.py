#!/usr/bin/env python3
"""Who a page lets frame it (VitaSurf): python3 frame-options-server.py PORT

http://127.0.0.1:PORT/ frames a page of each origin (the other is
http://localhost:PORT) under each header below, and says which were shown.
Chrome prints the same; frame-options-test.sh holds the harness to it.
"""
import http.server
import json
import sys
import urllib.parse

PORT = int(sys.argv[1])
SAME, OTHER = 'http://127.0.0.1:%d' % PORT, 'http://localhost:%d' % PORT
X, C = 'X-Frame-Options', 'Content-Security-Policy'
CASES = [
    ('nothing said', OTHER, []),
    ('deny', SAME, [(X, 'DENY')]),
    ('deny, small', SAME, [(X, ' deny ')]),
    ('sameorigin, it is', SAME, [(X, 'SAMEORIGIN')]),
    ('sameorigin, it is not', OTHER, [(X, 'sameorigin')]),
    ('allow-from is no rule', OTHER, [(X, 'ALLOW-FROM http://a.b')]),
    ('a word of none', OTHER, [(X, 'maybe')]),
    ('two that agree', SAME, [(X, 'SAMEORIGIN, sameorigin')]),
    ('two that do not', SAME, [(X, 'SAMEORIGIN, allowall')]),
    ('two headers', SAME, [(X, 'SAMEORIGIN'), (X, 'DENY')]),
    ("policy 'none'", SAME, [(C, "frame-ancestors 'none'")]),
    ("policy of nothing", SAME, [(C, "frame-ancestors")]),
    ("policy 'self', it is", SAME, [(C, "img-src *; frame-ancestors 'self'")]),
    ("policy 'self', it is not", OTHER, [(C, "frame-ancestors 'self'")]),
    ('policy names it', OTHER, [(C, 'frame-ancestors https://x.y ' + SAME)]),
    ('policy names it with no scheme', OTHER, [(C, 'frame-ancestors 127.0.0.1:%d' % PORT)]),
    ('policy names it at any port', OTHER, [(C, 'frame-ancestors http://127.0.0.1:*')]),
    ('policy names another port', OTHER, [(C, 'frame-ancestors http://127.0.0.1:1')]),
    ('policy names it with no port', OTHER, [(C, 'frame-ancestors http://127.0.0.1')]),
    ('policy of a scheme', OTHER, [(C, 'Frame-Ancestors http:')]),
    ('policy of another scheme', OTHER, [(C, 'frame-ancestors https:')]),
    ('policy of anything', OTHER, [(C, 'frame-ancestors *')]),
    ('policy of another host', OTHER, [(C, 'frame-ancestors *.example.com')]),
    ('policy wins', OTHER, [(C, 'frame-ancestors *'), (X, 'DENY')]),
    ('policy of other things', SAME, [(C, "img-src 'self'"), (X, 'DENY')]),
    ('two policies', SAME, [(C, 'frame-ancestors *'), (C, "frame-ancestors 'none'")]),
    ('two in one', SAME, [(C, "frame-ancestors *, frame-ancestors 'none'")]),
    ('the first of a policy counts', SAME, [(C, "frame-ancestors *; frame-ancestors 'none'")]),
]
MAIN = """<!DOCTYPE html><title>frames</title><body><script>
var CASES=%s,shown={},left=0;
onmessage=function(e){shown[e.data]=true;};
CASES.forEach(function(c,i){
 var f=document.createElement('iframe');
 f.onload=function(){f.loaded=(f.loaded||0)+1;};
 f.style.cssText='width:100px;height:20px';
 f.src=c[1]+'/f?'+i;f.id='f'+i;document.body.appendChild(f);});
setTimeout(function(){
 CASES.forEach(function(c,i){
  console.log(c[0]+': '+(shown[i]?'shown':'refused')+(document.getElementById('f'+i).loaded?'':', no load event'));});
 console.log('deep: '+(shown.deep?'shown':'refused'));
 console.log('done');},%d);
</script><iframe src="%s/middle"></iframe>"""


class H(http.server.BaseHTTPRequestHandler):
    def do_GET(self):
        path, _, q = self.path.partition('?')
        extra = []
        if path == '/':
            body = MAIN % (json.dumps([[c[0], c[1]] for c in CASES]), 4000, OTHER)
        elif path == '/middle':
            # a page of this origin in one of another's in one of this
            body = '<iframe src="%s/deep"></iframe>' % SAME
        elif path == '/deep':
            body = '<script>top.postMessage("deep","*")</script>'
            extra = [(X, 'SAMEORIGIN')]
        else:
            body = '<script>parent.postMessage(%s,"*")</script>shown' % q
            extra = CASES[int(q)][2]
        self.send_response(200)
        self.send_header('Content-Type', 'text/html')
        self.send_header('Content-Length', str(len(body)))
        self.send_header('Cache-Control', 'no-store')
        for k, v in extra:
            self.send_header(k, v)
        self.end_headers()
        self.wfile.write(body.encode())

    def log_message(self, *a):
        pass


http.server.ThreadingHTTPServer(('', PORT), H).serve_forever()
