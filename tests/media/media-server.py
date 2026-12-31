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


EME_KID = '00112233445566778899aabbccddeeff'
EME_KEY = '000102030405060708090a0b0c0d0e0f'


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
    # Clear Key fixtures: the fragmented video and audio encrypted with
    # each Common Encryption scheme (cenc-pack.py), for the EME pages
    pack = os.path.join(os.path.dirname(os.path.abspath(__file__)),
                        'cenc-pack.py')
    for src, kind in (('v180.mp4', 'v'), ('a.m4a', 'a')):
        for scheme in ('cenc', 'cbcs'):
            f = os.path.join(DIR, 'e%s-%s.mp4' % (kind, scheme))
            if not os.path.exists(f):
                subprocess.check_call([sys.executable, '-I', pack,
                                       os.path.join(DIR, src), f, scheme,
                                       EME_KID, EME_KEY])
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
t('canPlayType webm', /^(maybe|probably)$/.test(v.canPlayType('video/webm; codecs="vp9"')), true);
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
<source id=s1 src="/v.ogv" type='video/ogg; codecs="theora"'>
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
  t('decodingInfo vp9', r.supported, true);
});
navigator.mediaCapabilities.decodingInfo({type: 'file'}).catch(function (e) { t('decodingInfo with neither', e.name, 'TypeError'); });
/* protected playback: only Clear Key, so a Widevine (or FairPlay,
   PlayReady) keySystemConfiguration is unsupported though the codec is */
navigator.mediaCapabilities.decodingInfo({type: 'media-source', video: {contentType: 'video/mp4; codecs="avc1.4d401f"', width: 1280, height: 720, bitrate: 2000000, framerate: 30}, keySystemConfiguration: {keySystem: 'com.widevine.alpha'}}).then(function (r) {
  t('decodingInfo widevine', r.supported, false);
});
navigator.mediaCapabilities.decodingInfo({type: 'media-source', video: {contentType: 'video/mp4; codecs="avc1.4d401f"', width: 1280, height: 720, bitrate: 2000000, framerate: 30}, keySystemConfiguration: {keySystem: 'org.w3.clearkey'}}).then(function (r) {
  t('decodingInfo clearkey', r.supported, true);
});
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
# a server that says its bytes are from somewhere else than was asked, or
# that the file is larger than any: the element hears an error, and
# nothing is kept where the server said
PAGES['/lies'] = COMMON + r"""<script>
var left = ['/lie-offset/v.mp4', '/lie-near/v.mp4', '/lie-size/v.mp4'];
(function next() {
  var src = left.shift(), v = document.createElement('video');
  if (!src) { console.log('media: done'); return; }
  v.addEventListener('error', function () {
    t(src + ' is an error', v.error && v.error.code, 4);
    next(); }, {once: true});
  v.addEventListener('loadedmetadata', function () { t(src + ' loaded', true, false); next(); });
  v.muted = true; v.src = src; v.load();
})();
</script>"""
PAGES['/clock'] = COMMON + r"""<video id=v src="/v.mp4" muted autoplay></video>
<script>
// a script that holds the page while a video plays: currentTime stays as it is
// for that script, and what comes after it is told the time now: its promise
// jobs, each later one, and the next script, though it was asked for before
var v = document.getElementById('v'), ch = new MessageChannel(), was, held;
function hold(ms) { for (var x = performance.now(); performance.now() - x < ms;); }
v.addEventListener('timeupdate', function first() {
  if (v.currentTime < 0.4) return;
  v.removeEventListener('timeupdate', first);
  ch.port2.postMessage(0);
});
ch.port1.onmessage = function () {
  ch.port1.onmessage = function () {
    near('the next script', v.currentTime - was, 1.8, 0.35);
    console.log('media: done');
  };
  ch.port2.postMessage(0);
  was = v.currentTime;
  hold(600);
  held = v.currentTime;
  t('one time for one script', held, was);
  Promise.resolve().then(function () {
    near('a promise job after it', v.currentTime - was, 0.6, 0.25);
    hold(600);
  }).then(function () {
    near('and one after that', v.currentTime - was, 1.2, 0.3);
    hold(600);
  });
};
</script>"""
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


