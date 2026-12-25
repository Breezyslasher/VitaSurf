#!/usr/bin/env python3
"""Pages with Content Security Policies for csp-test.sh.

/case/N is case N's page, with its policy as a header, or as a meta element
where the case says so; the page tries what the case lists and says on the
console what came of each. /all has each case's page in a frame, one after
another, and gathers what they say."""
import base64, hashlib, http.server, json, sys

PORT = int(sys.argv[1]) if len(sys.argv) > 1 else 8943
PIXEL = base64.b64decode('R0lGODlhAQABAIAAAAAAAP///yH5BAEAAAAALAAAAAABAAEAAAIBRAA7')
INLINE = "ran('hashed');"


def h(bits, text=INLINE):
    return "'sha%d-%s'" % (bits, base64.b64encode(
        hashlib.new('sha%d' % bits, text.encode()).digest()).decode())


HERE, THERE = 'http://127.0.0.1:%d' % PORT, 'http://localhost:%d' % PORT
# name, policy, in a meta
CASES = [
    ('no policy', None),
    ("nothing but itself", "default-src 'self'; script-src 'self' 'nonce-abc'"),
    ("nothing at all", "default-src 'none'; script-src 'nonce-abc'"),
    ('unsafe-inline', "script-src 'self' 'unsafe-inline'"),
    ('unsafe-inline beside a nonce', "script-src 'unsafe-inline' 'nonce-abc'"),
    ('a nonce', "script-src 'nonce-abc'; style-src 'nonce-abc'"),
    ('sha256', "script-src 'nonce-abc' %s" % h(256)),
    ('sha384', "script-src 'nonce-abc' %s" % h(384)),
    ('sha512', "script-src %s 'nonce-abc'" % h(512)),
    ('strict-dynamic', "script-src 'nonce-abc' 'strict-dynamic' 'self'"),
    ('eval allowed', "script-src 'nonce-abc' 'unsafe-eval'"),
    ('another host', "default-src 'nonce-abc' " + THERE),
    ('a path', "script-src 'nonce-abc' %s/js/ ; img-src %s/other/" % (HERE, HERE)),
    ('a scheme', "default-src 'nonce-abc' http:"),
    ('data:', "script-src 'nonce-abc'; img-src data:"),
    ('anything', "default-src * 'nonce-abc'"),
    ('images from nowhere', "img-src 'none'"),
    ('nowhere to connect', "connect-src 'none'"),
    ('no frames', "frame-src 'none'"),
    ('frames by child-src', "child-src " + THERE),
    ('no base', "base-uri 'none'"),
    ('attributes apart', "script-src 'nonce-abc'; script-src-attr 'unsafe-inline'"),
    ('elements apart', "script-src 'none'; script-src-elem 'nonce-abc' 'self'"),
    ('two policies', "script-src 'nonce-abc' 'self', script-src 'nonce-abc' " + THERE),
    ('a meta element', "script-src 'nonce-abc'; img-src 'none'", True),
    ('style allowed', "style-src 'unsafe-inline'; script-src 'nonce-abc'"),
]

