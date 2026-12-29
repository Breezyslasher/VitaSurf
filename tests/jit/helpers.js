// return s.charCodeAt( i ) and its like: the whole body of a small helper,
// a tail call, which machine code answers itself
function at( s, i ) { return s.charCodeAt( i ); }
function mul( a, b ) { return Math.imul( a, b ); }
function odd( s, i ) { if ( i & 1 ) return s.charCodeAt( i ); return -1; }
function slice( s, i ) { return s.slice( i, i + 2 ); }
function held( s, i ) { var a = [ i ], f = function () { return a; }; if ( f().length ) return s.charCodeAt( a[ 0 ] ); }
var rope = 'x', i, sums = [ 0, 0, 0, 0 ], text = 'The quick brown fox \u0416\u4e2d jumps over it';
for ( i = 0; i < 40; i++ ) rope += 'ab' + i;
var part = ( 'zz' + text + text ).slice( 2, 60 );
function all( n, strings ) {
	var out = [], k, j, v;
	for ( k = 0; k < n; k++ ) {
		var s = strings[ k % strings.length ];
		v = at( s, k % 70 );
		out.push( v, mul( k * 0x9e3779b1 | 0, 0xcc9e2d51 ), mul( k + 0.5, 4294967297 ), odd( s, k % 9 ), held( s, k % 30 ) );
		if ( typeof s == 'string' ) out.push( slice( s, k % 7 ) );
		if ( k % 300 == 299 ) { print( out.slice( -40 ).join() ); out = []; }
	}
}
all( 1500, [ text, rope, part, 'a' ] );
all( 900, [ text, { charCodeAt: function ( i ) { return 'own ' + i; }, slice: 1 }, 'b' ] );
print( at( 'abc', -1 ), at( 'abc', 3 ), at( 'abc', 1.5 ), at( 'abc', 'x' ), at( new String( 'q' ), 0 ) );
try { at( null, 0 ); } catch ( e ) { print( e.name ); }
try { at( { charCodeAt: function () { throw 'thrown'; } }, 0 ); } catch ( e ) { print( e ); }
String.prototype.charCodeAt = function ( i ) { return 'mine ' + i + this.length; };
all( 600, [ text, rope ] );
