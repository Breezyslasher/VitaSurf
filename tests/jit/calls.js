// Calls between functions with machine code, and try, catch, finally and
// throw in it. Each case runs often enough to be compiled.
var log = [];
function show(name, v) { print(name + ': ' + v); }
function many(name, f, n) {
  var h = 0, i, v;
  for (i = 0; i < (n || 300); i++) {
    try { v = f(i); } catch (e) { v = 'threw ' + (e && e.message || e); }
    v = String(v);
    for (var k = 0; k < v.length; k++) h = (h * 31 + v.charCodeAt(k)) | 0;
  }
  show(name, h + ' last ' + v);
}
// arguments: too few, too many, objects, changed by the function
function a4(a, b, c, d) { a = a + 1; d = d || {n: a}; b = [b, c]; return a + '/' + b.length + '/' + b[0] + '/' + d.n; }
many('few', function (i) { return a4(i) + a4(i, 'x') + a4(i, {}, i) + a4(i, 1, 2, {n: 7}) + a4(i, 1, 2, null, 5, {}); });
many('objects', function (i) { var o = {n: i}, s = 'k' + i; return a4(o, s, o) + a4(s, o) + a4([i], s, s, o); });
function args() { return arguments.length + ':' + Array.prototype.join.call(arguments, ','); }
function args3(a, b, c) { a = 'z'; arguments[1] = 'y'; return a + b + c + arguments[0] + arguments.length; }
function rest(a, ...r) { a = 'q'; return a + r.length + r.join('|'); }
function dflt(a = {v: 3}, b = a.v, ...r) { a = 1; return b + ':' + r.length; }
many('arguments', function (i) { return args() + args(i) + args({}, i, 's') + args3() + args3(i) + args3(i, 's' + i, {}, 4); });
many('rest', function (i) { return rest() + rest(i) + rest('a' + i, i, {}) + dflt() + dflt({v: i}) + dflt(i, 's' + i, 2, 3); });
// this
function th() { return typeof this; }
function ths() { 'use strict'; return this === undefined ? 'u' : typeof this; }
var ob = {th: th, ths: ths, v: 5, get: function () { return this.v; }};
String.prototype.th_ = th; String.prototype.ths_ = ths;
many('this', function (i) { return th() + ths() + ob.th() + ob.ths() + ob.get() + 'x'.th_() + 'x'.ths_(); });
// closures over arguments and variables, held after the call
function mk(a, b) { var c = a + 1; return {inc: function () { return ++c + a; }, set: function (v) { a = v; }, b: function () { return typeof b; }}; }
var held = [];
many('closures', function (i) { var m = mk(i), n = mk('s' + i, {}); held[i % 7] = m; m.set(10); var o = held[(i + 3) % 7]; return m.inc() + n.b() + m.b() + (o ? o.inc() : ''); });
// recursion, and running out of stack
function fib(n) { return n < 2 ? n : fib(n - 1) + fib(n - 2); }
show('fib', fib(18));
function deep(n) { return n ? 1 + deep(n - 1) : 0; }
many('deep', function (i) { return deep(i % 90); });
function endless(o) { return endless({p: o}) + 1; }
function trying(n) { try { return trying(n + 1); } catch (e) { return e instanceof RangeError ? 'range' : String(e); } finally { log.length = 0; } }
show('endless', (function () { var r = ''; for (var i = 0; i < 4; i++) try { endless({}); } catch (e) { r += e.name; } return r; })());
show('trying', trying(0));
// functions that are none
var none = {u: undefined, n: 3, o: {}, s: 'x'};
many('not a function', function (i) { try { if (i % 4 == 0) return none.u(i); if (i % 4 == 1) return none.n({}); if (i % 4 == 2) return none.o('a' + i); var f = none.s; return f(); } catch (e) { return e.name + e.message; } });
class K { constructor(a) { this.a = a; } m() { return this.a; } static s(x) { return x; } }
many('classes', function (i) { try { return new K(i).m() + K.s('v' + i) + (i % 3 ? 1 : K(i)); } catch (e) { return e.message; } });
// tail calls
function t1(a) { return t2(a, {k: a}); }
function t2(a, b) { if (a % 5 == 4) throw new Error('t2 ' + a); return t3(b); }
function t3(b) { return b.k; }
many('tail', function (i) { return t1(i); });
many('tail method', function (i) { return [3, 1, 2].concat(i).map(function (x) { return String(x); }).join(''); });
// try
function th1(x) { if (x % 3 == 0) throw x; if (x % 3 == 1) throw {message: 'o' + x}; return x; }
function catches(i) { var s = ''; try { s += th1(i); s += 'a'; } catch (e) { s += 'c' + (e.message || e); } finally { s += 'f'; } return s; }
many('catch', catches);
function nested(i) { var s = ''; try { try { s += th1(i); } finally { s += '1'; } } catch (e) { try { s += '2'; th1(i + 1); s += '3'; } catch (f) { s += '4' + (f === e); } finally { s += '5'; } } return s; }
many('nested', nested);
function rethrow(i) { try { th1(i); } catch (e) { if (typeof e == 'number') throw 'again' + e; throw e; } return 'fine'; }
many('rethrow', rethrow);
function fret(i) { try { if (i % 4 == 0) return 'try' + th1(i + 2); if (i % 4 == 1) throw {i: i}; if (i % 4 == 2) return {toString: function () { return 'obj' + i; }}; } catch (e) { return 'catch' + typeof e; } finally { if (i % 7 == 0) return 'finally'; log.push(i); if (log.length > 5) log.length = 0; } return 'end' + log.length; }
many('return through finally', fret);
function brk(n) { var s = ''; out: for (var i = 0; i < 6; i++) { try { if (i == n) break out; if (i == 1) continue; s += i; if (i == 4) throw 'x'; } catch (e) { s += e; } finally { s += '.'; if (n == 5 && i == 3) break; } } return s; }
many('break through finally', function (i) { return brk(i % 7); });
function loops(n) { var t = 0; for (var i = 0; i < n; i++) { try { if (i & 1) throw i; t += i; } catch (e) { t -= e; } } return t; }
show('loop', loops(20001));
function doubles(n) { var t = 0.5; for (var i = 0; i < n; i++) { try { t = t * 1.0001 + 0.25; if (i % 100 == 99) throw t; } catch (e) { t = e / 2; } finally { t += 0.125; } } return t.toFixed(6); }
show('doubles', doubles(5000));
// what the engine throws itself, and where it says it was
function engine(i) { var o = i % 2 ? null : undefined; try { if (i % 5 == 0) return o.x; if (i % 5 == 1) o.x = 1; if (i % 5 == 2) return missing; if (i % 5 == 3) return [].reduce(function () {}); let q = z; let z = 1; } catch (e) { return e.name + ':' + e.message + String(e.stack).split('\n')[0].replace(/^.*\//, ''); } }
many('engine errors', engine);
function where(i) {
  try {
    if (i % 2)
      throw new Error('one');
    null.x;
  } catch (e) { return String(e.stack).split('\n').slice(0, 2).join('|').replace(/[^ |]*\//g, ''); }
}
many('stacks', where);
// iterators closed on the way out
function it(n) { var i = 0; return {[Symbol.iterator]: function () { return this; }, next: function () { return {done: i >= n, value: i++}; }, return: function () { log.push('r'); return {}; }}; }
function forof(i) { log = []; var s = 0; try { for (var x of it(5)) { if (x == i % 7) throw 'at' + x; if (x == 3 && i % 2) return 'ret' + log.length; try { if (x == 2) throw s; } catch (e) { s += e + 1; } s += x; } } catch (e) { s = e; } finally { s += log.join(''); } return s; }
many('for of', forof);
many('for of returned', function (i) { var r = forof(i); return r + log.join(''); });
function* gen(n) { for (var i = 0; i < n; i++) { try { if (i % 3 == 2) throw i; yield i; } catch (e) { yield 'c' + e; } finally { yield 'f'; } } }
many('generators', function (i) { return [...gen(i % 9)].join(''); });
// a destructured, a labelled, and catch without a name
many('catch forms', function (i) { try { throw {a: i, b: [i, 's']}; } catch ({a, b: [c, d]}) { try { throw 1; } catch { return a + c + d; } } });
// values that go as the exception goes through
function drops(i) { var o = {i: i}; return [o, 's' + i, th1(i), {o: o}].length + (function () { try { return ['a' + i, th1(i * 3)]; } catch (e) { return e; } })(); }
many('dropped', drops);
// the code let go of and made again under a call
function shifty(f, x) { return f(x); }
many('shifting kinds', function (i) { return shifty(i % 50 < 25 ? function (x) { return x + 1; } : Math.abs, i % 100 < 50 ? i : 's' + i) + shifty(String, i) + shifty(th1, 2); }, 2000);
gc();
show('end', held.length);
// typeof
var kinds = [1, 1.5, NaN, 's', 'a' + held.length, true, null, undefined, {}, [], function () {}, class {}, Math.abs, Symbol(), 10n, 1n << 80n, new Proxy({}, {}), new Proxy(show, {}), new Date(0), /x/, show.bind(null), new Uint8Array(2)];
function ty(x) { return typeof x + (typeof x === 'object' && x ? 'o' : '') + ('function' == typeof x) + (typeof x == 'undefined') + ('undefined' !== typeof x ? 1 : 0) + (typeof x == 'string') + typeof (x || 0) + (typeof x[Symbol] === 'function'); }
many('typeof', function (i) { try { return ty(kinds[i % kinds.length]); } catch (e) { return typeof kinds[i % kinds.length] + e.name; } }, 3000);
function change(a, b) { var was = a; a = {n: b}; b = 'b'; return typeof was + a.n + arguments.length; }
many('called from C', function (i) { var l = [i, 's' + i, {}, i / 2]; return l.map(change).join() + l.filter(change).length + l.reduce(change) + [3, 1, 2].sort(function (x, y) { if (i % 11 == 0 && x == 1) throw 'sorted'; return x - y; }) + l.join(); });
// the code of a function let go of while what it called last still runs
function lastly(f, x, n) { var y = x.v; return n ? lastly(f, x, n - 1) : f(x, y); }
function under(x, y) { for (var i = 0; i < 30; i++) lastly(plain, i % 3 ? {v: i} : i % 2 ? {w: 1, v: i} : {a: 1, b: 2, v: 's'}, 2); return y + 1; }
function plain(x, y) { return y; }
many('let go of under a tail call', function (i) { return lastly(under, {v: i}, 3) + ',' + lastly(under, {z: 0, v: i / 2}, 1); }, 600);
// the hash loop that is run whole, and loops that are nearly it
function hashy(h, s) { var i = s.length; while (i) h = 33 * h ^ s.charCodeAt(--i); return h; }
function hashw(h, s) { for (var i = s.length; i;) h = h * 33 ^ s.charCodeAt(--i); return h + ':' + i; }
function hashn(h, s) { for (var i = s.length; i;) h = 33 * h ^ s.charCodeAt(i -= 1); return h; }
function hash31(h, s) { var i = s.length; while (i > 0) h = 31 * h ^ s.charCodeAt(--i); return h; }
var fake = {length: 5, charCodeAt: function (i) { return i * 3; }}, wide = 'caf\u4e2d\u6587 et tout';
many('hash loops', function (i) { var s = ['', 'a', 'display:flex;' + i, wide + i, fake, 'x'.repeat(200)][i % 6]; if (i % 6 == 2) s += 'rope' + s; return hashy(5381, s) + hashw(i, s) + hashn(i / 2, s) + hash31(-1, s); }, 1200);
// who called, and with what: read from the frames machine code makes
function inner(a, b) { var c = inner.caller, g = inner.arguments; return (c ? c.name : 'none') + g.length + ':' + g[0] + ',' + typeof g[1]; }
function outerA(x) { return inner(x) + '|' + inner(x, {}, 3); }
function outerB(x) { var r = inner(x, 's'); return r + (outerB.caller ? outerB.caller.name : 'none'); }
function strictOne(x) { 'use strict'; return inner(x, x); }
many('caller and arguments', function (i) { try { return outerA(i) + outerB(i) + strictOne(i) + [i].map(inner)[0]; } catch (e) { return e.name; } });
// a sum half done while a property is read
function half(o, a, i) { return (i * 7 + 1) % a.length + (i ^ 3) * (o.x + (i + 2) * (o.y | 0)) - (i - 9) * ('s' + i).length % (a.length + o.x) + ((i | 1) + (i & 6) + a.length * o.z.w); }
many('half done sums', function (i) { return half({x: i, y: 2, z: {w: i & 3}}, [1, 2, 3, i], i) + half({y: i, x: 1.5, z: {q: 1, w: 2}}, 'abcdef', i); }, 900);