PAGE = '''<!doctype html><meta charset=utf-8>%s<title>%s</title>
<script nonce=abc>
var R={},told=[];function ran(n){R[n]='ran';}
document.addEventListener('securitypolicyviolation',function(e){
 told.push(e.effectiveDirective+' '+e.blockedURI.replace(/.*:\\d+/,''));});
</script>
<style nonce=abc>#n{width:7px}</style><style>#s{width:9px}</style>
<div id=n></div><div id=s></div><div id=at onclick="ran('attribute')"></div>
<script>ran('inline');</script>
<script nonce=xyz>ran('another nonce');</script>
<script>%s</script>
<script nonce=abc>ran('nonced');</script>
<script src="/js/here.js"></script>
<script src="%s/js/there.js"></script>
<script nonce=abc src="/js/nonced.js"></script>
<script nonce=abc>
(function(){
 var left=0,D=document;
 function wait(n){left++;return function(v){if(R[n]===undefined)R[n]=v;left--;};}
 var s=D.createElement('script'),d=wait('put in by script');s.src='/js/dynamic.js';
 s.onload=function(){d('ran');};s.onerror=function(){d('error');};D.head.appendChild(s);
 function img(n,u){var i=new Image(),d=wait(n);i.onload=function(){d('loaded');};i.onerror=function(){d('error');};i.src=u;}
 img('image','/i.gif');img('image from there','%s/i.gif');
 img('image data','data:image/gif;base64,R0lGODlhAQABAIAAAAAAAP///yH5BAEAAAAALAAAAAABAAEAAAIBRAA7');
 var f=wait('fetch');fetch('/text').then(function(){f('answered');},function(e){f(e.name);});
 var x=wait('xhr'),q=new XMLHttpRequest();q.open('GET','/text');q.onload=function(){x('answered');};q.onerror=function(){x('error');};q.send();
 try{R.eval=String((0,eval)('1+1'));}catch(e){R.eval=e.name;}
 try{R.Function=String(new Function('return 3')());}catch(e){R.Function=e.name;}
 at.click();if(!R.attribute)R.attribute='no';
 R.styles=[getComputedStyle(n).width,getComputedStyle(D.getElementById('s')).width].join();
 at.style.height='5px';R['a style by script']=getComputedStyle(at).height;
 var b=D.createElement('base');b.href='/elsewhere/';D.head.appendChild(b);R.base=D.baseURI.replace(/.*:\\d+/,'');b.remove();
 var fr=D.createElement('iframe'),fd=wait('frame');fr.src='/framed';
 addEventListener('message',function(e){if(e.data==='framed')fd('shown');});
 fr.onload=function(){setTimeout(function(){fd('not shown');},300);};D.body.appendChild(fr);
 var tick=setInterval(function(){
  if(left>0&&tick.n++<60)return;
  clearInterval(tick);
  ['inline','another nonce','hashed','nonced','here','there','nonced file'].forEach(function(k){if(!R[k])R[k]='no';});
  var o={},k=Object.keys(R).sort();k.forEach(function(x){o[x]=R[x];});
  told.sort();o.told=told;
  parent.postMessage({c:%s,o:o},'*');},100);
 tick.n=0;
})();
</script>'''

ALL = '''<!doctype html><meta charset=utf-8><title>All of them</title><body><script>
var N=%s,i=-1,f;
addEventListener('message',function(e){
 if(!e.data||e.data.c!==i)return;
 var o=e.data.o,t={},k=Object.keys(o).filter(function(k){return k!='told';});
 o.told.forEach(function(w){t[w]=(t[w]||0)+1;});
 function say(a){console.log('csp: '+N[i]+': '+a.map(function(k){return k+' '+o[k];}).join(', '));}
 say(k.slice(0,9));say(k.slice(9));
 console.log('csp: '+N[i]+': told '+JSON.stringify(t));next();});
var late;
function next(){clearTimeout(late);if(f)f.remove();if(++i>=N.length){console.log('csp: done');return;}
 f=document.createElement('iframe');f.src='/case/'+i;document.body.appendChild(f);
 late=setTimeout(function(){console.log('csp: '+N[i]+': said nothing');next();},8000);}
next();
</script>'''


# what else a page does, under one policy
MORE_POLICY = ("script-src 'nonce-abc' blob:; worker-src 'none'; connect-src 'none'; "
               "media-src 'none'; object-src 'none'; form-action 'none'; img-src 'self'")
