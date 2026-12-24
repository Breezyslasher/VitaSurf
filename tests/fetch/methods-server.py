#!/usr/bin/env python3
"""A request's method, its redirects, what another site is asked before one
and synchronous XMLHttpRequests (VitaSurf). /echo says what came to it, /rNNN
redirects there, and what has "cors" in it lets other sites' pages read it,
"corsall" by any means. Its page's console lines are Chrome's.
Usage: methods-server.py PORT"""
import http.server
import json
import sys

class H(http.server.BaseHTTPRequestHandler):
    protocol_version='HTTP/1.1'
    def any(s):
        n=int(s.headers.get('Content-Length') or 0); b=s.rfile.read(n).decode('latin1')
        o=s.headers.get('Origin')
        if s.path.startswith('/r3'):
            s.send_response(int(s.path[2:5])); s.send_header('Location','/echo?after='+s.path[2:5]); s.send_header('Content-Length','0'); s.end_headers(); return
        if s.path=='/':
            r=PAGE.encode(); t='text/html'
        elif s.path=='/worker.js': r=WORKER; t='text/javascript'
        elif s.path=='/log': r=json.dumps([l[8:l.index(' body')]+l[l.index(' acrm='):].replace('acrm=','').replace('acrh=','') for l in LOG if l[:7]=='OPTIONS']).encode(); t='text/plain'
        else:
            r=(s.command+' '+s.path+' body='+b+' len='+str(s.headers.get('Content-Length'))+' ct='+str(s.headers.get('Content-Type'))+' x='+str(s.headers.get('X-Test'))+' auth='+str(s.headers.get('Authorization'))+' acrm='+str(s.headers.get('Access-Control-Request-Method'))+' acrh='+str(s.headers.get('Access-Control-Request-Headers'))).encode(); t='text/plain'
            LOG.append(r.decode())
        s.send_response(200)
        if 'cors' in s.path:
            s.send_header('Access-Control-Allow-Origin','*')
            if 'corsall' in s.path: s.send_header('X-Shown','a'); s.send_header('Access-Control-Expose-Headers','X-Shown'); s.send_header('Access-Control-Max-Age','60'); s.send_header('Access-Control-Allow-Methods','PUT, DELETE'); s.send_header('Access-Control-Allow-Headers','x-test, content-type')
        s.send_header('Content-Type',t);s.send_header('X-Method',s.command);s.send_header('Content-Length',str(len(r)));s.end_headers()
        if s.command!='HEAD': s.wfile.write(r)
    do_GET=do_POST=do_PUT=do_DELETE=do_PATCH=do_HEAD=do_OPTIONS=do_PROPFIND=any
    def log_message(s,*a):pass
