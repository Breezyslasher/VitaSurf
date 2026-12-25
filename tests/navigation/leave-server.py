#!/usr/bin/env python3
"""
Pages that are left, and what they leave behind (VitaSurf), for leave-test.sh:
python3 leave-server.py PORT. Each page prints on the console what the one
before it heard and kept. Expected: Chrome's answers, but that the browser
tells a page's frames first and Chrome the page, so the events are printed
in order of their page.
"""
import http.server
import sys

PORT = int(sys.argv[1])
THERE = 'http://localhost:%d' % PORT

HEAR = '''var n='%s';function put(w){localStorage.log=(localStorage.log||'')+n+':'+w+' ';}
['beforeunload','pagehide','unload'].forEach(function(e){addEventListener(e,function(v){
 put(e+(e=='pagehide'?'('+v.persisted+','+v.constructor.name+')':'')+','+document.visibilityState+
  (v.target===document?',document':'')+(v.cancelable?',cancelable':''));});});
document.addEventListener('visibilitychange',function(e){put('visibilitychange,'+document.visibilityState+','+document.hidden+','+e.bubbles);});'''
SAY = '''function told(){var l=(localStorage.log||'').trim().split(' '),o=[];localStorage.log='';
 ['top','frame','inner','b'].forEach(function(n){l.forEach(function(x){if(x.indexOf(n+':')==0)o.push(x);});});
 return o.join(' ');}
function say(n,v){console.log('leave: '+n+': '+v);}'''

PAGES = {
    # what is heard, by a page with a frame in a frame
    '/a': '<script>localStorage.log="";sessionStorage.clear();' + HEAR % 'top' + '''
addEventListener('pageshow',function(e){sessionStorage.shown=e.constructor.name+' '+e.persisted+' '+document.readyState;});
sessionStorage.setItem('kept','from a');</script><iframe src=/f></iframe>
<script>onload=function(){setTimeout(function(){location.href='/b';},400);}</script>''',
    '/f': '<script>' + HEAR % 'frame' + '</script><iframe src=/g></iframe>',
    '/g': '<script>' + HEAR % 'inner' + '</script>',
    '/b': '<script>' + SAY + HEAR % 'b' + '''
if(!sessionStorage.again){say('link',told());say('pageshow',sessionStorage.shown);say('session kept',sessionStorage.kept);
 sessionStorage.again=1;setTimeout(function(){location.reload();},300);}
else{say('reload',told());say('session after a reload',sessionStorage.kept+' '+sessionStorage.length);
 setTimeout(function(){location.replace('%s/there');},300);}</script>''' % THERE,
    # another site, and back, as a sign-in does
    '/there': '''<script>console.log('leave: session there: '+sessionStorage.length+' '+localStorage.length);
sessionStorage.x=localStorage.x='there';setTimeout(function(){location.href='http://127.0.0.1:%d/back';},300);</script>''' % PORT,
    '/back': '<script>' + SAY + '''say('replace',told());say('session back',sessionStorage.kept+' '+sessionStorage.x);</script>
<iframe id=i src=/heard></iframe><script>
var got=[];addEventListener('storage',function(e){got.push(e.key);});
onload=function(){localStorage.one='1';localStorage.one='1';sessionStorage.two='2';localStorage.removeItem('one');localStorage.removeItem('none');
 setTimeout(function(){say('storage events here',got.join()||'none');say('in the frame',i.contentWindow.got.sort().join(' '));
  say('the frame has it',i.contentWindow.sessionStorage.two+' '+i.contentWindow.localStorage.one);
  i.contentWindow.localStorage.from='frame';say('and this page the frame\\'s',localStorage.from);
  try{localStorage.big=new Array(6000000).join('x');say('too much','taken');}catch(e){say('too much',e.name+' '+localStorage.getItem('big'));}
  localStorage.clear();location.href='/base';},300);};</script>''',
    '/heard': '''<script>var got=[];localStorage.one;sessionStorage.two;addEventListener('storage',function(e){
 got.push([e.key,e.oldValue,e.newValue,e.url.replace(/.*:\\d+/,''),e.storageArea===localStorage?'local':e.storageArea===sessionStorage?'session':'?'].join());});</script>''',
    # a <base> is not where a page is from
    '/base': '<base href="%s/"><script>' % THERE + SAY + '''say('storage under a base',localStorage.x+' '+sessionStorage.x+' '+sessionStorage.kept);
fetch('/plain').then(function(){say('fetch under a base','read');},function(e){say('fetch under a base',e.name);}).then(function(){say('done','');});</script>''',
    '/plain': 'text',
    # the user asked first; a click is where the page is used
    '/ask': '''<body style="margin:0"><button id=b style="width:300px;height:200px">use</button><script>
b.onclick=function(){setTimeout(function(){location.href='/left';},100);setTimeout(function(){console.log('leave: stayed');location.href='/left';},1500);};
onbeforeunload=function(e){console.log('leave: asked');return 'unsaved';};</script>''',
    '/unused': '''<script>onbeforeunload=function(e){console.log('leave: asked an unused page');e.preventDefault();return 'x';};
setTimeout(function(){location.href='/ask';},300);</script>''',
    '/left': "<script>console.log('leave: left');</script>",
}


class Handler(http.server.BaseHTTPRequestHandler):
    protocol_version = 'HTTP/1.1'

    def log_message(self, *a):
        pass

    def do_GET(self):
        body = ('<!doctype html><meta charset=utf-8><title>x</title>' + PAGES.get(self.path, '')).encode()
        self.send_response(200)
        self.send_header('Content-Type', 'text/html')
        self.send_header('Content-Length', str(len(body)))
        self.end_headers()
        self.wfile.write(body)


http.server.ThreadingHTTPServer(('127.0.0.1', PORT), Handler).serve_forever()
