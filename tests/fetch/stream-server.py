#!/usr/bin/env python3
"""Answers that come in pieces (VitaSurf): /slow?N sends N lines, one every
200 ms, /cut stops short of its length, /big?N sends N MB at once and /never
does not end. Its page's console lines are Chrome's.
Usage: stream-server.py PORT"""
import http.server
import sys
import time

GONE = []


class H(http.server.BaseHTTPRequestHandler):
    protocol_version = 'HTTP/1.1'

    def do_GET(self):
        path, _, q = self.path.partition('?')
        if path == '/':
            return self.whole('text/html', PAGE.encode())
        if path == '/gone':
            return self.whole('text/plain', ' '.join(GONE).encode())
        self.send_response(200, 'Fine')
        self.send_header('Content-Type', 'text/plain; charset=utf-8')
        # or a browser waits for enough of it to tell what it is
        self.send_header('X-Content-Type-Options', 'nosniff')
        if path == '/cut':
            self.send_header('Content-Length', '100')
            self.end_headers()
            self.wfile.write(b'only this')
            self.close_connection = True
            return
        if path == '/big':
            n = int(q) * 1048576
            self.send_header('Content-Length', str(n))
            self.end_headers()
            for i in range(n // 65536):
                self.wfile.write(b'x' * 65536)
            return
        self.send_header('Transfer-Encoding', 'chunked')
        self.end_headers()
        self.wfile.flush()
        try:
            for i in range(1000 if path == '/never' else int(q)):
                time.sleep(0.2)
                line = ('line %d \u00e9\n' % i).encode()
                # a character cut between two pieces
                for part in (line[:-2], line[-2:]):
                    self.wfile.write(b'%x\r\n%s\r\n' % (len(part), part))
                    self.wfile.flush()
                    time.sleep(0.02)
            self.wfile.write(b'0\r\n\r\n')
        except OSError:
            GONE.append(self.path)
            self.close_connection = True

    def whole(self, kind, body):
        self.send_response(200)
        self.send_header('Content-Type', kind)
        self.send_header('Content-Length', str(len(body)))
        self.end_headers()
        self.wfile.write(body)

    def log_message(self, *args):
        pass


PAGE = r'''<!doctype html><script>
function L(){console.log('stream: '+Array.prototype.join.call(arguments,' '));}
/* as long after begin() as it takes, or a little more on a busy machine */
function near(ms){var d=performance.now()-t0-ms;return d>-60&&d<450;}
var t0;
function begin(){t0=performance.now();}
(async function(){
 begin();
 var r=await fetch('/slow?4');L('headers first',near(0),r.status,r.statusText,r.bodyUsed);
 var rd=r.body.getReader(),x=await rd.read();L('first piece',near(200),new TextDecoder().decode(x.value).slice(0,6));
 var n=1,b=x.value.length;while(!(x=await rd.read()).done){n++;b+=x.value.length;}
 L('all of it',near(900),n>3,b,r.bodyUsed);
 begin();r=await fetch('/slow?3');var t=await r.text();L('text',near(660),escape(t));
 begin();r=await fetch('/slow?2');var c=r.clone();var two=await Promise.all([r.text(),c.text()]);L('clone',near(440),two[0]===two[1],two[0].length);
 r=await fetch('/slow?2');c=r.clone();rd=r.body.getReader();n=0;while(!(x=await rd.read()).done)n+=x.value.length;L('clone, one streamed',n,(await c.arrayBuffer()).byteLength);
 r=await fetch('/slow?2');rd=r.body.pipeThrough(new TextDecoderStream()).getReader();t='';while(!(x=await rd.read()).done)t+=x.value;L('decoded',escape(t));
 begin();var a=new AbortController();r=await fetch('/never',{signal:a.signal});rd=r.body.getReader();await rd.read();a.abort();
 try{while(!(await rd.read()).done);L('went on');}catch(e){L('aborted',e.name,near(200));}
 a=new AbortController();r=await fetch('/never',{signal:a.signal});setTimeout(function(){a.abort();},300);
 await r.text().then(function(){L('went on');},function(e){L('aborted text',e.name);});
 r=await fetch('/never?cancel');rd=r.body.getReader();await rd.read();await rd.cancel();L('cancelled',(await rd.read()).done);
 await fetch('/cut').then(function(r){return r.text();}).then(function(t){L('cut ended',t.length);},function(e){L('cut',e.name);});
 r=await fetch('/big?12');rd=r.body.getReader();n=0;while(!(x=await rd.read()).done)n+=x.value.length;L('big',n);
 await new Promise(function(f){setTimeout(f,300);});
 begin();x=new XMLHttpRequest();var ev=[];x.open('GET','/slow?3');
 x.onreadystatechange=function(){ev.push(x.readyState);if(x.readyState===2)L('xhr headers',x.status,x.statusText,x.responseText==='');};
 x.onprogress=function(e){var l=x.responseText.length;if(x.readyState===3&&!ev.part){ev.part=1;L('xhr part',l>0&&l<39,e.loaded>=l);}};
 await new Promise(function(f){x.onload=function(){L('xhr all',near(660),escape(x.responseText),ev.filter(function(v,i){return v!==ev[i-1];}).join());f();};x.send();});
 x=new XMLHttpRequest();x.open('GET','/never?xhr');L('waiting');await new Promise(function(f){x.onprogress=function(){x.abort();L('xhr aborted',x.readyState,x.status,x.responseText==='');f();};x.send();});
 await new Promise(function(f){setTimeout(f,700);});
 L('gone',(await (await fetch('/gone')).text()).split(' ').length);
 L('done');
})();
</script>'''
http.server.ThreadingHTTPServer(('127.0.0.1', int(sys.argv[1])), H).serve_forever()