EME_COMMON = MSE_COMMON + r"""<script>
var KID = '00112233445566778899aabbccddeeff', KEY = '000102030405060708090a0b0c0d0e0f';
function hexBytes(h) { var u = new Uint8Array(h.length / 2), i; for (i = 0; i < u.length; i++) u[i] = parseInt(h.substr(2 * i, 2), 16); return u; }
function b64url(u) { var s = '', i; for (i = 0; i < u.length; i++) s += String.fromCharCode(u[i]); return btoa(s).replace(/\+/g, '-').replace(/\//g, '_').replace(/=+$/, ''); }
function jwk(kidHex, keyHex) { return new TextEncoder().encode(JSON.stringify({ keys: [{ kty: 'oct', kid: b64url(hexBytes(kidHex)), k: b64url(hexBytes(keyHex)) }], type: 'temporary' })); }
function errName(p) { return p.then(function (v) { return 'resolved ' + v; }, function (e) { return e.name; }); }
var VIDEO_CAPS = [{ contentType: 'video/mp4; codecs="avc1.4d401e"' }];
var AUDIO_CAPS = [{ contentType: 'audio/mp4; codecs="mp4a.40.2"' }];
</script>
"""

# the API's checks, written from the specification (not yet run in Chrome)
PAGES['/eme-api'] = EME_COMMON + r"""<video id=v></video><video id=w></video>
<script>
var v = document.getElementById('v'), w = document.getElementById('w'), steps = [];
t('requestMediaKeySystemAccess', typeof navigator.requestMediaKeySystemAccess, 'function');
t('its length', navigator.requestMediaKeySystemAccess.length, 2);
t('mediaKeys before', v.mediaKeys, null);
t('onencrypted', v.onencrypted, null);
t('MediaKeys is no constructor', (function () { try { new MediaKeys(); return 'made'; } catch (e) { return e.name; } })(), 'TypeError');
var me = new MediaEncryptedEvent('encrypted');
t('MediaEncryptedEvent defaults', me.initDataType + ',' + me.initData, ',null');
t('MediaKeyMessageEvent needs its init', (function () { try { new MediaKeyMessageEvent('message'); return 'made'; } catch (e) { return e.name; } })(), 'TypeError');
var mm = new MediaKeyMessageEvent('message', { messageType: 'license-request', message: new ArrayBuffer(3) });
t('MediaKeyMessageEvent', mm.messageType + ',' + mm.message.byteLength, 'license-request,3');
var rq = navigator.requestMediaKeySystemAccess.bind(navigator);
Promise.all([
  errName(rq('com.example.nothing', [{ videoCapabilities: VIDEO_CAPS }])),
  errName(rq('org.w3.clearkey', [])),
  errName(rq('', [{}])),
  errName(rq('org.w3.clearkey', [{ videoCapabilities: [{ contentType: 'video/mp4; codecs="avc1.4d401e"', robustness: 'SW_SECURE_DECODE' }] }])),
  errName(rq('org.w3.clearkey', [{ distinctiveIdentifier: 'required', videoCapabilities: VIDEO_CAPS }])),
  errName(rq('org.w3.clearkey', [{ initDataTypes: ['nothing'], videoCapabilities: VIDEO_CAPS }])),
  errName(rq('org.w3.clearkey', [{ videoCapabilities: [{ contentType: 'video/x-nothing' }] }])),
  errName(rq('org.w3.clearkey', [{ sessionTypes: ['persistent-license'], videoCapabilities: VIDEO_CAPS }]))
]).then(function (r) {
  t('an unknown key system', r[0], 'NotSupportedError');
  t('no configurations', r[1], 'TypeError');
  t('an empty key system', r[2], 'TypeError');
  t('a robustness Clear Key does not have', r[3], 'NotSupportedError');
  t('a distinctive identifier required', r[4], 'NotSupportedError');
  t('an init data type unknown', r[5], 'NotSupportedError');
  t('a content type not played', r[6], 'NotSupportedError');
  t('a persistent session', r[7], 'NotSupportedError');
  return rq('org.w3.clearkey', [{ label: 'a', initDataTypes: ['nothing', 'cenc', 'keyids'],
    videoCapabilities: [{ contentType: 'video/x-nothing' }, VIDEO_CAPS[0]], audioCapabilities: AUDIO_CAPS }]);
}).then(function (access) {
  t('keySystem', access.keySystem, 'org.w3.clearkey');
  t('a MediaKeySystemAccess', Object.prototype.toString.call(access), '[object MediaKeySystemAccess]');
  var c = access.getConfiguration();
  t('the label', c.label, 'a');
  t('the init data types granted', c.initDataTypes.join(), 'cenc,keyids');
  t('the video capabilities granted', c.videoCapabilities.length + ' ' + c.videoCapabilities[0].contentType, '1 ' + VIDEO_CAPS[0].contentType);
  t('the audio capabilities granted', c.audioCapabilities.length, 1);
  t('no distinctive identifier', c.distinctiveIdentifier, 'not-allowed');
  t('no persistent state', c.persistentState, 'not-allowed');
  t('temporary sessions', c.sessionTypes.join(), 'temporary');
  t('a copy each time', access.getConfiguration() !== c, true);
  return access.createMediaKeys();
}).then(function (mk) {
  t('a MediaKeys', Object.prototype.toString.call(mk), '[object MediaKeys]');
  t('createSession of an unknown type', (function () { try { mk.createSession('nothing'); return 'made'; } catch (e) { return e.name; } })(), 'TypeError');
  t('createSession of a persistent type', (function () { try { mk.createSession('persistent-license'); return 'made'; } catch (e) { return e.name; } })(), 'NotSupportedError');
  var s = mk.createSession(), statusEvents = 0, msg = null;
  t('a session', s instanceof EventTarget && Object.prototype.toString.call(s), '[object MediaKeySession]');
  t('its id before a request', s.sessionId, '');
  t('its expiration', isNaN(s.expiration), true);
  t('its key statuses', s.keyStatuses.size, 0);
  s.addEventListener('keystatuseschange', function () { statusEvents++; });
  s.onmessage = function (e) { msg = e; };
  var ids = new TextEncoder().encode(JSON.stringify({ kids: [b64url(hexBytes(KID))] }));
  return Promise.all([
    errName(mk.setServerCertificate(new Uint8Array(4))),
    errName(mk.setServerCertificate(new Uint8Array(0))),
    errName(s.update(jwk(KID, KEY))),
    errName(s.generateRequest('keyids', new Uint8Array(0))),
    errName(s.generateRequest('nothing', ids)),
    errName(s.generateRequest('cenc', new Uint8Array(40)))
  ]).then(function (r) {
    t('setServerCertificate', r[0], 'resolved false');
    t('an empty certificate', r[1], 'TypeError');
    t('update before a request', r[2], 'InvalidStateError');
    t('empty init data', r[3], 'TypeError');
    t('an unknown init data type', r[4], 'NotSupportedError');
    t('cenc init data without a pssh box', r[5], 'NotSupportedError');
    return s.generateRequest('keyids', ids);
  }).then(function () {
    t('a session id once requested', s.sessionId !== '', true);
    return errName(s.generateRequest('keyids', ids));
  }).then(function (again) {
    t('a second request', again, 'InvalidStateError');
    return new Promise(function (r) { setTimeout(r, 50); });
  }).then(function () {
    t('the message', msg && msg.type + ' ' + msg.messageType + ' ' + msg.isTrusted, 'message license-request true');
    var req = JSON.parse(new TextDecoder().decode(msg.message));
    t('the licence request', JSON.stringify(req), JSON.stringify({ kids: [b64url(hexBytes(KID))], type: 'temporary' }));
    return Promise.all([errName(s.update(new TextEncoder().encode('{"keys":[]}'))),
      errName(s.update(new Uint8Array(0)))]);
  }).then(function (r) {
    t('a licence of no keys', r[0], 'TypeError');
    t('an empty licence', r[1], 'TypeError');
    return s.update(jwk(KID, KEY));
  }).then(function () {
    return new Promise(function (r) { setTimeout(r, 50); });
  }).then(function () {
    t('keystatuseschange', statusEvents, 1);
    t('the key usable', s.keyStatuses.get(hexBytes(KID)), 'usable');
    t('has', s.keyStatuses.has(hexBytes(KID)) + ',' + s.keyStatuses.has(new Uint8Array(16)), 'true,false');
    var seen = []; s.keyStatuses.forEach(function (st, kid) { seen.push(kid.byteLength + st); });
    t('forEach', seen.join(), '16usable');
    t('entries', Array.from(s.keyStatuses).length, 1);
    return v.setMediaKeys(mk);
  }).then(function () {
    t('mediaKeys set', v.mediaKeys === mk, true);
    return errName(w.setMediaKeys(mk));
  }).then(function (r) {
    t('the same MediaKeys on another element', r, 'QuotaExceededError');
    return errName(w.setMediaKeys({}));
  }).then(function (r) {
    t('not a MediaKeys', r, 'TypeError');
    return s.close();
  }).then(function () {
    return s.closed;
  }).then(function (why) {
    t('closed', why, 'closed-by-application');
    t('no keys once closed', s.keyStatuses.size, 0);
    return v.setMediaKeys(null);
  }).then(function () {
    t('mediaKeys cleared', v.mediaKeys, null);
    console.log('media: done');
  });
}).catch(function (e) { console.log('media: FAIL ' + e); });
</script>"""

