/*
 * Copyright 2026 VitaSurf contributors
 *
 * This file is part of VitaSurf, a PS Vita port of NetSurf.
 * Licensed under the GNU General Public License version 2.
 */

/*
 * Text tracks (VitaSurf): TextTrack, TextTrackCue, VTTCue and their lists,
 * the <track> element's loading and WebVTT, as the HTML and WebVTT
 * standards have them; a unit run the first time a page uses one of them
 * or a media element with a <track> in it begins to load (lazy.js).
 *
 * The media element tells it of its events (NV.__vitaTracksHear), and it
 * keeps a timer for the next time a cue begins or ends while one plays.
 * What a showing track has to say goes to the player, which the page's
 * painting draws over the picture (html_redraw_media). Not done: regions,
 * ::cue styles, a cue's position and size across the picture, and vertical
 * text: a line goes to the picture's foot, or its top where its line says.
 */
(function(){
'use strict';
var W = window, S = new WeakMap(), MEDIA = new WeakMap(), TRACKS = new WeakMap();
var ETP = W.EventTarget.prototype, uaEvent = NV.__vitaIdbNeeds ?
 NV.__vitaIdbNeeds.uaEvent : NV.__vitaUaEvent;
var Watch = W.MutationObserver;
var FILE_MAX = 4 * 1024 * 1024, CUES_MAX = 20000;

function own(o, kind){
 var s = o !== null && typeof o === 'object' ? S.get(o) : undefined;
 if (!s || s.kind !== kind && s.also !== kind) throw new TypeError('Illegal invocation');
 return s;
}
function members(proto, obj){
 Object.getOwnPropertyNames(obj).forEach(function(k){
  var d = Object.getOwnPropertyDescriptor(obj, k);
  d.enumerable = true; d.configurable = true;
  Object.defineProperty(proto, k, d);
 });
}
function iface(name, parent){
 var F = function(){ throw new TypeError('Illegal constructor'); };
 Object.defineProperty(F, 'name', { value: name });
 F.prototype = Object.create(parent, { constructor: { value: F, writable: true,
  configurable: true } });
 W[name] = F;
 return F;
}
function handlers(proto, kind, names){
 names.forEach(function(n){
  Object.defineProperty(proto, n, { configurable: true, enumerable: true,
   get: function(){ return own(this, kind)[n] || null; },
   set: function(f){ own(this, kind)[n] = typeof f === 'function' ||
    f !== null && typeof f === 'object' ? f : null; } });
 });
}
function tell(o, type, track){
 var e = uaEvent(track ? new W.TrackEvent(type, { track: track }) : new Event(type)), h = S.get(o)['on' + type];
 try { e.target = o; e.currentTarget = o; } catch (x) {}
 if (typeof h === 'function') {
  try { h.call(o, e); } catch (err) { NV.__vitaReportError(err); }
 }
 ETP.dispatchEvent.call(o, e);
}
function later(f){ setTimeout(f, 0); }

/* ------------------------------------------------------------- the lists */

/* a list whose members are its indexes, read from what it stands for */
function listOf(F, kind, items){
 var o = Object.create(F.prototype), n = 0;
 S.set(o, { kind: kind, items: items, sync: function(){
  var l = items(), i;
  for (i = n; i < l.length; i++) (function(i){
   Object.defineProperty(o, i, { configurable: true, enumerable: true,
    get: function(){ return items()[i]; } });
  })(i);
  for (i = l.length; i < n; i++) delete o[i];
  n = l.length;
 } });
 return o;
}
var TextTrackList = iface('TextTrackList', ETP);
members(TextTrackList.prototype, {
 get length(){ return own(this, 'tracks').items().length; },
 getTrackById: function getTrackById(id){
  var l = own(this, 'tracks').items(), i;
  for (i = 0; i < l.length; i++) if (l[i].id === String(id)) return l[i];
  return null;
 }
});
handlers(TextTrackList.prototype, 'tracks', ['onchange', 'onaddtrack', 'onremovetrack']);
var TextTrackCueList = iface('TextTrackCueList', Object.prototype);
members(TextTrackCueList.prototype, {
 get length(){ return own(this, 'cues').items().length; },
 getCueById: function getCueById(id){
  var l = own(this, 'cues').items(), i;
  id = String(id);
  for (i = 0; i < l.length; i++) if (S.get(l[i]).id === id) return l[i];
  return null;
 }
});
[TextTrackList, TextTrackCueList].forEach(function(F, i){
 Object.defineProperty(F.prototype, Symbol.iterator, { configurable: true, writable: true,
  value: function values(){
   return own(this, i ? 'cues' : 'tracks').items().slice()[Symbol.iterator]();
  } });
});

/* -------------------------------------------------------------- the cues */

var TextTrackCue = iface('TextTrackCue', ETP);
function time(v, what, end){
 v = Number(v);
 if (v !== v || !end && Math.abs(v) === Infinity || v === -Infinity)
  throw new TypeError("Failed to set the '" + what + "' property on 'TextTrackCue': " +
   'The provided double value is non-finite.');
 return v;
}
/* a cue that moves in time takes its new place in its track */
function moved(s){
 if (s.track) { place(S.get(s.track), S.get(s.track).cues.indexOf(s.self)); changed(S.get(s.track)); }
}
members(TextTrackCue.prototype, {
 get track(){ return own(this, 'cue').track; },
 get id(){ return own(this, 'cue').id; },
 set id(v){ own(this, 'cue').id = String(v); },
 get startTime(){ return own(this, 'cue').start; },
 set startTime(v){ var s = own(this, 'cue'); s.start = time(v, 'startTime'); moved(s); },
 get endTime(){ return own(this, 'cue').end; },
 set endTime(v){ var s = own(this, 'cue'); s.end = time(v, 'endTime', true); moved(s); },
 get pauseOnExit(){ return own(this, 'cue').pause; },
 set pauseOnExit(v){ own(this, 'cue').pause = !!v; }
});
handlers(TextTrackCue.prototype, 'cue', ['onenter', 'onexit']);

function VTTCue(start, end, text){
 var n = arguments.length;
 if (!new.target) throw new TypeError("Failed to construct 'VTTCue': Please use the " +
  "'new' operator, this DOM object constructor cannot be called as a function.");
 if (n < 3) throw new TypeError("Failed to construct 'VTTCue': 3 arguments required, " +
  'but only ' + n + ' present.');
 start = Number(start); end = Number(end);
 if (!isFinite(start) || end !== end || end === -Infinity) throw new TypeError(
  "Failed to construct 'VTTCue': The provided double value is non-finite.");
 var o = this;
 S.set(o, { kind: 'cue', self: o, id: '', start: start, end: end, text: String(text), pause: false,
  track: null, on: false, region: null, vertical: '', snap: true, line: 'auto',
  lineAlign: 'start', position: 'auto', positionAlign: 'auto', size: 100, align: 'center' });
}
VTTCue.prototype = Object.create(TextTrackCue.prototype, { constructor: { value: VTTCue,
 writable: true, configurable: true } });
W.VTTCue = VTTCue;
function setting(key, allowed){
 return { get: function(){ return own(this, 'cue')[key]; }, set: function(v){
  var s = own(this, 'cue');
  v = String(v);
  if (allowed.indexOf(v) >= 0) { s[key] = v; moved(s); }
 } };
}
function percent(key, auto, what){
 return { get: function(){ return own(this, 'cue')[key]; }, set: function(v){
  var s = own(this, 'cue'), n;
  if (auto && v === 'auto') { s[key] = 'auto'; moved(s); return; }
  n = Number(v);
  if (!isFinite(n)) throw new TypeError("Failed to set the '" + what + "' property on " +
   "'VTTCue': The provided double value is non-finite.");
  if (key !== 'line' && (n < 0 || n > 100)) throw new DOMException("Failed to set the '" + what +
   "' property on 'VTTCue': The value provided (" + n + ') is outside the range [0, 100].',
   'IndexSizeError');
  s[key] = n; moved(s);
 } };
}
var VP = { region: { get: function(){ return own(this, 'cue').region; },
  set: function(v){ own(this, 'cue').region = v || null; } },
 vertical: setting('vertical', ['', 'rl', 'lr']),
 snapToLines: { get: function(){ return own(this, 'cue').snap; },
  set: function(v){ var s = own(this, 'cue'); s.snap = !!v; moved(s); } },
 line: percent('line', true, 'line'),
 lineAlign: setting('lineAlign', ['start', 'center', 'end']),
 position: percent('position', true, 'position'),
 positionAlign: setting('positionAlign', ['line-left', 'center', 'line-right', 'auto']),
 size: percent('size', false, 'size'),
 align: setting('align', ['start', 'center', 'end', 'left', 'right']),
 text: { get: function(){ return own(this, 'cue').text; },
  set: function(v){ var s = own(this, 'cue'); s.text = String(v); moved(s); } } };
Object.keys(VP).forEach(function(k){
 VP[k].enumerable = VP[k].configurable = true;
 Object.defineProperty(VTTCue.prototype, k, VP[k]);
});

/* a cue's text as pieces: {t: text}, {open: tag, a: annotation, c: classes},
   {close: tag} and {at: seconds} */
var ENT = { amp: '&', lt: '<', gt: '>', lrm: '\u200e', rlm: '\u200f', nbsp: '\u00a0',
 quot: '"', apos: "'" };
function decode(t){
 return t.replace(/&(#x[0-9a-f]+|#[0-9]+|[a-z]+);/gi, function(m, n){
  if (n.charAt(0) !== '#') return ENT[n] || m;
  n = /^#x/i.test(n) ? parseInt(n.slice(2), 16) : parseInt(n.slice(1), 10);
  return n > 0 && n <= 0x10ffff && !(n >= 0xd800 && n < 0xe000) ? String.fromCodePoint(n) : '\ufffd';
 });
}
function pieces(text){
 var out = [], re = /<([^>]*)(?:>|$)|([^<]+)/g, m, b, name, c;
 while ((m = re.exec(text)) !== null) {
  if (m[0] === '') { re.lastIndex++; continue; }
  if (m[2] !== undefined) { out.push({ t: decode(m[2]) }); continue; }
  b = m[1];
  if (/^[0-9]/.test(b)) {
   c = stamp(b.trim());
   if (c !== null) out.push({ at: c });
   continue;
  }
  if (b.charAt(0) === '/') { out.push({ close: b.slice(1).trim() }); continue; }
  c = /^([^\s.]*)((?:\.[^\s.]*)*)(?:\s+([^]*))?$/.exec(b);
  if (!c) continue;
  name = c[1];
  if (/^(c|i|b|u|ruby|rt|v|lang)$/.test(name)) out.push({ open: name,
   c: c[2].split('.').filter(Boolean).join(' '), a: decode((c[3] || '').trim().replace(/\s+/g, ' ')) });
 }
 return out;
}
function plain(text){
 return pieces(text).map(function(p){ return p.t || ''; }).join('');
}
VTTCue.prototype.getCueAsHTML = function getCueAsHTML(){
 var D = W.document, f = D.createDocumentFragment(), at = f, names = [];
 pieces(own(this, 'cue').text).forEach(function(p){
  var e;
  if (p.t !== undefined) at.appendChild(D.createTextNode(p.t));
  else if (p.at !== undefined) at.appendChild(D.createProcessingInstruction('timestamp', written(p.at)));
  else if (p.open) {
   if (p.open === 'rt' && names[names.length - 1] !== 'ruby') return;
   e = D.createElement(/^(c|v|lang)$/.test(p.open) ? 'span' : p.open);
   if (p.c) e.className = p.c;
   if (p.open === 'v') e.title = p.a;
   if (p.open === 'lang') e.lang = p.a;
   at.appendChild(e); at = e; names.push(p.open);
  } else if (names.length && names[names.length - 1] === p.close) {
   at = at.parentNode; names.pop();
  } else if (p.close === 'ruby' && names[names.length - 1] === 'rt') {
   at = at.parentNode.parentNode; names.length -= 2;
  }
 });
 return f;
};
function written(t){
 var ms = Math.round(t * 1000), z = function(n, w){ n = String(n); while (n.length < w) n = '0' + n; return n; };
 return z(Math.floor(ms / 3600000), 2) + ':' + z(Math.floor(ms / 60000) % 60, 2) + ':' +
  z(Math.floor(ms / 1000) % 60, 2) + '.' + z(ms % 1000, 3);
}

/* ------------------------------------------------------------ the tracks */

var TextTrack = iface('TextTrack', ETP), KINDS = ['subtitles', 'captions', 'descriptions',
 'chapters', 'metadata'];
function makeTrack(kind, label, language, media, el){
 var o = Object.create(TextTrack.prototype), s;
 S.set(o, s = { kind: 'track', self: o, what: kind, label: label, language: language, id: '',
  mode: 'disabled', cues: [], active: [], media: media, el: el || null, state: 0, src: null });
 s.list = listOf(TextTrackCueList, 'cues', function(){ return s.cues; });
 s.now = listOf(TextTrackCueList, 'cues', function(){ return s.active; });
 return o;
}
/* put the cue at i where its times have it */
function place(s, i){
 var c = s.cues.splice(i, 1)[0], a = S.get(c), lo = 0, hi = s.cues.length, m, b;
 while (lo < hi) {
  m = (lo + hi) >> 1; b = S.get(s.cues[m]);
  if (b.start < a.start || b.start === a.start && b.end >= a.end) lo = m + 1; else hi = m;
 }
 s.cues.splice(lo, 0, c);
}
members(TextTrack.prototype, {
 get kind(){ var s = own(this, 'track'); return s.el ? s.el.kind : s.what; },
 get label(){ var s = own(this, 'track'); return s.el ? s.el.label : s.label; },
 get language(){ var s = own(this, 'track'); return s.el ? s.el.srclang : s.language; },
 get id(){ var s = own(this, 'track'); return s.el ? s.el.id : s.id; },
 get mode(){ return own(this, 'track').mode; },
 set mode(v){
  var s = own(this, 'track');
  v = String(v);
  if (v === s.mode || ['disabled', 'hidden', 'showing'].indexOf(v) < 0) return;
  s.mode = v;
  if (s.el) load(s);
  if (v === 'disabled') s.active.forEach(function(c){ S.get(c).on = false; });
  if (v === 'disabled') s.active = [];
  if (s.media) listChanged(MEDIA.get(s.media));
  changed(s);
 },
 get cues(){ var s = own(this, 'track'); if (s.mode === 'disabled') return null;
  S.get(s.list).sync(); return s.list; },
 get activeCues(){ var s = own(this, 'track'); if (s.mode === 'disabled') return null;
  S.get(s.now).sync(); return s.now; },
 addCue: function addCue(cue){
  var s = own(this, 'track'), c;
  if (!arguments.length) throw new TypeError("Failed to execute 'addCue' on 'TextTrack': " +
   '1 argument required, but only 0 present.');
  c = S.get(cue);
  if (!c || c.kind !== 'cue') throw new TypeError("Failed to execute 'addCue' on 'TextTrack': " +
   "parameter 1 is not of type 'TextTrackCue'.");
  if (s.cues.length >= CUES_MAX) return;
  if (c.track) c.track.removeCue(cue);
  c.track = this;
  s.cues.push(cue);
  place(s, s.cues.length - 1);
  changed(s);
 },
 removeCue: function removeCue(cue){
  var s = own(this, 'track'), i = s.cues.indexOf(cue), c = S.get(cue);
  if (i < 0) throw new DOMException("Failed to execute 'removeCue' on 'TextTrack': The " +
   'specified cue is not listed in the TextTrack\'s list of cues.', 'NotFoundError');
  s.cues.splice(i, 1);
  c.track = null; c.on = false;
  i = s.active.indexOf(cue);
  if (i >= 0) s.active.splice(i, 1);
  changed(s);
 }
});
handlers(TextTrack.prototype, 'track', ['oncuechange']);

/* ----------------------------------------------------------- the element */

function mediaOf(el){
 var m = MEDIA.get(el), l;
 if (!m) {
  m = { el: el, tracks: [], timer: 0, last: 0, change: false, due: false, shown: '\n', chose: false };
  l = listOf(TextTrackList, 'tracks', function(){ return m.tracks; });
  m.list = l;
  MEDIA.set(el, m);
  new Watch(function(){ gather(m); }).observe(el, { childList: true });
 }
 return m;
}
function add(m, t){
 m.tracks.push(t);
 S.get(m.list).sync();
 later(function(){ tell(m.list, 'addtrack', t); });
}
/* the element's <track> children, as they are now */
function gather(m){
 var c, t, i, seen = [];
 for (c = m.el.firstElementChild; c; c = c.nextElementSibling)
  if (c.localName === 'track' && c.namespaceURI === 'http://www.w3.org/1999/xhtml') {
   t = trackOf(c); seen.push(t);
   if (S.get(t).media !== m.el) { S.get(t).media = m.el; add(m, t); }
  }
 for (i = m.tracks.length - 1; i >= 0; i--) {
  t = m.tracks[i];
  if (!S.get(t).el || seen.indexOf(t) >= 0) continue;
  m.tracks.splice(i, 1);
  S.get(t).media = null;
  S.get(m.list).sync();
  (function(t){ later(function(){ tell(m.list, 'removetrack', t); }); })(t);
 }
 if (!seen.length) return;
 /* the one the page asks for, once: a caption or subtitle shows, and any
    chapters and metadata are read */
 seen.forEach(function(t){
  var s = S.get(t), k = s.el.kind;
  if (s.asked || !s.el.hasAttribute('default')) return;
  s.asked = true;
  if (s.mode !== 'disabled') return;
  if (k === 'metadata' || k === 'chapters') t.mode = 'hidden';
  else if (!m.tracks.some(function(o){ return S.get(o).mode === 'showing'; })) t.mode = 'showing';
 });
}
function trackOf(el){
 var t = TRACKS.get(el);
 if (!t) { TRACKS.set(el, t = makeTrack('', '', '', null, el)); }
 return t;
}
function listChanged(m){
 if (!m || m.change) return;
 m.change = true;
 later(function(){ m.change = false; tell(m.list, 'change'); });
}
/* what a track's cues or mode came to is seen to once */
function changed(s){
 var m = s.media && MEDIA.get(s.media);
 if (!m || m.due) return;
 m.due = true;
 later(function(){ m.due = false; march(m, true); });
}

/* the "time marches on" steps: which cues hold now, telling the page of
   those that began and ended, sought over when jumped */
function march(m, jumped){
 var el = m.el, t = el.currentTime, last = m.last, evs = [], heard = [], pause = false, next = Infinity;
 m.last = t;
 if (m.timer) { clearTimeout(m.timer); m.timer = 0; }
 m.tracks.forEach(function(track, n){
  var s = S.get(track), i, c, now, was, any = false, act;
  if (s.mode === 'disabled') return;
  act = [];
  for (i = 0; i < s.cues.length; i++) {
   c = S.get(s.cues[i]);
   now = c.start <= t && c.end > t && el.readyState > 0; was = c.on;
   if (now) act.push(c.self);
   if (now && c.end < next) next = c.end;
   if (c.start > t && c.start < next) next = c.start;
   if (now && !was) { evs.push([c.start, 0, c.self, 'enter', n, i]); any = true; }
   else if (!now && was) { evs.push([Math.max(c.end, c.start), 1, c.self, 'exit', n, i]); any = true;
    if (c.pause && !jumped) pause = true; }
   else if (!now && !jumped && c.start > last && c.end <= t) {
    /* it came and went between two looks */
    evs.push([c.start, 0, c.self, 'enter', n, i], [Math.max(c.end, c.start), 1, c.self, 'exit', n, i]); any = true;
    if (c.pause) pause = true; }
   c.on = now;
  }
  s.active = act;
  S.get(s.now).sync();
  if (any) heard.push(track);
 });
 show(m);
 if (pause && !el.paused) el.pause();
 evs.sort(function(a, b){ return a[0] - b[0] || a[4] - b[4] || a[5] - b[5] || a[1] - b[1]; });
 if (evs.length) later(function(){
  evs.forEach(function(e){ tell(e[2], e[3]); });
  heard.forEach(function(t){
   tell(t, 'cuechange');
   if (S.get(t).el) S.get(t).el.dispatchEvent(uaEvent(new Event('cuechange')));
  });
 });
 if (next < Infinity && !el.paused && !el.ended && el.readyState > 2)
  m.timer = setTimeout(function(){ m.timer = 0; march(m, false); },
   Math.max(10, Math.min(1000, (next - t) / (el.playbackRate || 1) * 1000 + 5)));
}

/* what is shown, to the player: the lines at the foot, then those at the
   top, and whether there is anything a user could turn on */
function show(m){
 var foot = [], top = [], any = 0, text;
 m.tracks.forEach(function(track){
  var s = S.get(track), k = track.kind;
  if (k !== 'subtitles' && k !== 'captions') return;
  any = Math.max(any, s.mode === 'showing' ? 2 : 1);
  if (s.mode !== 'showing') return;
  s.active.forEach(function(c){
   c = S.get(c);
   (c.line !== 'auto' && (c.snap ? c.line >= 0 && c.line < 8 : c.line < 50) ? top : foot)
    .push(plain(c.text));
  });
 });
 text = foot.join('\n') + '\u0000' + top.join('\n') + '\u0000' + any;
 if (text === m.shown) return;
 m.shown = text;
 NV.__vitaMediaCaption(NV.__vitaMediaId(m.el), foot.join('\n'), top.join('\n'), any);
}
/* the controls' button: each caption in turn, then none */
NV.__vitaCaptionsNext = function(el){
 var l = mediaOf(el).tracks.filter(function(t){ return t.kind === 'subtitles' || t.kind === 'captions'; }),
  i = l.findIndex(function(t){ return S.get(t).mode === 'showing'; });
 if (i >= 0) l[i].mode = 'disabled';
 if (i + 1 < l.length) l[i + 1].mode = 'showing';
};

/* ----------------------------------------------------------- <track src> */

/* 0 not loaded, 1 loading, 2 loaded, 3 failed */
function load(s){
 var src = s.el.getAttribute('src'), abs = '', mode;
 if (s.mode === 'disabled' || !s.media) return;
 try { if (src) abs = new URL(src, W.document.baseURI).href; } catch (e) { abs = ''; }
 if (s.src === abs && s.state) return;
 s.src = abs; s.state = 1; s.cues = []; s.active = [];
 function end(state){
  if (s.src !== abs) return;
  s.state = state;
  changed(s);
  s.el.dispatchEvent(uaEvent(new Event(state === 2 ? 'load' : 'error')));
 }
 if (!abs) { later(function(){ end(3); }); return; }
 /* another origin's needs the element's crossorigin, as any text does */
 mode = s.media.getAttribute('crossorigin');
 if (mode === null && !/^(data|blob):/i.test(abs) && new URL(abs).origin !== W.origin) {
  later(function(){ end(3); });
  return;
 }
 W.fetch(abs, { credentials: mode !== null && mode.toLowerCase() === 'use-credentials' ?
  'include' : 'same-origin' }).then(function(r){
  if (!r.ok) throw new Error('status');
  return r.arrayBuffer();
 }).then(function(b){
  var cues;
  if (s.src !== abs) return;
  cues = b.byteLength <= FILE_MAX ? parse(new TextDecoder().decode(b)) : null;
  if (!cues) { end(3); return; }
  cues.forEach(function(c){ S.get(c).track = s.self; });
  s.cues = cues.sort(function(a, b){ a = S.get(a); b = S.get(b);
   return a.start - b.start || b.end - a.end; });
  end(2);
 }).catch(function(){ end(3); });
}
NV.__vitaTrackState = function(el){ var t = TRACKS.get(el); return t ? S.get(t).state : 0; };
/* its src changed: read again, if it is wanted */
NV.__vitaTrackSrc = function(el){ var t = TRACKS.get(el); if (t && S.get(t).media) load(S.get(t)); };

/* a time stamp's seconds, or null */
function stamp(t){
 var m = /^(?:(\d{2,}):)?([0-5]\d):([0-5]\d)\.(\d{3})$/.exec(t);
 return m ? (m[1] ? +m[1] * 3600 : 0) + +m[2] * 60 + +m[3] + +m[4] / 1000 : null;
}
/* the WebVTT parser: its cues, or null for a file that is not one */
function parse(text){
 var l, i = 0, cues = [], id, m, a, b, c, lines, p;
 text = text.replace(/\u0000/g, '\ufffd').replace(/^\ufeff/, '');
 if (!/^WEBVTT(?:[ \t\n\r]|$)/.test(text)) return null;
 l = text.replace(/\r\n?/g, '\n').split('\n');
 i = 1;
 /* the header, unless a cue comes right after the first line */
 while (i < l.length && l[i] !== '' && l[i].indexOf('-->') < 0) i++;
 while (i < l.length && cues.length < CUES_MAX) {
  while (i < l.length && l[i] === '') i++;
  if (i >= l.length) break;
  id = '';
  if (l[i].indexOf('-->') < 0) {
   id = l[i++];
   if (i >= l.length || l[i].indexOf('-->') < 0) {
    /* a comment, a style or nothing known */
    while (i < l.length && l[i] !== '' && l[i].indexOf('-->') < 0) i++;
    if (i >= l.length || l[i] === '') continue;
    id = '';
   }
  }
  m = /^\s*(\S+?)\s*-->\s*(\S+)(.*)$/.exec(l[i++]);
  a = m ? stamp(m[1]) : null; b = m ? stamp(m[2]) : null;
  lines = [];
  while (i < l.length && l[i] !== '' && l[i].indexOf('-->') < 0) lines.push(l[i++]);
  if (a === null || b === null) continue;
  c = new VTTCue(a, b, lines.join('\n'));
  p = S.get(c);
  p.id = id;
  m[3].split(/[ \t\f]+/).forEach(function(w){ option(p, w); });
  cues.push(c);
 }
 return cues;
}
function option(p, w){
 var i = w.indexOf(':'), k = w.slice(0, i), v = w.slice(i + 1), n, q;
 if (i < 1 || v === '') return;
 q = v.split(',');
 n = /^\d+(?:\.\d+)?%$/.test(q[0]) ? parseFloat(q[0]) : NaN;
 if (n > 100) return;
 switch (k) {
 case 'vertical': if (v === 'rl' || v === 'lr') p.vertical = v; break;
 case 'line':
  if (q[1] !== undefined && ['start', 'center', 'end'].indexOf(q[1]) < 0) return;
  if (n === n) { p.line = n; p.snap = false; }
  else if (/^-?\d+(?:\.\d+)?$/.test(q[0])) { p.line = parseFloat(q[0]); p.snap = true; }
  else return;
  if (q[1] !== undefined) p.lineAlign = q[1];
  break;
 case 'position':
  if (n !== n || q[1] !== undefined && ['line-left', 'center', 'line-right'].indexOf(q[1]) < 0) return;
  p.position = n;
  if (q[1] !== undefined) p.positionAlign = q[1];
  break;
 case 'size': if (n === n) p.size = n; break;
 case 'align': if (['start', 'center', 'end', 'left', 'right'].indexOf(v) >= 0) p.align = v; break;
 }
}

/* ------------------------------------------------ the prelude's side of it */

NV.__vitaTracks = function(el){ var m = mediaOf(el); gather(m); return m.list; };
NV.__vitaTrackOf = trackOf;
NV.__vitaTrackAdd = function(el, kind, label, language){
 var t, m = mediaOf(el);
 kind = String(kind);
 if (KINDS.indexOf(kind) < 0) throw new TypeError("Failed to execute 'addTextTrack' on " +
  "'HTMLMediaElement': The provided value '" + kind + "' is not a valid enum value of type TextTrackKind.");
 t = makeTrack(kind, label === undefined ? '' : String(label), language === undefined ? '' :
  String(language), el, null);
 S.get(t).mode = 'hidden';
 gather(m);
 add(m, t);
 return t;
};
/* a media element's own event */
NV.__vitaTracksHear = function(el, type){
 var m = mediaOf(el);
 if (type === 'loadstart' || type === 'emptied') m.shown = '\n';
 gather(m);
 if (!m.tracks.length) return;
 switch (type) {
 case 'timeupdate': case 'play': case 'playing': case 'pause': case 'ended': case 'ratechange':
  march(m, false); break;
 case 'loadedmetadata': case 'loadeddata': case 'seeking': case 'seeked': case 'emptied':
  march(m, true); break;
 }
};
})();
