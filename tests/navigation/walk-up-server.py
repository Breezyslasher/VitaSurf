#!/usr/bin/env python3
"""Pages for walk-up-test.sh: frames of two origins inside one another, each
of which walks up to the top window as an advertisement's script does."""
import http.server
import sys

WALK = r'''
function walk(name){
 const say=(k,f)=>{let v;try{v=String(f())}catch(e){v=e.name}out.push(name+' '+k+'='+v)},out=[];
 const steps=(over)=>{let w=window,n=0;while(over(w)&&n<20){w=w.parent;n++}return n};
 say('to top',()=>steps(w=>w!==top));
 say('to its own parent',()=>steps(w=>w.parent!==w));
 say('to window.top',()=>steps(w=>w!==window.top));
 say('ends at top',()=>{let w=window,n=0;while(w!==w.parent&&n++<20)w=w.parent;return w===top});
 say('top is one',()=>top===top.top&&top===parent.top&&top===top.window&&top===top.parent);
 say('parent is one',()=>parent===parent&&parent===parent.self);
 say('parent.parent is one',()=>parent.parent===parent.parent);
 say('reach top',()=>typeof top.document);
 say('reach parent',()=>typeof parent.document);
 top.postMessage(out,'*');}
'''
SRC = "<body><script src='/walk.js'><\\/script><script>walk(NAME)<\\/script>"
PAGES = {
    '/walk.js': WALK,
    '/': '''<!doctype html><title>walk up</title><body><script>
const want=6;let n=0;
addEventListener('message',e=>{if(!Array.isArray(e.data))return;
 e.data.forEach(s=>console.log('walk-up: '+s));if(++n===want)console.log('walk-up: done')});
const f=document.createElement('iframe');f.src='http://localhost:'+location.port+'/ad';document.body.append(f);
const g=document.createElement('iframe');g.src='/same';document.body.append(g);
</script>''',
    '/same': '<!doctype html><body><script src="/walk.js"></script><script>walk("same origin")</script>',
    '/ad': '''<!doctype html><body><script src="/walk.js"></script><script>
walk('ad');
const blank=(d)=>{const f=d.createElement('iframe');d.body.append(f);return f};
const run=(f,name)=>{const s=f.contentDocument.createElement('script');
 s.textContent=walk.toString()+';walk('+JSON.stringify(name)+')';f.contentDocument.body.append(s)};
const a=blank(document);run(a,'blank in ad');
const b=blank(a.contentDocument);run(b,'blank in blank in ad');
const c=document.createElement('iframe');c.srcdoc="'''+SRC.replace('NAME', "'srcdoc in ad'")+'''";document.body.append(c);
const e=document.createElement('iframe');e.src='http://127.0.0.1:'+location.port+'/back';document.body.append(e);
</script>''',
    '/back': '<!doctype html><body><script src="/walk.js"></script><script>walk("home in ad")</script>',
}


class Page(http.server.BaseHTTPRequestHandler):
    def do_GET(self):
        body = PAGES.get(self.path)
        self.send_response(200 if body else 404)
        body = (body or '').encode()
        self.send_header('Content-Type', 'text/javascript' if
                         self.path.endswith('.js') else 'text/html')
        self.send_header('Content-Length', str(len(body)))
        self.end_headers()
        self.wfile.write(body)

    def log_message(self, *args):
        pass


http.server.ThreadingHTTPServer(('', int(sys.argv[1])), Page).serve_forever()