# a worker of a blob, where nothing may be connected to, and a javascript:
# address that makes code: each kind of thing has its own directive
APART_POLICY = "script-src 'unsafe-inline'; worker-src blob:; connect-src 'none'; img-src 'none'"
APART = '''<!doctype html><meta charset=utf-8><title>Apart</title><body><a id=j href="javascript:run()">x</a>
<svg width=20 height=20><path d="M0 0h20v20z"/></svg><img src="data:image/gif;base64,R0lGODlhAQABAIAAAAAAAP///yH5BAEAAAAALAAAAAABAAEAAAIBRAA7"><script>
var pictures=0;document.addEventListener('securitypolicyviolation',function(e){if(e.effectiveDirective=='img-src')pictures++;});
function say(n,v){console.log('csp apart: '+n+': '+v);}
function run(){try{say('eval in a javascript: address',eval('1+1'));}catch(e){say('eval in a javascript: address',e.name);}}
try{var w=new Worker(URL.createObjectURL(new Blob(['postMessage(1)'])));w.onmessage=function(){say('blob worker','ran');next();};
 w.onerror=function(){say('blob worker','error');next();};}catch(e){say('blob worker',e.name);next();}
function next(){fetch(URL.createObjectURL(new Blob(['x']))).then(function(){say('blob fetch','read');},function(e){say('blob fetch',e.name);}).then(function(){
 j.click();setTimeout(function(){say('pictures refused',pictures);say('done','');},300);});}
</script>'''

MORE = '''<!doctype html><meta charset=utf-8><title>More</title><body>
<script nonce=abc id=me>
var told=[],D=document;function say(n,v){console.log('csp more: '+n+': '+v);}
D.addEventListener('securitypolicyviolation',function(e){
 told.push([e.effectiveDirective,e.blockedURI.replace(/.*:\\d+/,''),e.target===D?'document':e.target.tagName||typeof e.target].join(' '));});
</script>
<form id=f action=/sent target=g><input name=a></form><iframe name=g id=g></iframe>
<a id=j href="javascript:ran=1">x</a>
<iframe id=s srcdoc="<script>parent.ran=2</script><script nonce=abc>parent.nonced=1</script>"></iframe>
<script nonce=abc>
var ran,nonced,steps=[
 ['a nonce is hidden',function(d){d(JSON.stringify(me.getAttribute('nonce'))+' '+me.nonce);}],
 ['worker',function(d){try{var w=new Worker('/js/here.js');w.onerror=function(e){d('error '+e.type);};w.onmessage=function(){d('ran');};}catch(e){d(e.name);}}],
 ['blob worker',function(d){try{var w=new Worker(URL.createObjectURL(new Blob(['postMessage(1)'])));w.onerror=function(e){d('error');};w.onmessage=function(){d('ran');};}catch(e){d(e.name);}}],
 ['socket',function(d){try{var w=new WebSocket('ws://'+location.host+'/s');w.onerror=function(){d('error');};}catch(e){d(e.name);}}],
 ['beacon',function(d){d(navigator.sendBeacon('/text','x'));}],
 ['event source',function(d){try{var w=new EventSource('/text');w.onerror=function(){d('error '+w.readyState);w.close();};}catch(e){d(e.name);}}],
 ['video',function(d){var v=D.createElement('video');v.onerror=function(){d('error '+v.error.code);};v.src='/v.mp4';}],
 ['form',function(d){f.submit();setTimeout(function(){var u;try{u=g.contentWindow.location.href;}catch(e){u=e.name;}d(u);},500);}],
 ['javascript:',function(d){j.click();setTimeout(function(){d(ran===1);},200);}],
 ['srcdoc',function(d){d(ran+' '+nonced);}],
 ['timer of text',function(d){var r;try{r=typeof setTimeout('ran=3',0);}catch(e){r=e.name;}setTimeout(function(){d(r+' '+(ran===3));},100);}],
 ['handler set as text',function(d){var b=D.createElement('b');b.setAttribute('onclick','ran=4');b.click();d((ran===4)+' '+b.onclick);}],
 ['innerHTML',function(d){var b=D.createElement('div');D.body.appendChild(b);b.innerHTML='<img src="/i.gif" onload="ran=5"><b onclick="ran=5">x</b>';b.lastChild.click();setTimeout(function(){d(ran===5);},300);}],
 ['script with no nonce',function(d){var b=D.createElement('script');b.textContent='ran=6';D.body.appendChild(b);d(ran===6);}],
 ['script with a nonce',function(d){var b=D.createElement('script');b.nonce='abc';b.textContent='ran=7';D.body.appendChild(b);d(ran===7);}],
 ['script of a blob',function(d){var b=D.createElement('script');b.onload=function(){d('loaded '+(ran===8));};b.onerror=function(){d('error');};b.src=URL.createObjectURL(new Blob(['ran=8']));D.body.appendChild(b);}],
 ['generator',function(d){var G=Object.getPrototypeOf(function*(){}).constructor;try{G('yield 1');d('made');}catch(e){d(e.name);}}],
 ['wasm',function(d){WebAssembly.compile(new Uint8Array([0,97,115,109,1,0,0,0])).then(function(){d('compiled');},function(e){d(e.name);});}],
 ['meta later',function(d){var m=D.createElement('meta');m.httpEquiv='Content-Security-Policy';m.content="img-src 'none'";D.head.appendChild(m);
  var i=new Image();i.onload=function(){d('loaded');};i.onerror=function(){d('error');};i.src='/i.gif?2';}],
 ['blank frame',function(d){var i=D.createElement('iframe');D.body.appendChild(i);var x;try{x=i.contentWindow.eval('1+1');}catch(e){x=e.name;}d(x);}]],n=-1;
function go(){if(++n>=steps.length){console.log('csp more: done');return;}
 var late=setTimeout(function(){end('nothing');},3000),over;
 function end(v){if(over)return;over=true;clearTimeout(late);setTimeout(function(){
  say(steps[n][0],v+(told.length?' ['+told.join(', ')+']':''));told=[];go();},50);}
 told=[];steps[n][1](end);}
setTimeout(go,300);
</script>'''


