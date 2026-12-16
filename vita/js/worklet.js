/* --- AudioWorkletGlobalScope (VitaSurf) -----------------------------------
 *
 * The global scope of a context's audio worklet, run in a QuickJS
 * runtime of its own (vita/js/worklet.c) on the thread that renders the
 * context: registerProcessor, AudioWorkletProcessor and its port,
 * sampleRate, currentFrame and currentTime, and a console that writes to
 * the log. The page reaches a processor through its node's port;
 * messages are cloned between the two runtimes, a SharedArrayBuffer
 * shared. worklet.c calls the functions this leaves on the global
 * (__wk*) and deletes them from it.
 */
(function(g){
var post=g.__wkPost,log=g.__wkLog;
delete g.__wkPost;delete g.__wkLog;
var REG=new Map(),PORTS=new Map(),NEW=[],pending=null,PORT=new WeakMap(),OWN=new WeakMap();
var FLT_MAX=3.4028234663852886e38;

function DOMException(message,name){
 if(!new.target)throw new TypeError("Failed to construct 'DOMException': Please use the 'new' operator.");
 var e=Reflect.construct(Error,[message===undefined?'':String(message)],new.target);
 Object.defineProperty(e,'name',{value:name===undefined?'Error':String(name),configurable:true,writable:true});
 return e;}
DOMException.prototype=Object.create(Error.prototype,{constructor:{value:DOMException,writable:true,configurable:true}});

/* the processor's end of its node's port */
function MessagePort(){throw new TypeError('Illegal constructor');}
function makePort(id){
 var p=Object.create(MessagePort.prototype);
 PORT.set(p,{id:id,l:[],on:null,closed:false,q:[],started:false});
 PORTS.set(id,p);
 return p;}
function deliverTo(p,s){
 while(s.started&&s.q.length){
  var e={type:'message',data:s.q.shift(),target:p,currentTarget:p,ports:[]};
  if(typeof s.on==='function')try{s.on.call(p,e);}catch(x){report(x);}
  s.l.slice().forEach(function(f){
   try{typeof f==='function'?f.call(p,e):f.handleEvent(e);}catch(x){report(x);}});}}
Object.defineProperties(MessagePort.prototype,{
 postMessage:{value:function(message){
  var s=PORT.get(this);
  if(!s)throw new TypeError('Illegal invocation');
  if(!s.closed)post(s.id,message);},writable:true,enumerable:true,configurable:true},
 start:{value:function(){var s=PORT.get(this);s.started=true;deliverTo(this,s);},
  writable:true,enumerable:true,configurable:true},
 close:{value:function(){var s=PORT.get(this);s.closed=true;PORTS.delete(s.id);},
  writable:true,enumerable:true,configurable:true},
 onmessage:{get:function(){return PORT.get(this).on;},
  set:function(f){var s=PORT.get(this);s.on=typeof f==='function'?f:null;s.started=true;deliverTo(this,s);},
  enumerable:true,configurable:true},
 addEventListener:{value:function(t,f){var s=PORT.get(this);
  if(t==='message'&&f&&s.l.indexOf(f)<0)s.l.push(f);},writable:true,enumerable:true,configurable:true},
 removeEventListener:{value:function(t,f){var s=PORT.get(this);
  s.l=s.l.filter(function(x){return x!==f;});},writable:true,enumerable:true,configurable:true},
 dispatchEvent:{value:function(){return true;},writable:true,enumerable:true,configurable:true},
 [Symbol.toStringTag]:{value:'MessagePort',configurable:true}});

function report(e){
 try{log(2,e&&e.stack?String(e)+'\n'+e.stack:String(e));}catch(x){}}

function AudioWorkletProcessor(){
 if(!new.target)throw new TypeError("Failed to construct 'AudioWorkletProcessor': Please use the 'new' operator.");
 if(pending===null)throw new TypeError("Failed to construct 'AudioWorkletProcessor': Illegal invocation");
 OWN.set(this,pending);
 pending=null;}
Object.defineProperty(AudioWorkletProcessor.prototype,'port',{enumerable:true,configurable:true,
 get:function(){var p=OWN.get(this);if(!p)throw new TypeError('Illegal invocation');return p;}});
Object.defineProperty(AudioWorkletProcessor.prototype,Symbol.toStringTag,{value:'AudioWorkletProcessor',configurable:true});

function descriptors(ctor){
 var d=ctor.parameterDescriptors,out=[],names=new Set();
 if(d===undefined)return out;
 if(d===null||typeof d!=='object'||typeof d[Symbol.iterator]!=='function')
  throw new TypeError("Failed to execute 'registerProcessor' on 'AudioWorkletGlobalScope': The provided value cannot be converted to a sequence.");
 for(var x of d){
  if(x===null||typeof x!=='object')throw new TypeError("Failed to execute 'registerProcessor' on 'AudioWorkletGlobalScope': The provided value is not of type 'AudioParamDescriptor'.");
  if(x.name===undefined)throw new TypeError("Failed to execute 'registerProcessor' on 'AudioWorkletGlobalScope': Failed to read the 'name' property from 'AudioParamDescriptor': Required member is undefined.");
  var r={name:String(x.name),
   defaultValue:x.defaultValue===undefined?0:Math.fround(+x.defaultValue),
   minValue:x.minValue===undefined?-FLT_MAX:Math.fround(+x.minValue),
   maxValue:x.maxValue===undefined?FLT_MAX:Math.fround(+x.maxValue),
   automationRate:x.automationRate===undefined?'a-rate':String(x.automationRate)};
  if(r.automationRate!=='a-rate'&&r.automationRate!=='k-rate')
   throw new TypeError("Failed to execute 'registerProcessor' on 'AudioWorkletGlobalScope': The provided value '"+r.automationRate+"' is not a valid enum value of type AutomationRate.");
  [r.defaultValue,r.minValue,r.maxValue].forEach(function(v){
   if(!isFinite(v))throw new TypeError("Failed to execute 'registerProcessor' on 'AudioWorkletGlobalScope': The provided float value is non-finite.");});
  if(names.has(r.name))throw new DOMException("Failed to execute 'registerProcessor' on 'AudioWorkletGlobalScope': Duplicated name \""+r.name+"\" in parameterDescriptors.",'NotSupportedError');
  if(r.defaultValue<r.minValue||r.defaultValue>r.maxValue)
   throw new DOMException("Failed to execute 'registerProcessor' on 'AudioWorkletGlobalScope': The default value of AudioParam '"+r.name+"' is outside its range.",'InvalidStateError');
  names.add(r.name);out.push(r);}
 return out;}

function registerProcessor(name,processorCtor){
 if(arguments.length<2)throw new TypeError("Failed to execute 'registerProcessor' on 'AudioWorkletGlobalScope': 2 arguments required, but only "+arguments.length+" present.");
 var n=String(name);
 if(n==='')throw new DOMException("Failed to execute 'registerProcessor' on 'AudioWorkletGlobalScope': The processor name cannot be empty.",'NotSupportedError');
 if(REG.has(n))throw new DOMException("Failed to execute 'registerProcessor' on 'AudioWorkletGlobalScope': An AudioWorkletProcessor with name:\""+n+"\" is already registered.",'NotSupportedError');
 if(typeof processorCtor!=='function')throw new TypeError("Failed to execute 'registerProcessor' on 'AudioWorkletGlobalScope': The provided callback is not a function.");
 try{Reflect.construct(String,[],processorCtor);}catch(e){
  throw new TypeError("Failed to execute 'registerProcessor' on 'AudioWorkletGlobalScope': The provided callback is not a constructor.");}
 var proto=processorCtor.prototype;
 if(proto===null||typeof proto!=='object')throw new TypeError("Failed to execute 'registerProcessor' on 'AudioWorkletGlobalScope': The 'prototype' object on the class does not exist.");
 var d=descriptors(processorCtor);
 REG.set(n,{ctor:processorCtor,desc:d});
 NEW.push([n,d]);}

function con(level){
 return function(){
  var parts=[];
  for(var i=0;i<arguments.length;i++){
   var a=arguments[i];
   try{parts.push(typeof a==='string'?a:(a&&typeof a==='object'?JSON.stringify(a):String(a)));}
   catch(e){parts.push(Object.prototype.toString.call(a));}}
  log(level,parts.join(' '));};}
var console={log:con(0),info:con(0),debug:con(0),warn:con(1),error:con(2),trace:con(0),
 assert:function(c){if(!c)con(2).apply(null,['Assertion failed:'].concat([].slice.call(arguments,1)));}};

function def(k,v){Object.defineProperty(g,k,{value:v,writable:true,configurable:true,enumerable:false});}
def('registerProcessor',registerProcessor);
def('AudioWorkletProcessor',AudioWorkletProcessor);
def('MessagePort',MessagePort);
def('DOMException',DOMException);
def('console',console);
def('globalThis',g);
var FRAME=0,TIME=0,RATE=g.__wkRate;
delete g.__wkRate;
Object.defineProperty(g,'sampleRate',{get:function(){return RATE;},configurable:true,enumerable:true});
Object.defineProperty(g,'currentFrame',{get:function(){return FRAME;},configurable:true,enumerable:true});
Object.defineProperty(g,'currentTime',{get:function(){return TIME;},configurable:true,enumerable:true});
Object.defineProperty(g,Symbol.toStringTag,{value:'AudioWorkletGlobalScope',configurable:true});

/* for worklet.c */
def('__wkClock',function(frame,time){FRAME=frame;TIME=time;});
def('__wkDeliver',function(id,value){
 var p=PORTS.get(id),s=p&&PORT.get(p);
 if(!s||s.closed)return;
 s.q.push(value);deliverTo(p,s);});
def('__wkTakeRegistered',function(){var r=JSON.stringify(NEW);NEW=[];return r;});
def('__wkConstruct',function(name,id,options){
 var r=REG.get(name);
 if(!r)throw new TypeError('no processor '+name);
 pending=makePort(id);
 try{
  var obj=Reflect.construct(r.ctor,[options]);
  if(obj===null||typeof obj!=='object')throw new TypeError('the processor constructor did not return an object');
  return obj;}
 finally{pending=null;}});
def('__wkReport',report);
})(globalThis);
