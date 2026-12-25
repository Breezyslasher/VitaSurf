#!/usr/bin/env python3
"""Forms for logins-page-test.sh: each field named on the command line of its
address (?focus=id) has the focus, and the page says what it hears."""
import http.server, sys

PAGE = b"""<!DOCTYPE html><meta charset=utf-8><title>logins</title>
<form id=f1><input id=other name=search_term><input id=u1 name=login value=ann><input type=password id=p1 value=secret>
<input type=checkbox><button>Sign in</button></form>
<form id=f2 autocomplete=off><input id=plain name=comment value=hi><input id=off name=email></form>
<div id=d3></div>
<form id=f4><input id=mail type=email name=x value="me@x.example"></form>
<form id=f5><input id=first name="first_name" value=Ann><input id=zip autocomplete="shipping postal-code" value=1234>
<input id=code autocomplete=one-time-code value=99><input id=card autocomplete=cc-number value=4111><input id=q name=q value=cats></form>
<form id=f6><input id=u6 name=user value=bob><input type=password id=old value=was><input type=password id=new value=is>
<input type=password id=again value=is></form>
<form id=f7><input id=u7 value=bob><input type=password id=n7 autocomplete=new-password value=fresh></form>
<form id=f8><input style="display:none" id=trap value=trap><input id=u8 value=kim><input type=password id=p8 value=pw>
<input style="display:none" type=password value=hidden></form>
<script>
var log = [], only = new URLSearchParams(location.search);
/* a field as React keeps one: its own value, over the interface's */
function tracked(i){
 var d = Object.getOwnPropertyDescriptor(HTMLInputElement.prototype, 'value'), seen = i.value;
 Object.defineProperty(i, 'value', { configurable: true, get: function(){ return d.get.call(i); },
  set: function(v){ seen = v; d.set.call(i, v); } });
 i.addEventListener('input', function(){ if (d.get.call(i) !== seen){ seen = d.get.call(i); log.push(i.id + '=' + seen); } });
 i.addEventListener('change', function(e){ log.push('change ' + i.id + ' ' + e.isTrusted); });
}
[].forEach.call(document.querySelectorAll('input'), tracked);
var keep = only.get('only');
if (keep) [].forEach.call(document.querySelectorAll('form'), function(f){ if (f.id !== keep) f.remove(); });
addEventListener('load', function(){ setTimeout(function(){ document.getElementById(only.get('focus')).focus(); }, 100); });
function said(){ console.log('LG heard: ' + log.join(',')); }
</script>"""


class H(http.server.BaseHTTPRequestHandler):
    def do_GET(self):
        self.send_response(200)
        self.send_header("Content-Type", "text/html")
        self.send_header("Content-Length", str(len(PAGE)))
        self.end_headers()
        self.wfile.write(PAGE)

    def log_message(self, *a):
        pass


http.server.ThreadingHTTPServer(("127.0.0.1", int(sys.argv[1])), H).serve_forever()
