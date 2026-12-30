#!/usr/bin/env python3
"""What performance says a page has loaded.

    python3 tests/dom/resource-server.py 8004

then load http://localhost:8004/, which comes slowly and loads one of each
kind, one of them from 127.0.0.1, another origin, and says PASS or FAIL on its console; the
values are Chrome's and Firefox's.
"""
import gzip, http.server, sys, time

PORT = int(sys.argv[1]) if len(sys.argv) > 1 else 8004
PAGE = """<!doctype html><title>resources</title>
<link rel=stylesheet href=/a.css><script src=/b.js></script>
<img src=/c.svg width=5 height=5><img src="http://127.0.0.1:%d/other.svg" width=5 height=5>
<iframe src=/d.html></iframe>
<script>
var first = performance.now(), atHead = performance.getEntriesByType('navigation')[0].toJSON();
</script><script>
function is(name, got, want) {
  got = JSON.stringify(got); want = JSON.stringify(want);
  console.log((got === want ? 'PASS ' : 'FAIL ') + name +
    (got === want ? '' : ' got ' + got + ' want ' + want));
}
var seen = [], of = n => performance.getEntriesByName(new URL(n, location).href, 'resource')[0];
is('at once', of('/b.js') && of('/b.js').initiatorType, 'script');
new PerformanceObserver(l => l.getEntries().forEach(e => seen.push(new URL(e.name).pathname)))
  .observe({type: 'resource', buffered: true});
is('it is supported', PerformanceObserver.supportedEntryTypes.includes('resource'), true);
onload = async () => {
  await (await fetch('/e.txt')).text();
  await new Promise(r => { var x = new XMLHttpRequest; x.open('GET', '/f.txt'); x.onloadend = r; x.send(); });
  await new Promise(r => setTimeout(r, 300));
  is('what each is', ['/a.css', '/b.js', '/c.svg', '/d.html', '/e.txt', '/f.txt'].map(n => (of(n) || {}).initiatorType),
    ['link', 'script', 'img', 'iframe', 'fetch', 'xmlhttprequest']);
  var e = of('/e.txt'), o = of('http://127.0.0.1:%d/other.svg');
  is('its kind', [String(e), e instanceof PerformanceResourceTiming, e.entryType, Object.keys(e).length],
    ['[object PerformanceResourceTiming]', true, 'resource', 0]);
  is('its times are in order', e.startTime > 0 && e.startTime <= e.fetchStart && e.fetchStart <= e.requestStart &&
    e.requestStart <= e.responseStart && e.responseStart <= e.responseEnd && e.responseEnd <= performance.now() &&
    Math.abs(e.duration - (e.responseEnd - e.startTime)) < 0.01, true);
  is('its size', [e.encodedBodySize, e.decodedBodySize, e.transferSize, e.responseStatus], [5, 5, 305, 200]);
  is("another origin's", [o.requestStart, o.responseStart, o.transferSize, o.encodedBodySize, o.responseEnd >= o.startTime],
    [0, 0, 0, 0, true]);
  is('an observer', ['/a.css', '/b.js', '/e.txt', '/f.txt'].map(n => seen.filter(x => x === n).length), [1, 1, 1, 1]);
  is('in the order they began', (l => l.every((x, i) => !i || l[i - 1].startTime <= x.startTime))(performance.getEntriesByType('resource')), true);
  var n = performance.getEntriesByType('navigation')[0], T = performance.timing;
  is('the page counts from when it was asked for', [first > 280, atHead.responseStart > 280, atHead.responseEnd,
    Math.abs(performance.timeOrigin + performance.now() - Date.now()) < 20], [true, true, 0, true]);
  is("the page's own times are in order", n.responseStart <= n.responseEnd && n.responseEnd > 580 &&
    n.responseEnd <= n.domInteractive && n.domInteractive <= n.loadEventEnd && T.responseEnd - T.navigationStart > 580, true);
  is("the page's own answer", [n.nextHopProtocol, n.responseStatus, n.encodedBodySize, n.transferSize - n.encodedBodySize],
    ['http/1.0', 200, SIZE, 300]);
  is("the page's request, by the network's own clock", [0 < n.requestStart, n.requestStart < n.responseStart - 250,
    n.fetchStart <= n.domainLookupStart && n.domainLookupStart <= n.domainLookupEnd && n.domainLookupEnd <= n.connectStart &&
    n.connectStart <= n.connectEnd && n.connectEnd <= n.requestStart, n.secureConnectionStart,
    T.requestStart >= T.navigationStart && T.requestStart < T.responseStart - 250], [true, true, true, 0, true]);
  await (await fetch('/z.txt')).text();
  await new Promise(r => setTimeout(r, 200));
  var z = of('/z.txt');
  is('the size of what came packed', [z.encodedBodySize, z.decodedBodySize, z.transferSize], [ZLEN, 90000, ZLEN + 300]);
  var s = (await (await fetch('/slow.txt')).text(), await new Promise(r => setTimeout(r, 200)), of('/slow.txt'));
  is('one that was thought about', [s.requestStart < s.responseStart - 250, s.connectEnd <= s.requestStart], [true, true]);
  is("a resource's protocol", [e.nextHopProtocol, o.nextHopProtocol], ['http/1.0', '']);
  performance.clearResourceTimings();
  is('cleared', performance.getEntriesByType('resource').length, 0);
  console.log('DONE');
};
</script>""" % (PORT, PORT)
PACKED = gzip.compress(b"vitasurf " * 10000, mtime=0)
PAGE = PAGE.replace("ZLEN", str(len(PACKED)))
PAGE = PAGE.replace("SIZE", str(len(PAGE)).rjust(4))
SVG = b"<svg xmlns='http://www.w3.org/2000/svg' width='5' height='5'/>"


class Handler(http.server.BaseHTTPRequestHandler):
    def log_message(self, *args):
        pass

    def do_GET(self):
        ctype, body = {
            "/": ("text/html", PAGE.encode()), "/a.css": ("text/css", b"p{}"),
            "/b.js": ("text/javascript", b"1"), "/c.svg": ("image/svg+xml", SVG),
            "/other.svg": ("image/svg+xml", SVG), "/d.html": ("text/html", b"<p>d"),
        }.get(self.path, ("text/plain", b"hello"))
        if self.path == "/z.txt":
            body = PACKED
        if self.path in ("/", "/slow.txt"):	# thought about; "/" is sent in two parts
            time.sleep(0.3)
        self.send_response(200)
        if self.path == "/z.txt":
            self.send_header("Content-Encoding", "gzip")
        self.send_header("Content-Type", ctype)
        self.send_header("Content-Length", str(len(body)))
        self.end_headers()
        if self.path == "/":
            half = body.index(b"onload =")
            self.wfile.write(body[:half - 40])
            self.wfile.flush()
            time.sleep(0.3)
            body = body[half - 40:]
        self.wfile.write(body)


http.server.ThreadingHTTPServer(("127.0.0.1", PORT), Handler).serve_forever()
