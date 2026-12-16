#!/usr/bin/env python3
r"""A page whose objects come from one HTTP/2 host and eight HTTP/1.1 hosts,
each answer held back, to see how NetSurf's fetch slots are shared.

    python3 -m pip install h2       (once, into a venv if need be)
    python3 tests/fetch/h2-slots-server.py 8443 /tmp/h2slots

Needs the openssl command, which makes a certificate for h2.test and
a.test to h.test in the directory given; hand it to the browser as its
CA bundle (the native harness: EXTRA=--ca_bundle=/tmp/h2slots/cert.pem).
The names must reach 127.0.0.1: the harness uses the system's resolver,
so put them in /etc/hosts for the run (a build with VitaSurf's own
resolver can ask the DNS server this also runs on 127.0.0.1:5354, which
answers every name under .test, through VITASURF_DNS_SERVER), and keep
them from any proxy (no_proxy=.test).

Then open https://h2.test:8443/ .

h2.test:8443 answers over HTTP/2 alone; a.test to h.test on the next
port over HTTP/1.1 alone. The page asks for 48 images from the first
and 6 from each of the others, every answer held 400 ms, and logs
"h2-slots: N images in T ms, F failed" once each has sent load or error
(an <img>'s events, object.c), then "h2-slots: done". max_fetchers is 24
and max_fetchers_per_host 5 in the harness, 6 on the Vita. An HTTP/2
host known as one holds one of the usual slots, for its connection, and
its other fetches are extra streams (fetch_choose_and_dispatch in
content/fetch.c, VitaSurf), so the HTTP/1.1 hosts can have every other
usual slot. In the native harness, whose transfers end at once, the
old order and this one both had 24 HTTP/1.1 and 48 HTTP/2 requests in
flight at most and took about 2.1 s; what it does on the Vita, where a
transfer holds its slot for seconds while script runs, is for its log,
whose "net: a fetch to ... waited" lines say what held the slots.

https://h2.test:8443/?busy=3000 asks for the same images, the HTTP/2
ones from h2i.test (the same server under another name), and then runs
a script for three seconds. h2i.test is not yet known to answer over
HTTP/2 when the images are asked for, so five of them go out (six on
the Vita) and the rest queue. Their first answer comes 400 ms in, while
the script still runs; the pump inside it notes the host as one that
multiplexes from the headers curl holds, and the queued images go out
there and then (fetch_curl_note_mux_held in curl.c, VitaSurf), where
they had waited for the script to end: the log had "net: a fetch to
h2i.test waited 3... ms for a slot" for each of them, and now has none.
"""
import asyncio, os, ssl, subprocess, sys

PORT = int(sys.argv[1]) if len(sys.argv) > 1 else 8443
DIR = sys.argv[2] if len(sys.argv) > 2 else '/tmp/h2slots'
DELAY = 0.4
H2N, H1HOSTS, H1N = 48, ['a.test', 'b.test', 'c.test', 'd.test',
                         'e.test', 'f.test', 'g.test', 'h.test'], 6
DNS_PORT = 5354

GIF = (b'GIF89a\x01\x00\x01\x00\x80\x00\x00\x00\x00\x00\xff\xff\xff!'
       b'\xf9\x04\x01\x00\x00\x00\x00,\x00\x00\x00\x00\x01\x00\x01\x00'
       b'\x00\x02\x02D\x01\x00;')


def page(busy=0):
    # a busy page's HTTP/2 images come from a name not yet seen to
    # answer over HTTP/2, as the page's own host already has
    h2host = 'h2i.test' if busy else 'h2.test'
    imgs = ['https://%s:%d/i/%d' % (h2host, PORT, i) for i in range(H2N)]
    for h in H1HOSTS:
        imgs += ['https://%s:%d/i/%d' % (h, PORT + 1, i)
                 for i in range(H1N)]
    spin = ('var e = Date.now() + %d; while (Date.now() < e) {}'
            ' console.log("h2-slots: busy done");' % busy) if busy else ''
    return ('<!DOCTYPE html><meta charset="utf-8"><title>h2 slots</title>'
            '<body><script>var t0 = performance.now(), left = %d, bad = 0;'
            'function one(ok) { if (!ok) bad++; if (--left) return;'
            ' console.log("h2-slots: %d images in " +'
            ' Math.round(performance.now() - t0) + " ms, " + bad +'
            ' " failed"); console.log("h2-slots: done"); }'
            '%s.forEach(function (u) {'
            ' var i = document.createElement("img"); i.width = i.height = 1;'
            ' i.onload = function () { one(true); };'
            ' i.onerror = function () { one(false); };'
            ' i.src = u; document.body.appendChild(i); });'
            '%s'
            'setTimeout(function () { console.log("h2-slots: " + left +'
            ' " still waiting after 10 s"); }, 10000);</script>'
            % (len(imgs), len(imgs), repr(imgs).replace("'", '"'),
               spin)).encode()


