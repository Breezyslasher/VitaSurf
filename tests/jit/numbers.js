// numbers at their edges, in loops hot enough to be made machine code
function each(f, list) { var r = []; for (var k = 0; k < 30; k++) for (var i = 0; i < list.length; i++) for (var j = 0; j < list.length; j++) { var v = f(list[i], list[j]); if (k === 29) r.push(Object.is(v, -0) ? '-0' : v); } return r.join(); }
var ints = [0, 1, -1, 2, 7, 31, 32, 255, 65535, 46341, -46341, 2147483647, -2147483648, 1073741824, -7];
var nums = ints.concat([0.5, -0.5, -0, NaN, Infinity, -Infinity, 4294967296, 4294967295, -4294967297, 1e10, 1e300, 9007199254740993, 2147483648, -2147483649, 1.7, -1.7, 5e-324]);
var odd = [1, 'a', '1', '', null, undefined, true, false, 2.5, {}, [], [3], 10n, 'ab'];
var ops = {
  add: function (a, b) { return a + b; }, sub: function (a, b) { return a - b; }, mul: function (a, b) { return a * b; },
  div: function (a, b) { return a / b; }, mod: function (a, b) { return a % b; }, and: function (a, b) { return a & b; },
  or: function (a, b) { return a | b; }, xor: function (a, b) { return a ^ b; }, shl: function (a, b) { return a << b; },
  sar: function (a, b) { return a >> b; }, shr: function (a, b) { return a >>> b; }, lt: function (a, b) { return a < b; },
  le: function (a, b) { return a <= b; }, gt: function (a, b) { return a > b; }, ge: function (a, b) { return a >= b; },
  eq: function (a, b) { return a == b; }, seq: function (a, b) { return a === b; }, ne: function (a, b) { return a != b; },
  sne: function (a, b) { return a !== b ? 1 : 2; }, neg: function (a, b) { return -a; }, not: function (a, b) { return ~b; },
  inc: function (a, b) { var c = a; c++; return c; }, dec: function (a, b) { var c = b; return c-- + c; },
  imul: function (a, b) { return Math.imul(a, b); }, consts: function (a, b) { return (a & 255) + (b | 0) - 3 + (a >>> 1) * 5 + a % 8; },
  jump: function (a, b) { if (a < b) return 'l'; else if (a > b) return 'g'; return a == b ? 'e' : 'n'; },
  logic: function (a, b) { return a && b || (a ? 1 : 0); }, truth: function (a, b) { return !a + ' ' + !!b; },
  nul: function (a, b) { return (a == null) + '' + (b === undefined) + (a ?? b); }
};
for (var name in ops) {
  print(name, each(ops[name], ints)); print(name, each(ops[name], nums));
  if (name === 'consts' || name === 'neg' || name === 'inc' || name === 'dec' || name === 'not') continue;
  print(name, each(function (a, b) { try { return String(ops[name](a, b)); } catch (e) { return e.name; } }, odd));
}
