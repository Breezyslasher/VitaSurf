/*
 * Copyright 2026 VitaSurf contributors
 *
 * This file is part of VitaSurf, a PS Vita port of NetSurf.
 * Licensed under the GNU General Public License version 2.
 */

/*
 * The Web Locks API (VitaSurf): navigator.locks, LockManager and Lock, a
 * unit run the first time a page uses one of them (lazy.js), on secure
 * contexts alone.
 *
 * An origin's locks are one list, shared by its pages, frames and workers
 * that are in one runtime: the first to ask makes it, and the others take
 * it from any of those that has it (NV.__vitaPeers). An entry belongs to
 * the realm that asked, and only that realm's functions settle it. One
 * whose realm has gone, or whose page was left, holds nothing: it is
 * dropped by whoever looks at the list next, and a realm that waits behind
 * another's looks again every WATCH ms, as nothing tells it.
 */
(function(){
'use strict';
var W = window, WATCH = 250, reject = Promise.reject.bind(Promise);
var state = null, LOCKS = new WeakMap(), manager, client = null, watching = null;

function failed(op, msg, name){
 var text = "Failed to execute '" + op + "' on 'LockManager': " + msg;
 return name ? new REAL.DOMException(text, name) : new TypeError(text);
}
/* the origin's list: {held: [entry], queue: [entry]} */
function shared(){
 var i, p;
 if (state) return state;
 p = NV.__vitaPeers();
 for (i = 0; i < p.length && !state; i++) state = p[i].__vitaLockState || null;
 if (!state) state = { held: [], queue: [] };
 NV.__vitaLockState = state;
 return state;
}
function drop(list, e){
 var i = list.indexOf(e);
 if (i >= 0) list.splice(i, 1);
 return i >= 0;
}
/* what a realm that has gone still had */
function sweep(){
 var s = shared(), p = null;
 [s.held, s.queue].forEach(function(l){
  for (var i = l.length - 1; i >= 0; i--) {
   if (l[i].realm === NV) continue;
   if (!p) p = NV.__vitaPeers();
   if (p.indexOf(l[i].realm) < 0) l.splice(i, 1);
  }
 });
}
/* whether e could be held now, with what is before it in the queue */
function free(e){
 var s = shared(), i, q;
 for (i = 0; i < s.held.length; i++)
  if (s.held[i].name === e.name &&
      (e.mode === 'exclusive' || s.held[i].mode === 'exclusive')) return false;
 for (i = 0; i < s.queue.length; i++) {
  q = s.queue[i];
  if (q === e) return true;
  if (q.name === e.name) return false;
 }
 return true;
}
/* give the locks that can be had to those that wait, in their order */
function serve(){
 var s, i, e, waits = false;
 sweep();
 s = shared();
 for (i = 0; i < s.queue.length; i++) {
  e = s.queue[i];
  if (!free(e)) { if (e.realm === NV) waits = true; continue; }
  s.queue.splice(i--, 1);
  s.held.push(e);
  e.granted();
 }
 if (waits && watching === null && s.held.concat(s.queue).some(
     function(o){ return o.realm !== NV; }))
  watching = setTimeout(function(){ watching = null; serve(); }, WATCH);
}

function Lock(){ throw new TypeError('Illegal constructor'); }
['name', 'mode'].forEach(function(k){
 Object.defineProperty(Lock.prototype, k, { configurable: true, enumerable: true,
  get: function(){
   var e = LOCKS.get(this);
   if (!e) throw new TypeError('Illegal invocation');
   return e[k];
  } });
});
function lockOf(e){
 var l = Object.create(REAL.Lock.prototype);
 LOCKS.set(l, e);
 return l;
}

function LockManager(){ throw new TypeError('Illegal constructor'); }
LockManager.prototype.request = function request(name, options){
 var op = 'request', n = arguments.length, cb, o, mode = 'exclusive', signal,
  ifAvailable, steal;
 if (this !== manager) return reject(failed(op, 'Illegal invocation'));
 if (n < 2) return reject(failed(op, '2 arguments required, but only ' + n +
  ' present.'));
 try {
  name = String(name);
  cb = n > 2 ? arguments[2] : options;
  if (typeof cb !== 'function') throw failed(op, 'parameter ' +
   (n > 2 ? 3 : 2) + " is not of type 'Function'.");
  o = n > 2 && options !== undefined && options !== null ? options : {};
  if (typeof o !== 'object' && typeof o !== 'function') throw failed(op,
   "The provided value is not of type 'LockOptions'.");
  ifAvailable = !!o.ifAvailable;
  if (o.mode !== undefined) mode = String(o.mode);
  if (mode !== 'exclusive' && mode !== 'shared') throw failed(op,
   "Failed to read the 'mode' property from 'LockOptions': The provided value '" +
   mode + "' is not a valid enum value of type LockMode.");
  signal = o.signal;
  if (signal !== undefined && !(signal instanceof REAL.AbortSignal)) throw failed(op,
   "Failed to read the 'signal' property from 'LockOptions': Failed to convert " +
   "value to 'AbortSignal'.");
  steal = !!o.steal;
 } catch (e) { return reject(e); }
 if (NV.__vitaOpaque) return reject(failed(op, 'Access to the Locks API is ' +
  'denied in this context.', 'SecurityError'));
 function no(msg){ return reject(failed(op, msg, 'NotSupportedError')); }
 if (name.charAt(0) === '-') return no("Names cannot start with '-'.");
 if (steal && ifAvailable) return no("The 'steal' and 'ifAvailable' options " +
  'cannot be used together.');
 if (steal && mode !== 'exclusive') return no("The 'steal' option may only be " +
  "used with 'exclusive' locks.");
 if (signal && ifAvailable) return no("The 'signal' and 'ifAvailable' options " +
  'cannot be used together.');
 if (signal && steal) return no("The 'signal' and 'steal' options cannot be " +
  'used together.');
 if (signal && signal.aborted) return reject(signal.reason);
 if (client === null) client = W.crypto.randomUUID();
 return new Promise(function(resolve, refuse){
  var s = shared(), e = { name: name, mode: mode, realm: NV, client: client };
  function aborted(){
   if (!drop(s.queue, e) && !drop(s.held, e)) return;
   e.over = true;
   refuse(signal.reason);
   serve();
  }
  /* call the page's function with what it is given, and hold the lock for
     as long as what it answers is pending */
  function call(lock){
   var r;
   try { r = Promise.resolve(cb(lock)); } catch (x) { r = reject(x); }
   function done(settle){
    return function(v){
     if (lock && !drop(s.held, e)) return;
     settle(v);
     if (lock) serve();
    };
   }
   r.then(done(resolve), done(refuse));
  }
  /* the lock is e's; its function runs in a job of its own */
  e.granted = function(){
   Promise.resolve().then(function(){
    if (e.over) return;
    if (signal) signal.removeEventListener('abort', aborted);
    call(lockOf(e));
   });
  };
  e.broken = function(){
   e.over = true;
   refuse(new REAL.DOMException("Lock broken by another request with the 'steal' " +
    'option.', 'AbortError'));
  };
  sweep();
  if (steal) {
   s.held.filter(function(h){ return h.name === name; }).forEach(function(h){
    drop(s.held, h);
    h.broken();
   });
   s.held.push(e);
   e.granted();
   return;
  }
  if (ifAvailable && !free(e)) {
   Promise.resolve().then(function(){ call(null); });
   return;
  }
  if (signal) signal.addEventListener('abort', aborted);
  s.queue.push(e);
  serve();
 });
};
LockManager.prototype.query = function query(){
 if (this !== manager) return reject(failed('query', 'Illegal invocation'));
 sweep();
 var s = shared();
 function shown(e){ return { clientId: e.client, mode: e.mode, name: e.name }; }
 return Promise.resolve({ held: s.held.map(shown), pending: s.queue.map(shown) });
};
W.LockManager = LockManager;
W.Lock = Lock;
manager = Object.create(LockManager.prototype);
NV.__vitaLocks = manager;
})();