class Handler(http.server.BaseHTTPRequestHandler):
    protocol_version = 'HTTP/1.1'

    def log_message(self, *a):
        pass

    def do_GET(self):
        path, kind, extra = self.path.split('?')[0], 'text/html', []
        if path == '/all':
            body = ALL % json.dumps([c[0] for c in CASES])
        elif path == '/apart':
            body = APART
            extra.append(('Content-Security-Policy', APART_POLICY))
        elif path == '/more':
            body = MORE
            extra.append(('Content-Security-Policy', MORE_POLICY))
        elif path.startswith('/case/'):
            i = int(path[6:])
            case = CASES[i]
            meta = ''
            if case[1] and len(case) > 2:
                meta = '<meta http-equiv="Content-Security-Policy" content="%s">' % case[1]
            elif case[1]:
                extra.append(('Content-Security-Policy', case[1]))
            body = PAGE % (meta, case[0], INLINE, THERE, THERE, i)
        elif path.startswith('/js/'):
            kind = 'text/javascript'
            name = {'here': 'here', 'there': 'there', 'nonced': 'nonced file',
                    'dynamic': 'dynamic'}[path[4:-3]]
            body = 'ran(%s);' % json.dumps(name) if name != 'dynamic' else ''
        elif path == '/framed':
            body = "<script>parent.postMessage('framed','*')</script>"
        elif path == '/i.gif':
            kind, body = 'image/gif', PIXEL
        else:
            kind, body = 'text/plain', 'text'
        if isinstance(body, str):
            body = body.encode()
        self.send_response(200)
        self.send_header('Content-Type', kind)
        self.send_header('Content-Length', str(len(body)))
        self.send_header('Access-Control-Allow-Origin', '*')
        self.send_header('Cache-Control', 'no-store')
        for k, v in extra:
            self.send_header(k, v)
        self.end_headers()
        self.wfile.write(body)


http.server.ThreadingHTTPServer(('127.0.0.1', PORT), Handler).serve_forever()
