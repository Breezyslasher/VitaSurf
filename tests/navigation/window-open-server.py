#!/usr/bin/env python3
"""window.open and its way back (VitaSurf): python3 window-open-server.py PORT

Load http://127.0.0.1:PORT/ and touch it once: each step opens a window, of
this origin or of http://localhost:PORT, and says on the console what the two
see of each other. Chrome prints the same (with its pop-up blocker's word for
the first), and window-open-test.sh holds the harness to it.
"""
import http.server
import sys

PORT = int(sys.argv[1])
MAIN = r"""<!DOCTYPE html><title>opener</title><body style="margin:0">
<div id=b style="position:absolute;left:0;top:0;width:900px;height:500px">touch</div>
<script>
var OTHER='http://localhost:PORT';
function say(n,v){console.log(n+': '+JSON.stringify(v===undefined?null:v));}
function T(f){try{return f();}catch(e){return '!'+e.name;}}
function msg(w){return new Promise(function(ok){
 addEventListener('message',function l(e){if(w()&&e.source!==w())return;removeEventListener('message',l);ok(e);});});}
function until(f){return new Promise(function(ok){(function look(){f()?ok():setTimeout(look,30);})();});}
say('untouched',window.open('/same')===null);
say('own',[window.opener,window.closed,window.name]);
document.getElementById('b').onclick=async function(){
 this.onclick=null;
 var w,e,x,n=0;
 /* a sign-in window of this origin, which reports back and closes */
 w=open('/same','login','width=400,height=300');
 say('opened',[typeof w,w===null,w.closed,w===w.window]);
 e=await msg(function(){return w;});
 say('same: message',[e.data,e.origin===location.origin,e.source===w]);
 say('same: reached',[w.document.title,w.shared.n,w.opener===window,w.name,w.location.pathname,w.top===w]);
 w.shared.n=7;w.postMessage('bye','*');
 await until(function(){return w.closed;});
 say('same: closed itself',[w.closed,window.returned]);
 /* one of another origin */
 w=open(OTHER+'/other');
 e=await msg(function(){return w;});
 say('other: message',[e.data,e.origin===OTHER,e.source===w]);
 say('other: kept out',[T(function(){return w.document;}),T(function(){return w.location.href;}),w.closed,w.length,T(function(){return w.foo;})]);
 w.postMessage({to:'you'},OTHER);
 e=await msg(function(){return w;});
 say('other: answered',e.data);
 w.postMessage('unheard','http://example.com');
 w.close();
 await until(function(){return w.closed;});
 say('other: closed from here',w.closed);
 /* one of a name is the same one again */
 w=open('/named?1','again');
 e=await msg(function(){return w;});
 x=open('/named?2','again');
 e=await msg(function(){return w;});
 say('named: one',[x===w,e.data]);
 /* another origin first, then back here: the sign-in's usual way round */
 w.location=OTHER+'/bounce';
 e=await msg(function(){return w;});
 say('bounced back',[e.data,w.location.search]);
 w.close();await until(function(){return w.closed;});
 /* a page written into one with none */
 w=open('','');
 w.document.write('<title>written</title><p id=p>by hand<script>opener.postMessage(document.title+" "+document.getElementById("p").firstChild.data,"*")<\/script>');
 w.document.close();
 e=await msg(function(){return null;});
 say('written',e.data);
 w.close();await until(function(){return w.closed;});
 say('a bad address',T(function(){return open('http://[');}));
 say('itself',open('#here','_self')===window);
 console.log('done');
};
</script>"""
SAME = r"""<!DOCTYPE html><title>popup</title><script>
var shared={n:1};
onmessage=function(e){
 opener.returned=[e.data,shared.n,e.source===opener,opener.document.title];
 window.close();};
onload=function(){opener.postMessage('hello from '+window.name,'*');};
</script>"""
OTHER = r"""<!DOCTYPE html><title>other</title><script>
onmessage=function(e){
 var read;
 try{read=opener.document.title;}catch(x){read='!'+x.name;}
 opener.postMessage([e.data,e.origin,e.source===opener,read],e.origin);};
onload=function(){opener.postMessage('from afar','*');};
</script>"""
NAMED = "<script>onload=function(){opener.postMessage(location.search,'*');}</script>"
BOUNCE = ("<script>location='http://127.0.0.1:PORT/named?token=1&n='+name;"
          "</script>")


class H(http.server.BaseHTTPRequestHandler):
    def do_GET(self):
        path = self.path.split('?')[0]
        body = {'/': MAIN, '/same': SAME, '/other': OTHER, '/named': NAMED,
                '/bounce': BOUNCE}.get(path, '').replace('PORT', str(PORT))
        self.send_response(200)
        self.send_header('Content-Type', 'text/html')
        self.send_header('Content-Length', str(len(body)))
        self.end_headers()
        self.wfile.write(body.encode())

    def log_message(self, *a):
        pass


http.server.ThreadingHTTPServer(('', PORT), H).serve_forever()
