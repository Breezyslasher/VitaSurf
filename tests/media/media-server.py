#!/usr/bin/env python3
r"""Media elements (vita/media, the prelude's HTMLMediaElement, VitaSurf).

    python3 -I tests/media/media-server.py 8790 [DIR]

DIR holds the media served (made with ffmpeg if missing): v.mp4, a 4 s
320x180 H.264 and AAC video, a.mp3, a 3 s tone, and long.mp3, 300 s of
it. Then open
http://127.0.0.1:8790/ and the pages it links. Each page logs its events
in order and PASS or FAIL lines, as Chrome gives them, then "media:
done". The server answers Range requests with 206, as a web server does,
and /norange/ paths with the whole file and 200.
"""
import base64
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
    frag = ['-movflags', 'frag_keyframe+empty_moov+default_base_moof']
    for name, size in (('v180.mp4', '320x180'), ('v360.mp4', '640x360')):
        f = os.path.join(DIR, name)
        if not os.path.exists(f):
            subprocess.check_call(ff + [
                '-f', 'lavfi', '-i', 'testsrc2=size=%s:rate=25' % size,
                '-t', '6', '-c:v', 'libx264', '-profile:v', 'main',
                '-g', '25', '-bf', '2', '-pix_fmt', 'yuv420p', '-an'] +
                frag + [f])
    f = os.path.join(DIR, 'a.m4a')
    if not os.path.exists(f):
        subprocess.check_call(ff + [
            '-f', 'lavfi', '-i', 'sine=frequency=440:sample_rate=44100',
            '-t', '6', '-c:a', 'aac', '-frag_duration', '1000000'] + frag +
            [f])
    a = os.path.join(DIR, 'a.mp3')
    if not os.path.exists(a):
        subprocess.check_call(ff + [
            '-f', 'lavfi', '-i', 'sine=frequency=440:sample_rate=44100',
            '-t', '3', '-c:a', 'libmp3lame', '-b:a', '128k', a])
    a = os.path.join(DIR, 'long.mp3')
    if not os.path.exists(a):
        subprocess.check_call(ff + [
            '-f', 'lavfi', '-i', 'sine=frequency=440:sample_rate=44100',
            '-t', '300', '-c:a', 'libmp3lame', '-b:a', '128k', a])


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


