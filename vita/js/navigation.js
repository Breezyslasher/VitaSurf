/*
 * Copyright 2026 VitaSurf contributors
 *
 * This file is part of VitaSurf, a PS Vita port of NetSurf.
 * Licensed under the GNU General Public License version 2.
 */

/*
 * The Navigation API (VitaSurf): window.navigation, a unit run the first
 * time a page asks for it (lazy.js). Until then nothing here costs a page
 * that routes with history alone anything.
 *
 * The entries are the document's own, those history (prelude.js) keeps for
 * pushState and fragments; what the window had before the page is not among
 * them. Everything that moves the document asks here first (NV.__vitaNavAsk:
 * history, location, a link a script or the user follows, NetSurf's own
 * through js_navigating), and is told when it has moved (NV.__vitaNavMoved).
 * A page that intercepts one has its address changed at once, whatever the
 * address, and its handlers run; one that cancels it stays where it is. A
 * form's navigation is not asked about yet.
 */
(function(){
'use strict';
var W = window, D = W.document, H = NV.__vitaHist, ET = REAL.EventTarget,
 S = new WeakMap(), ENTRY = new WeakMap(), ongoing = null, transition = null,
 handling = 0, nav;

function get(o){
 var s = S.get(o);
 if (!s) throw new TypeError('Illegal invocation');
 return s;
}
/* an interface: its attributes read from what the object holds */
function kind(name, parent, attrs){
 var C = function(){ throw new TypeError("Failed to construct '" + name + "': Illegal constructor"); };
 C.prototype = Object.create(parent ? parent.prototype : Object.prototype, {
  constructor: { value: C, writable: true, configurable: true } });
 attrs.forEach(function(k){
  Object.defineProperty(C.prototype, k, { configurable: true, enumerable: true,
   get: function(){ var v = get(this)[k]; return typeof v === 'function' ? v() : v; } });
 });
 W[name] = C;
 return C;
}
function make(C, state){
 var o = Object.create(C.prototype);
 S.set(o, state);
 return o;
}
function method(C, name, f){
 Object.defineProperty(C.prototype, name, { configurable: true, enumerable: true,
  writable: true, value: f });
}
function handler(C, type){
 var on = new WeakMap(), k = 'on' + type;
 Object.defineProperty(C.prototype, k, { configurable: true, enumerable: true,
  get: function(){ var h = on.get(this); return h ? h.f : null; },
  set: function(f){
   var h = on.get(this);
   if (!h) {
    h = { f: null };
    on.set(this, h);
    this.addEventListener(type, function(e){
     if (typeof h.f === 'function' && h.f.call(this, e) === false) e.preventDefault();
    });
   }
   h.f = typeof f === 'function' ? f : null;
  } });
}
function send(target, e){
 try { target.dispatchEvent(H.ua(e)); }
 catch (x) { if (NV.__vitaReportError) NV.__vitaReportError(x, W.location.href); }
}
function clone(v){ return v === undefined ? undefined : W.structuredClone(v); }

/* --- entries ----------------------------------------------------------- */
var Entry = kind('NavigationHistoryEntry', ET, ['url', 'key', 'id', 'index', 'sameDocument']);
method(Entry, 'getState', function getState(){ return clone(get(this).e.navState); });
handler(Entry, 'dispose');
function uuid(){
 var h = '0123456789abcdef', s = '', i;
 for (i = 0; i < 36; i++)
  s += i === 8 || i === 13 || i === 18 || i === 23 ? '-' : i === 14 ? '4' : h[Math.random() * 16 | 0];
 return s;
}
/* the object for what history keeps, one for as long as it is there */
function entryOf(e){
 var o = ENTRY.get(e);
 if (!o) {
  if (!e.key) e.key = uuid();
  e.id = uuid();
  o = make(Entry, { e: e, url: e.url, key: e.key, id: e.id, sameDocument: true,
   index: function(){ return H.stack().indexOf(e); } });
  ENTRY.set(e, o);
 }
 return o;
}
function current(){ return H.stack()[H.at()]; }
var known = H.stack().map(entryOf);
/* the ones that are gone from the list hear of it */
function dispose(){
 var now = H.stack().map(entryOf), gone = known.filter(function(o){ return now.indexOf(o) < 0; });
 known = now;
 gone.forEach(function(o){ send(o, new REAL.Event('dispose')); });
}

/* --- events ------------------------------------------------------------ */
function eventKind(name, attrs){
 var C = function(type, init){
  if (!new.target) throw new TypeError("Failed to construct '" + name + "': Please use the 'new' operator, this DOM object constructor cannot be called as a function.");
  if (!init) throw new TypeError("Failed to construct '" + name + "': 2 arguments required, but only " + arguments.length + ' present.');
  var e = Reflect.construct(REAL.Event, [type, init], new.target), s = {};
  attrs.forEach(function(k){ s[k[0]] = init[k[0]] !== undefined ? init[k[0]] : k[1]; });
  S.set(e, s);
  return e;
 };
 C.prototype = Object.create(REAL.Event.prototype, {
  constructor: { value: C, writable: true, configurable: true } });
 attrs.forEach(function(k){
  Object.defineProperty(C.prototype, k[0], { configurable: true, enumerable: true,
   get: function(){ return get(this)[k[0]]; } });
 });
 W[name] = C;
 return C;
}
var NavigateEvent = eventKind('NavigateEvent', [['navigationType', 'push'], ['destination', null],
 ['canIntercept', false], ['userInitiated', false], ['hashChange', false], ['signal', null],
 ['formData', null], ['downloadRequest', null], ['info', undefined], ['hasUAVisualTransition', false],
 ['sourceElement', null]]),
 ChangeEvent = eventKind('NavigationCurrentEntryChangeEvent', [['navigationType', null], ['from', null]]);
method(NavigateEvent, 'intercept', function intercept(o){
 var s = get(this);
 if (!s.canIntercept) throw new REAL.DOMException("Failed to execute 'intercept' on 'NavigateEvent': A navigation with URL '" +
  s.destination.url + "' cannot be intercepted by in a window with origin '" + W.location.origin + "' and URL '" + W.location.href + "'.", 'SecurityError');
 if (!s.sending) throw new REAL.DOMException("Failed to execute 'intercept' on 'NavigateEvent': intercept() may only be called while the navigate event is being dispatched.", 'InvalidStateError');
 if (this.defaultPrevented) throw new REAL.DOMException("Failed to execute 'intercept' on 'NavigateEvent': intercept() may not be called if the event has been canceled.", 'InvalidStateError');
 s.taken = true;
 if (o && typeof o === 'object') {
  if (typeof o.handler === 'function') s.handlers.push(o.handler);
  if (o.focusReset !== undefined) s.focus = String(o.focusReset);
  if (o.scroll !== undefined) s.scrolls = String(o.scroll);
 }
});
method(NavigateEvent, 'scroll', function scroll(){
 var s = get(this);
 if (!s.taken || s.over) throw new REAL.DOMException("Failed to execute 'scroll' on 'NavigateEvent': scroll() may only be called on an intercepted event that is not finished.", 'InvalidStateError');
 scrollFor(s);
});
var Destination = kind('NavigationDestination', null, ['url', 'key', 'id', 'index', 'sameDocument']);
method(Destination, 'getState', function getState(){ return clone(get(this).state); });
var Transition = kind('NavigationTransition', null, ['navigationType', 'from', 'finished', 'committed', 'to']);
var Activation = kind('NavigationActivation', null, ['navigationType', 'from', 'entry']);

/* --- a navigation ------------------------------------------------------ */
/* where the page is to be scrolled once its new content is there */
function scrollFor(s){
 var i, t = null, e = s.to;
 if (s.scrolled) return;
 s.scrolled = true;
 if (s.navigationType === 'traverse' || s.navigationType === 'reload') {
  if (e && e.y !== undefined) W.scrollTo(e.x, e.y);
  return;
 }
 i = s.destination.url.indexOf('#');
 if (i >= 0) try { t = D.getElementById(decodeURIComponent(s.destination.url.slice(i + 1))); } catch (x) {}
 if (t) t.scrollIntoView(); else W.scrollTo(0, 0);
}
function changed(type, from){
 send(nav, new ChangeEvent('currententrychange', { navigationType: type, from: from }));
 dispose();
}
function abortError(){ return new REAL.DOMException('Navigation was aborted', 'AbortError'); }
/* one that ends without its page: the page hears why, then who asked */
function fail(s, err){
 var m = err && err.message !== undefined ? 'Uncaught ' + (err instanceof REAL.DOMException ? '' : err.name + ': ' + err.message) : 'Uncaught ' + err;
 if (s.over) return;
 s.over = true;
 if (ongoing === s) ongoing = null;
 H.abort(s.signal, err);
 send(nav, new REAL.ErrorEvent('navigateerror', { error: err, message: m }));
 if (s.api) { s.api.uncommitted(err); s.api.unfinished(err); }
 if (s.transition) { s.transition.no(err); if (transition === s.transition.o) transition = null; }
}
function finish(s){
 if (s.over) return;
 s.over = true;
 if (ongoing === s) ongoing = null;
 if (s.taken) {
  if (s.focus !== 'manual' && D.activeElement && D.activeElement !== D.body && D.activeElement === s.focused)
   D.activeElement.blur();
  if (s.scrolls !== 'manual') scrollFor(s);
 }
 send(nav, new REAL.Event('navigatesuccess'));
 if (s.api) s.api.finished(entryOf(current()));
 if (s.transition) { s.transition.yes(); if (transition === s.transition.o) transition = null; }
}
function deferred(){
 var d = {};
 d.p = new Promise(function(yes, no){ d.yes = yes; d.no = no; });
 d.p.catch(function(){});
 return d;
}
/* navigate()'s two promises and what settles them */
function result(){
 var c = deferred(), f = deferred();
 return { o: { committed: c.p, finished: f.p }, committed: c.yes, uncommitted: c.no,
  finished: f.yes, unfinished: f.no };
}
var asking = null;	/* what this unit itself is doing: its promises and state */

/*
 * A document is to move: true when it is not to, for a page that has
 * cancelled it or taken it over. url is whole; o.same says that the document
 * stays (a fragment, or history's), o.hash that only the fragment differs,
 * o.state what history.pushState was given, o.index a traversal's place, o.user
 * and o.el who began it and from what.
 */
NV.__vitaNavAsk = function(type, url, o){
 var api = asking, from = entryOf(current()), e, s, to = null, c, dest, u, can, list;
 asking = null;
 if (ongoing) fail(ongoing, abortError());
 if (type === 'traverse') to = H.stack()[o.index];
 dest = make(Destination, { url: url, key: to ? entryOf(to).key : '', id: to ? entryOf(to).id : '',
  index: to ? o.index : -1, sameDocument: !!o.same,
  state: to ? to.navState : api && api.given ? api.state : type === 'reload' ? current().navState : undefined });
 try { u = new REAL.URL(url); } catch (x) { u = null; }
 c = W.location;
 /* only within what the page's own address may be made */
 can = !!u && u.protocol === c.protocol && u.host === c.host &&
  (/^https?:$/.test(u.protocol) || u.pathname === c.pathname);
 e = new NavigateEvent('navigate', { cancelable: true, navigationType: type, destination: dest,
  canIntercept: can, userInitiated: !!o.user, hashChange: !!o.hash && type !== 'reload',
  signal: new REAL.AbortController().signal, info: api ? api.info : undefined, sourceElement: o.el || null });
 s = get(e);
 s.handlers = []; s.sending = true; s.api = api; s.to = to; s.focused = null;
 ongoing = s;
 send(nav, e);
 s.sending = false;
 if (s.over) return true;	/* a listener began another */
 if (e.defaultPrevented) { fail(s, abortError()); return true; }
 if (!s.taken) {
  /* moved by who asked, who says so when it has; one that leaves the
     document takes this with it */
  s.waits = true;
  return false;
 }
 /* the page's: its address is the new one at once */
 c = deferred();
 s.transition = { yes: c.yes, no: c.no, o: make(Transition, { navigationType: type, from: from,
  finished: c.p, committed: Promise.resolve(), to: dest }) };
 transition = s.transition.o;
 if (type === 'reload') {
  if (api && api.given) current().navState = api.state;
 } else {
  NV.__vitaNavQuiet = true;
  try {
   if (to) H.walk(o.index);
   else H.move({ state: o.state === undefined ? null : o.state, url: url,
     navState: api && api.given ? api.state : o.hash ? current().navState : undefined,
     key: type === 'replace' ? current().key : undefined }, type === 'replace');
  } finally { NV.__vitaNavQuiet = false; }
 }
 changed(type, from);
 if (api) api.committed(entryOf(current()));
 s.focused = D.activeElement;
 list = s.handlers.map(function(h){ try { return Promise.resolve(h()); } catch (x) { return Promise.reject(x); } });
 list.forEach(function(p){ p.then(undefined, function(x){ fail(s, x); }); });
 Promise.all(list).then(function(){ finish(s); }, function(){});
 return true;
};
/* history or the location has moved the document, from the entry given */
NV.__vitaNavMoved = function(type, was){
 var s = ongoing, api = s && s.api;
 if (NV.__vitaNavQuiet) return;
 if (api && api.given && type !== 'traverse') current().navState = api.state;
 changed(type, entryOf(was));
 if (!s || !s.waits) return;
 if (api) api.committed(entryOf(current()));
 Promise.resolve().then(function(){ finish(s); });
};

/* --- navigation -------------------------------------------------------- */
var Navigation = kind('Navigation', ET, []);
function attr(k, f){
 Object.defineProperty(Navigation.prototype, k, { configurable: true, enumerable: true,
  get: function(){ get(this); return f(); } });
}
attr('currentEntry', function(){ return entryOf(current()); });
attr('transition', function(){ return transition; });
attr('activation', function(){ return activation; });
attr('canGoBack', function(){ return H.at() > 0; });
attr('canGoForward', function(){ return H.at() < H.stack().length - 1; });
['navigate', 'navigatesuccess', 'navigateerror', 'currententrychange'].forEach(function(t){ handler(Navigation, t); });
method(Navigation, 'entries', function entries(){ get(this); return H.stack().map(entryOf); });
method(Navigation, 'updateCurrentEntry', function updateCurrentEntry(o){
 var e = current();
 get(this);
 if (!arguments.length) throw new TypeError("Failed to execute 'updateCurrentEntry' on 'Navigation': 1 argument required, but only 0 present.");
 if (!o || o.state === undefined) throw new TypeError("Failed to execute 'updateCurrentEntry' on 'Navigation': Failed to read the 'state' property from 'NavigationUpdateCurrentEntryOptions': Required member is undefined.");
 e.navState = clone(o.state);
 changed(null, entryOf(e));
});
function refused(err){
 var r = result();
 r.uncommitted(err); r.unfinished(err);
 return r.o;
}
function begin(o){
 var r = result();
 r.info = o && o.info;
 r.given = !!o && o.state !== undefined;
 if (r.given) r.state = clone(o.state);
 return r;
}
method(Navigation, 'navigate', function navigate(url, o){
 var u, r, how, here = W.location.href;
 get(this);
 if (!arguments.length) throw new TypeError("Failed to execute 'navigate' on 'Navigation': 1 argument required, but only 0 present.");
 how = o && o.history !== undefined ? String(o.history) : 'auto';
 if (!/^(?:auto|push|replace)$/.test(how)) throw new TypeError("Failed to execute 'navigate' on 'Navigation': Failed to read the 'history' property from 'NavigationNavigateOptions': The provided value '" + how + "' is not a valid enum value of type NavigationHistoryBehavior.");
 try { u = new REAL.URL(String(url), D.baseURI || here).href; }
 catch (x) { return refused(new REAL.DOMException("Invalid URL '" + url + "'.", 'SyntaxError')); }
 if (how === 'push' && /^javascript:/i.test(u)) return refused(new REAL.DOMException("A navigation to a javascript: URL cannot be a push.", 'NotSupportedError'));
 try { r = begin(o); } catch (x) { return refused(x); }
 asking = r;
 NV.__vitaGo(u, how === 'replace' || how === 'auto' && u === here);
 asking = null;
 return r.o;
});
method(Navigation, 'reload', function reload(o){
 var r;
 get(this);
 try { r = begin(o); } catch (x) { return refused(x); }
 asking = r;
 W.location.reload();
 asking = null;
 return r.o;
});
function traverse(i, o){
 var r = begin({ info: o && o.info });
 W.setTimeout(function(){
  asking = r;
  if (!H.go(i)) { asking = null; r.uncommitted(abortError()); r.unfinished(abortError()); }
  asking = null;
 }, 0);
 return r.o;
}
method(Navigation, 'traverseTo', function traverseTo(key, o){
 var l = H.stack(), i, r;
 get(this);
 if (!arguments.length) throw new TypeError("Failed to execute 'traverseTo' on 'Navigation': 1 argument required, but only 0 present.");
 key = String(key);
 for (i = 0; i < l.length && entryOf(l[i]).key !== key; i++);
 if (i === l.length) return refused(new REAL.DOMException('Invalid key', 'InvalidStateError'));
 if (i === H.at()) { r = result(); r.committed(entryOf(l[i])); r.finished(entryOf(l[i])); return r.o; }
 return traverse(i, o);
});
method(Navigation, 'back', function back(o){
 get(this);
 return H.at() > 0 ? traverse(H.at() - 1, o) : refused(new REAL.DOMException('Cannot go back', 'InvalidStateError'));
});
method(Navigation, 'forward', function forward(o){
 get(this);
 return H.at() < H.stack().length - 1 ? traverse(H.at() + 1, o) : refused(new REAL.DOMException('Cannot go forward', 'InvalidStateError'));
});
nav = make(Navigation, {});
var activation = make(Activation, { navigationType: 'push', from: null, entry: known[0] });
NV.__vitaNavigation = nav;
})();
