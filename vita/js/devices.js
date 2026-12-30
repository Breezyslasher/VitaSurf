/*
 * Copyright 2026 VitaSurf contributors
 *
 * This file is part of VitaSurf, a PS Vita port of NetSurf.
 * Licensed under the GNU General Public License version 2.
 */

/*
 * What a page may ask of a device that this one does not give it
 * (VitaSurf): where it is, a camera or a microphone, a stored credential,
 * a voice. Pages call these without looking whether they are there, as
 * every browser has them, and stopped at a TypeError; each now answers as
 * a browser does with nothing to give or a user who said no. A unit run
 * the first time a page uses one of them (lazy.js).
 *
 * PublicKeyCredential is not here, as pages offer a passkey where it is,
 * and nor is RTCPeerConnection. A wake lock is granted: the screen stays on
 * while a page is on it (vita/surface/vita.c). The cookie store, which is the
 * document's cookies by promises, is here as it is made of the same parts, and
 * so is navigator.connection, which a page reads before it chooses pictures:
 * nothing is measured, so it says what one that has not looked yet does.
 */
(function(){
'use strict';
var W = window, n = W.navigator, secure = !!W.isSecureContext, D = W.document;
var reject = Promise.reject.bind(Promise), STATE = new WeakMap();

function illegal(name){
 return function(){ throw new TypeError("Failed to construct '" + name + "': Illegal constructor"); };
}
function named(name, C, parent){
 Object.defineProperty(C, 'name', { value: name, configurable: true });
 if (parent) C.prototype = Object.create(parent.prototype, { constructor: { value: C, writable: true, configurable: true } });
 W[name] = C;
 return C.prototype;
}
function failed(op, on, msg, name){
 var text = "Failed to execute '" + op + "' on '" + on + "': " + msg;
 return name ? new REAL.DOMException(text, name) : new TypeError(text);
}
function state(o){
 var s = STATE.get(o);
 if (!s) throw new TypeError('Illegal invocation');
 return s;
}
function getters(proto, names){
 names.split(' ').filter(Boolean).forEach(function(k){
  Object.defineProperty(proto, k, { configurable: true, enumerable: true, get: function(){ return state(this)[k]; } });
 });
}
/* an event handler attribute, which hears after what was there before it */
function handler(proto, type){
 Object.defineProperty(proto, 'on' + type, { configurable: true, enumerable: true,
  get: function(){ return state(this)['on' + type] || null; },
  set: function(f){
   var s = state(this), me = this;
   if (!s['hears' + type]) {
    s['hears' + type] = true;
    this.addEventListener(type, function(e){ var f = s['on' + type]; if (f) f.call(me, e); });
   }
   s['on' + type] = typeof f === 'function' ? f : null;
  } });
}
function send(o, e){ o.dispatchEvent(NV.__vitaUaEvent(e)); }
function soon(f){ setTimeout(f, 0); }

/* --- where it is ------------------------------------------------------- */
var GP = named('Geolocation', illegal('Geolocation')), watches = 0;
var GEP = named('GeolocationPositionError', illegal('GeolocationPositionError'));
getters(GEP, 'code message');
getters(named('GeolocationPosition', illegal('GeolocationPosition')), 'coords timestamp');
getters(named('GeolocationCoordinates', illegal('GeolocationCoordinates')),
 'latitude longitude altitude accuracy altitudeAccuracy heading speed');
[['PERMISSION_DENIED', 1], ['POSITION_UNAVAILABLE', 2], ['TIMEOUT', 3]].forEach(function(c){
 [GEP, REAL.GeolocationPositionError].forEach(function(o){
  Object.defineProperty(o, c[0], { value: c[1], enumerable: true }); });
});
/* what a browser gives of one to JSON.stringify */
function json(name, keys){
 REAL[name].prototype.toJSON = function toJSON(){
  var o = {}, self = this;
  keys.split(' ').forEach(function(k){
   var v = self[k];
   o[k] = v && typeof v.toJSON === 'function' ? v.toJSON() : v; });
  return o; };
}
json('GeolocationPosition', 'timestamp coords');
json('GeolocationCoordinates',
 'accuracy latitude longitude altitude altitudeAccuracy heading speed');
function refuse(op, args){
 if (args.length < 1) throw failed(op, 'Geolocation', '1 argument required, but only 0 present.');
 if (typeof args[0] !== 'function') throw failed(op, 'Geolocation', "parameter 1 is not of type 'Function'.");
 if (args[1] !== undefined && args[1] !== null && typeof args[1] !== 'function')
  throw failed(op, 'Geolocation', "parameter 2 is not of type 'Function'.");
 var no = args[1];
 if (no) soon(function(){
  var e = Object.create(GEP);
  STATE.set(e, { code: 1, message: secure ? 'User denied Geolocation' :
   'Only secure origins are allowed (see: https://goo.gl/Y0ZkNV).' });
  no(e);
 });
}
GP.getCurrentPosition = function getCurrentPosition(successCallback){ refuse('getCurrentPosition', arguments); };
GP.watchPosition = function watchPosition(successCallback){ refuse('watchPosition', arguments); return ++watches; };
GP.clearWatch = function clearWatch(watchId){
 if (arguments.length < 1) throw failed('clearWatch', 'Geolocation', '1 argument required, but only 0 present.');
};

var got = { geolocation: Object.create(GP) };

if (secure) {
 /* --- cameras and microphones ------------------------------------------ */
 var MP = named('MediaDevices', illegal('MediaDevices'), REAL.EventTarget);
 getters(named('MediaDeviceInfo', illegal('MediaDeviceInfo')), 'deviceId kind label groupId');
 json('MediaDeviceInfo', 'deviceId kind label groupId');
 named('InputDeviceInfo', illegal('InputDeviceInfo'), REAL.MediaDeviceInfo).getCapabilities =
  function getCapabilities(){ state(this); return {}; };
 handler(MP, 'devicechange');
 MP.enumerateDevices = function enumerateDevices(){ return Promise.resolve([]); };
 MP.getSupportedConstraints = function getSupportedConstraints(){ return {}; };
 MP.getUserMedia = function getUserMedia(constraints){
  if (!constraints || (!constraints.audio && !constraints.video))
   return reject(failed('getUserMedia', 'MediaDevices', 'At least one of audio and video must be requested'));
  return reject(new REAL.DOMException('Requested device not found', 'NotFoundError'));
 };
 MP.getDisplayMedia = function getDisplayMedia(){ return reject(new REAL.DOMException('Not supported', 'NotSupportedError')); };
 got.mediaDevices = Object.create(MP);
 STATE.set(got.mediaDevices, {});

 /* --- credentials ------------------------------------------------------- */
 var CP = named('CredentialsContainer', illegal('CredentialsContainer'));
 getters(named('Credential', illegal('Credential')), 'id type');
 function asked(o, names){ return !!o && names.some(function(k){ return o[k] !== undefined; }); }
 CP.get = function get(options){
  if (!asked(options, ['password', 'federated', 'publicKey', 'otp', 'identity', 'digital']))
   return reject(new REAL.DOMException('No credential type was specified in the request.', 'NotSupportedError'));
  if (options.publicKey || options.identity || options.otp || options.digital)
   return reject(new REAL.DOMException('The operation either timed out or was not allowed. See: ' +
    'https://www.w3.org/TR/webauthn-2/#sctn-privacy-considerations-client.', 'NotAllowedError'));
  /* no password of this page's was ever kept through here */
  return Promise.resolve(null);
 };
 CP.create = function create(options){
  if (asked(options, ['publicKey'])) return reject(new REAL.DOMException('The operation either timed out or was not allowed.', 'NotAllowedError'));
  return reject(new REAL.DOMException("Only exactly one of 'password', 'federated', and 'publicKey' " +
   'credential types are currently supported.', 'NotSupportedError'));
 };
 CP.store = function store(credential){ return reject(new REAL.DOMException('Store operation not permitted for this credential.', 'NotSupportedError')); };
 CP.preventSilentAccess = function preventSilentAccess(){ return Promise.resolve(); };
 got.credentials = Object.create(CP);

 /* --- the screen, which stays on --------------------------------------------- */
 var WP = named('WakeLock', illegal('WakeLock'));
 var SP = named('WakeLockSentinel', illegal('WakeLockSentinel'), REAL.EventTarget), locks = [];
 getters(SP, 'type released');
 handler(SP, 'release');
 function letGo(l){
  var s = state(l), i = locks.indexOf(l);
  if (i >= 0) locks.splice(i, 1);
  if (s.released) return;
  s.released = true;
  send(l, new REAL.Event('release'));
 }
 SP.release = function release(){ var me = this; state(me); return Promise.resolve().then(function(){ letGo(me); }); };
 WP.request = function request(type){
  type = type === undefined ? 'screen' : String(type);
  if (type !== 'screen') return reject(failed('request', 'WakeLock', "The provided value '" + type +
   "' is not a valid enum value of type WakeLockType."));
  if (D.visibilityState !== 'visible') return reject(new REAL.DOMException('The requesting page is not visible', 'NotAllowedError'));
  var l = Object.create(SP);
  STATE.set(l, { type: 'screen', released: false });
  if (!locks.length) D.addEventListener('visibilitychange', function gone(){
   if (D.visibilityState === 'visible') return;
   D.removeEventListener('visibilitychange', gone);
   locks.slice().forEach(letGo);
  });
  locks.push(l);
  return Promise.resolve(l);
 };
 got.wakeLock = Object.create(WP);

 /* --- the document's cookies, by promises ------------------------------- */
 var KP = named('CookieStore', illegal('CookieStore'), REAL.EventTarget), seen = null, watching = false;
 function badCookie(op, msg){ return failed(op, 'CookieStore', msg); }
 function cookies(){
  return D.cookie.split('; ').filter(Boolean).map(function(c){
   var i = c.indexOf('=');
   return i < 0 ? { name: '', value: c } : { name: c.slice(0, i), value: c.slice(i + 1) };
  });
 }
 /* tell what changed since it was last looked at */
 function look(){
  var was = seen, now, changed, deleted;
  if (!was) return;
  now = seen = cookies();
  function lacks(l, c, same){ return !l.some(function(o){ return o.name === c.name && (!same || o.value === c.value); }); }
  changed = now.filter(function(c){ return lacks(was, c, true); });
  deleted = was.filter(function(c){ return lacks(now, c); }).map(function(c){ return { name: c.name, value: undefined }; });
  if (changed.length) send(got.cookieStore, new REAL.CookieChangeEvent('change', { changed: changed }));
  if (deleted.length) send(got.cookieStore, new REAL.CookieChangeEvent('change', { deleted: deleted }));
 }
 /* a response and another window set cookies without a word, so while
    anyone listens they are looked at now and then */
 function watch(){
  if (watching) return;
  watching = true;
  try { seen = cookies(); } catch (e) { return; }
  setInterval(look, 250);
 }
 function wanted(op, args, all){
  var o = args[0], name, url;
  if (o !== null && typeof o === 'object') {
   if (o.name !== undefined) name = String(o.name);
   if (o.url !== undefined) {
    url = new REAL.URL(String(o.url), D.baseURI);
    url.hash = '';
    if (url.href !== W.location.href.split('#')[0]) throw badCookie(op, 'URL must match the document URL');
   }
   if (!all && name === undefined && url === undefined) throw badCookie(op, 'CookieStoreGetOptions must not be empty');
  } else if (o !== undefined) {
   name = String(o);
  } else if (!all) {
   throw badCookie(op, 'CookieStoreGetOptions must not be empty');
  }
  name = name === undefined ? name : trim(name);
  return cookies().filter(function(c){ return name === undefined || c.name === name; });
 }
 function trim(s){ return s.replace(/^[ \t]+|[ \t]+$/g, ''); }
 /* write one, or take one out, once what was given holds */
 function put(op, o, gone){
  var name = trim(String(o.name)), value = gone ? '' : trim(String(o.value)), domain = null,
   path = o.path === undefined ? '/' : String(o.path), site = o.sameSite === undefined ? 'strict' : String(o.sameSite),
   until = null, text, host = W.location.hostname;
  if (['strict', 'lax', 'none'].indexOf(site) < 0) throw badCookie(op, "The provided value '" + site +
   "' is not a valid enum value of type CookieSameSite.");
  if (/[;\u0000-\u0008\u000a-\u001f\u007f]/.test(name + value)) throw badCookie(op,
   "Cookie name and value cannot contain ';' or a control character");
  if (name.indexOf('=') >= 0) throw badCookie(op, "Cookie name cannot contain '='");
  if (!name && !gone && (!value || value.indexOf('=') >= 0)) throw badCookie(op,
   "A cookie with an empty name must have a value without '='");
  if (new REAL.TextEncoder().encode(name + value).length > 4096) throw badCookie(op, 'Cookie name and value are too long');
  if (o.domain !== undefined && o.domain !== null) {
   domain = String(o.domain).toLowerCase();
   if (/^\.|[;\u0000-\u001f\u007f]/.test(domain)) throw badCookie(op, 'Cookie domain is not valid');
   if (domain !== host && host.slice(-domain.length - 1) !== '.' + domain)
    throw badCookie(op, 'Cookie domain must domain-match current host');
  }
  if (path.charAt(0) !== '/' || /[;\u0000-\u001f\u007f]/.test(path)) throw badCookie(op, "Cookie path must start with '/'");
  if (/^__(Host|Http|Host-Http)-/i.test(name) && (domain !== null || path !== '/') || /^__(Http|Host-Http)-/i.test(name))
   throw badCookie(op, 'Cookie name has a prefix whose conditions it does not meet');
  if (gone) until = 0;
  else if (o.maxAge !== undefined && o.maxAge !== null) until = Date.now() + 1000 * Math.trunc(+o.maxAge);
  else if (o.expires !== undefined && o.expires !== null) until = +o.expires;
  if (until !== null && !isFinite(until)) throw badCookie(op, 'The provided double value is non-finite.');
  text = name + '=' + value + '; path=' + path;
  if (domain !== null) text += '; domain=' + domain;
  if (until !== null) text += '; expires=' + new Date(Math.min(Math.max(until, 0), 253402300799000)).toUTCString();
  if (W.location.protocol === 'https:') text += '; secure';
  D.cookie = text + '; samesite=' + site;
  look();
 }
 KP.get = function get(){
  var me = this, args = arguments;
  try { state(me); args = wanted('get', args); } catch (e) { return reject(e); }
  return Promise.resolve(args.length ? args[0] : null);
 };
 KP.getAll = function getAll(){
  var me = this, args = arguments;
  try { state(me); args = wanted('getAll', args, true); } catch (e) { return reject(e); }
  return Promise.resolve(args);
 };
 KP.set = function set(name){
  var o = name;
  try {
   state(this);
   if (arguments.length > 1) o = { name: name, value: arguments[1] };
   if (o === null || typeof o !== 'object' || o.name === undefined || o.value === undefined)
    throw badCookie('set', "Required member 'name' or 'value' is undefined.");
   put('set', o);
  } catch (e) { return reject(e); }
  return Promise.resolve();
 };
 KP['delete'] = { 'delete': function(name){
  try {
   state(this);
   if (arguments.length < 1) throw badCookie('delete', '1 argument required, but only 0 present.');
   if (name === null || typeof name !== 'object') name = { name: name };
   if (name.name === undefined) throw badCookie('delete', "Required member 'name' is undefined.");
   put('delete', { name: name.name, domain: name.domain, path: name.path }, true);
  } catch (e) { return reject(e); }
  return Promise.resolve();
 } }['delete'];
 handler(KP, 'change');
 var KE = function(type, init){
  if (arguments.length < 1) throw new TypeError("Failed to construct 'CookieChangeEvent': 1 argument required, but only 0 present.");
  var e = Reflect.construct(REAL.Event, [type, init], new.target || KE), o = init || {};
  STATE.set(e, { changed: list(o.changed), deleted: list(o.deleted) });
  return e;
 };
 getters(named('CookieChangeEvent', KE, REAL.Event), 'changed deleted');
 function list(l){ return Object.freeze(l ? arrayFrom(l) : []); }
 got.cookieStore = Object.create(KP);
 STATE.set(got.cookieStore, {});
 NV.__vitaCookies = [got.cookieStore, watch];
}

/* --- speech, of which it has no voice ----------------------------------------- */
var UP = named('SpeechSynthesisUtterance', function SpeechSynthesisUtterance(text){
 if (!(this instanceof REAL.SpeechSynthesisUtterance)) throw new TypeError("Failed to construct 'SpeechSynthesisUtterance': " +
  "Please use the 'new' operator, this DOM object constructor cannot be called as a function.");
 var u = Reflect.construct(REAL.EventTarget, [], new.target);
 STATE.set(u, { text: text === undefined ? '' : String(text), lang: '', voice: null, volume: 1, rate: 1, pitch: 1 });
 return u;
}, REAL.EventTarget);
[['text'], ['lang'], ['volume', 0, 1], ['rate', 0.1, 10], ['pitch', 0, 2]].forEach(function(a){
 Object.defineProperty(UP, a[0], { configurable: true, enumerable: true,
  get: function(){ return state(this)[a[0]]; },
  set: function(v){
   var s = state(this);
   if (a.length === 1) { s[a[0]] = String(v); return; }
   v = Number(v);
   if (!isFinite(v)) throw new TypeError("Failed to set the '" + a[0] + "' property on 'SpeechSynthesisUtterance': The provided float value is non-finite.");
   s[a[0]] = Math.min(a[2], Math.max(a[1], v));
  } });
});
Object.defineProperty(UP, 'voice', { configurable: true, enumerable: true,
 get: function(){ return state(this).voice; }, set: function(v){ if (v === null) state(this).voice = null; } });
'start end error pause resume mark boundary'.split(' ').forEach(function(t){ handler(UP, t); });
getters(named('SpeechSynthesisVoice', illegal('SpeechSynthesisVoice')), 'voiceURI name lang localService default');
function speechEvent(name, parent, extra){
 var C = function(type, init){
  if (arguments.length < 2) throw new TypeError("Failed to construct '" + name + "': 2 arguments required, but only " + arguments.length + ' present.');
  var e = Reflect.construct(parent, name === 'SpeechSynthesisEvent' ? [type, init] : [type, init], new.target || C), s = STATE.get(e) || {};
  extra.forEach(function(k){ s[k[0]] = init[k[0]] === undefined ? k[1] : init[k[0]]; });
  STATE.set(e, s);
  return e;
 };
 getters(named(name, C, parent), extra.map(function(k){ return k[0]; }).join(' '));
}
speechEvent('SpeechSynthesisEvent', REAL.Event, [['utterance', null], ['charIndex', 0], ['charLength', 0], ['elapsedTime', 0], ['name', '']]);
speechEvent('SpeechSynthesisErrorEvent', REAL.SpeechSynthesisEvent, [['error', 'synthesis-unavailable']]);
var YP = named('SpeechSynthesis', illegal('SpeechSynthesis'), REAL.EventTarget);
getters(YP, 'pending speaking paused');
handler(YP, 'voiceschanged');
YP.getVoices = function getVoices(){ return []; };
YP.cancel = function cancel(){};
YP.pause = function pause(){ state(this).paused = true; };
YP.resume = function resume(){ state(this).paused = false; };
YP.speak = function speak(utterance){
 if (arguments.length < 1) throw failed('speak', 'SpeechSynthesis', '1 argument required, but only 0 present.');
 if (!(utterance instanceof REAL.SpeechSynthesisUtterance)) throw failed('speak', 'SpeechSynthesis', "parameter 1 is not of type 'SpeechSynthesisUtterance'.");
 soon(function(){ send(utterance, new REAL.SpeechSynthesisErrorEvent('error', { utterance: utterance, error: 'synthesis-unavailable' })); });
};
got.speechSynthesis = Object.create(YP);
STATE.set(got.speechSynthesis, { pending: false, speaking: false, paused: false });

/* --- the network -------------------------------------------------------- */
var IP = named('NetworkInformation', illegal('NetworkInformation'), REAL.EventTarget);
handler(IP, 'change');
getters(IP, 'effectiveType rtt downlink saveData');
got.connection = Object.create(IP);
STATE.set(got.connection, { effectiveType: '4g', rtt: 100, downlink: 10, saveData: false });

/* --- tasks by priority --------------------------------------------------- */
var RANK = { 'user-blocking': 0, 'user-visible': 2, background: 4 }, tasks = [], turns = 0;
var KP = named('Scheduler', illegal('Scheduler')), running = null;
/* one task at a time, the most urgent there is when its turn comes; what goes
   on after a yield before what has not begun */
function turn(){
 var best = 0, i, t, was = running;
 if (!tasks.length) return;
 for (i = 1; i < tasks.length; i++) if (rank(tasks[i]) < rank(tasks[best])) best = i;
 t = tasks.splice(best, 1)[0];
 running = t.priority();
 try { t.run(); } finally { running = was; }
}
function rank(t){ return RANK[t.priority()] - (t.more ? 1 : 0); }
function queue(t){ tasks.push(t); NV.__vitaQueueTask(turn); }
function drop(t){ var i = tasks.indexOf(t); if (i >= 0) tasks.splice(i, 1); }
function priorityIn(v, op){
 v = String(v);
 if (!HAS.call(RANK, v)) throw failed(op, 'Scheduler', "Failed to read the 'priority' property from 'SchedulerPostTaskOptions': The provided value '" + v + "' is not a valid enum value of type TaskPriority.");
 return v;
}
KP.postTask = function postTask(f, o){
 var signal, fixed = null, delay = 0;
 state(this);
 if (typeof f !== 'function') return reject(failed('postTask', 'Scheduler', "parameter 1 is not of type 'Function'."));
 try {
  o = o || {};
  signal = o.signal || null;
  if (o.priority !== undefined) fixed = priorityIn(o.priority, 'postTask');
  delay = Math.max(0, Number(o.delay) || 0);
 } catch (e) { return reject(e); }
 return new Promise(function(yes, no){
  var over = false, t = {
   priority: function(){ return fixed || signal && TASK.get(signal) || 'user-visible'; },
   run: function(){
    over = true;
    if (signal) signal.removeEventListener('abort', stop);
    try { yes(f()); } catch (e) { no(e); }
   } };
  function stop(){ if (over) return; over = true; drop(t); no(signal.reason); }
  if (signal) {
   if (signal.aborted) { no(signal.reason); return; }
   signal.addEventListener('abort', stop);
  }
  if (delay) setTimeout(function(){ if (!over) queue(t); }, delay); else queue(t);
 });
};
KP['yield'] = { 'yield': function(){
 var p = running || 'user-visible';
 state(this);
 return new Promise(function(yes){ queue({ more: true, priority: function(){ return p; }, run: function(){ yes(); } }); });
} }['yield'];
var TASK = new WeakMap();
getters(named('TaskSignal', illegal('TaskSignal'), REAL.AbortSignal), '');
Object.defineProperty(REAL.TaskSignal.prototype, 'priority', { configurable: true, enumerable: true,
 get: function(){ if (!TASK.has(this)) throw new TypeError('Illegal invocation'); return TASK.get(this); } });
handler(REAL.TaskSignal.prototype, 'prioritychange');
/* AbortSignal.any's, with a priority: a word, or another signal's */
REAL.TaskSignal.any = function any(signals){
 var init = arguments[1], s = REAL.AbortSignal.any(signals), p = init && init.priority;
 if (p === undefined) p = 'user-visible';
 Object.setPrototypeOf(s, REAL.TaskSignal.prototype);
 STATE.set(s, {});
 TASK.set(s, TASK.has(p) ? TASK.get(p) : priorityIn(p, 'any'));
 if (TASK.has(p)) p.addEventListener('prioritychange', function(){ TASK.set(s, TASK.get(p)); });
 return s;
};
getters(named('TaskPriorityChangeEvent', function(type, init){
 if (!new.target || !init) throw new TypeError("Failed to construct 'TaskPriorityChangeEvent': 2 arguments required.");
 var e = Reflect.construct(REAL.Event, [type, init], new.target);
 STATE.set(e, { previousPriority: init.previousPriority });
 return e;
}, REAL.Event), 'previousPriority');
var CP = named('TaskController', function(o){
 if (!new.target) throw new TypeError("Failed to construct 'TaskController': Please use the 'new' operator, this DOM object constructor cannot be called as a function.");
 var c = Reflect.construct(REAL.AbortController, [], new.target);
 Object.setPrototypeOf(c.signal, REAL.TaskSignal.prototype);
 STATE.set(c.signal, {});
 TASK.set(c.signal, o && o.priority !== undefined ? priorityIn(o.priority, 'postTask') : 'user-visible');
 return c;
}, REAL.AbortController);
CP.setPriority = function setPriority(p){
 var was = TASK.get(this.signal);
 p = priorityIn(p, 'postTask');
 if (p === was) return;
 TASK.set(this.signal, p);
 send(this.signal, new REAL.TaskPriorityChangeEvent('prioritychange', { previousPriority: was }));
};
got.scheduler = Object.create(KP);
STATE.set(got.scheduler, {});

NV.__vitaDevices = got;
})();
