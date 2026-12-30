/*
 * Copyright 2026 VitaSurf contributors
 *
 * This file is part of VitaSurf, a PS Vita port of NetSurf.
 * Licensed under the GNU General Public License version 2.
 */

/*
 * Units of the prelude, run the first time a page uses them (VitaSurf).
 *
 * Intl (intl_core.js to intl.js) was a fifth of the prelude, and streams
 * (streams.js), IndexedDB (idb.js) and WebAssembly (wasm.js) another
 * sixth, read back and run on every page, frame and worker, and most
 * pages never format a date, read a stream, open a database or compile
 * a module. Each is now a unit of its own (prelude_units in
 * vita/js/qjs.c), and each property one installs starts as a lazy one
 * in its place: it looks like the property it stands for -- the same
 * attributes and the same place among its object's keys -- and the
 * first read, write, delete or redefinition of any of them runs the
 * unit, which installs everything as it always did (QuickJS's
 * JS_DefineLazyProperty). While a unit runs, a property it has not
 * reached yet reads as what was there before. The interfaces a unit
 * installs get their WebIDL shape when it has run (interfaces.js,
 * NV.__vitaShapeLater).
 *
 * Without the bindings' lazy properties, every unit runs at once, as
 * the prelude used to run them; Intl does too without its locale data.
 */
