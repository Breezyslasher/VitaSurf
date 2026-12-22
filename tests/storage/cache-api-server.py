#!/usr/bin/env python3
"""The Cache API (vita/js/cache.js), in any browser: /  prints a line a case.

  python3 tests/storage/cache-api-server.py [PORT]

Run it in Chrome and in the harness and compare: the lines are the same.
/again, opened after /, reads what / left in its caches.
"""
import http.server
import sys

PAGE = r"""<!DOCTYPE html><title>cache api</title><pre id=o></pre><script>
var n = 0;
function say(k, v){ console.log('cache: ' + k + ' = ' + v); document.getElementById('o').textContent += k + ' = ' + v + '\n'; }
async function t(k, f){ try { say(k, await f()); } catch (e) { say(k, 'threw ' + e.name); } }
(async function(){
 var again = location.pathname === '/again';
 if (again) {
  await t('names kept', async () => (await caches.keys()).join());
  await t('body kept', async () => (await (await caches.match('/a.txt')).text()));
  console.log('cache: done'); return;
 }
 for (var k of await caches.keys()) await caches.delete(k);
 await t('shape', () => [typeof caches, String(caches), typeof Cache, Cache.length, CacheStorage.prototype.match.length, Cache.prototype.put.length, Cache.prototype.matchAll.length, Object.keys(caches).length].join());
 await t('illegal constructor', () => new Cache());
 await t('illegal this', () => Cache.prototype.keys.call({}));
 await t('has none', () => caches.has('v1'));
 var c = await caches.open('v1');
 await t('has', () => caches.has('v1'));
 await t('open again, same object', async () => (await caches.open('v1')) === c);
 await t('put', async () => String(await c.put('/a.txt', new Response('hello', {headers: {'X-A': '1', 'Content-Type': 'text/plain'}}))));
 await t('match', async () => { var r = await c.match('/a.txt'); return [r.status, r.headers.get('x-a'), r.ok, await r.text()].join(); });
 await t('match twice', async () => { var a = await c.match('/a.txt'), b = await c.match('/a.txt'); return (a !== b) + await a.text() + await b.text(); });
 await t('absolute', async () => (await c.match(location.origin + '/a.txt')) !== undefined);
 await t('fragment', async () => (await c.match('/a.txt#x')) !== undefined);
 await t('search', async () => (await c.match('/a.txt?q')) === undefined);
 await t('ignoreSearch', async () => (await c.match('/a.txt?q', {ignoreSearch: true})) !== undefined);
 await t('POST does not match', async () => (await c.match(new Request('/a.txt', {method: 'POST'}))) === undefined);
 await t('ignoreMethod', async () => (await c.match(new Request('/a.txt', {method: 'POST'}), {ignoreMethod: true})) !== undefined);
 await t('put POST', () => c.put(new Request('/b', {method: 'POST'}), new Response('')));
 await t('put data:', () => c.put('data:,x', new Response('')));
 await t('put 206', () => c.put('/b', new Response('', {status: 206})));
 await t('put Vary *', () => c.put('/b', new Response('', {headers: {Vary: 'a, *'}})));
 await t('put used', async () => { var r = new Response('x'); await r.text(); return c.put('/b', r); });
 await t('put uses the body', async () => { var r = new Response('x'); await c.put('/used', r); return r.bodyUsed; });
 await t('put not a response', () => c.put('/b', {}));
 await t('put one argument', () => c.put('/b'));
 await t('replace', async () => { await c.put('/a.txt', new Response('second')); return (await c.matchAll('/a.txt')).length + await (await c.match('/a.txt')).text(); });
 await t('vary', async () => { await c.put(new Request('/v', {headers: {'X-L': 'en'}}), new Response('en', {headers: {Vary: 'X-L'}})); await c.put(new Request('/v', {headers: {'X-L': 'fr'}}), new Response('fr', {headers: {Vary: 'X-L'}})); return (await c.matchAll('/v')).length + ',' + (await c.matchAll('/v', {ignoreVary: true})).length + ',' + await (await c.match(new Request('/v', {headers: {'X-L': 'fr'}}))).text(); });
 await t('bytes', async () => { var b = new Uint8Array(256).map((x, i) => i); await c.put('/bytes', new Response(b)); var g = new Uint8Array(await (await c.match('/bytes')).arrayBuffer()); return g.length + ',' + g.every((x, i) => x === i); });
 await t('keys', async () => (await c.keys()).map(r => new URL(r.url).pathname + ' ' + r.method).join());
 await t('keys of one', async () => (await c.keys('/a.txt')).length);
 await t('add', async () => { await c.add('/file'); var r = await c.match('/file'); return r.status + r.headers.get('x-file') + await r.text() + new URL(r.url).pathname; });
 await t('add 404', () => c.add('/missing'));
 await t('addAll, one missing', async () => { var e; try { await c.addAll(['/two', '/missing']); } catch (x) { e = x.name; } return e + ((await c.match('/two')) === undefined); });
 await t('addAll duplicates', () => c.addAll(['/two', '/two']));
 await t('addAll', async () => { await c.addAll(['/two', '/three']); return (await c.matchAll()).length; });
 await t('delete', async () => [await c.delete('/two'), await c.delete('/two')].join());
 await t('delete with a search', async () => [await c.delete('/three?x'), await c.delete('/three?x', {ignoreSearch: true})].join());
 var d = await caches.open('v2');
 await d.put('/a.txt', new Response('other'));
 await d.put('/only2', new Response('two'));
 await t('storage match', async () => await (await caches.match('/a.txt')).text() + await (await caches.match('/only2')).text());
 await t('storage match, a name', async () => await (await caches.match('/a.txt', {cacheName: 'v2'})).text());
 await t('storage match, no such name', async () => await caches.match('/a.txt', {cacheName: 'v9'}));
 await t('names in order', async () => { await caches.open('10'); await caches.open('2'); return (await caches.keys()).join(); });
 await t('deleted cache', async () => { var r = [await caches.delete('v2'), await caches.delete('v2'), await caches.has('v2')]; return r.join() + await (await d.match('/only2')).text(); });
 await t('undefined key', async () => (await c.match(undefined)) === undefined);
 await caches.delete('10'); await caches.delete('2');
 console.log('cache: done');
})();
</script>"""


class H(http.server.BaseHTTPRequestHandler):
    def do_GET(self):
        p = self.path.split('?')[0]
        code, kind, body = 200, 'text/plain', b'served ' + p.encode()
        if p in ('/', '/again'):
            kind, body = 'text/html', PAGE.encode()
        elif p not in ('/file', '/two', '/three'):
            code = 404
        self.send_response(code)
        self.send_header('Content-Type', kind)
        self.send_header('Content-Length', str(len(body)))
        self.send_header('X-File', 'yes')
        self.end_headers()
        self.wfile.write(body)

    def log_message(self, *a):
        pass


http.server.ThreadingHTTPServer(('127.0.0.1', int(sys.argv[1]) if len(sys.argv) > 1 else 8791), H).serve_forever()
