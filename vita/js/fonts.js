/*
 * Copyright 2026 VitaSurf contributors
 *
 * This file is part of VitaSurf, a PS Vita port of NetSurf.
 * Licensed under the GNU General Public License version 2.
 */

/*
 * The CSS Font Loading API (VitaSurf): document.fonts and FontFace, a unit
 * run the first time a page uses one (lazy.js).
 *
 * The faces of the page's @font-face rules are the browser's (html/webfont.c
 * in NetSurf), which fetches a family once an element is set in it, one face
 * for each of regular, bold, italic and both. What the set lists is read from
 * it, load() has it fetch a family, and it says when one has come
 * (__vitaFontsChanged). A face a script makes is fetched here, and its bytes
 * given to the browser when it is in the set and loaded.
 */
(function(){
'use strict';
var W = window, D = W.document, FACE = new WeakMap(), ET = REAL.EventTarget;
/* the natives' operations */
var LIST = 0, ASK = 1, ADD = 2, REMOVE = 3, WANTED = 4, CALM = 5;
/* a script's own faces, in the order they were added; a rule's by its key */
var mine = [], rules = new Map(), order = [];
var pending = new Set(), came = [], failed_ = [], told = false, set, SET = {};
var ALL = 'U+0-10FFFF';

function own(f, k){
 var s = FACE.get(f);
 if (!s) throw new TypeError('Illegal invocation');
 return s;
}
function error(name, text){ return new REAL.DOMException(text, name); }

/* --- descriptors ---------------------------------------------------------- */

var STRETCH = { 'ultra-condensed': 50, 'extra-condensed': 62.5, condensed: 75, 'semi-condensed': 87.5,
 normal: 100, 'semi-expanded': 112.5, expanded: 125, 'extra-expanded': 150, 'ultra-expanded': 200 };
var NUM = '(?:\\d+\\.?\\d*|\\.\\d+)', PCT = NUM + '%';
function rx(s){ return new RegExp('^(?:' + s + ')$', 'i'); }
var METRIC = rx('normal|' + PCT);
var DESC = {
 style: ['normal', rx('normal|italic|oblique(?: [-+]?' + NUM + '(?:deg|grad|rad|turn)){0,2}')],
 weight: ['normal', function(v){
  var p = v.split(' ');
  return p.length < 3 && p.every(function(x){ return /^(?:normal|bold)$/i.test(x) || rx(NUM).test(x) && +x >= 1 && +x <= 1000; });
 }],
 stretch: ['normal', function(v){
  var p = v.split(' ');
  return p.length < 3 && p.every(function(x){ return HAS.call(STRETCH, x.toLowerCase()) || rx(PCT).test(x); });
 }],
 unicodeRange: [ALL, function(v){ return !!ranges(v); }],
 variant: ['normal', /^[-\w() ]+$/],
 featureSettings: ['normal', rx('normal|(?:"[^"]{4}"|\'[^\']{4}\')(?: (?:\\d+|on|off))?(?:, ?(?:"[^"]{4}"|\'[^\']{4}\')(?: (?:\\d+|on|off))?)*')],
 variationSettings: ['normal', rx('normal|(?:"[^"]{4}"|\'[^\']{4}\') [-+]?' + NUM + '(?:, ?(?:"[^"]{4}"|\'[^\']{4}\') [-+]?' + NUM + ')*')],
 display: ['auto', /^(?:auto|block|swap|fallback|optional)$/i],
 ascentOverride: ['normal', METRIC],
 descentOverride: ['normal', METRIC],
 lineGapOverride: ['normal', METRIC],
 sizeAdjust: ['100%', rx(PCT)]
};
/* [[from, to], ...] of a unicode-range, or null */
function ranges(v){
 var out = [], ok = v.split(',').every(function(p){
  var m = /^\s*u\+([0-9a-f]{0,6})(\?{0,6})(?:-([0-9a-f]{1,6}))?\s*$/i.exec(p), a, b;
  if (!m || !(m[1] + m[2]) || (m[1] + m[2]).length > 6 || m[2] && m[3]) return false;
  a = parseInt((m[1] + m[2]).replace(/\?/g, '0'), 16);
  b = m[3] ? parseInt(m[3], 16) : parseInt((m[1] + m[2]).replace(/\?/g, 'f'), 16);
  out.push([a, b]);
  return a <= b && b <= 0x10ffff;
 });
 return ok ? out : null;
}
function clean(k, v){
 var d = DESC[k][1];
 v = String(v).trim().replace(/\s+/g, ' ');
 if (!(typeof d === 'function' ? d(v) : d.test(v))) return null;
 if (k === 'unicodeRange')
  return ranges(v).map(function(r){
   return 'U+' + r[0].toString(16).toUpperCase() + (r[0] === r[1] ? '' : '-' + r[1].toString(16).toUpperCase());
  }).join(', ');
 return /^["']/.test(v) ? v : v.toLowerCase();
}

/* --- a face --------------------------------------------------------------- */

function face(s){
 s.loaded = new Promise(function(yes, no){ s.yes = yes; s.no = no; });
 /* nobody asked: a face that fails is no unhandled rejection */
 s.loaded.then(null, function(){});
 return s;
}
/* its state, and the set's with it */
function become(f, status, why){
 var s = own(f);
 if (s.status === status || s.status === 'loaded') return;
 /* one of the browser's may have come before it was seen to begin */
 if (s.status === 'unloaded' && s.known && status !== 'loading' && !pending.has(f)) { pending.add(f); begin(); }
 s.status = status;
 if (status === 'loading') { if (inSet(f)) { pending.add(f); begin(); } return; }
 if (status === 'loaded') { s.yes(f); if (s.adding) give(f); }
 else if (status === 'error') s.no(why || error('NetworkError', 'A network error occurred.'));
 if (pending.delete(f)) (status === 'loaded' ? came : failed_).push(f);
 settle();
}
function inSet(f){
 var s = own(f);
 return s.key !== undefined ? rules.get(s.key) === f : mine.indexOf(f) >= 0;
}
/* the family as its rule or its maker names it, without what quotes it */
function bare(n){
 var m = /^\s*(["'])(.*)\1\s*$/.exec(n);
 return (m ? m[2] : n.trim().replace(/\\(?:([0-9a-f]{1,6})\s?|(.))/gi, function(a, h, c){
  return h ? String.fromCodePoint(parseInt(h, 16) || 65533) : c; }).replace(/\s+/g, ' ')).toLowerCase();
}
function weightOf(v){
 return v.split(' ').map(function(x){ return x === 'normal' ? 400 : x === 'bold' ? 700 : +x; });
}
/* the one of the browser's four it is */
function slot(s){
 var w = weightOf(s.weight), v = Math.max(w[0], Math.min(400, w[1] || w[0]));
 return [bare(s.family), v >= 600 ? 700 : 400, /^(?:italic|oblique)/.test(s.style)];
}
function give(f){
 var s = own(f), at = slot(s), r = ranges(s.unicodeRange);
 if (!s.bytes || s.given) return;
 /* the browser has one face of each, and takes that for Latin text */
 if (!r.some(function(x){ return x[0] <= 65 && x[1] >= 65; }) &&
     mine.some(function(o){ return o !== f && bare(own(o).family) === at[0]; })) return;
 if (NV.__vitaFonts(ADD, at[0], at[1], at[2], s.bytes)) s.given = at;
}
function take(f){
 var s = own(f);
 if (s.given) NV.__vitaFonts(REMOVE, s.given[0], s.given[1], s.given[2]);
 s.given = null;
}
/* what a font file may begin with */
function isFont(b){
 var v = new Uint8Array(b, 0, Math.min(b.byteLength, 4)), t = String.fromCharCode.apply(null, v);
 return b.byteLength > 12 && (t === '\0\x01\0\0' || /^(?:OTTO|true|ttcf|wOFF|wOF2)$/.test(t));
}
/* the addresses of a source, best first, or null for none that can be read */
function sources(text){
 var re = /\s*(url|local)\(\s*(?:"((?:[^"\\]|\\.)*)"|'((?:[^'\\]|\\.)*)'|([^)]*?))\s*\)((?:\s*(?:format|tech)\([^)]*\))*)\s*(,|$)/gi, out = [], at = 0, m;
 while (at < text.length) {
  re.lastIndex = at;
  m = re.exec(text);
  if (!m || m.index !== at) return null;
  at = re.lastIndex;
  if (m[1].toLowerCase() === 'url' && !/embedded-opentype|svg/i.test(m[5]))
   out.push(m[2] !== undefined ? m[2] : m[3] !== undefined ? m[3] : m[4]);
  if (!m[6]) break;
 }
 return out.length || text.trim() !== '' ? out : null;
}
function get(url){
 var p;
 try { url = new REAL.URL(url, D ? D.baseURI : W.location.href).href; } catch (e) { return Promise.reject(e); }
 if (!/^data:/i.test(url) && !NV.__vitaPolicy('font', url, null)) return Promise.reject(url);
 /* asked about as a font already, not as something a script connects to */
 NV.__vitaOwnCode(true);
 try { p = NV.__vitaPageFetch.call(W, url, { credentials: 'same-origin' }); }
 finally { NV.__vitaOwnCode(false); }
 return p.then(function(r){
  if (!r.ok) throw url;
  return r.arrayBuffer();
 }).then(function(b){
  if (!isFont(b)) throw url;
  return b;
 });
}
function load(f){
 var s = own(f), i = 0;
 if (s.status !== 'unloaded') return s.loaded;
 if (s.key !== undefined) {
  if (!NV.__vitaFonts(ASK, s.family)) become(f, 'error');
  else refresh();
  /* one the browser has another of the family for: that is what is drawn */
  if (s.status === 'unloaded') { s.other = true; become(f, 'loading'); refresh(); }
  return s.loaded;
 }
 become(f, 'loading');
 (function next(){
  if (i >= s.urls.length) { become(f, 'error'); return; }
  get(s.urls[i++]).then(function(b){ s.bytes = b; become(f, 'loaded'); }, next);
 })();
 return s.loaded;
}

function FontFace(family, source, desc){
 var s = face({ status: 'unloaded', family: String(family), urls: [] }), f = this, k, v, bad;
 if (!new.target) throw new TypeError("Failed to construct 'FontFace': Please use the 'new' operator, this DOM object constructor cannot be called as a function.");
 FACE.set(f, s);
 /* a name that is not one word after another is a string */
 if (!/^(?:-?(?:[_a-z\u0080-\uffff]|\\.)(?:[-\w\u0080-\uffff]|\\.)*(?: +(?=\S)|$))+$/i.test(s.family) || /\s|\\/.test(s.family) || GENERIC.test(s.family.toLowerCase()))
  s.family = '"' + s.family.replace(/["\\]/g, '\\$&') + '"';
 for (k in DESC) s[k] = DESC[k][0];
 if (desc !== undefined && desc !== null) for (k in DESC) {
  v = desc[k];
  if (v === undefined) continue;
  v = clean(k, v);
  if (v === null) bad = bad || error('SyntaxError', "Failed to construct 'FontFace': Failed to set '" + desc[k] + "' as a property value.");
  else s[k] = v;
 }
 if (source instanceof ArrayBuffer || ArrayBuffer.isView(source)) {
  v = source instanceof ArrayBuffer ? source.slice(0) : source.buffer.slice(source.byteOffset, source.byteOffset + source.byteLength);
  if (bad) become(f, 'error', bad);
  else if (isFont(v)) { s.bytes = v; become(f, 'loaded'); }
  else become(f, 'error', error('SyntaxError', 'Invalid font data in ArrayBuffer.'));
  return;
 }
 s.urls = sources(String(source));
 if (!s.urls) bad = bad || error('SyntaxError', "The source provided ('" + source + "') could not be parsed as a value list.");
 if (bad) become(f, 'error', bad);
}
function attribute(C, k, read, write){
 var d = { configurable: true, enumerable: true, get: read };
 if (write) d.set = write;
 Object.defineProperty(C.prototype, k, d);
}
function method(C, k, f){
 Object.defineProperty(C.prototype, k, { configurable: true, enumerable: true, writable: true, value: f });
}
attribute(FontFace, 'family', function(){ return own(this).family; }, function(v){ own(this).family = String(v); });
Object.keys(DESC).forEach(function(k){
 attribute(FontFace, k, function(){ return own(this)[k]; }, function(v){
  var s = own(this), c = clean(k, v);
  if (c === null) throw error('SyntaxError', "Failed to set the '" + k + "' property on 'FontFace': Failed to set '" + v + "' as a property value.");
  if (s[k] === c) return;
  s[k] = c;
  if (s.given) { take(this); give(this); }
 });
});
Object.defineProperty(FontFace.prototype, 'width', { configurable: true, enumerable: true,
 get: function(){ return this.stretch; }, set: function(v){ this.stretch = v; } });
attribute(FontFace, 'status', function(){ var s = own(this); if (s.key !== undefined) refresh(); return s.status; });
attribute(FontFace, 'loaded', function(){ return own(this).loaded; });
method(FontFace, 'load', { load: function(){
 try { return load(this); } catch (e) { return Promise.reject(e); } } }.load);
W.FontFace = FontFace;

/* --- the set -------------------------------------------------------------- */

function FontFaceSet(){ throw new TypeError("Failed to construct 'FontFaceSet': Illegal constructor"); }
FontFaceSet.prototype = Object.create(ET.prototype, { constructor: { value: FontFaceSet, writable: true, configurable: true } });
W.FontFaceSet = FontFaceSet;
function FontFaceSetLoadEvent(type, init){
 if (!new.target) throw new TypeError("Failed to construct 'FontFaceSetLoadEvent': Please use the 'new' operator, this DOM object constructor cannot be called as a function.");
 if (!arguments.length) throw new TypeError("Failed to construct 'FontFaceSetLoadEvent': 1 argument required, but only 0 present.");
 var e = Reflect.construct(REAL.Event, [type, init || {}], new.target);
 FACE.set(e, { faces: Object.freeze(arrayFrom(init && init.fontfaces || [])) });
 return e;
}
FontFaceSetLoadEvent.prototype = Object.create(REAL.Event.prototype, { constructor: { value: FontFaceSetLoadEvent, writable: true, configurable: true } });
attribute(FontFaceSetLoadEvent, 'fontfaces', function(){ return own(this).faces; });
W.FontFaceSetLoadEvent = FontFaceSetLoadEvent;

/* what the page's rules are now, and how far each has come */
var STATUS = ['unloaded', 'loading', 'loaded', 'error'], busy = false;
function refresh(){
 var seen = new Map(), next = [];
 if (busy) return;
 busy = true;
 NV.__vitaFonts(LIST).forEach(function(r){
  var f = rules.get(r[0]), s, k;
  if (f && (own(f).family !== r[1] || own(f).unicodeRange !== (r[6] || ALL))) f = undefined;
  if (!f) {
   f = Object.create(FontFace.prototype);
   s = face({ status: 'unloaded', key: r[0] });
   for (k in DESC) s[k] = DESC[k][0];
   s.family = r[1]; s.weight = r[2] || 'normal'; s.style = r[3]; s.stretch = r[4] || 'normal';
   s.display = r[5] || 'auto'; s.unicodeRange = r[6] || ALL;
   FACE.set(f, s);
  }
  seen.set(r[0], f); next.push([f, r[7]]);
 });
 rules.forEach(function(f, k){ if (seen.get(k) !== f) pending.delete(f); });
 rules = seen;
 order = next.map(function(n){ return n[0]; });
 busy = false;
 next.forEach(function(n){
  var s = own(n[0]), fam;
  if (n[1]) { become(n[0], STATUS[n[1]]); return; }
  s.known = true;
  if (!s.other) return;
  fam = next.filter(function(o){ return bare(own(o[0]).family) === bare(s.family); });
  if (fam.some(function(o){ return o[1] === 1; })) return;
  become(n[0], fam.some(function(o){ return o[1] === 2; }) ? 'loaded' : 'error');
 });
}
function all(){ refresh(); return order.concat(mine); }

/* events, and ready, each in a task of its own */
var ready, isReady, waiting = false;
function promise(){ ready = new Promise(function(yes){ isReady = yes; }); }
promise();
function send(type, faces){
 set.dispatchEvent(NV.__vitaUaEvent(new FontFaceSetLoadEvent(type, { fontfaces: faces })));
}
function begin(){
 if (told) return;
 told = true;
 if (!isReady) promise();
 setTimeout(function(){ send('loading', []); }, 0);
 settle();
}
/* ready once the page is read and laid out and nothing it uses is still to
   come; what has not begun is looked at again */
function settle(){
 if (waiting || !isReady && !told) return;
 waiting = true;
 setTimeout(check, 0);
}
function check(){
 var a, b;
 waiting = false;
 want();
 /* the faces are listed once the page is quiet: listing them goes through
    every rule of its sheets, 15 ms of the Vita's on YouTube, and a face that
    comes meanwhile is told of (__vitaFontsChanged) */
 a = (!D || D.readyState !== 'loading') && NV.__vitaFonts(CALM);
 if (a) refresh();
 if (!a || pending.size) {
  if (!waiting) { waiting = true; setTimeout(check, 100); }
  return;
 }
 if (told) {
  told = false; a = came; b = failed_; came = []; failed_ = [];
  send('loadingdone', a);
  if (b.length) send('loadingerror', b);
 }
 if (isReady && !pending.size) { a = isReady; isReady = null; a(set); }
}
/* a script's face is fetched when text is set in it */
function want(){
 mine.forEach(function(f){
  var s = own(f);
  if (s.status === 'unloaded' && NV.__vitaFonts(WANTED, bare(s.family))) load(f);
 });
}
NV.__vitaFontsChanged = function(){ refresh(); settle(); };
if (D && D.readyState !== 'complete') W.addEventListener('load', settle, { once: true });

/* the font shorthand: [style, weight, stretch, families] or null */
var GENERIC = /^(?:serif|sans-serif|monospace|cursive|fantasy|system-ui|ui-(?:sans-serif|serif|monospace|rounded)|math|emoji|fangsong)$/;
function shorthand(v){
 var m = /^\s*((?:[-\w.%]+(?:\([^)]*\))?\s+)*?)(xx-small|x-small|small|medium|large|x-large|xx-large|xxx-large|smaller|larger|(?:\d+\.?\d*|\.\d+)(?:[a-z]+|%)|0|(?:calc|min|max|clamp)\(.*?\))(?:\s*\/\s*(?:normal|(?:\d+\.?\d*|\.\d+)(?:[a-z]*|%)|calc\(.*?\)))?\s+(\S.*)$/i.exec(v);
 var r = { style: 'normal', weight: 400, stretch: 100, families: [] }, ok;
 if (!m) return null;
 ok = m[1].trim().split(/\s+/).every(function(w){
  w = w.toLowerCase();
  if (w === '' || w === 'normal' || w === 'small-caps') return true;
  if (w === 'italic' || w === 'oblique') { r.style = w; return true; }
  if (w === 'bold' || w === 'bolder') { r.weight = 700; return true; }
  if (w === 'lighter') { r.weight = 100; return true; }
  if (rx(NUM).test(w) && +w >= 1 && +w <= 1000) { r.weight = +w; return true; }
  if (HAS.call(STRETCH, w)) { r.stretch = STRETCH[w]; return true; }
  return /^-?[\d.]+(?:deg|grad|rad|turn)$/.test(w) && r.style === 'oblique';
 });
 m[3].replace(/\s*("(?:[^"\\]|\\.)*"|'(?:[^'\\]|\\.)*'|[^,"']+)\s*(,|$)|[^]/g, function(a, name, end, at){
  if (name === undefined || name.trim() === '' || end === ',' && at + a.length >= m[3].length) ok = false;
  else if (!/^["']/.test(name) && !/^(?:-?(?:[_a-z\u0080-\uffff]|\\.)(?:[-\w\u0080-\uffff]|\\.)*(?:\s+|$))+$/i.test(name)) ok = false;
  else r.families.push(name);
 });
 return ok && r.families.length ? r : null;
}
/* the best of some by how far each is from what is wanted, all that tie */
function nearest(l, far){
 var least = Infinity, d = l.map(function(f){ var x = far(own(f)); if (x < least) least = x; return x; });
 return l.filter(function(f, i){ return d[i] === least; });
}
function apart(want, span, low){
 var a = Math.min.apply(null, span), b = Math.max.apply(null, span);
 if (want >= a && want <= b) return 0;
 /* the side that is looked at first is always nearer */
 return low ? (b < want ? want - b : 1e4 + a - want) : (a > want ? a - want : 1e4 + want - b);
}
/* the faces text in a font would be set in */
function matched(op, font, text){
 var q = shorthand(String(font)), chars = [], out = [], c, faces;
 if (!q) throw error('SyntaxError', op + "Could not resolve '" + font + "' as a font.");
 text = text === undefined ? ' ' : String(text);
 for (c of text) chars.push(c.codePointAt(0));
 faces = all();
 q.families.forEach(function(n){
  var l;
  if (GENERIC.test(n.trim().toLowerCase())) return;
  n = bare(n);
  l = faces.filter(function(f){ return bare(own(f).family) === n; });
  l = nearest(l, function(s){
   return apart(q.stretch, s.stretch.split(' ').map(function(x){ return STRETCH[x] || parseFloat(x); }), q.stretch <= 100); });
  l = nearest(l, function(s){
   var k = s.style.split(' ')[0];
   return k === q.style ? 0 : q.style === 'normal' ? k === 'oblique' ? 1 : 2 : k === 'normal' ? 2 : 1; });
  l = nearest(l, function(s){
   var w = weightOf(s.weight);
   /* between 400 and 500 the lighter of the two is next, then below, then above */
   if (q.weight >= 400 && q.weight <= 500) {
    if (Math.min.apply(null, w) > q.weight && Math.min.apply(null, w) <= 500) return Math.min.apply(null, w) - q.weight;
    return apart(q.weight, w, true) + (apart(q.weight, w, true) ? 200 : 0);
   }
   return apart(q.weight, w, q.weight < 400); });
  l.forEach(function(f){
   var r = ranges(own(f).unicodeRange);
   if (chars.some(function(c){ return r.some(function(x){ return c >= x[0] && c <= x[1]; }); })) out.push(f);
  });
 });
 return out;
}

function S(o){ if (o !== set) throw new TypeError('Illegal invocation'); }
function needs(o, op, n){ S(o); if (n < 1) throw new TypeError("Failed to execute '" + op + "' on 'FontFaceSet': 1 argument required, but only 0 present."); }
function aFace(op, f){
 if (!FACE.has(f) || FACE.get(f).status === undefined) throw new TypeError("Failed to execute '" + op + "' on 'FontFaceSet': parameter 1 is not of type 'FontFace'.");
}
[{ add: function(f){
 var s;
 needs(this, 'add', arguments.length); aFace('add', f);
 s = own(f);
 if (s.key !== undefined || mine.indexOf(f) >= 0) return this;
 mine.push(f);
 s.adding = true;
 if (s.status === 'loaded') give(f);
 else if (s.status === 'loading') { pending.add(f); begin(); }
 else setTimeout(want, 0);
 return this;
} }, { 'delete': function(f){
 var i;
 needs(this, 'delete', arguments.length); aFace('delete', f);
 i = mine.indexOf(f);
 if (i < 0) return false;
 mine.splice(i, 1);
 own(f).adding = false;
 take(f);
 if (pending.delete(f)) settle();
 return true;
} }, { clear: function(){
 S(this);
 mine.splice(0).forEach(function(f){ own(f).adding = false; take(f); pending.delete(f); });
 settle();
} }, { has: function(f){
 needs(this, 'has', arguments.length); aFace('has', f);
 return all().indexOf(f) >= 0;
} }, { check: function(font, text){
 needs(this, 'check', arguments.length);
 return matched("Failed to execute 'check' on 'FontFaceSet': ", font, text).every(function(f){ return own(f).status === 'loaded'; });
} }, { load: function(font, text){
 try {
  needs(this, 'load', arguments.length);
  return Promise.all(matched('', font, text).map(load));
 } catch (e) { return Promise.reject(e); }
} }, { forEach: function(f, t){
 var me = this;
 needs(this, 'forEach', arguments.length);
 if (typeof f !== 'function') throw new TypeError("Failed to execute 'forEach' on 'FontFaceSet': parameter 1 is not of type 'Function'.");
 all().forEach(function(v){ f.call(t, v, v, me); });
} }, { entries: function(){ S(this); return iterator(all().map(function(f){ return [f, f]; })); }
}, { keys: function(){ S(this); return iterator(all()); }
}, { values: function(){ S(this); return iterator(all()); } }].forEach(function(o){
 var k = Object.keys(o)[0];
 method(FontFaceSet, k, o[k]);
});
Object.defineProperty(FontFaceSet.prototype, Symbol.iterator, { configurable: true, writable: true, value: FontFaceSet.prototype.values });
var ITER = Object.create(Object.getPrototypeOf(Object.getPrototypeOf([][Symbol.iterator]())));
Object.defineProperty(ITER, Symbol.toStringTag, { configurable: true, value: 'FontFaceSet Iterator' });
method({ prototype: ITER }, 'next', { next: function(){
 var s = own(this);
 return s.i < s.l.length ? { value: s.l[s.i++], done: false } : { value: undefined, done: true };
} }.next);
function iterator(l){ var it = Object.create(ITER); FACE.set(it, { l: l, i: 0 }); return it; }
attribute(FontFaceSet, 'size', function(){ S(this); return all().length; });
attribute(FontFaceSet, 'status', function(){ S(this); refresh(); return pending.size || told ? 'loading' : 'loaded'; });
attribute(FontFaceSet, 'ready', function(){ S(this); settle(); return ready; });
['loading', 'loadingdone', 'loadingerror'].forEach(function(type){
 attribute(FontFaceSet, 'on' + type, function(){ S(this); return SET[type] || null; }, function(f){
  S(this);
  if (!(type in SET)) set.addEventListener(type, function(e){ if (SET[type]) SET[type].call(set, e); });
  SET[type] = typeof f === 'function' ? f : null;
 });
});

set = Object.create(FontFaceSet.prototype);
NV.__vitaFontSet = set;
refresh();
settle();
})();