# A page tapped, and the page its link leads to asking for sound six
# seconds later, past the five a tap counts for (VitaSurf): Chrome lets it
# play when the page before was of its origin and had been activated
# ("had sticky activation before navigation"), as YouTube's watch page is
# reached from a tapped thumbnail, and refuses it from another origin.
TAP_GO = COMMON + r"""<a id=go href="%s" style="display:block;width:300px;height:200px;background:#ccc">go</a>
<script>document.getElementById('go').addEventListener('click', function () {});</script>"""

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

    '/tap-go': TAP_GO % '/sound-later?want=resolved',
    '/tap-go-x': TAP_GO % ('http://localhost:%d/sound-later?want=rejected' % PORT),
    '/sound-later': COMMON + r'''<video id=v src="/v.mp4"></video>
<script>
var v = document.getElementById('v'), want = /want=(\w+)/.exec(location.search)[1];
setTimeout(function () {
  v.play().then(function () { t('play() with sound six seconds after a tap on the page before', 'resolved', want);
      v.pause(); console.log('media: done'); },
    function (e) { t('play() with sound six seconds after a tap on the page before', 'rejected', want);
      console.log('media: done'); });
}, 6000);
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

MSE_COMMON = COMMON + r"""<script>
/* the boxes of a fragmented MP4: [type, start, size] */
function boxes(u8) {
  var out = [], i = 0;
  while (i + 8 <= u8.length) {
    var size = ((u8[i] << 24) >>> 0) + (u8[i+1] << 16) + (u8[i+2] << 8) + u8[i+3];
    var type = String.fromCharCode(u8[i+4], u8[i+5], u8[i+6], u8[i+7]);
    out.push([type, i, size]); if (size < 8) break; i += size;
  }
  return out;
}
/* the init segment and each moof+mdat, as a DASH player has them */
function segments(buf) {
  var u8 = new Uint8Array(buf), b = boxes(u8), init = null, segs = [], i;
  for (i = 0; i < b.length; i++) {
    if (b[i][0] === 'moov') init = u8.slice(0, b[i][1] + b[i][2]);
    if (b[i][0] === 'moof' && b[i + 1] && b[i + 1][0] === 'mdat')
      segs.push(u8.slice(b[i][1], b[i + 1][1] + b[i + 1][2]));
  }
  return { init: init, segs: segs };
}
function get(u) { return fetch(u).then(function (r) { return r.arrayBuffer(); }); }
function appendAll(sb, list) {
  return new Promise(function (resolve, reject) {
    var i = 0;
    function next() {
      if (i >= list.length) { sb.removeEventListener('updateend', next); resolve(); return; }
      try { sb.appendBuffer(list[i++]); } catch (e) { reject(e); }
    }
    sb.addEventListener('updateend', next);
    next();
  });
}
function rangesOf(r) { var o = [], i; for (i = 0; i < r.length; i++) o.push(r.start(i).toFixed(2) + '-' + r.end(i).toFixed(2)); return o.join(','); }
</script>
"""

PAGES['/mse'] = MSE_COMMON + r"""<video id=v muted></video>
<script>
var v = document.getElementById('v'), ms = new MediaSource(), mlog = [], sizes = [];
watch(v, 'v');
['sourceopen','sourceended','sourceclose'].forEach(function (e) { ms.addEventListener(e, function () { mlog.push(e); }); });
v.addEventListener('resize', function () { sizes.push(v.videoWidth + 'x' + v.videoHeight); });
t('readyState before', ms.readyState, 'closed');
v.src = URL.createObjectURL(ms);
ms.addEventListener('sourceopen', function () {
  t('readyState on sourceopen', ms.readyState, 'open');
  var vb = ms.addSourceBuffer('video/mp4; codecs="avc1.4d401e"');
  var ab = ms.addSourceBuffer('audio/mp4; codecs="mp4a.40.2"');
  t('two source buffers', ms.sourceBuffers.length, 2);
  Promise.all([get('/v180.mp4'), get('/v360.mp4'), get('/a.m4a')]).then(function (r) {
    var lo = segments(r[0]), hi = segments(r[1]), au = segments(r[2]);
    t('segments', lo.segs.length + ',' + hi.segs.length + ',' + au.segs.length, '6,6,6');
    return Promise.all([
      appendAll(vb, [lo.init].concat(lo.segs.slice(0, 3), [hi.init], hi.segs.slice(3))),
      appendAll(ab, [au.init].concat(au.segs))
    ]).then(function () {
      t('video buffered', rangesOf(vb.buffered), '0.08-6.08');
      t('audio buffered', rangesOf(ab.buffered), '0.00-6.02');
      t('the element buffered', rangesOf(v.buffered), '0.08-6.02');
      ms.endOfStream();
      t('readyState after endOfStream', ms.readyState, 'ended');
      near('duration after endOfStream', ms.duration, 6.08, 0.01);
      v.play();
    });
  }).catch(function (e) { console.log('media: FAIL ' + e); });
});
v.addEventListener('ended', function () {
  near('ended at', v.currentTime, 6.08, 0.15);
  t('the quality switch resized the picture', sizes.join(' '), '320x180 640x360');
  t('MediaSource events', mlog.join(','), 'sourceopen,sourceended');
  t('element events in order', before(log, 'v:loadedmetadata', 'v:loadeddata') &&
    before(log, 'v:loadeddata', 'v:canplay') && before(log, 'v:play', 'v:playing') &&
    before(log, 'v:pause', 'v:ended'), true);
  v.removeAttribute('src'); v.load();
  setTimeout(function () {
    t('closed after detaching', ms.readyState + ',' + ms.sourceBuffers.length, 'closed,0');
    t('sourceclose', mlog[mlog.length - 1], 'sourceclose');
    console.log('media: done');
  }, 50);
});
</script>"""

PAGES['/mse-api'] = MSE_COMMON + r"""<video id=v></video>
<script>
function throws(label, fn, name) {
  try { fn(); t(label, 'no exception', name); } catch (e) { t(label, e.name, name); }
}
t('isTypeSupported avc1', MediaSource.isTypeSupported('video/mp4; codecs="avc1.42E01E"'), true);
t('isTypeSupported aac', MediaSource.isTypeSupported('audio/mp4; codecs="mp4a.40.2"'), true);
t('isTypeSupported vp9', MediaSource.isTypeSupported('video/webm; codecs="vp9"'), false);
t('isTypeSupported hevc', MediaSource.isTypeSupported('video/mp4; codecs="hev1.1.6.L93.B0"'), false);
t('isTypeSupported mp4 without codecs', MediaSource.isTypeSupported('video/mp4'), false);
t('isTypeSupported audio/mp4 without codecs', MediaSource.isTypeSupported('audio/mp4'), true);
t('isTypeSupported 1080p', MediaSource.isTypeSupported('video/mp4; codecs="avc1.640028"; width=1920; height=1080; framerate=30'), true);
t('isTypeSupported 1440p', MediaSource.isTypeSupported('video/mp4; codecs="avc1.640032"; width=2560; height=1440'), false);
t('isTypeSupported 120 fps', MediaSource.isTypeSupported('video/mp4; codecs="avc1.4d401f"; framerate=120'), false);
navigator.mediaCapabilities.decodingInfo({type: 'media-source', video: {contentType: 'video/mp4; codecs="avc1.4d401f"', width: 1280, height: 720, bitrate: 2000000, framerate: 30}}).then(function (r) {
  t('decodingInfo 720p', r.supported + ',' + r.smooth + ',' + r.powerEfficient, 'true,true,true');
});
navigator.mediaCapabilities.decodingInfo({type: 'file', video: {contentType: 'video/webm; codecs="vp9"', width: 640, height: 360, bitrate: 1000000, framerate: 30}}).then(function (r) {
  t('decodingInfo vp9', r.supported, false);
});
navigator.mediaCapabilities.decodingInfo({type: 'file'}).catch(function (e) { t('decodingInfo with neither', e.name, 'TypeError'); });
var v = document.getElementById('v'), ms = new MediaSource();
throws('addSourceBuffer while closed', function () { ms.addSourceBuffer('video/mp4; codecs="avc1.42E01E"'); }, 'InvalidStateError');
throws('a new SourceBuffer', function () { new SourceBuffer(); }, 'TypeError');
t('duration while closed', isNaN(ms.duration), true);
v.src = URL.createObjectURL(ms);
ms.addEventListener('sourceopen', function () {
  throws('an unsupported type', function () { ms.addSourceBuffer('video/webm; codecs="vp8"'); }, 'NotSupportedError');
  throws('an empty type', function () { ms.addSourceBuffer(''); }, 'TypeError');
  var sb = ms.addSourceBuffer('video/mp4; codecs="avc1.4d401e"');
  t('mode', sb.mode, 'segments');
  t('appendWindowEnd', sb.appendWindowEnd, Infinity);
  throws('appendWindowEnd below its start', function () { sb.appendWindowEnd = 0; }, 'TypeError');
  throws('a negative duration', function () { ms.duration = -1; }, 'TypeError');
  get('/v180.mp4').then(function (buf) {
    var lo = segments(buf);
    sb.appendBuffer(lo.init);
    t('updating after appendBuffer', sb.updating, true);
    throws('appendBuffer while updating', function () { sb.appendBuffer(lo.segs[0]); }, 'InvalidStateError');
    return new Promise(function (res) { sb.addEventListener('updateend', res, { once: true }); }).then(function () {
      sb.timestampOffset = 10;
      return appendAll(sb, lo.segs.slice(0, 2));
    }).then(function () {
      t('timestampOffset moves the frames', rangesOf(sb.buffered), '10.08-12.08');
      throws('duration below what is buffered', function () { ms.duration = 5; }, 'InvalidStateError');
      ms.duration = 20;
      t('duration set', ms.duration, 20);
      sb.timestampOffset = 0;
      sb.appendWindowStart = 0; sb.appendWindowEnd = 1.5;
      return appendAll(sb, lo.segs.slice(0, 3));
    }).then(function () {
      /* a frame ending past the window goes, and the frames after it in
         decode order up to the next key frame, B-frames shown before it
         among them */
      t('the append window keeps what is in it', rangesOf(sb.buffered), '0.08-1.44,10.08-12.08');
      sb.appendWindowEnd = Infinity;
      return new Promise(function (res) { sb.addEventListener('updateend', res, { once: true }); sb.remove(10, 11); });
    }).then(function () {
      t('remove() takes out what it covers, to the next key frame', rangesOf(sb.buffered), '0.08-1.44,11.08-12.08');
      sb.mode = 'sequence';
      sb.timestampOffset = 3;
      return appendAll(sb, lo.segs.slice(4, 6));
    }).then(function () {
      t('sequence mode puts them at the offset', rangesOf(sb.buffered), '0.08-1.44,3.00-5.00,11.08-12.08');
      near('and moves the offset', sb.timestampOffset, -1.08, 0.01);
      var bad = new Uint8Array([0, 0, 0, 16, 120, 120, 120, 120, 0, 0, 0, 0, 0, 0, 0, 0]);
      var errs = [];
      sb.addEventListener('error', function () { errs.push('error'); });
      sb.addEventListener('updateend', function () {
        errs.push('updateend');
        t('a bad append fires error then updateend', errs.join(','), 'error,updateend');
        t('and ends the stream', ms.readyState, 'ended');
        console.log('media: done');
      }, { once: true });
      sb.appendBuffer(bad);
    });
  }).catch(function (e) { console.log('media: FAIL ' + e); });
});
</script>"""

# an audiobook's length: 4.8 MB of MP3, more than an audio element's
# store holds, so playing it must not evict what is next to be read and
# go back for it (VitaSurf sent a request every 30 ms so)
PAGES['/long-audio'] = COMMON + r"""<audio id=a src="/long.mp3" muted></audio>
<script>
var a = document.getElementById('a');
a.play();
setTimeout(function () {
  t('it plays', a.currentTime > 4, true);
  fetch('/long-requests').then(function (r) { return r.text(); }).then(function (n) {
    t('a few requests for 6 s of it', +n <= 3, true);
    console.log('media: done');
  });
}, 6000);
</script>"""

PAGES['/blob'] = COMMON + r"""<video id=v muted></video>
<script>
var v = document.getElementById('v');
fetch('/v.mp4').then(function (r) { return r.blob(); }).then(function (b) {
  v.src = URL.createObjectURL(b);
  v.play();
});
v.addEventListener('ended', function () {
  near('a blob played to its end', v.currentTime, 4, 0.1);
  t('its picture size', v.videoWidth + 'x' + v.videoHeight, '320x180');
  console.log('media: done');
});
</script>"""


# a video in a data: URL, played from its bytes as a Blob's are, and one
# whose data is not base64 that cannot be decoded, which fails
# Players closed from their own events (VitaSurf): an element's events
# run inside the tick that walks the players, and a listener that closes
# another player, the next one walked, or its own (a new src, load()),
# left the walk on a freed player. Build 987 crashed so on YouTube.
PAGES['/close-in-events'] = COMMON + r"""<video id=a src="/v.mp4" muted autoplay></video>
<video id=b src="/v.mp4" muted autoplay></video>
<video id=c src="/v.mp4" muted autoplay></video>
<script>
var a = document.getElementById('a'), b = document.getElementById('b'),
    c = document.getElementById('c'), n = 0, closed = 0;
function closeAll(ev) {
  if (closed++ >= 6) return;
  [a, b, c].forEach(function (el) {
    el.removeAttribute('src');
    el.load();
    el.src = '/v.mp4?' + (++n);
    el.play();
  });
}
[a, b, c].forEach(function (el) {
  el.addEventListener('playing', closeAll);
  el.addEventListener('timeupdate', closeAll);
  el.addEventListener('loadedmetadata', closeAll);
});
setTimeout(function () {
  t('closed and opened again from their events', closed >= 6, true);
  t('they play after it', !a.paused && !b.paused && !c.paused, true);
  console.log('media: done');
}, 4000);
</script>"""


DATA_PAGE = COMMON + r"""<video id=v muted src="%s"></video>
<video id=bad muted src="data:video/mp4;base64,%%%%"></video>
<script>
var v = document.getElementById('v'), bad = document.getElementById('bad');
v.play().then(function () { t('play() of a data: URL resolves', 'ok', 'ok'); },
  function (e) { t('play() of a data: URL resolves', e.name, 'ok'); });
bad.addEventListener('error', function () {
  t('a data: URL that cannot be decoded fails',
    bad.error && bad.error.code, 4);
});
v.addEventListener('ended', function () {
  near('a data: URL played to its end', v.currentTime, 4, 0.1);
  t('its picture size', v.videoWidth + 'x' + v.videoHeight, '320x180');
  console.log('media: done');
});
</script>"""


LONG_REQUESTS = 0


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
        if p == '/data':
            v = open(os.path.join(DIR, 'v.mp4'), 'rb').read()
            body = (DATA_PAGE % ('data:video/mp4;base64,' +
                                 base64.b64encode(v).decode())).encode()
            self.send_response(200)
            self.send_header('Content-Type', 'text/html; charset=utf-8')
            self.send_header('Content-Length', str(len(body)))
            self.end_headers()
            self.wfile.write(body)
        elif p in PAGES:
            body = PAGES[p].encode()
            self.send_response(200)
            self.send_header('Content-Type', 'text/html; charset=utf-8')
            self.send_header('Content-Length', str(len(body)))
            self.end_headers()
            self.wfile.write(body)
        elif p in ('/v.mp4', '/norange/v.mp4'):
            self.send_file(os.path.join(DIR, 'v.mp4'), 'video/mp4',
                           not p.startswith('/norange/'))
        elif p in ('/v180.mp4', '/v360.mp4', '/a.m4a'):
            self.send_file(os.path.join(DIR, p[1:]), 'video/mp4', True)
        elif p == '/a.mp3':
            self.send_file(os.path.join(DIR, 'a.mp3'), 'audio/mpeg', True)
        elif p == '/long.mp3':
            global LONG_REQUESTS
            LONG_REQUESTS += 1
            self.send_file(os.path.join(DIR, 'long.mp3'), 'audio/mpeg', True)
        elif p == '/long-requests':
            body = str(LONG_REQUESTS).encode()
            self.send_response(200)
            self.send_header('Content-Type', 'text/plain')
            self.send_header('Content-Length', str(len(body)))
            self.end_headers()
            self.wfile.write(body)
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
