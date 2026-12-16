#!/usr/bin/env python3
r"""Media elements (vita/media, the prelude's HTMLMediaElement, VitaSurf).

    python3 -I tests/media/media-server.py 8790 [DIR]

DIR holds the media served (made with ffmpeg if missing): v.mp4, a 4 s
320x180 H.264 and AAC video, and a.mp3, a 3 s tone. Then open
http://127.0.0.1:8790/ and the pages it links. Each page logs its events
in order and PASS or FAIL lines, as Chrome gives them, then "media:
done". The server answers Range requests with 206, as a web server does,
and /norange/ paths with the whole file and 200.
"""
import os, re, subprocess, sys
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer

PORT = int(sys.argv[1]) if len(sys.argv) > 1 else 8790
DIR = sys.argv[2] if len(sys.argv) > 2 else os.path.join(
    os.path.dirname(os.path.abspath(__file__)), 'media-out')


def make_media():
    os.makedirs(DIR, exist_ok=True)
    ff = ['ffmpeg', '-hide_banner', '-loglevel', 'error', '-y']
    v = os.path.join(DIR, 'v.mp4')
    if not os.path.exists(v):
        subprocess.check_call(ff + [
            '-f', 'lavfi', '-i', 'testsrc2=size=320x180:rate=25',
            '-f', 'lavfi', '-i', 'sine=frequency=440:sample_rate=44100',
            '-t', '4', '-c:v', 'libx264', '-profile:v', 'main',
            '-pix_fmt', 'yuv420p', '-c:a', 'aac', '-movflags', '+faststart',
            v])
    a = os.path.join(DIR, 'a.mp3')
    if not os.path.exists(a):
        subprocess.check_call(ff + [
            '-f', 'lavfi', '-i', 'sine=frequency=440:sample_rate=44100',
            '-t', '3', '-c:a', 'libmp3lame', '-b:a', '128k', a])


COMMON = r'''<!DOCTYPE html><meta charset="utf-8">
<style>body{margin:0}</style><body><script>
var log = [];
function t(label, got, want) {
  console.log('media: ' + label + (got === want ? ' PASS' : ' FAIL ' + got + ' want ' + want));
}
function near(label, got, want, slack) {
  console.log('media: ' + label + (Math.abs(got - want) <= slack ? ' PASS' : ' FAIL ' + got + ' want ' + want));
}
var EVENTS = ['loadstart','progress','suspend','abort','error','emptied','stalled',
  'loadedmetadata','loadeddata','canplay','canplaythrough','playing','waiting',
  'seeking','seeked','ended','durationchange','timeupdate','play','pause',
  'ratechange','resize','volumechange'];
function watch(el, name) {
  EVENTS.forEach(function (e) {
    el.addEventListener(e, function (ev) {
      if (e === 'timeupdate' || e === 'progress') return;
      log.push(name + ':' + e);
    });
  });
}
function once(list, e) { return list.indexOf(e) >= 0; }
function before(list, a, b) { return list.indexOf(a) >= 0 && list.indexOf(a) < list.indexOf(b); }
</script>
'''