LOG=[]
WORKER=b"var x=new XMLHttpRequest();x.open('PUT','/echo',false);x.timeout=9000;x.responseType='arraybuffer';x.send('w');postMessage(x.status+' '+x.response.byteLength);"
PAGE=r'''<!doctype html><script>
function L(){console.log('methods: '+Array.prototype.join.call(arguments,' '));}
var O='http://localhost:'+location.port;
function f(n,u,o){return fetch(u,o).then(function(r){return r.text().then(function(t){L(n,r.status,r.headers.get('x-method'),r.redirected,t);});},function(e){L(n,e.name);});}
(async function(){
 for(var m of ['GET','HEAD','POST','PUT','DELETE','PATCH','OPTIONS','put'])await f(m,'/echo',{method:m});
 for(m of ['POST','PUT','DELETE','PATCH'])await f(m+'b','/echo',{method:m,body:'a=1',headers:{'X-Test':'y'}});
 for(var c of [301,302,303,307,308])for(m of ['GET','HEAD','POST','PUT'])await f(m+c,'/r'+c,{method:m,body:m=='POST'||m=='PUT'?'zz':undefined});
 await f('x-get',O+'/cors',{});await f('x-hdr',O+'/cors1',{headers:{'X-Test':'1'}});await f('x-put',O+'/cors2',{method:'PUT',body:'q'});
 await f('x-allput',O+'/corsall',{method:'PUT',body:'q',headers:{'X-Test':'1'}});await f('x-json',O+'/corsall1',{method:'POST',body:'{}',headers:{'Content-Type':'application/json'}});
 await f('x-patch',O+'/corsall2',{method:'PATCH',body:'{}'});await f('x-post',O+'/cors3',{method:'POST',body:'a'});await f('x-ct',O+'/cors4',{method:'POST',body:'a',headers:{'Content-Type':'application/json'}});
 await f('x-nocors',O+'/n5',{mode:'no-cors',method:'POST',body:'a'});
 var x=new XMLHttpRequest();
 for(m of ['PUT','DELETE','HEAD','delete']){x=new XMLHttpRequest();x.open(m,'/echo');x.setRequestHeader('X-Test','q');await new Promise(function(r){x.onloadend=r;x.send(m=='HEAD'?null:'b');});L('xhr',m,x.status,x.getResponseHeader('x-method'),x.responseText);}
 await f('x-again',O+'/corsall',{method:'PUT',body:'r',headers:{'X-Test':'2'}});
 await f('x-cred',O+'/corsall3',{credentials:'include'});
 await f('x-auth',O+'/corsall4',{headers:{Authorization:'t'}});
 await fetch(O+'/corsall').then(function(r){L('exposed',r.headers.get('x-shown'),r.headers.get('x-method'),r.headers.get('content-type'),r.type);});
 await fetch('/r302',{redirect:'manual'}).then(function(r){L('manual',r.status,r.type,r.ok,r.headers.get('location'),r.url.slice(-5));});
 await f('error','/r302',{redirect:'error'});
 await f('auth','/r307',{headers:{Authorization:'secret'}});
 await f('body of a GET','/echo',{body:'a'});
 await f('bad url','http://');
 await f('trace','/echo',{method:'TRACE'});
 L('request',new Request('/a?b').url===location.origin+'/a?b',new Request('/a',{method:'post'}).method,new Request('/a',{method:'patch'}).method);
 await new Promise(function(r){new Worker('/worker.js').onmessage=function(e){L('worker',e.data);r();};});
 await f('asked','/log');
 for(m of ['CONNECT','trace','b d']){try{x.open(m,'/echo');L(m,'opened');}catch(e){L(m,e.name);}}
 try{x.setRequestHeader(':method','PUT');L('hdr set');}catch(e){L('hdr',e.name);}
 var ev=[];x=new XMLHttpRequest();x.open('POST','/echo',false);['readystatechange','loadstart','progress','load','loadend'].forEach(function(t){x.addEventListener(t,function(){ev.push(t+x.readyState);});});
 x.setRequestHeader('X-Test','s');setTimeout(function(){ev.push('timer');},0);x.send('sync');L('sync',x.status,x.readyState,x.responseText,ev.join());
 x=new XMLHttpRequest();x.open('GET','/r302',false);x.send();L('syncr',x.status,x.responseURL.slice(-15),x.responseText);
 x=new XMLHttpRequest();x.open('GET','http://127.0.0.1:9/',false);try{x.send();L('sync err none');}catch(e){L('syncerr',e.name,x.readyState,x.status);}
 x=new XMLHttpRequest();x.open('GET',O+'/no',false);try{x.send();L('sync err none');}catch(e){L('syncerr2',e.name,x.readyState,x.status);}
 x=new XMLHttpRequest();x.open('GET','data:text/plain,hi',false);x.send();L('syncdata',x.status,x.responseText);
 x=new XMLHttpRequest();x.open('GET',URL.createObjectURL(new Blob(['blob'])),false);x.send();L('syncblob',x.status,x.responseText);
 x=new XMLHttpRequest();x.timeout=5;try{x.open('GET','/echo',false);L('to2');}catch(e){L('to2',e.name);}
 x=new XMLHttpRequest();x.open('GET','/echo',undefined);x.send();L('undef',x.readyState);
 L('done');
})();
</script>'''
http.server.ThreadingHTTPServer(('127.0.0.1',int(sys.argv[1])),H).serve_forever()
