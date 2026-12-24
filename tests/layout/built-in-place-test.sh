#!/bin/sh
# What scripts put into the body of most sites does not have the page built
# again (VitaSurf): scripts by the dozen, Next.js's hidden announcer, and
# markup with line breaks between its blocks. Where it all ends up is checked
# too. Usage: built-in-place-test.sh path/to/nsmonkey
bin=$(cd "$(dirname "${1:?usage: built-in-place-test.sh nsmonkey}")" && pwd)/$(basename "$1")
here=$(cd "$(dirname "$0")" && pwd)
page=$(mktemp --suffix=.html)
out=$(mktemp)
trap 'rm -f "${out:?}" "${page:?}"' EXIT
bad=0
cd "$here/../../deps/netsurf" || exit 1

# check NAME WANT, the page's script on standard input
check() {
	{ echo '<!DOCTYPE html><style>body{margin:8px;font:20px/20px monospace}'
	  echo 'div,p{margin:0}</style><body><div>block</div><div id=k>keep</div>'
	  echo '<script id=s></script><script>'
	  echo 'var B=document.body,K=document.getElementById("k");'
	  echo 'function at(e){var r=e.getBoundingClientRect();'
	  echo 'return Math.round(r.y)+"+"+Math.round(r.height)}'
	  echo 'onload=function(){setTimeout(function(){'
	  cat
	  echo '},500)}</script>'; } > "$page"
	{ echo "WINDOW NEW file://$page"; sleep 3; echo QUIT; } |
		timeout 60 "$bin" --enable_javascript=1 > "$out" 2>&1
	if grep -qaF "console: in place: $2" "$out"; then
		echo "$1: PASS it is where it should be"
	else
		echo "$1: FAIL not $2"; bad=1
	fi
	if grep -qa 'need the layout rebuilt' "$out"; then
		echo "$1: FAIL the page was built again"; bad=1
	else
		echo "$1: PASS the page was not built again"
	fi
}

# past 16 children of one element they were noted as one change of the body's
check scripts 48+15 <<'P'
for (var i = 0; i < 40; i++) {
  var s = document.createElement(i % 3 ? 'script' : 'link');
  s.type = 'text/none';
  B.insertBefore(s, document.getElementById('s'));
}
var d = document.createElement('div');
d.style.height = '15px';
B.appendChild(d);
console.log('in place: ' + at(d));
P

# and drawn ones, which nothing round the body can be built for instead
check blocks '48+5 193+5 148+5' <<'P'
var f = document.createDocumentFragment(), d, e;
for (var i = 0; i < 60; i++) {
  d = document.createElement('div');
  d.style.cssText = i % 2 ? 'height:5px' : 'display:none';
  if (i == 1) e = d;
  if (i < 30) B.appendChild(d); else f.appendChild(d);
}
B.appendChild(f);
var m = B.lastChild, o = at(e) + ' ' + at(m);
for (i = 0; i < 18; i++) e.nextSibling.nextSibling.remove();
console.log('in place: ' + o + ' ' + at(m));
P

# a new element put round one of the page's, and a canvas given its size
check wrapped '28+30 33+20 58+9' <<'P'
var w = document.createElement('div'), c = document.createElement('canvas');
w.style.padding = '5px';
B.insertBefore(w, K);
w.appendChild(K);
B.insertBefore(c, w.nextSibling);
c.style.display = 'block';
c.width = 7;
c.height = 9;
console.log('in place: ' + at(w) + ' ' + at(K) + ' ' + at(c));
P

# an absolutely positioned block in an inline: put in, changed, taken out
check announcer '48+10 48+30 48+15' <<'P'
var a = document.createElement('next-route-announcer'), o;
B.appendChild(a);
B.offsetHeight;
var p = document.createElement('p');
p.style.cssText = 'position:absolute;width:20px;height:10px';
a.appendChild(p);
o = at(p);
p.textContent = 'a page';
p.style.height = '30px';
o += ' ' + at(p);
a.removeChild(p);
B.offsetHeight;
var d = document.createElement('div');
d.style.height = '15px';
B.appendChild(d);
console.log('in place: ' + o + ' ' + at(d));
P

check markup '28+20 48+20 88+20 108+20' <<'P'
function put(h, before) {
  var t = document.createElement('template');
  t.innerHTML = h;
  B.insertBefore(t.content, before);
}
put('\n<div id=a>one</div>\n', K);
var o = at(document.getElementById('a')) + ' ' + at(K);
put('tail<div id=b>x</div>\n<div id=c>y</div>', null);
console.log('in place: ' + o + ' ' + at(document.getElementById('b')) +
            ' ' + at(document.getElementById('c')));
P
exit $bad
