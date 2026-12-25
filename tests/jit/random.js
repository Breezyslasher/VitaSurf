// Functions made at random, each called with many kinds of value; what they
// give is told as a hash of its text, every so many of them.
var seed = 12345; function rnd(n) { seed = (seed * 1103515245 + 12345) & 0x7fffffff; return (seed >> 8) % n; }
function pick(a) { return a[rnd(a.length)]; }
var V = ['a', 'b', 'c', 'x', 'y', 'o.p', 'o.q', 'l[i&3]', 't[i&3]', 'u'];
function ex(d) { if (d <= 0 || rnd(5) === 0) return pick(V.concat(['0', '1', '-1', '2.5', '255', '1e9', '"s"', 'i', 'i', 'null', 'k']));
  switch (rnd(9)) { case 0: return '(' + ex(d - 1) + ' ' + pick(['<', '>', '<=', '>=', '==', '===', '!=', '!==']) + ' ' + ex(d - 1) + ')';
  case 1: return '(' + ex(d - 1) + '?' + ex(d - 1) + ':' + ex(d - 1) + ')'; case 2: return '(' + pick(['-', '~', '!', '+']) + '(' + ex(d - 1) + '))';
  case 3: return '(' + ex(d - 1) + pick(['&&', '||', '??']) + '(' + ex(d - 1) + '))'; case 4: return 'g(' + ex(d - 1) + ',' + ex(d - 1) + ')';
  case 5: return '(' + pick(['a', 'b', 'x', 'y', 'o.p', 'l[i&3]', 'u']) + pick(['++', '--']) + ')';
  default: return '(' + ex(d - 1) + ' ' + pick(['+', '-', '*', '/', '%', '&', '|', '^', '<<', '>>', '>>>']) + ' ' + ex(d - 1) + ')'; } }
function st(d) { switch (rnd(d > 0 ? 9 : 5)) { case 5: return 'if(' + ex(2) + '){' + st(d - 1) + '}else{' + st(d - 1) + '}'; case 6: return 'for(var j' + d + '=0;j' + d + '<3;j' + d + '++){' + st(d - 1) + '}';
  case 7: return 'try{' + st(d - 1) + '}catch(e){y=e.name;}'; case 8: return 'switch(' + ex(1) + '){case 1:' + st(d - 1) + 'break;case "s":' + st(d - 1) + 'default:' + st(d - 1) + '}';
  default: return pick(['x', 'y', 'a', 'c', 'o.p', 'o.q', 'l[i&3]', 't[i&3]', 'u', 'x', 'y']) + pick(['=', '=', '+=', '-=', '^=', '|=', '=']) + ex(3) + ';'; } }
function g(p, q) { return q === undefined ? p : p > q ? p : q; }
var vals = [0, 1, -5, 2.5, 'str', '7', null, undefined, true, NaN, 1e12, -0], h = 0, bad = 0;
function mix(s) { for (var i = 0; i < s.length; i++) h = (Math.imul(h, 31) + s.charCodeAt(i)) | 0; }
for (var n = 0; n < 700; n++) {
  var src = 'var u=0.5;return function(a,b,c){var x=1,y=2.5,o={p:a,q:3},l=[1,2.5,a,"z"],t=new ' + pick(['Int32Array', 'Float64Array', 'Uint8Array', 'Uint32Array', 'Int16Array']) + '(4),k="k";for(var i=0;i<12;i++){' + st(2) + st(2) + st(1) + '}return[x,y,a,b,c,o.p,o.q,l.join(),t.join(),u].map(String).join("|");}';
  var f = Function('g', src)(g);
  for (var m = 0; m < 14; m++) { var r; try { r = f(pick(vals), pick(vals), pick(vals)); } catch (e) { r = e.name + e.message; } mix(r.length > 400 ? r.slice(0, 400) + r.length : r); }
  if (n % 10 === 9) print(n, h);
}
