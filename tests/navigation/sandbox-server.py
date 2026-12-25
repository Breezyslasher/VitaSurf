#!/usr/bin/env python3
"""Pages for sandbox-test.sh: what a frame's script may do in each sandbox,
what srcdoc, blob: and blank frames are, and which cookies a page's requests
carry. /echo says what reached it."""
import http.server
import sys
import threading

PORT = int(sys.argv[1]) if len(sys.argv) > 1 else 8945
FRAME = r'''
const out=[];
const T=async(n,f)=>{let v;try{v=String(await f())}catch(e){v=e.name+': '+e.message}out.push(n+'='+v)};
(async()=>{
await T('origin',()=>origin+' '+isSecureContext+' '+document.domain);
await T('localStorage',()=>localStorage.kept);await T('sessionStorage',()=>typeof sessionStorage);
await T('cookie',()=>document.cookie);await T('set cookie',()=>{document.cookie='frame=1';return 'set'});
await T('indexedDB',()=>typeof indexedDB.open('a'));await T('databases',()=>indexedDB.databases().then(()=>'there'));
await T('caches',()=>caches.open('x').then(()=>'there'));
await T('locks',()=>navigator.locks.request('x',()=>1));
await T('estimate',()=>navigator.storage.estimate().then(()=>'there'));
await T('parent',()=>{try{return typeof parent.document}catch(e){return e.name}});
await T('frameElement',()=>frameElement&&frameElement.tagName);
await T('confirm',()=>SAYS.indexOf('modals')<0?confirm('x'):'not asked');
await T('open',()=>SAYS.indexOf('popups')<0?open('about:blank'):'not asked');
await T('top',()=>{if(origin!=='null')return 'not asked';try{top.location='/gone'}catch(e){return e.name}});
await T('a frame of its own',()=>{const f=document.createElement('iframe');document.body.append(f);
 return f.contentDocument===null?'apart':f.contentWindow.origin});
await T('object URL',()=>URL.createObjectURL(new Blob(['x'])).split('/')[0]);
await T('object fetched',()=>fetch(URL.createObjectURL(new Blob(['x']))).then(r=>r.text()));
await T('worker',()=>new Promise((r,j)=>{const w=new Worker(URL.createObjectURL(new Blob(['postMessage(origin)'])));w.onmessage=e=>r(e.data);w.onerror=()=>j(new Error('worker'))}));
await T('its site',()=>fetch(HERE+'/plain').then(r=>r.text()));
await T('echo',()=>fetch(HERE+'/echo').then(r=>r.text()));
await T('echo include',()=>fetch(HERE+'/echo',{credentials:'include'}).then(r=>r.text()));
await T('to its own origin',()=>new Promise(r=>{onmessage=()=>r('heard');postMessage(1,'/');setTimeout(()=>r('silent'),300)}));
parent.postMessage({out},'*');})();
'''
PAGE = r'''<!doctype html><meta charset="utf-8"><title>sandbox</title><body><script>
const HERE=location.origin,THERE='http://localhost:'+location.port,
 NEAR='http://127.0.0.1:'+(+location.port+1),FRAME=`%s`;
const say=(k,v)=>console.log('sandbox: '+k+' | '+String(v).split(+location.port+1).join('PORT+1').split(location.port).join('PORT'));
const one=(k,box,how)=>new Promise(r=>{const f=document.createElement('iframe');
 if(box!==null)f.setAttribute('sandbox',box);
 let gone=setTimeout(()=>{say(k,'no script');removeEventListener('message',l);r()},4000);
 function l(e){if(!e.data||!e.data.out)return;clearTimeout(gone);removeEventListener('message',l);
  let d;try{d=f.contentDocument===null?'no document':'a document'}catch(x){d=x.name}
  say(k,'from '+e.origin+', '+d+', its window '+(e.source===f.contentWindow));
  e.data.out.forEach(s=>say(k,s));f.remove();r();}
 addEventListener('message',l);
 const html='<body><script>const HERE='+JSON.stringify(HERE)+',SAYS='+JSON.stringify(box||'modals popups')+';'+FRAME+'<\/script>';
 if(how==='blob')f.src=URL.createObjectURL(new Blob([html],{type:'text/html'}));
 else if(how==='written'){document.body.append(f);f.contentDocument.open();f.contentDocument.write(html);f.contentDocument.close();return}
 else f.srcdoc=html;
 document.body.append(f);});
(async()=>{
 localStorage.kept='kept';document.cookie='lax=1';
 await fetch(HERE+'/set');
 await one('srcdoc',null);await one('blob',null,'blob');await one('written',null,'written');
 await one('nothing allowed','');await one('scripts','allow-scripts');
 await one('blob, scripts','allow-scripts','blob');
 await one('scripts and origin','allow-scripts allow-same-origin');
 let f=document.createElement('iframe');f.setAttribute('sandbox','');document.body.append(f);
 say('a blank one','its document '+f.contentDocument);f.remove();
 const T=async(n,u,o)=>{let v;try{const r=await fetch(u,o);v=r.type+' '+r.status+' '+r.ok+' '+(await r.text())}catch(e){v=e.name}say(n,v)};
 for(const c of ['omit','same-origin','include'])await T('own site, '+c,HERE+'/echo',{credentials:c});
 for(const c of ['omit','same-origin','include'])await T('other site, '+c,THERE+'/echo',{credentials:c});
 for(const c of ['omit','same-origin','include'])await T('other origin, '+c,NEAR+'/echo',{credentials:c});
 await T('other site, any origin',THERE+'/any');await T('other site, any origin, include',THERE+'/any',{credentials:'include'});
 await T('other site, no permission',THERE+'/plain');await T('other site, no-cors',THERE+'/plain',{mode:'no-cors'});
 await T('own site, no-cors',HERE+'/plain',{mode:'no-cors'});
 const X=(u,w)=>new Promise(r=>{const x=new XMLHttpRequest();x.open('GET',u);x.withCredentials=w;x.onload=()=>r(x.responseText);x.onerror=()=>r('error');x.send()});
 say('XMLHttpRequest',await X(NEAR+'/echo',false));say('XMLHttpRequest withCredentials',await X(NEAR+'/echo',true));
 const q=new Request(HERE+'/echo',{credentials:'omit'});say('a Request made of one',new Request(q).credentials);
 console.log('sandbox: done');
})();
</script>''' % FRAME