PAGES = {
    '/': COMMON + r'''<video id=v src="/v.mp4" controls muted autoplay></video>
<script>
var v = document.getElementById('v');
watch(v, 'v');
t('canPlayType mp4 avc1', v.canPlayType('video/mp4; codecs="avc1.4d401e, mp4a.40.2"'), 'probably');
t('canPlayType mp4', v.canPlayType('video/mp4'), 'maybe');
t('canPlayType hevc', v.canPlayType('video/mp4; codecs="hvc1.1.6.L93.B0"'), '');
t('canPlayType webm', v.canPlayType('video/webm; codecs="vp9"'), '');
t('canPlayType mp3', v.canPlayType('audio/mpeg'), 'maybe');
t('networkState at first', v.networkState === 2 || v.networkState === 3, true);
v.addEventListener('loadedmetadata', function () {
  near('duration', v.duration, 4, 0.05);
  t('videoWidth', v.videoWidth, 320);
  t('videoHeight', v.videoHeight, 180);
  t('readyState at loadedmetadata', v.readyState >= 1, true);
});
v.addEventListener('ended', function () {
  t('paused at the end', v.paused, true);
  t('ended', v.ended, true);
  near('currentTime at the end', v.currentTime, 4, 0.1);
  t('order: loadstart, durationchange, loadedmetadata, loadeddata, canplay',
    before(log, 'v:loadstart', 'v:loadedmetadata') &&
    before(log, 'v:durationchange', 'v:loadedmetadata') &&
    before(log, 'v:loadedmetadata', 'v:loadeddata') &&
    before(log, 'v:loadeddata', 'v:canplay'), true);
  t('play before playing', before(log, 'v:play', 'v:playing'), true);
  t('pause before ended', before(log, 'v:pause', 'v:ended'), true);
  t('buffered', v.buffered.length === 1 && v.buffered.end(0) > 3.9, true);
  t('seekable', v.seekable.length === 1 && Math.abs(v.seekable.end(0) - 4) < 0.05, true);
  console.log('media: events ' + log.join(' '));
  console.log('media: done');
});
</script>''',

    '/seek': COMMON + r'''<video id=v src="/v.mp4" preload=auto></video>
<script>
var v = document.getElementById('v'), seeks = 0;
watch(v, 'v');
v.addEventListener('loadedmetadata', function () { v.currentTime = 2.5; });
v.addEventListener('seeked', function () {
  seeks++;
  near('currentTime after the seek', v.currentTime, 2.5, 0.05);
  t('seeking after seeked', v.seeking, false);
  t('seeking then seeked', before(log, 'v:seeking', 'v:seeked'), true);
  v.muted = true;
  v.play().then(function () {
    t('play() resolved', true, true);
  });
});
v.addEventListener('ended', function () {
  near('ended at', v.currentTime, 4, 0.1);
  t('one seek', seeks, 1);
  console.log('media: events ' + log.join(' '));
  console.log('media: done');
});
</script>''',

    '/sources': COMMON + r'''<video id=v muted autoplay>
<source id=s1 src="/v.webm" type="video/webm; codecs=vp9">
<source id=s2 src="/missing.mp4" type="video/mp4">
<source id=s3 src="/v.mp4" type="video/mp4">
</video>
<script>
var v = document.getElementById('v'), errs = [];
watch(v, 'v');
['s1','s2','s3'].forEach(function (id) {
  document.getElementById(id).addEventListener('error', function () { errs.push(id); });
});
v.addEventListener('loadedmetadata', function () {
  t('currentSrc is the third', /\/v\.mp4$/.test(v.currentSrc), true);
  t('the first two sources heard error', errs.join(','), 's1,s2');
  t('no error on the element', v.error, null);
  console.log('media: done');
});
</script>''',

    '/error': COMMON + r'''<video id=v src="/missing.mp4"></video>
<audio id=a src="/notmedia"></audio>
<script>
var v = document.getElementById('v'), a = document.getElementById('a'), n = 0;
function done() { if (++n === 2) console.log('media: done'); }
v.addEventListener('error', function () {
  t('error code for a 404', v.error && v.error.code, 4);
  t('networkState after it', v.networkState, 3);
  v.play().catch(function (e) { t('play() rejects', e.name, 'NotSupportedError'); done(); });
});
a.addEventListener('error', function () {
  t('error code for HTML', a.error && a.error.code, 4);
  t('MediaError constant', a.error.MEDIA_ERR_SRC_NOT_SUPPORTED, 4);
  done();
});
</script>''',

    '/audio': COMMON + r'''<script>
var a = new Audio('/a.mp3'), started;
watch(a, 'a');
a.muted = true;
a.addEventListener('canplaythrough', function () {
  if (started) return;
  started = Date.now();
  a.play();
});
a.addEventListener('ended', function () {
  near('the sound played for its length (s)', (Date.now() - started) / 1000, 3, 0.4);
  near('duration', a.duration, 3, 0.1);
  t('audio has no videoWidth', a.videoWidth, undefined);
  console.log('media: events ' + log.join(' '));
  console.log('media: done');
});
</script>''',

    '/norange': COMMON + r'''<video id=v src="/norange/v.mp4" muted autoplay></video>
<script>
var v = document.getElementById('v');
watch(v, 'v');
v.addEventListener('ended', function () {
  near('played to the end without ranges', v.currentTime, 4, 0.1);
  console.log('media: done');
});
</script>''',

    '/size': COMMON + r'''<video id=a src="/v.mp4" preload=auto></video><br>
<video id=b src="/v.mp4" preload=auto style="width:640px;height:auto;width:640px"></video><br>
<video id=c width=200 height=50></video><br>
<canvas id=d style="width:600px"></canvas><br>
<video id=e src="/v.mp4" preload=none></video>
<script>
var a = document.getElementById('a'), b = document.getElementById('b');
function box(el) { var r = el.getBoundingClientRect(); return Math.round(r.width) + 'x' + Math.round(r.height); }
window.addEventListener('load', function () {
  t('a video with no metadata', box(document.getElementById('e')), '300x150');
  t('width and height attributes', box(document.getElementById('c')), '200x50');
  t('a canvas with a width keeps its ratio', box(document.getElementById('d')), '600x300');
  check();
});
var n = 0;
function check() {
  if (++n < 3) return;
  setTimeout(function () {
    t('a video at its picture size', box(a), '320x180');
    t('a video with a width keeps its ratio', box(b), '640x360');
    console.log('media: done');
  }, 100);
}
a.addEventListener('loadeddata', check);
b.addEventListener('loadeddata', check);
</script>''',

    '/sound': COMMON + r'''<video id=v src="/v.mp4"></video>
<script>
var v = document.getElementById('v');
setTimeout(function () {
  v.play().then(function () { t('play() with sound and no tap', 'resolved', 'rejected'); },
    function (e) { t('play() with sound and no tap', e.name, 'NotAllowedError');
      t('still paused', v.paused, true);
      console.log('media: done'); });
}, 300);
</script>''',
}


