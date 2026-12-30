#!/bin/sh
# Style sheets that come, go and change at random, in the document and in
# shadow trees, and a style read of every element after each: selecting
# through the index, which is put together from parts of the one before, says
# what going sheet by sheet does (VitaSurf).
# Usage: tests/css/index-parts-test.sh path/to/nsmonkey
bin=$(cd "$(dirname "${1:?usage: index-parts-test.sh nsmonkey}")" && pwd)/$(basename "$1")
here=$(cd "$(dirname "$0")" && pwd)
dir=$(mktemp -d)
trap 'rm -rf "${dir:?}"' EXIT
cat > "$dir/page.html" <<'PAGE'
<!DOCTYPE html><title>Sheets that come, go and change</title>
<style id=first></style><body><div id=root></div><script>
var seed = +location.search.slice( 1 );
function R( n ) { seed = ( seed * 1103515245 + 12345 ) & 0x7fffffff; return ( seed >> 8 ) % n; }
function L() { return 'abcde'[ R( 5 ) ]; }
var props = [ 'margin-top', 'padding-left', 'column-gap', 'z-index', 'order', 'flex-grow' ];
function rule( shadow ) {
	var s, r = R( 10 ), p = props[ R( 6 ) ], v = R( 90 ) + 1;
	if ( shadow && r < 3 ) s = [ ':host', ':host(.' + L() + ')', '::slotted(.' + L() + ')' ][ r ];
	else {
		s = [ '.' + L(), 'p', '#i' + R( 6 ), '[t' + R( 3 ) + ']', '*', 'div', '.' + L() + '.' + L(), ':first-child' ][ R( 8 ) ];
		if ( R( 3 ) == 0 ) s = [ '.' + L() + ' ', 'div>', '[t' + R( 3 ) + '] ', 'p+' ][ R( 4 ) ] + s;
	}
	if ( !/z-|order|flex/.test( p ) ) v += 'px';
	r = R( 12 );
	if ( r == 0 ) p = '--v' + R( 2 );
	if ( r == 1 ) v = 'var(--v' + R( 2 ) + ',' + v + ')';
	s += '{' + p + ':' + v + ( R( 9 ) ? '' : '!important' ) + '}';
	if ( R( 8 ) == 0 ) s = '@layer l' + R( 3 ) + '{' + s + '}';
	if ( R( 9 ) == 0 ) s = '@media (' + ( R( 2 ) ? 'min' : 'max' ) + '-width:' + ( R( 2 ) ? 100 : 3000 ) + 'px){' + s + '}';
	return s;
}
function css( n, shadow ) { var t = ''; while ( n-- ) t += rule( shadow ) + '\n'; return t; }
document.getElementById( 'first' ).textContent = css( 300 );
var root = document.getElementById( 'root' ), hosts = [], h = 0, out = [], n;
function el( tag ) {
	var e = document.createElement( tag || ( R( 2 ) ? 'p' : 'div' ) );
	e.className = L() + ' ' + L();
	if ( R( 3 ) == 0 ) e.id = 'i' + R( 6 );
	if ( R( 3 ) == 0 ) e.setAttribute( 't' + R( 3 ), '' );
	return e;
}
for ( n = 0; n < 8; n++ ) root.append( el() );
function all( what, from ) {
	return hosts.reduce( ( l, x ) => l.concat( [ ...x.shadowRoot.querySelectorAll( what ) ] ), [ ...from ] );
}
function read() {
	all( 'p,div', root.children ).forEach( e => {
		var c = getComputedStyle( e ), o = props.concat( '--v0', '--v1' ).map( p => c.getPropertyValue( p ) ).join();
		for ( var k = 0; k < o.length; k++ ) h = ( h * 31 + o.charCodeAt( k ) ) | 0;
	} );
}
function step() {
	var styles = all( 'style', document.querySelectorAll( 'style' ) ), x;
	var what = R( 9 ), style = styles[ R( styles.length ) ], sheet = style.sheet;
	if ( what < 2 ) {
		x = el( 'div' );
		x.attachShadow( { mode: 'open' } ).innerHTML = '<style>' + css( R( 6 ) + 1, true ) + '</style>';
		x.shadowRoot.append( el(), el() );
		if ( R( 2 ) ) { x.append( el() ); x.shadowRoot.append( document.createElement( 'slot' ) ); }
		root.insertBefore( x, root.children[ R( root.children.length + 1 ) ] || null );
		hosts.push( x );
	} else if ( what == 2 ) {
		x = document.createElement( 'style' );
		x.textContent = css( R( 8 ) + 1 );
		document.head.insertBefore( x, R( 2 ) ? null : document.head.children[ R( document.head.children.length ) ] );
	} else if ( what < 5 ) {
		try { sheet.insertRule( rule(), R( sheet.cssRules.length + 1 ) ); } catch ( e ) {}
	} else if ( what == 5 ) {
		if ( sheet.cssRules.length ) sheet.deleteRule( R( sheet.cssRules.length ) );
	} else if ( what == 6 ) {
		if ( hosts.length > 12 ) hosts.splice( R( hosts.length ), 1 )[ 0 ].remove();
	} else if ( style.id != 'first' ) {
		if ( what == 7 ) style.remove(); else style.textContent = css( R( 5 ) );
	}
}
function note() { step(); read(); if ( n % 10 == 9 ) out.push( h ); }
/* as the page is parsed, and once it is built */
for ( n = 0; n < 60; n++ ) note();
function late() {
	step(); step(); note();
	if ( ++n < 120 ) setTimeout( late, 1 );
	else console.log( 'IP ' + location.search + ' ' + out );
}
onload = () => setTimeout( late, 1 );
</script>
PAGE
cd "$here/../../deps/netsurf" || exit 1
# $1: where what the browser says goes; each page once the last has read
run() {
	{ for i in 1 2 3 4 5 6; do
		echo "WINDOW NEW file://$dir/page.html?$i"
		n=0
		while [ "$(grep -ac "console: IP" "$1")" -lt $i ] && [ $n -lt 100 ]; do
			sleep 0.2; n=$((n + 1))
		done
	  done; echo QUIT; } | VITASURF_WIN_SIZE=960x544 timeout 120 "$bin" \
		--enable_javascript=1 > "$1" 2>&1
	grep -a "console: IP" "$1" | sed 's/.*console: //' > "$1.got"
}
: > "$dir/index"; : > "$dir/sheets"
run "$dir/index" &
(export VITASURF_NO_INDEX=1; run "$dir/sheets")
wait
if [ "$(wc -l < "$dir/index.got")" = 6 ] && diff "$dir/sheets.got" "$dir/index.got"; then
	echo "the selector index in parts: PASS"
else
	echo "the selector index in parts: FAIL ($(wc -l < "$dir/index.got") of 6 read)"
	exit 1
fi