class Handler(http.server.BaseHTTPRequestHandler):
    protocol_version = 'HTTP/1.1'

    def do_GET(self):
        origin, body, kind, extra = self.headers.get('Origin'), b'', 'text/plain', []
        if self.path == '/':
            body, kind = PAGE.encode(), 'text/html; charset=utf-8'
        elif self.path == '/set':
            extra = [('Set-Cookie', 'strict=1; SameSite=Strict')]
        elif self.path == '/echo':
            names = sorted(c.split('=')[0].strip() for c in
                           (self.headers.get('Cookie') or '').split(';') if c)
            body = ('origin %s, cookies %s, %s, %s' % (
                origin, ' '.join(names) or 'none',
                self.headers.get('Sec-Fetch-Site'),
                self.headers.get('Sec-Fetch-Mode'))).encode()
            extra = [('Access-Control-Allow-Origin', origin or '*'),
                     ('Access-Control-Allow-Credentials', 'true')]
        elif self.path == '/any':
            body, extra = b'any', [('Access-Control-Allow-Origin', '*')]
        else:
            body = b'plain'
        self.send_response(200)
        for name, value in extra + [('Content-Type', kind), ('Cache-Control', 'no-store'),
                                    ('Content-Length', str(len(body)))]:
            self.send_header(name, value)
        self.end_headers()
        self.wfile.write(body)

    def log_message(self, *args):
        pass


threading.Thread(target=http.server.ThreadingHTTPServer(
    ('127.0.0.1', PORT + 1), Handler).serve_forever, daemon=True).start()
http.server.ThreadingHTTPServer(('127.0.0.1', PORT), Handler).serve_forever()
