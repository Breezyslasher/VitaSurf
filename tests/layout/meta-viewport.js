/* The checks meta-viewport.html and meta-viewport-static.html share:
   see meta-viewport.html (VitaSurf). */
var Q = {};
location.search.slice(1).split('&').forEach(function (p) {
  var i = p.indexOf('='); if (i > 0) Q[p.slice(0, i)] = decodeURIComponent(p.slice(i + 1));
});
/* the meta the page has, where the query names none */
if (!Q.meta) {
  var m = document.querySelector('meta[name=viewport]');
  Q.meta = m ? m.getAttribute('content') : 'none';
}
function t(label, got, want) {
  console.log((window.TAG || 'meta-viewport') + ': ' + label + (got === want ? ' PASS' : ' FAIL ' + got + ' want ' + want));
}
/* what a phone browser gives: the layout width from the meta, the
   ratio of the window's pixels to it */
function expected() {
  var scale = (Number(Q.scale) || 100) / 100, win = Number(Q.win) || 0;
  var meta = Q.meta && Q.meta !== 'none' ? Q.meta : '', width = 0, initial = 0;
  meta.split(/[,;]/).forEach(function (kv) {
    var p = kv.split('='), k = (p[0] || '').trim().toLowerCase(), v = (p[1] || '').trim();
    if (k === 'width') width = v === 'device-width' ? -1 : Math.max(1, Math.min(10000, parseInt(v, 10) || 0));
    if (k === 'initial-scale') initial = parseFloat(v) || 0;
  });
  if (!win || scale === 1 || (!width && !initial)) return null;
  var dw = win / scale, lw = width < 0 ? dw : width > 0 ? width : dw / initial;
  if (width && initial && lw < dw / initial) lw = dw / initial;
  return { inner: Math.floor(win / (win / lw)), ratio: Math.round(win / lw * 100) / 100 };
}
addEventListener('load', function () { setTimeout(function () {
  var e = expected(), r = devicePixelRatio, w = innerWidth;
  var full = document.getElementById('full').getBoundingClientRect().width;
  if (e) {
    t('innerWidth is the layout width', w, e.inner);
    t('devicePixelRatio', r, e.ratio);
  } else {
    t('no meta read: devicePixelRatio is 1', r, 1);
    if (Q.win) t('no meta read: the window width', w, Number(Q.win));
  }
  t('a block is the layout width', Math.round(full), w);
  t('documentElement.clientWidth', document.documentElement.clientWidth, w);
  t('screen.width is the device in CSS pixels', screen.width, Math.round(960 / r));
  t('screen.height', screen.height, Math.round(544 / r));
  t('the stylesheet\'s max-width query', document.getElementById('narrow').offsetHeight, w <= 700 ? 7 : 1);
  t('matchMedia agrees', matchMedia('(max-width: 700px)').matches, w <= 700);
  t('the stylesheet\'s resolution query', document.getElementById('hires').offsetHeight, r >= 1.5 ? 9 : 1);
  t('matchMedia resolution', matchMedia('(min-resolution: 1.5dppx)').matches, r >= 1.5);
  t('matchMedia dpi', matchMedia('(min-resolution: 144dpi)').matches, r >= 1.5);
  t('webkit pixel ratio', matchMedia('(-webkit-min-device-pixel-ratio: 1.5)').matches, r >= 1.5);
  console.log((window.TAG || 'meta-viewport') + ': done');
}, 50); });
