// a function's machine code let go of while what it called last still runs:
// under it, the function meets more shapes than it was made for
function shaped(n) { var a = []; for (var q = 0; q < n; q++) { var o = {}; for (var z = 0; z <= q % 9; z++) o['p' + q + '_' + z] = z; o.v = q; a.push(o); } return a; }
function round(all, last, leaf, many) {
  var h = 0;
  for (var i = 0; i < 400; i++) h = (h * 31 + last(i > 200 && i % 10 == 9 ? many : leaf, all[0])) | 0;
  return h;
}
for (var k = 0; k < 8; k++) {
  // each time functions of their own, with no machine code yet
  var fresh = Function('all', 'round', 'k', `
    function last(f, o) { var v = o.v; return f(o, v); }
    function lastm(f, o) { var v = o.v; this.f = f; return this.f(o, v); }
    function leaf(o, v) { return v + k; }
    function many(o, v) { var s = 0; for (var i = 0; i < all.length; i++) s += last(leaf, all[i]); return s + v; }
    function manym(o, v) { var s = 0; for (var i = 0; i < all.length; i++) s += lastm.call({}, leaf, all[i]); return s + v; }
    return round(all, last, leaf, many) + '/' + round(all, function (f, o) { return lastm.call({}, f, o); }, leaf, manym);`);
  print('let go of ' + k + ': ' + fresh(shaped(90), round, k));
}
