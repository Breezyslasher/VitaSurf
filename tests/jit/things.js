// arrays, strings, closures, calls and what is thrown through them
function f1(a, n) { var s = 0; for (var i = 0; i < n; i++) s += a[i % a.length]; return s; }
[[1, 2, 3], [1.5, 2, 3], new Int8Array([-1, 127, -128]), new Uint8Array([255, 1, 2]), new Uint8ClampedArray([300, -1, 7]),
 new Int16Array([-300, 5]), new Uint16Array([65535, 1]), new Int32Array([-2147483648, 1]), new Uint32Array([4294967295, 7]),
 new Float32Array([1.1, NaN, 2]), new Float64Array([0.1, -0, 3]), ['a', 1], [undefined, 2], 'xyz'].forEach(function (a) {
  for (var k = 0; k < 5; k++) f1(a, 60); print(f1(a, 7)); });
function put(a, v) { for (var i = 0; i < 50; i++) { a[i % 4] = v; } return Array.prototype.join.call(a, ','); }
[Array, Int8Array, Uint8Array, Uint8ClampedArray, Int16Array, Uint16Array, Int32Array, Uint32Array, Float32Array, Float64Array].forEach(function (C) {
  [1, -1, 300, 2.5, 4294967296.5, -0.5, NaN, Infinity, 'w', true, null].forEach(function (v) { put(new C(4), 1); print(C.name, put(new C(4), v)); }); });
var hole = [1, , 3]; function rd(a, i) { return a[i]; } for (var i = 0; i < 90; i++) rd([1, 2, 3], i % 3); print(rd(hole, 1), rd([1], 5), rd([1], -1), rd({ 1: 'o' }, 1), rd('str', 1));
var fz = Object.freeze([1, 2]); print(put(fz, 9)); var ab = new Int32Array(4); put(ab, 3); structure(ab); function structure(x) { print(x.buffer.byteLength); }
function hash(t) { var e = 5381; for (var r = t.length; r;) e = 33 * e ^ t.charCodeAt(--r); return e >>> 0; }
function fnv(t) { var h = 0x811c9dc5; for (var i = 0; i < t.length; i++) { h ^= t.charCodeAt(i); h = Math.imul(h, 16777619); } return h >>> 0; }
var rope = ''; for (i = 0; i < 300; i++) rope += 'part' + i; var wide = rope + '\u4e2d\u6587'; var slice = rope.slice(7, 900);
[rope, wide, slice, 'x', '', wide.slice(3), rope + 'q'].forEach(function (t) { hash(t); print(hash(t), fnv(t), t.charCodeAt(9999)); });
function cmp(a, b) { var n = 0; for (var i = 0; i < 40; i++) { if (a[i % a.length] === b[i % b.length]) n++; if (a[i % a.length] == b[i % b.length]) n += 100; } return n; }
print(cmp(['a', 'b', 'c'], ['a', 'b', 'c']), cmp(['abc', 'x' + i], ['ab' + 'c', 'x' + i]), cmp([1, '1'], [1, 1]), cmp([{}, null], [{}, undefined]), cmp([1.5, NaN], [1.5, NaN]), cmp([1n, 2n], [1n, 2]));
function counter() { var c = 0, d = 0.5; return { up: function (n) { for (var i = 0; i < n; i++) c++, d += 0.25; return c; }, get: function () { return c + ',' + d; } }; }
var c = counter(); for (i = 0; i < 50; i++) c.up(20); print(c.get());
function argy(a, b) { var s = 0; for (var i = 0; i < 40; i++) { arguments[0] = i; s += a; b = i; s += arguments[1]; } return s; } argy(1, 2); print(argy(1, 2), argy.length);
function strictArgs(a) { 'use strict'; for (var i = 0; i < 40; i++) arguments[0] = i; return a; } strictArgs(5); print(strictArgs(5));
function fib(n) { return n < 2 ? n : fib(n - 1) + fib(n - 2); } print(fib(18));
function ack(m, n) { return m === 0 ? n + 1 : n === 0 ? ack(m - 1, 1) : ack(m - 1, ack(m, n - 1)); } print(ack(2, 9));
function deep(n) { return n ? deep(n - 1) + 1 : 0; } deep(50); try { deep(1e6); print('no'); } catch (e) { print(e.name); }
function thrower(n) { for (var i = 0; ; i++) if (i === n) throw new Error('at ' + n); }
function catcher(k) { var r = []; for (var i = 0; i < k; i++) { try { thrower(i % 60); } catch (e) { r.push(e.message); } finally { r.push(i); } } return r.length + r[r.length - 2]; } catcher(80); print(catcher(200));
function line() { var x; for (var i = 0; i < 60; i++) if (i === 59) x.y; } for (i = 0; i < 6; i++) try { line(); } catch (e) { if (i === 5) print(e.message, e.stack.split('\n')[0]); }
function* gen(n) { var t = 0; for (var i = 0; i < n; i++) { t += i; if (i % 7 === 0) t += yield t; } return t; }
var g = gen(100), v = g.next(), out = []; while (!v.done) { out.push(v.value); v = g.next(out.length); } print(out.join(), v.value);
class A { #p = 1; constructor(k) { this.k = k; } sum(n) { var s = 0; for (var i = 0; i < n; i++) s += this.k + this.#p; return s; } static of(k) { return new this(k); } }
class B extends A { constructor(k) { super(k + 1); this.z = k; } sum(n) { return super.sum(n) + this.z; } } for (i = 0; i < 40; i++) new B(i).sum(5); print(B.of(4).sum(100)); try { B(); } catch (e) { print(e.message); }
function tdz(k) { for (var i = 0; i < 40; i++) { if (i === k) return q; } let q = 1; return q; } tdz(99); try { tdz(3); } catch (e) { print(e.name); }
function defaults(a, b = a + 1, ...r) { var s = 0; for (var i = 0; i < 30; i++) s += a * b + r.length; return s; } defaults(1); print(defaults(1), defaults(2, 3, 4, 5), defaults('x'));
function sw(x) { var n = 0; for (var i = 0; i < 30; i++) switch (x) { case 1: n++; break; case 'a': n += 2; break; case null: n += 3; default: n += 4; } return n; } [1, 'a', null, 1.5, 'b'].forEach(function (x) { sw(x); print(sw(x)); });
function chg(f) { var r = 0; for (var i = 0; i < 100; i++) r += f(i); return r; } print(chg(function (i) { return i; }), chg(function (i) { return i / 2; }), chg(function (i) { return '' + i; }).length, chg(Math.sqrt) | 0);
var G = 1; function glob(n) { for (var i = 0; i < n; i++) G += i; return G; } glob(50); print(glob(50)); let L = 3; function lex() { var s = 0; for (var i = 0; i < 50; i++) s += L; return s; } lex(); L = 4.5; print(lex());
function objs(n) { var o = null; for (var i = 0; i < n; i++) o = { next: o, i: i, s: 'k' + i }; var c = 0; for (; o; o = o.next) c += o.i + o.s.length; return c; } objs(50); print(objs(3000));
(async function () { var s = 0; for (var i = 0; i < 90; i++) { s += i; if (i % 30 === 0) s += await i; } print('async', s); })();