def make_cert():
    os.makedirs(DIR, exist_ok=True)
    cert, key = os.path.join(DIR, 'cert.pem'), os.path.join(DIR, 'key.pem')
    if not os.path.exists(cert):
        san = ','.join('DNS:' + h for h in ['h2.test', 'h2i.test'] +
                       H1HOSTS)
        subprocess.run(['openssl', 'req', '-x509', '-newkey', 'rsa:2048',
                        '-nodes', '-keyout', key, '-out', cert, '-days',
                        '2', '-subj', '/CN=localhost', '-addext',
                        'subjectAltName=' + san], check=True,
                       capture_output=True)
    return cert, key


async def h2_conn(reader, writer):
    import h2.config, h2.connection, h2.events
    conn = h2.connection.H2Connection(
        config=h2.config.H2Configuration(client_side=False))
    conn.initiate_connection()
    writer.write(conn.data_to_send())

    async def answer(sid, path):
        if path.startswith('/i/'):
            await asyncio.sleep(DELAY)
            body, ctype = GIF, 'image/gif'
        else:
            busy = path.split('busy=')[1] if 'busy=' in path else '0'
            body, ctype = page(int(busy) if busy.isdigit() else 0), \
                'text/html'
        conn.send_headers(sid, [(':status', '200'),
                                ('content-type', ctype),
                                ('content-length', str(len(body)))])
        conn.send_data(sid, body, end_stream=True)
        writer.write(conn.data_to_send())
        await writer.drain()

    while True:
        data = await reader.read(65536)
        if not data:
            break
        for ev in conn.receive_data(data):
            if isinstance(ev, h2.events.RequestReceived):
                path = dict(ev.headers).get(b':path', b'/').decode()
                asyncio.ensure_future(answer(ev.stream_id, path))
        writer.write(conn.data_to_send())
        await writer.drain()
    writer.close()


async def h1_conn(reader, writer):
    while True:
        line = await reader.readline()
        if not line:
            break
        path = line.split()[1].decode() if len(line.split()) > 1 else '/'
        while (await reader.readline()) not in (b'\r\n', b''):
            pass
        await asyncio.sleep(DELAY)
        writer.write(b'HTTP/1.1 200 OK\r\nContent-Type: image/gif\r\n'
                     b'Content-Length: %d\r\n\r\n' % len(GIF) + GIF)
        await writer.drain()
    writer.close()


class Dns(asyncio.DatagramProtocol):
    """Every A query for a name under .test is 127.0.0.1."""
    def connection_made(self, transport):
        self.t = transport

    def datagram_received(self, d, addr):
        i, labels = 12, []
        while d[i]:
            labels.append(d[i + 1:i + 1 + d[i]].decode())
            i += 1 + d[i]
        q = d[12:i + 5]
        qtype = int.from_bytes(d[i + 1:i + 3], 'big')
        ok = labels[-1:] == ['test'] and qtype == 1
        head = d[:2] + (b'\x81\x80' if ok else b'\x81\x83') + \
            b'\x00\x01' + (b'\x00\x01' if ok else b'\x00\x00') + \
            b'\x00\x00\x00\x00'
        ans = (b'\xc0\x0c\x00\x01\x00\x01\x00\x00\x00\x3c\x00\x04'
               b'\x7f\x00\x00\x01') if ok else b''
        self.t.sendto(head + q + ans, addr)


async def main():
    cert, key = make_cert()
    c2 = ssl.SSLContext(ssl.PROTOCOL_TLS_SERVER)
    c2.load_cert_chain(cert, key)
    c2.set_alpn_protocols(['h2'])
    c1 = ssl.SSLContext(ssl.PROTOCOL_TLS_SERVER)
    c1.load_cert_chain(cert, key)
    c1.set_alpn_protocols(['http/1.1'])
    s2 = await asyncio.start_server(h2_conn, '127.0.0.1', PORT, ssl=c2)
    servers = [s2, await asyncio.start_server(h1_conn, '127.0.0.1',
                                              PORT + 1, ssl=c1)]
    loop = asyncio.get_running_loop()
    await loop.create_datagram_endpoint(Dns, local_addr=('127.0.0.1',
                                                         DNS_PORT))
    print('https://h2.test:%d/  CA %s  DNS 127.0.0.1:%d' %
          (PORT, cert, DNS_PORT), flush=True)
    await asyncio.gather(*(s.serve_forever() for s in servers))


asyncio.run(main())
