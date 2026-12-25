#!/usr/bin/env python3
# A page whose sheets are of two origins, for linked-rules-test.sh. Usage:
# linked-rules-server.py port
import http.server
import sys

PAGE = '''<!doctype html>
<link rel=stylesheet href="/own.css" id=own>
<link rel=stylesheet href="http://localhost:%(port)d/own.css" id=other>
<link rel=stylesheet href="http://localhost:%(port)d/open.css" id=nocors>
<link rel=stylesheet href="http://localhost:%(port)d/open.css?2" crossorigin id=open>
<link rel=stylesheet href="/gone.css" id=gone>
<link rel=stylesheet href="/importer.css" id=importer>
<script>
function say(what, f) {
	var is;
	try { is = f(); } catch (e) { is = e.name + ': ' + e.message; }
	console.log('rules: ' + what + ': ' + is);
}
function sheet(id) { return document.getElementById(id).sheet; }
addEventListener('load', function () {
	say('own', function () { return sheet('own').cssRules.length; });
	say('other', function () { return sheet('other').cssRules.length; });
	say('other rules', function () { return sheet('other').rules.length; });
	say('other insert', function () { return sheet('other').insertRule('a{}', 0); });
	say('other delete', function () { return sheet('other').deleteRule(0); });
	say('not asked for with CORS', function () { return sheet('nocors').cssRules.length; });
	say('with CORS', function () { return sheet('open').cssRules.length; });
	say('not found', function () { return sheet('gone').cssRules.length; });
	say('imported', function () { return sheet('importer').cssRules[0].styleSheet.cssRules.length; });
	say('imported of the other', function () { return sheet('importer').cssRules[1].styleSheet.cssRules.length; });
	var late = document.createElement('link');
	late.rel = 'stylesheet';
	late.href = '/slow.css';
	document.head.appendChild(late);
	say('not there yet', function () { return late.sheet + ' of ' + document.styleSheets.length; });
	late.onload = function () {
		say('there', function () { return late.sheet.cssRules.length + ' of ' + document.styleSheets.length; });
		var was = late.sheet;
		late.href = '/own.css';
		late.onload = function () {
			say('another', function () { return (late.sheet === was) + ' ' + late.sheet.cssRules.length; });
			console.log('rules: done');
		};
	};
});
</script>
'''


class Handler(http.server.BaseHTTPRequestHandler):
    def do_GET(self):
        path = self.path.split('?')[0]
        kind, extra, code = 'text/css', {}, 200
        if path == '/':
            kind, text = 'text/html', PAGE % {'port': self.server.server_port}
        elif path == '/own.css':
            text = '.a{color:red}.b{color:blue}'
        elif path == '/open.css':
            text, extra = '.a{color:red}', {'Access-Control-Allow-Origin': '*'}
        elif path == '/slow.css':
            text = '.a{color:red}.b{color:blue}.c{color:green}'
        elif path == '/importer.css':
            text = ('@import "/own.css";@import "http://localhost:%d/own.css";'
                    '.d{color:red}' % self.server.server_port)
        else:
            kind, text, code = 'text/html', '<p>.x{} no such page', 404
        self.send_response(code)
        self.send_header('Content-Type', kind)
        self.send_header('Content-Length', str(len(text)))
        for k, v in extra.items():
            self.send_header(k, v)
        self.end_headers()
        self.wfile.write(text.encode())

    def log_message(self, *args):
        pass


http.server.ThreadingHTTPServer(('127.0.0.1', int(sys.argv[1])),
                                Handler).serve_forever()
