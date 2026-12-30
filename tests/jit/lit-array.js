// [literals].includes(x) and .indexOf(x), which make no array: in machine
// code, beside what they stand for when the built-ins are not there
function inc( x ) { return [ 10, 13, 32 ].includes( x ); }
function idx( x ) { return [ 'a', 1.5, NaN, null, 7 ].indexOf( x ); }
function nan( x ) { return [ 'b', NaN, -0, undefined, true ].includes( x ); }
function branch( o ) { if ( [ 1, 2, 3 ].includes( o.k ) ) o.yes++; else o.no++; }
function two( x, y ) { return [ 1, 2 ].includes( x ) && [ x, 'q', 4 ].includes( y ) ? 'both' : 'not'; }
function thrown( f ) { try { return [ 1, 2 ].includes( f() ); } catch ( e ) { return 'caught ' + e; } }
var values = [ 10, 13, 32, 11, 'a', 'b', 1.5, NaN, null, undefined, 7, 0, -0, true, 1, 2, 10.5, {}, [], 'q', 4 ];
function all( n ) {
	var out = [], i, o = { k: 0, yes: 0, no: 0 };
	for ( i = 0; i < n; i++ ) {
		var v = values[ i % values.length ];
		o.k = v;
		branch( o );
		out.push( inc( v ), idx( v ), nan( v ), two( v, values[ i * 7 % values.length ] ),
			thrown( function () { if ( i % 5 == 0 ) throw i; return v; } ) );
	}
	return out.slice( -200 ).join() + ' ' + o.yes + ' ' + o.no;
}
print( all( 1500 ) );
var real = Array.prototype.includes, realIndex = Array.prototype.indexOf, seen = 0;
Array.prototype.includes = function ( x ) { seen += this.length; return real.call( this, x ); };
print( all( 500 ), seen );
Array.prototype.includes = 5;
try { print( inc( 10 ) ); } catch ( e ) { print( e.name, e.message ); }
Object.defineProperty( Array.prototype, 'includes', { get: function () { throw new Error( 'got ' + this.length ); }, configurable: true } );
for ( var i = 0; i < 3; i++ ) try { print( inc( 10 ) ); } catch ( e ) { print( e.message ); }
delete Array.prototype.includes;
try { inc( 1 ); } catch ( e ) { print( e.message ); }
Object.defineProperty( Array.prototype, 'includes', { value: real, writable: true, configurable: true } );
print( all( 500 ) );