# an encrypted stream played: encrypted, the licence exchange,
# waitingforkey while the key is held back, then to the end. ?ks=widevine
# asks the module that is at cdm/libwidevinecdm.so instead of Clear Key, with
# the licence the stand-in one takes (tests/cdm/eme-cdm.cpp), and &inside has
# it decode the video too
PAGES['/eme'] = EME_COMMON + r"""<video id=v muted></video>
<script>
var scheme = /s=cbcs/.test(location.search) ? 'cbcs' : 'cenc';
var late = /late/.test(location.search), wrong = /wrong/.test(location.search);
var widevine = /ks=widevine/.test(location.search), inside = /inside/.test(location.search);
var v = document.getElementById('v'), ms, enc = [], waits = 0, session = null, licence = null;
watch(v, 'v');
v.addEventListener('waitingforkey', function () {
  waits++;
  if (late && licence) { var l = licence; licence = null; session.update(l); }
});
v.addEventListener('encrypted', function (e) {
  enc.push(e.initDataType + ':' + e.initData.byteLength + ':' + e.isTrusted);
  if (session) return;
  session = v.mediaKeys.createSession();
  session.addEventListener('message', function (m) {
    var k = wrong ? 'ffffffffffffffffffffffffffffffff' : KEY, l;
    if (widevine) {
      t('the request holds the init data', m.message.byteLength, e.initData.byteLength);
      l = hexBytes(KID + k);
    } else {
      var kids = JSON.parse(new TextDecoder().decode(m.message)).kids;
      t('the request names the key', kids.join(), b64url(hexBytes(KID)));
      l = jwk(KID, k);
    }
    /* a module's request comes after the wait may have begun */
    if (late && !waits) licence = l; else session.update(l);
  });
  session.generateRequest(e.initDataType, e.initData);
});
navigator.requestMediaKeySystemAccess(widevine ? 'com.widevine.alpha' : 'org.w3.clearkey', [{ initDataTypes: ['cenc'],
  videoCapabilities: [{ contentType: 'video/mp4; codecs="avc1.4d401e"', encryptionScheme: scheme, robustness: inside ? 'SW_SECURE_DECODE' : '' }],
  audioCapabilities: [{ contentType: 'audio/mp4; codecs="mp4a.40.2"', encryptionScheme: scheme }] }])
.then(function (a) { return a.createMediaKeys(); })
.then(function (mk) { return v.setMediaKeys(mk); })
.then(function () {
  ms = new MediaSource();
  v.src = URL.createObjectURL(ms);
  ms.addEventListener('sourceopen', function () {
    var vb = ms.addSourceBuffer('video/mp4; codecs="avc1.4d401e"');
    var ab = ms.addSourceBuffer('audio/mp4; codecs="mp4a.40.2"');
    Promise.all([get('/ev-' + scheme + '.mp4'), get('/ea-' + scheme + '.mp4')]).then(function (r) {
      var vs = segments(r[0]), as = segments(r[1]);
      return Promise.all([appendAll(vb, [vs.init].concat(vs.segs)), appendAll(ab, [as.init].concat(as.segs))]);
    }).then(function () {
      t('two encrypted events', enc.join(' '), 'cenc:' + enc[0].split(':')[1] + ':true cenc:' + enc[1].split(':')[1] + ':true');
      t('buffered', rangesOf(v.buffered), '0.08-6.02');
      ms.endOfStream();
      v.play();
      if (wrong) setTimeout(function () { console.log('media: wrong key played to ' + v.currentTime.toFixed(2) + ' error ' + (v.error && v.error.code)); console.log('media: done'); }, 4000);
    }).catch(function (e) { console.log('media: FAIL ' + e); });
  });
}).catch(function (e) { console.log('media: FAIL ' + e); });
v.addEventListener('ended', function () {
  near('ended at', v.currentTime, 6.08, 0.15);
  /* a module's licence takes a while, and the element may say it waits */
  if (late || !widevine) t('waitingforkey', late ? waits >= 1 : waits === 0, true);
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
            total, shift = len(data), 0
            if self.path.startswith('/lie-offset/'):
                shift, total = 0x3ffffff0 * 65536, 0x40000000 * 65536
            elif self.path.startswith('/lie-near/'):
                shift, total = 65536, len(data) + 65536
            elif self.path.startswith('/lie-size/'):
                total = 1 << 60
            self.send_header('Content-Range', 'bytes %d-%d/%d' % (a + shift, b + shift, total))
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
        elif p in ('/v.mp4', '/norange/v.mp4', '/lie-offset/v.mp4',
                   '/lie-near/v.mp4', '/lie-size/v.mp4'):
            self.send_file(os.path.join(DIR, 'v.mp4'), 'video/mp4',
                           not p.startswith('/norange/'))
        elif p in ('/v180.mp4', '/v360.mp4', '/a.m4a'):
            self.send_file(os.path.join(DIR, p[1:]), 'video/mp4', True)
        elif re.match(r'^/e[va]-(cenc|cbcs)\.mp4$', p):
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
