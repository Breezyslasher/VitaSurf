/*
 * The prelude, and each unit run later, is one function of NV: the
 * natives the bindings made and the functions the prelude leaves for C,
 * every __vita* name. qjs.c takes them off the global before the prelude
 * runs and calls this function with them, so a page finds none of them
 * on window, where no browser has any (VitaSurf). natives-close.js ends
 * it; CMake puts the two around the parts. Its this is the global, the
 * window every part means: a unit can run in a worker, whose global no
 * longer has window by then, and Intl installed nothing there.
 *
 * REAL.X is the browser's own interface X, whatever the page has since put
 * on its window under that name: a polyfill, a wrapper or nothing at all.
 * The browser's code had said window.X, so a page that replaced
 * MessageEvent got no messages. interfaces.js fills it in; until then, and
 * for a unit not yet run, it is the window's. scripts/check-natives.py has
 * the names checked.
 */
(function(NV){
var window=this,REAL=NV.__vitaReal||(NV.__vitaReal=window.Object.create(window));
/* what Object has, and not the function, which is toObj: Prototype.js has an Object.keys of
   its own, which lists what is inherited too */
function own(o){
 return {__proto__:null,prototype:o.prototype,assign:o.assign,create:o.create,
  defineProperties:o.defineProperties,defineProperty:o.defineProperty,
  entries:o.entries,freeze:o.freeze,fromEntries:o.fromEntries,
  getOwnPropertyDescriptor:o.getOwnPropertyDescriptor,
  getOwnPropertyDescriptors:o.getOwnPropertyDescriptors,
  getOwnPropertyNames:o.getOwnPropertyNames,
  getOwnPropertySymbols:o.getOwnPropertySymbols,
  getPrototypeOf:o.getPrototypeOf,is:o.is,isExtensible:o.isExtensible,
  isFrozen:o.isFrozen,keys:o.keys,preventExtensions:o.preventExtensions,
  seal:o.seal,setPrototypeOf:o.setPrototypeOf,values:o.values};}
/* and the language's own: a page's Promise or Map is for the page, and so is
  Array.from, which Prototype.js makes its own function of */
var Object=NV.__vitaObject||(NV.__vitaObject=own(REAL.Object)),
 Array=REAL.Array, Function=REAL.Function,
 String=REAL.String, Number=REAL.Number, Boolean=REAL.Boolean,
 Symbol=REAL.Symbol, Date=REAL.Date, RegExp=REAL.RegExp, Error=REAL.Error,
 EvalError=REAL.EvalError, RangeError=REAL.RangeError,
 ReferenceError=REAL.ReferenceError, SyntaxError=REAL.SyntaxError,
 TypeError=REAL.TypeError, URIError=REAL.URIError, Promise=REAL.Promise,
 Proxy=REAL.Proxy, Reflect=REAL.Reflect, Map=REAL.Map, Set=REAL.Set,
 WeakMap=REAL.WeakMap, WeakSet=REAL.WeakSet, WeakRef=REAL.WeakRef,
 FinalizationRegistry=REAL.FinalizationRegistry, Math=REAL.Math,
 JSON=REAL.JSON, ArrayBuffer=REAL.ArrayBuffer, DataView=REAL.DataView,
 Int8Array=REAL.Int8Array, Uint8Array=REAL.Uint8Array,
 Uint8ClampedArray=REAL.Uint8ClampedArray, Int32Array=REAL.Int32Array,
 Uint32Array=REAL.Uint32Array, Float32Array=REAL.Float32Array,
 Float64Array=REAL.Float64Array, BigInt=REAL.BigInt,
 arrayFrom=NV.__vitaArrayFrom||(NV.__vitaArrayFrom=Array.from),
 toObj=REAL.Object,HAS=Object.prototype.hasOwnProperty;
