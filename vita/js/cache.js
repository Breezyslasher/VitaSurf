/*
 * Copyright 2026 VitaSurf contributors
 *
 * This file is part of VitaSurf, a PS Vita port of NetSurf.
 * Licensed under the GNU General Public License version 2.
 */

/*
 * The Cache API (VitaSurf): caches, CacheStorage and Cache as the Service
 * Workers specification has them, a unit run the first time a page uses
 * one of them (lazy.js), on secure contexts alone.
 *
 * An origin's caches are kept in its store with its localStorage
 * (storage.js), which is written whole, so what they may hold between them
 * is small: past CACHE_MAX characters a put is refused with a
 * QuotaExceededError, as a browser whose quota is spent refuses one.
 */
(function(){
'use strict';
var W = window, needs = NV.__vitaCacheNeeds;
if (!needs) return;
var CACHE_MAX = 1024 * 1024;

function domError(m, n){ return new REAL.DOMException(m, n); }
/* what is done happens in a promise job, as each method here answers with
   a promise and does its work after it */
function soon(fn){ return Promise.resolve().then(fn); }

/* [[name, [entry, ...]], ...], in the order they were made; an entry is
   {u: url, h: request headers, s: status, t: status text, H: headers,
   U: the response's url, b: its body in base64} */
function all(){
 var s = needs.readStore();
 if (!Array.isArray(s.cache)) s.cache = [];
 return s.cache;
}
function named(name){
 var a = all(), i;
 for (i = 0; i < a.length; i++) if (a[i][0] === name) return a[i];
 return null;
}
function size(){
 var n = 0;
 all().forEach(function(c){
  c[1].forEach(function(e){ n += e.b.length + e.u.length + 200; });
 });
 return n;
}

/* a RequestInfo as what is matched: its URL without a fragment, its method
   and its headers */
function asked(input){
 var r = input instanceof REAL.Request ? input : null;
 var u = new REAL.URL(r ? r.url : String(input), W.document ?
	W.document.baseURI : W.location.href);
 var h = [];
 if (r) r.headers.forEach(function(v, k){ h.push([k, v]); });
 u.hash = '';
 return { url: u.href, scheme: u.protocol, method: r ? r.method : 'GET', h: h };
}
function headerOf(list, name){
 for (var i = 0; i < list.length; i++) if (list[i][0] === name) return list[i][1];
 return null;
}
function varies(list){
 var v = headerOf(list, 'vary');
 return v === null ? [] : v.split(',').map(function(s){
  return s.trim().toLowerCase(); }).filter(Boolean);
}
function noSearch(u){ u = new REAL.URL(u); u.search = ''; return u.href; }
function options(o){
 o = o === undefined || o === null ? {} : o;
 return { search: !!o.ignoreSearch, method: !!o.ignoreMethod,
	vary: !!o.ignoreVary };
}
function matches(e, q, o){
 if (!o.method && q.method !== 'GET') return false;
 if (o.search ? noSearch(e.u) !== noSearch(q.url) : e.u !== q.url) return false;
 return o.vary || varies(e.H).every(function(n){
  return headerOf(e.h, n) === headerOf(q.h, n);
 });
}
function found(cache, input, o){
 if (input === undefined) return cache[1].slice();
 var q = asked(input);
 return cache[1].filter(function(e){ return matches(e, q, o); });
}

function response(e){
 var none = e.s === 204 || e.s === 205 || e.s === 304;
 return NV.__vitaResponse({ status: e.s, statusText: e.t, url: e.U,
	type: e.Y || 'basic', headers: e.H.map(function(p){ return p.slice(); }),
	body: none ? null : Uint8Array.fromBase64(e.b).buffer });
}
function request(e){ return new REAL.Request(e.u, { headers: e.h }); }

/* what put() and addAll() will not keep; a promise of the entry otherwise */
function entry(q, r){
 var H = [];
 if (q.scheme !== 'http:' && q.scheme !== 'https:')
  throw new TypeError("Request scheme '" + q.scheme.slice(0, -1) + "' is unsupported");
 if (q.method !== 'GET')
  throw new TypeError("Request method '" + q.method + "' is unsupported");
 if (r.status === 206)
  throw new TypeError('Partial response (status code 206) is unsupported');
 r.headers.forEach(function(v, k){ H.push([k, v]); });
 if (varies(H).indexOf('*') >= 0)
  throw new TypeError('Vary header contains *');
 if (r.bodyUsed || (r.body && r.body.locked))
  throw new TypeError('Response body is already used');
 return r.arrayBuffer().then(function(b){
  return { u: q.url, h: q.h, s: r.status, t: r.statusText, H: H,
	U: r.url, Y: r.type, b: new Uint8Array(b).toBase64() };
 });
}
/* each entry in place of those its request matches, or none of them */
function keep(cache, list){
 var was = cache[1], now = was.slice();
 list.forEach(function(e){
  var q = { url: e.u, method: 'GET', h: e.h }, o = options();
  now = now.filter(function(x){ return !matches(x, q, o); });
  now.push(e);
 });
 cache[1] = now;
 if (size() > CACHE_MAX) {
  cache[1] = was;
  throw domError('Quota exceeded.', 'QuotaExceededError');
 }
 needs.touch();
}

var CACHES = new WeakMap();
function cacheOf(c){
 var x = c !== null && typeof c === 'object' ? CACHES.get(c) : undefined;
 if (!x) throw new TypeError('Illegal invocation');
 return x;
}
function arg(n, want, name){
 if (n < want)
  throw new TypeError("Failed to execute " + name + ": " + want + " argument" +
	(want > 1 ? 's' : '') + " required, but only " + n + " present.");
}

function Cache(){ throw new TypeError('Illegal constructor'); }
/* methods, written so that each is not a constructor and has its length */
var cacheMethods = {
 match: function(input, opts){ var t = this, n = arguments.length;
  return soon(function(){
   arg(n, 1, "'match' on 'Cache'");
   var e = found(cacheOf(t), input === undefined ? 'undefined' : input,
	options(opts))[0];
   return e ? response(e) : undefined;
  });
 },
 matchAll: function(input, opts){ var t = this;
  return soon(function(){
   return found(cacheOf(t), input, options(opts)).map(response);
  });
 },
 add: function(input){ var t = this, n = arguments.length;
  return soon(function(){
   arg(n, 1, "'add' on 'Cache'");
   return addAll(cacheOf(t), [input]);
  });
 },
 addAll: function(list){ var t = this, n = arguments.length;
  return soon(function(){
   arg(n, 1, "'addAll' on 'Cache'");
   return addAll(cacheOf(t), Array.from(list));
  });
 },
 put: function(input, r){ var t = this, n = arguments.length;
  return soon(function(){
   arg(n, 2, "'put' on 'Cache'");
   var c = cacheOf(t);
   if (!(r instanceof REAL.Response))
    throw new TypeError("Failed to execute 'put' on 'Cache': parameter 2 is not of type 'Response'.");
   return entry(asked(input), r).then(function(e){ keep(c, [e]); });
  });
 },
 'delete': function(input, opts){ var t = this, n = arguments.length;
  return soon(function(){
   arg(n, 1, "'delete' on 'Cache'");
   var c = cacheOf(t), gone = found(c, input === undefined ? 'undefined' : input,
	options(opts));
   if (!gone.length) return false;
   c[1] = c[1].filter(function(e){ return gone.indexOf(e) < 0; });
   needs.touch();
   return true;
  });
 },
 keys: function(input, opts){ var t = this;
  return soon(function(){
   return found(cacheOf(t), input, options(opts)).map(request);
  });
 }
};
function addAll(cache, list){
 var qs = list.map(function(i){
  var q = asked(i);
  if (q.scheme !== 'http:' && q.scheme !== 'https:' || q.method !== 'GET')
   throw new TypeError("Request scheme or method is unsupported");
  return q;
 });
 return Promise.all(list.map(function(i, n){
  return W.fetch(i instanceof REAL.Request ? i : qs[n].url).then(function(r){
   if (!r.ok) throw new TypeError('Request failed');
   return entry(qs[n], r);
  });
 })).then(function(es){
  /* two of the list that match one another are a mistake of the page's */
  es.forEach(function(e, i){
   es.slice(0, i).forEach(function(x){
    if (matches(x, { url: e.u, method: 'GET', h: e.h }, options()))
     throw domError('duplicate requests', 'InvalidStateError');
   });
  });
  keep(cache, es);
 });
}

var STORAGE = new WeakSet();
function storageCheck(s){
 if (s === null || typeof s !== 'object' || !STORAGE.has(s))
  throw new TypeError('Illegal invocation');
}
function CacheStorage(){ throw new TypeError('Illegal constructor'); }
var storageMethods = {
 match: function(input, opts){ var t = this, n = arguments.length;
  return soon(function(){
   storageCheck(t);
   arg(n, 1, "'match' on 'CacheStorage'");
   var o = options(opts), only = opts && opts.cacheName !== undefined ?
	String(opts.cacheName) : null, a = all(), i, e;
   for (i = 0; i < a.length; i++) {
    if (only !== null && a[i][0] !== only) continue;
    e = found(a[i], input === undefined ? 'undefined' : input, o)[0];
    if (e) return response(e);
   }
   return undefined;
  });
 },
 has: function(name){ var t = this, n = arguments.length;
  return soon(function(){
   storageCheck(t);
   arg(n, 1, "'has' on 'CacheStorage'");
   return named(String(name)) !== null;
  });
 },
 open: function(name){ var t = this, n = arguments.length;
  return soon(function(){
   storageCheck(t);
   arg(n, 1, "'open' on 'CacheStorage'");
   name = String(name);
   var c = named(name), o;
   if (c === null) { c = [name, []]; all().push(c); needs.touch(); }
   o = Object.create(Cache.prototype);
   CACHES.set(o, c);
   return o;
  });
 },
 'delete': function(name){ var t = this, n = arguments.length;
  return soon(function(){
   storageCheck(t);
   arg(n, 1, "'delete' on 'CacheStorage'");
   var a = all(), c = named(String(name));
   if (c === null) return false;
   a.splice(a.indexOf(c), 1);
   needs.touch();
   return true;
  });
 },
 keys: function(){ var t = this;
  return soon(function(){
   storageCheck(t);
   return all().map(function(c){ return c[0]; });
  });
 }
};
function install(ctor, methods){
 Object.keys(methods).forEach(function(k){
  Object.defineProperty(ctor.prototype, k, { value: methods[k],
	configurable: true, enumerable: true, writable: true });
 });
}
/* the optional arguments are not in a method's length */
[['match', 1], ['matchAll', 0], ['delete', 1], ['keys', 0]].forEach(function(p){
 Object.defineProperty(cacheMethods[p[0]], 'length', { value: p[1], configurable: true });
});
Object.defineProperty(storageMethods.match, 'length', { value: 1, configurable: true });
install(Cache, cacheMethods);
install(CacheStorage, storageMethods);
W.Cache = Cache;
W.CacheStorage = CacheStorage;
var one = Object.create(CacheStorage.prototype);
STORAGE.add(one);
Object.defineProperty(W, 'caches', { configurable: true, enumerable: true,
 get: function(){ return one; } });
})();
