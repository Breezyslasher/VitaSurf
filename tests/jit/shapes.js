// A prototype that loses its properties and has them again comes back to a
// shape it had, with its values in another place: a value remembered by its
// address there must not be read (jic_fill in quickjs-jit.h).
var P = Object.create({ base: 1 }), Q = Object.create({ base: 1 });
function names(n) { var r = []; for (var i = 0; i < n; i++) r.push('n' + i); return r; }
var all = names(40);
P.a = 'first';
P.b = 'second';
Q.a = 1; Q.b = 2;
var o = Object.create(P), o2 = Object.create(Object.create(P));
function readA(x) { return x.a; }
function readB(x) { return x.b; }
function readBase(x) { return x.base; }
var s = '';
for (var i = 0; i < 200; i++) { s = readB(o) + readB(o2) + readA(o); readBase(P); }
print(s);
for (var round = 0; round < 6; round++) {
  all.forEach(function (n) { P[n] = 0; });
  all.forEach(function (n) { delete P[n]; });
  delete P.b;
  // so many gone, what is left is packed; then looked at, as a base is
  for (i = 0; i < 60; i++) { readBase(P); readA(P); }
  var junk = [];
  for (i = 0; i < 400; i++) junk.push([i, i + 1, i + 2, i + 3], { x: i, y: i });
  P.b = 'again ' + round;
  for (i = 0; i < 400; i++) junk.push([-1, -2, -3], { x: -i });
  gc();
  for (i = 0; i < 40; i++) s = readB(o) + ' ' + readB(o2) + ' ' + readA(o) + ' ' + readA(o2);
  print(s);
}
// a prototype's value, its getter, its going, another prototype's
function T() {} T.prototype.v = 1; T.prototype.f = function () { return this.w; };
var t = new T(), n = 0; t.w = 5;
function sum(x, k) { var r = 0; for (var i = 0; i < k; i++) r += x.v + x.f(); return r; }
print(sum(t, 300)); T.prototype.v = 2; print(sum(t, 300));
Object.defineProperty(T.prototype, 'v', { get: function () { return ++n; }, configurable: true }); print(sum(t, 10), n);
delete T.prototype.v; Object.prototype.v = 7; print(sum(t, 10)); delete Object.prototype.v; print(sum(t, 3));
t.v = 4; print(sum(t, 10)); Object.setPrototypeOf(t, { f: function () { return 1; } }); print(sum(t, 10));
// writes: a frozen one, a setter, one that is not there
function put(x, k) { for (var i = 0; i < k; i++) x.q = i; return x.q; }
var w = { q: 0 }; print(put(w, 300)); Object.freeze(w); print(put(w, 5));
var z = 0, sx = { set q(v) { z += v; }, get q() { return z; } }; print(put(sx, 300)); print(put({}, 9));
print(put(Object.create({ q: 3 }), 4)); print(put(Object.create(sx), 4));