class H(BaseHTTPRequestHandler):
    def log_message(self, *a):
        pass

    def send_file(self, path, ctype, ranges):
        data = open(path, 'rb').read()
        rng = self.headers.get('Range')
        m = re.match(r'bytes=(\d+)-(\d*)', rng or '')
        if ranges and m:
            a = int(m.group(1))
            b = int(m.group(2)) if m.group(2) else len(data) - 1
            if a >= len(data):
                self.send_response(416)
                self.send_header('Content-Range', 'bytes */%d' % len(data))
                self.end_headers()
                return
            b = min(b, len(data) - 1)
            self.send_response(206)
            self.send_header('Content-Range', 'bytes %d-%d/%d' % (a, b, len(data)))
            self.send_header('Content-Length', str(b - a + 1))
            self.send_header('Content-Type', ctype)
            self.send_header('Accept-Ranges', 'bytes')
            self.end_headers()
            self.wfile.write(data[a:b + 1])
            return
        self.send_response(200)
        self.send_header('Content-Length', str(len(data)))
        self.send_header('Content-Type', ctype)
        self.end_headers()
        self.wfile.write(data)

    def do_GET(self):
        p = self.path.split('?')[0]
        if p in PAGES:
            body = PAGES[p].encode()
            self.send_response(200)
            self.send_header('Content-Type', 'text/html; charset=utf-8')
            self.send_header('Content-Length', str(len(body)))
            self.end_headers()
            self.wfile.write(body)
        elif p in ('/v.mp4', '/norange/v.mp4'):
            self.send_file(os.path.join(DIR, 'v.mp4'), 'video/mp4',
                           not p.startswith('/norange/'))
        elif p == '/a.mp3':
            self.send_file(os.path.join(DIR, 'a.mp3'), 'audio/mpeg', True)
        elif p == '/notmedia':
            body = b'<!DOCTYPE html><p>not media'
            self.send_response(200)
            self.send_header('Content-Type', 'text/html')
            self.send_header('Content-Length', str(len(body)))
            self.end_headers()
            self.wfile.write(body)
        else:
            self.send_response(404)
            self.send_header('Content-Length', '0')
            self.end_headers()


if __name__ == '__main__':
    make_media()
    ThreadingHTTPServer(('127.0.0.1', PORT), H).serve_forever()
