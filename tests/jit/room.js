// More hot functions than there is room for code: some is let go of, of ones
// running further up the stack too, and made again.
var fs = [], s = 0;
for (var i = 0; i < 400; i++) fs.push(Function('fs', 'at', 'var s=' + i + ';for(var i=0;i<9;i++){s=(s*' + (i % 7 + 2) + '+i)%1000003;s+=i&' + i % 5 + ';if(i===4&&at>0){s+=fs[(at*7+' + i + ')%fs.length](fs,at-1);}}var o={a:s};o.a+=' + i / 4 + ';return Math.floor(o.a)+s%3;'));
for (var k = 0; k < 8; k++) for (i = 0; i < fs.length; i++) s = (s + fs[(i * 13 + k) % fs.length](fs, i % 6)) % 1e9;
print(s);
// and functions that go, code and all, while they run
var gone = 0; function self(n) { var f = Function('n', 'g', 'var t=0;for(var i=0;i<30;i++){t+=i;if(i===9&&n>0)t+=g(n-1);}return t;'); for (var i = 0; i < 3; i++) gone += f(n, n % 2 ? function () { f = null; gc(); return 1; } : self) || 0; return gone % 1000; }
for (i = 0; i < 30; i++) { try { self(i % 5); } catch (e) { gone += e.message.length; } } print(gone);
