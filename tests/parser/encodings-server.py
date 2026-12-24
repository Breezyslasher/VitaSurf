#!/usr/bin/env python3
"""Pages in legacy encodings (VitaSurf): /page/CODEC/LABEL/HOW for one in an
encoding, its label in a header, a meta or an http-equiv, with a script in the
same; /scripts, a windows-1252 page of scripts in others; and /, a Shift_JIS
page sent 97 bytes at a time, with a sheet, links, forms and requests.
Usage: encodings-server.py PORT. Its console lines are Chrome's."""
import http.server
import sys
import time
import urllib.parse

TEXT={'shift_jis':'日本語テスト','euc_jp':'日本語テスト','iso2022_jp':'日本語テスト','euc_kr':'한국어','gbk':'中文測試','gb18030':'中文測試\u1234','big5':'中文測試','koi8_r':'Русский','cp866':'Русский','cp1251':'Русский','utf-16':'日本','mac_roman':'é∞','cp874':'ไทย'}
SJ='漢字かな交じり文、表示テストソ能ア' 
def page(q):
    body=('<!doctype html><meta charset=shift_jis><title>表題</title><style>.x::before{content:"前"}</style><link rel=stylesheet href=/x.css><p id=t>'+SJ*400+'</p><p class=x id=x>x</p><p class=y id=y>y</p>'
    '<a id=a href="/r?q=日&amp;w=é">a</a><form id=f action=/r><input name=q value="日本語\u20ac髙é"><input type=hidden name=_charset_></form>'
    '<form id=g action=/r method=post enctype=multipart/form-data accept-charset="nosuch euc-jp"><input name="名" value="日本語"></form><iframe name=fr id=fr></iframe>').encode('shift_jis','xmlcharrefreplace')
    js=r'''<script>
function L(){console.log('encodings: '+Array.prototype.join.call(arguments,' '));}
var T="\u6f22\u5b57\u304b\u306a\u4ea4\u3058\u308a\u6587\u3001\u8868\u793a\u30c6\u30b9\u30c8\u30bd\u80fd\u30a2",s='';for(var i=0;i<400;i++)s+=T;
L('text',document.getElementById('t').textContent===s,escape(document.title));
L('css',escape(getComputedStyle(document.getElementById('x'),'::before').content),escape(getComputedStyle(document.getElementById('y'),'::before').content));
L('href',document.getElementById('a').search);
L('url',new URL('/r?q=\u65e5','http://a.b/').search);
function X(n,u,m,f){var x=new XMLHttpRequest();x.open('GET',u);if(m)x.overrideMimeType(m);x.onload=function(){L(n,escape(x.responseText));f&&f();};x.send();}
X('xhr','/t.txt');X('xhr2','/t2.txt');X('xud','/t2.txt','text/plain; charset=x-user-defined');X('xhrq','/r?q=\u65e5');
fetch('/t.txt').then(function(r){return r.text()}).then(function(t){L('fetch',escape(t))});
onload=function(){ var fr=document.getElementById('fr'),f=document.getElementById('f');f.target='fr';
 fr.onload=function(){L('get',fr.contentDocument.body.textContent);fr.onload=function(){L('post',fr.contentDocument.body.textContent);
  fr.onload=function(){L('click',fr.contentDocument.body.textContent);};var a=document.getElementById('a');a.target='fr';a.click();};
  var g=document.getElementById('g');g.target='fr';g.submit();};f.submit();};
</script>'''
    return body+js.encode('shift_jis')
class H(http.server.BaseHTTPRequestHandler):
    protocol_version='HTTP/1.1'
    def out(s,t,b,chunk=0):
        s.send_response(200);s.send_header('Content-Type',t);s.send_header('Content-Length',str(len(b)));s.end_headers()
        if chunk:
            for i in range(0,len(b),chunk): s.wfile.write(b[i:i+chunk]);s.wfile.flush();time.sleep(0.0005)
        else: s.wfile.write(b)
    def do_GET(s):
        p=s.path
        if p.startswith('/page/'):
            codec,label,how=p.split('/')[2:5]
            js="console.log('encodings: page %s '+document.characterSet+' '+(document.getElementById('t').textContent===\"%s\"));"%(label,''.join('\\u%04x'%ord(c) for c in TEXT[codec]))
            if how=='js':
                s.out('text/javascript',("var t='%s';console.log('encodings: script %s '+escape(t));"%(TEXT[codec],label)).encode(codec));return
            head={'meta':'<meta charset="%s">'%label,'http':'<meta http-equiv="Content-Type" content="text/html; charset=%s">'%label,'header':''}[how]
            s.out('text/html'+('; charset='+label if how=='header' else ''),('<!doctype html>'+head+'<p id=t>'+TEXT[codec]+'</p><script>'+js+'</script><script src="/page/'+codec+'/'+label+'/js"></script>').encode(codec))
        elif p=='/scripts': s.out('text/html',b'<!doctype html><meta charset=windows-1252><script src=/s/none></script><script src=/s/named charset=utf-8></script><script src=/s/utf8></script><script src=/s/bad></script><script src=/s/utf16></script><script src=/s/bom charset=shift_jis></script><script src=/s/sjis charset=sjis></script><script type=module src=/s/none></script>')
        elif p.startswith('/s/'):
            n=p[3:]
            t="console.log('encodings: script in %s '+escape('\u00e9\u65e5'))"%n
            s.out('text/javascript'+('; charset=utf-8' if n in ('utf8','bad') else ''),b"console.log('encodings: script in bad '+escape('\xff\xe3\x81x'))" if n=='bad' else t.encode({'none':'utf-8','named':'utf-8','utf8':'utf-8','utf16':'utf-16','bom':'utf-8-sig','sjis':'shift_jis'}[n],'ignore'))
        elif p=='/': s.out('text/html',page(0),97)
        elif p.startswith('/r'): s.out('text/html',('<body>'+p.replace('&','&amp;')).encode('latin1'))
        elif p=='/x.css': s.out('text/css','.y::before{content:"後"}'.encode('shift_jis'))
        elif p=='/t.txt': s.out('text/plain; charset=shift_jis','日本'.encode('shift_jis'))
        elif p=='/t2.txt': s.out('text/plain','日本'.encode('shift_jis'))
        elif p=='/child': s.out('text/html',b'<p>child')
        else: s.out('text/plain',b'')
    def do_POST(s):
        b=s.rfile.read(int(s.headers['Content-Length'])).decode('latin1')
        bd=s.headers['Content-Type'].split('boundary=')[1]
        s.out('text/html',('<body>'+urllib.parse.quote(b.replace(bd,'B'),safe=' =;"-')).encode())
    def log_message(s,*a):pass
http.server.ThreadingHTTPServer(('127.0.0.1',int(sys.argv[1])),H).serve_forever()
