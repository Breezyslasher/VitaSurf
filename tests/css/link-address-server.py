#!/usr/bin/env python3
# A page that gives a LINK other addresses, for link-address-test.sh. Usage:
# link-address-server.py port
import http.server
import sys
import time

SHEETS = {
    '/a.css': '.t{color:rgb(1,0,0)}',
    '/b.css': '.t{color:rgb(2,0,0)}',
    '/slow.css': '.t{color:rgb(3,0,0)}',
}

PAGE = '''<!doctype html><link rel=stylesheet href=/a.css id=L><div class=t id=t>t</div>
<script>
var T=document.getElementById('t'),L=document.getElementById('L'),O=[];
function q(s){console.log('href: '+s+' '+getComputedStyle(T).color+' sheet '+(L.sheet?L.sheet.cssRules.length+L.sheet.href.replace(/.*\\//,'/'):'null')+' n '+document.styleSheets.length)}
function w(ms){return new Promise(function(r){setTimeout(r,ms)})}
function ev(e,n){return new Promise(function(r){var d=0;e.onload=function(){d=1;q(n+' load');r()};e.onerror=function(){d=1;q(n+' error');r()};setTimeout(function(){if(!d){q(n+' no event');r()}},1500)})}
addEventListener('load',async function(){
q('first');var p=ev(L,'b');L.href='/b.css';q('b set');await p;
p=ev(L,'slow');L.setAttribute('href','/slow.css');q('slow set');await w(200);q('slow waits');await p;
p=ev(L,'same');L.href='/slow.css';q('same set');await p;
p=ev(L,'gone');L.href='/gone.css';await w(5);await p;
p=ev(L,'a');L.href='/a.css';await p;
p=ev(L,'twice');L.href='/slow.css';L.href='/b.css';await p;await w(800);q('twice after');
L.removeAttribute('href');q('no href');await w(100);q('no href later');
p=ev(L,'back');L.href='/a.css';await p;
L.rel='x';q('rel x');await w(50);q('rel x later');p=ev(L,'rel');L.rel='stylesheet';await p;
var N=document.createElement('link');L=N;document.head.appendChild(N);p=ev(N,'late');N.rel='stylesheet';await w(20);N.href='/b.css';await p;
L=document.createElement('link');L.rel='stylesheet';document.head.appendChild(L);p=ev(L,'late2');L.setAttribute('href','/slow.css');await p;
L=document.createElement('link');L.href='/a.css';document.head.appendChild(L);p=ev(L,'late3');L.rel='stylesheet';await p;
L.remove();q('removed');p=ev(L,'again');document.head.appendChild(L);await p;
console.log('href: done');
});
</script>
'''


class Handler(http.server.BaseHTTPRequestHandler):
    def do_GET(self):
        code, kind = 200, 'text/css'
        if self.path == '/':
            kind, body = 'text/html', PAGE
        elif self.path in SHEETS:
            body = SHEETS[self.path]
        else:
            code, kind, body = 404, 'text/html', 'no'
        if self.path == '/slow.css':
            time.sleep(0.6)
        self.send_response(code)
        self.send_header('Content-Type', kind)
        self.send_header('Content-Length', str(len(body)))
        self.end_headers()
        self.wfile.write(body.encode())

    def log_message(self, *args):
        pass


http.server.ThreadingHTTPServer(('127.0.0.1', int(sys.argv[1])),
                                Handler).serve_forever()