(function(){
var W=window,lazy=NV.__vitaLazy,load=NV.__vitaLoadUnit,isLazy=NV.__vitaIsLazy;
var N=NV.__vitaIntl,I=W.Intl;
if(typeof load!=='function')return;
/* QuickJS's property flags: configurable 1, writable 2, enumerable 4 */
var CW=3,CWE=7;
var canLazy=typeof lazy==='function'&&typeof isLazy==='function';
/* the functions of an object that is no interface's made what a browser's
   are, as interfaces.js has the interfaces' made: no prototype, not
   constructors, named for what holds them */
var members=NV.__vitaMembers;
function shown(o,k,v){if(k in o)Object.defineProperty(o,k,{enumerable:v});}
/* Intl is itself a namespace object, out of a for-in over the window */
if(I){
 Object.defineProperty(W,'Intl',{enumerable:false});
 Object.defineProperty(I,Symbol.toStringTag,{configurable:true,value:'Intl'});}
/* each unit: whether it has what it needs, and what it installs, with
   the attributes it leaves them with, and what is done when it has run */
var UNITS={};
var KEYS=['index','aliases','k:meta','g:meta','l:und','dt:index','tz:index'];
UNITS.intl={lazy:!!I&&!!N&&typeof N.has==='function'&&
 KEYS.every(function(k){return N.has(k);}),props:function(){
 var p=[
  [I,'Collator',CW],[I,'DateTimeFormat',CW],[I,'DisplayNames',CW],
  [I,'ListFormat',CW],[I,'Locale',CW],[I,'NumberFormat',CW],
  [I,'PluralRules',CW],[I,'RelativeTimeFormat',CW],[I,'Segmenter',CW],
  [I,'getCanonicalLocales',CW],[I,'supportedValuesOf',CW],
  [I,'DurationFormat',CW],
  [Date.prototype,'toLocaleString',CW],[Date.prototype,'toLocaleDateString',CW],
  [Date.prototype,'toLocaleTimeString',CW],
  [Number.prototype,'toLocaleString',CW],
  [String.prototype,'localeCompare',CW]];
 if(typeof BigInt==='function')p.push([BigInt.prototype,'toLocaleString',CW]);
 return p;},done:function(){
 var L={supportedLocalesOf:1};
 ['Collator','DateTimeFormat','DisplayNames','ListFormat','Locale','NumberFormat',
  'PluralRules','RelativeTimeFormat','Segmenter','DurationFormat'].forEach(function(n){
  if(typeof I[n]!=='function')return;
  shown(I,n,false);members(I[n],L);members(I[n].prototype);});
 [['DisplayNames',2],['Locale',1]].forEach(function(n){
  if(typeof I[n[0]]==='function')Object.defineProperty(I[n[0]],'length',{value:n[1]});});
 shown(I,'getCanonicalLocales',false);members(I,null,true);
 members(Date.prototype,{toLocaleString:0,toLocaleDateString:0,toLocaleTimeString:0});
 members(Number.prototype);
 if(typeof BigInt==='function')members(BigInt.prototype);}};
/* the interfaces end writable, configurable and not enumerable, as
   interfaces.js leaves every interface */
function onWindow(names,flags){
 return names.map(function(n){return [W,n,flags];});}
UNITS.streams={lazy:true,props:function(){
 return onWindow(['ReadableStream','ReadableStreamDefaultReader',
  'ReadableStreamDefaultController','ReadableStreamBYOBReader',
  'ReadableStreamBYOBRequest','WritableStream','WritableStreamDefaultWriter',
  'WritableStreamDefaultController','TransformStream',
  'TransformStreamDefaultController','CountQueuingStrategy',
  'ByteLengthQueuingStrategy','TextDecoderStream','TextEncoderStream',
  'CompressionStream','DecompressionStream'],CW)
  .concat(onWindow(['ReadableByteStreamController'],CWE));}};
UNITS.idb={lazy:!!NV.__vitaIdbNeeds,props:function(){
 return onWindow(['IDBFactory','IDBRequest','IDBOpenDBRequest','IDBDatabase',
  'IDBTransaction','IDBObjectStore','IDBIndex','IDBCursor',
  'IDBCursorWithValue','IDBKeyRange','IDBVersionChangeEvent'],CW)
  .concat(onWindow(['indexedDB'],CWE));}};
UNITS.cache={lazy:!!NV.__vitaCacheNeeds,props:function(){
 return onWindow(['CacheStorage','Cache'],CW)
  .concat(onWindow(['caches'],CWE));}};
UNITS.wasm={lazy:!!NV.__vitaWasm,props:function(){
 return onWindow(['WebAssembly'],CW);},done:function(){
 var A=W.WebAssembly;
 if(!A)return;
 members(A,null,true);
 ['Module','Instance','Memory','Table','Global'].forEach(function(n){
  if(typeof A[n]==='function'){members(A[n]);members(A[n].prototype);}});}};
UNITS.webaudio={lazy:!!NV.__vitaWaNew,props:function(){
 return onWindow(['BaseAudioContext','AudioContext','OfflineAudioContext',
  'AudioNode','AudioScheduledSourceNode','AudioDestinationNode','AudioParam',
  'AudioListener','AudioBuffer','PeriodicWave','AudioBufferSourceNode',
  'OscillatorNode','ConstantSourceNode','GainNode','DelayNode',
  'BiquadFilterNode','IIRFilterNode','StereoPannerNode','PannerNode',
  'ChannelSplitterNode','ChannelMergerNode','AnalyserNode','WaveShaperNode',
  'DynamicsCompressorNode','ConvolverNode','ScriptProcessorNode',
  'MediaElementAudioSourceNode','AudioProcessingEvent',
  'OfflineAudioCompletionEvent','Worklet','AudioWorklet','AudioWorkletNode',
  'AudioParamMap'],CW);}};
UNITS.eme={lazy:!!NV.__vitaMseKey&&!!NV.__vitaEmeEl,props:function(){
 return onWindow(['MediaKeySystemAccess','MediaKeys','MediaKeySession',
  'MediaKeyStatusMap','MediaKeyMessageEvent','MediaEncryptedEvent'],CW);}};
UNITS.canvas={lazy:!!NV.__vitaCanvasPath,props:function(){
 return onWindow(['CanvasRenderingContext2D','OffscreenCanvasRenderingContext2D',
  'CanvasGradient','CanvasPattern','Path2D','TextMetrics','ImageData',
  'ImageBitmap','ImageBitmapRenderingContext','OffscreenCanvas'],CW)
  .concat(onWindow(['createImageBitmap'],CWE));}};
UNITS.animation={lazy:!!NV.__vitaMotionEffect,props:function(){
 return onWindow(['Animation','CSSAnimation','CSSTransition','AnimationEffect',
  'KeyframeEffect','AnimationTimeline','DocumentTimeline'],CW);}};
UNITS.captions={lazy:!!NV.__vitaMediaCaption,props:function(){
 return onWindow(['TextTrack','TextTrackCue','VTTCue','TextTrackList',
  'TextTrackCueList'],CW);}};
UNITS.locks={lazy:!!W.isSecureContext&&!!NV.__vitaPeers,props:function(){
 return onWindow(['LockManager','Lock'],CW);}};
UNITS.devices={lazy:!!W.document&&!!W.navigator,props:function(){
 return onWindow(['Geolocation','GeolocationPosition','GeolocationCoordinates',
  'GeolocationPositionError','SpeechSynthesis','SpeechSynthesisUtterance',
  'SpeechSynthesisVoice','SpeechSynthesisEvent','SpeechSynthesisErrorEvent',
  'NetworkInformation','Scheduler','TaskSignal','TaskController',
  'TaskPriorityChangeEvent'].concat(
  W.isSecureContext?['CredentialsContainer','Credential','MediaDevices',
   'MediaDeviceInfo','InputDeviceInfo','WakeLock','WakeLockSentinel',
   'CookieStore','CookieChangeEvent']:[]),CW);}};
UNITS.navigation={lazy:!!W.document&&!!NV.__vitaHist,props:function(){
 return onWindow(['Navigation','NavigationHistoryEntry','NavigateEvent',
  'NavigationCurrentEntryChangeEvent','NavigationDestination',
  'NavigationTransition','NavigationActivation'],CW);}};
UNITS.fonts={lazy:!!W.document&&!!NV.__vitaFonts,props:function(){
 return onWindow(['FontFace','FontFaceSet','FontFaceSetLoadEvent'],CW);}};
UNITS.mathml={lazy:true,props:function(){return onWindow(['MathMLElement'],CW);}};
/* nothing of it shows: document.evaluate and its like run it by name */
UNITS.xpath={lazy:true,props:function(){return [];}};
/* nor of this: the prelude runs it for a property with a type */
UNITS.cssprops={lazy:true,props:function(){return [];}};

var LAZY=[];
Object.keys(UNITS).forEach(function(name){
 var u=UNITS[name];
 u.state=0;	/* 0 not run, 1 running, 2 run */
 if(!canLazy||!u.lazy){
  /* a unit that cannot do without its data still runs, to say so */
  if(u.lazy||name==='intl')run(name,'the prelude');
  else u.state=2;
  return;}
 u.props().forEach(function(p){
  var o=p[0],n=p[1],has=Object.prototype.hasOwnProperty.call(o,n);
  var e={unit:name,o:o,n:n,has:has,orig:has?o[n]:undefined};
  if(lazy(o,n,p[2],LAZY.length))LAZY.push(e);});});

/* run a unit, once; reason is what the page touched */
function run(name,reason){
 var u=UNITS[name];
 if(!u||u.state!==0)return;
 u.state=1;
 try{load(name,reason,NV);}
 finally{
  u.state=2;
  if(u.done)u.done();
  if(typeof NV.__vitaShapeLater==='function')NV.__vitaShapeLater();
  if(typeof NV.__vitaKeepReal==='function')
   NV.__vitaKeepReal(u.props().filter(function(p){return p[0]===W;})
    .map(function(p){return p[1];}));
  /* a worker's global, which has not all a unit makes (prelude.js) */
  if(NV.__vitaUnitRun)NV.__vitaUnitRun();}}
Object.defineProperty(NV,'__vitaRunUnit',{value:run});
/* navigator's member is an accessor on its prototype (singletons.js) */
/* what of a device a page may ask for, its unit run as one is read */
function device(o,k,replaced){
 var g={};
 g['get '+k]=function(){
  /* one of a navigator is not one of an object made from it */
  if(o===W.navigator&&this!==o)throw new TypeError('Illegal invocation');
  if(!NV.__vitaDevices)run('devices',k);
  return NV.__vitaDevices[k];};
 Object.defineProperty(o,k,{configurable:true,enumerable:true,get:g['get '+k],
  set:replaced?function(v){Object.defineProperty(o,k,{value:v,writable:true,configurable:true,enumerable:true});}:undefined});}
if(UNITS.devices.lazy){
 device(W.navigator,'geolocation');device(W.navigator,'connection');
 device(W,'speechSynthesis');device(W,'scheduler',true);
 if(W.isSecureContext)['mediaDevices','credentials','wakeLock'].forEach(function(k){
  device(W.navigator,k);});
 if(W.isSecureContext)device(W,'cookieStore');}
if(UNITS.fonts.lazy)
 Object.defineProperty(W.Document&&W.Document.prototype||W.document,'fonts',{configurable:true,enumerable:true,
  get:{'get fonts':function(){
   if(!NV.__vitaFontSet)run('fonts','document.fonts');
   return NV.__vitaFontSet;}}['get fonts']});
if(UNITS.navigation.lazy){
 Object.defineProperty(W,'navigation',{configurable:true,enumerable:true,
  get:{'get navigation':function(){
   if(!NV.__vitaNavigation)run('navigation','navigation');
   return NV.__vitaNavigation;}}['get navigation'],
  /* [Replaceable]: a page's own global of the name is its own */
  set:function(v){Object.defineProperty(W,'navigation',{value:v,writable:true,
   configurable:true,enumerable:true});}});}
if(UNITS.locks.lazy&&W.navigator)
 Object.defineProperty(W.navigator,'locks',{configurable:true,enumerable:true,
  get:{'get locks':function(){
   if(this!==W.navigator)throw new TypeError('Illegal invocation');
   if(!NV.__vitaLocks)run('locks','navigator.locks');
   return NV.__vitaLocks;}}['get locks']});

/* the bindings call this with a lazy property's number; what it returns
   is the property's value, unless it has already been given another */
Object.defineProperty(NV,'__vitaLazyInit',{value:function(id){
 var e=LAZY[id],u;
 if(!e)return undefined;
 u=UNITS[e.unit];
 if(u.state===1)return e.orig;
 if(u.state===0)run(e.unit,e.n);
 if(!isLazy(e.o,e.n))return e.o[e.n];
 if(e.has)return e.orig;
 delete e.o[e.n];
 return undefined;}});
})();
