/* --- Web Audio (VitaSurf) -------------------------------------------------
 *
 * The W3C Web Audio API 1.1's objects, a unit of the prelude that runs
 * the first time a page touches one of its interfaces (lazy.js). They
 * keep what WebIDL and the specification check here, and drive the
 * graph vita/media/webaudio.c renders through the __vitaWa natives: a
 * node is a number in its context's graph, a parameter a node's number
 * and its own, and the context's state, its sources' ended events, its
 * ScriptProcessorNodes and what decodeAudioData decoded come back
 * through NV.__vitaWaTick and NV.__vitaWaDecoded. An AudioContext starts
 * running only once the page has had the user's activation, as Chrome's
 * autoplay policy has it. Not here: AudioWorklet, MediaStream nodes.
 */
(function(){
var W=window;
if(typeof NV.__vitaWaNew!=='function')return;
var nNew=NV.__vitaWaNew,nClose=NV.__vitaWaClose,nRun=NV.__vitaWaRun,
 nTime=NV.__vitaWaTime,nNode=NV.__vitaWaNode,nOp=NV.__vitaWaOp,
 nParam=NV.__vitaWaParam,nEvent=NV.__vitaWaEvent,nValue=NV.__vitaWaValue,
 nSet=NV.__vitaWaSet,nData=NV.__vitaWaData,nStart=NV.__vitaWaStart,
 nStop=NV.__vitaWaStop,nRead=NV.__vitaWaRead,nResp=NV.__vitaWaResponse,
 nRender=NV.__vitaWaRender,nDecode=NV.__vitaWaDecode,nScript=NV.__vitaWaScript,
 nMedia=NV.__vitaWaMedia,nActive=NV.__vitaUserActive,
 nWkAdd=NV.__vitaWkAddModule,nWkNode=NV.__vitaWkNode,nWkPost=NV.__vitaWkPost;
var ua=NV.__vitaUaEvent||function(e){return e;};
var defH=NV.__vitaDefineHandlers||function(){};
var task=NV.__vitaQueueTask||function(f){Promise.resolve().then(f);};
var ET=REAL.EventTarget.prototype,EV=REAL.Event;
var FLT_MAX=3.4028234663852886e38;
/* as Chrome works them out, the second in single precision */
var DETUNE_MAX=1200*Math.log2(FLT_MAX),GAIN_MAX=1541.273681640625;
var S=new WeakMap();		/* each object's own state */
var CTX=new Map();		/* open contexts by number, for the ticks */
var DECODES=new Map();
var MEDIA_SRC=new WeakMap();	/* an element's MediaElementAudioSourceNode */
var reg=typeof FinalizationRegistry==='function'?
 new FinalizationRegistry(function(h){try{nOp(h[0],1,h[1]);}catch(e){}}):null;

/* ---- WebIDL ---- */
function ex(name,msg){return new REAL.DOMException(msg,name);}
function fail(iface,op,msg){
 return new TypeError("Failed to execute '"+op+"' on '"+iface+"': "+msg);}
function self(o,iface){
 var s=S.get(o);
 if(!s||(iface&&!s.is[iface]))throw new TypeError('Illegal invocation');
 return s;}
function finite(v,iface,what){
 var n=+v;
 if(!isFinite(n))throw new TypeError("Failed to execute '"+what+"' on '"+iface+
  "': The provided "+(what==='value'?'float':'double')+" value is non-finite.");
 return n;}
function setFinite(v,iface,attr){
 var n=+v;
 if(!isFinite(n))throw new TypeError("Failed to set the '"+attr+"' property on '"+
  iface+"': The provided float value is non-finite.");
 return n;}
function ulong(v){
 var n=+v;
 if(!isFinite(n))return 0;
 n=Math.trunc(n)%4294967296;
 return n<0?n+4294967296:n;}
function isF32(v){return ArrayBuffer.isView(v)&&
 Object.prototype.toString.call(v)==='[object Float32Array]';}
function isU8(v){return ArrayBuffer.isView(v)&&
 Object.prototype.toString.call(v)==='[object Uint8Array]';}
function dict(v,iface){
 if(v===undefined||v===null)return {};
 if(typeof v!=='object'&&typeof v!=='function')
  throw new TypeError("Failed to construct '"+iface+
   "': The provided value is not of type '"+iface.replace(/Node$/,'')+"Options'.");
 return v;}
function enumIn(v,list,what){
 var s=String(v);
 if(list.indexOf(s)<0)throw new TypeError("The provided value '"+s+
  "' is not a valid enum value of type "+what+".");
 return s;}
/* members as WebIDL places them: enumerable and configurable */
function members(proto,obj){
 Object.getOwnPropertyNames(obj).forEach(function(k){
  var d=Object.getOwnPropertyDescriptor(obj,k);
  d.enumerable=true;d.configurable=true;
  Object.defineProperty(proto,k,d);});}
function iface(name,parent){
 var F=function(){throw new TypeError('Illegal constructor');};
 Object.defineProperty(F,'name',{value:name});
 F.prototype=Object.create(parent,{constructor:{value:F,writable:true,configurable:true}});
 return F;}
function fire(t,type){
 task(function(){try{t.dispatchEvent(ua(new EV(type)));}catch(e){}});}

/* ---- AudioBuffer ---- */
function AudioBuffer(options){
 if(arguments.length<1||options===null||typeof options!=='object')
  throw new TypeError("Failed to construct 'AudioBuffer': 1 argument required, but only 0 present.");
 if(options.length===undefined)throw new TypeError("Failed to construct 'AudioBuffer': "+
  "Failed to read the 'length' property from 'AudioBufferOptions': Required member is undefined.");
 if(options.sampleRate===undefined)throw new TypeError("Failed to construct 'AudioBuffer': "+
  "Failed to read the 'sampleRate' property from 'AudioBufferOptions': Required member is undefined.");
 var n=options.numberOfChannels===undefined?1:ulong(options.numberOfChannels);
 bufferInit(this,n,ulong(options.length),finite(options.sampleRate,'AudioBuffer','sampleRate'),
  'AudioBuffer','construct');}
function bufferInit(o,n,len,rate,iface,op){
 if(n<1||n>32)throw ex('NotSupportedError',"Failed to "+op+" '"+iface+"': The number of channels provided ("+
  n+") is outside the range [1, 32].");
 if(len<1)throw ex('NotSupportedError',"Failed to "+op+" '"+iface+"': The number of frames provided ("+
  len+") is less than or equal to the minimum bound (0).");
 if(!(rate>=3000&&rate<=768000))throw ex('NotSupportedError',"Failed to "+op+" '"+iface+
  "': The sample rate provided ("+rate+") is outside the range [3000, 768000].");
 var ch=[],i;
 for(i=0;i<n;i++)ch.push(new Float32Array(len));
 S.set(o,{is:{AudioBuffer:1},len:len,rate:Math.fround(rate),ch:ch});
 return o;}
function bufferFrom(arrays,len,rate){
 var o=Object.create(AudioBuffer.prototype);
 S.set(o,{is:{AudioBuffer:1},len:len,rate:Math.fround(rate),ch:arrays});
 return o;}
members(AudioBuffer.prototype,{
 get sampleRate(){return self(this,'AudioBuffer').rate;},
 get length(){return self(this,'AudioBuffer').len;},
 get duration(){var s=self(this,'AudioBuffer');return s.len/s.rate;},
 get numberOfChannels(){return self(this,'AudioBuffer').ch.length;},
 getChannelData:function(channel){
  var s=self(this,'AudioBuffer');
  if(arguments.length<1)throw fail('AudioBuffer','getChannelData','1 argument required, but only 0 present.');
  var c=ulong(channel);
  if(c>=s.ch.length)throw ex('IndexSizeError',"Failed to execute 'getChannelData' on 'AudioBuffer': channel index ("+
   c+") exceeds number of channels ("+s.ch.length+")");
  return s.ch[c];},
 copyFromChannel:function(destination,channelNumber,bufferOffset){
  var s=self(this,'AudioBuffer');
  if(arguments.length<2)throw fail('AudioBuffer','copyFromChannel','2 arguments required, but only '+arguments.length+' present.');
  if(!isF32(destination))throw fail('AudioBuffer','copyFromChannel',"parameter 1 is not of type 'Float32Array'.");
  var c=ulong(channelNumber),at=bufferOffset===undefined?0:ulong(bufferOffset);
  if(c>=s.ch.length)throw ex('IndexSizeError',"Failed to execute 'copyFromChannel' on 'AudioBuffer': The channelNumber provided ("+
   c+") is outside the range [0, "+s.ch.length+").");
  if(at<s.len)destination.set(s.ch[c].subarray(at,at+Math.min(destination.length,s.len-at)));},
 copyToChannel:function(source,channelNumber,bufferOffset){
  var s=self(this,'AudioBuffer');
  if(arguments.length<2)throw fail('AudioBuffer','copyToChannel','2 arguments required, but only '+arguments.length+' present.');
  if(!isF32(source))throw fail('AudioBuffer','copyToChannel',"parameter 1 is not of type 'Float32Array'.");
  var c=ulong(channelNumber),at=bufferOffset===undefined?0:ulong(bufferOffset);
  if(c>=s.ch.length)throw ex('IndexSizeError',"Failed to execute 'copyToChannel' on 'AudioBuffer': The channelNumber provided ("+
   c+") is outside the range [0, "+s.ch.length+").");
  if(at<s.len)s.ch[c].set(source.subarray(0,Math.min(source.length,s.len-at)),at);}});

/* ---- PeriodicWave ---- */
function PeriodicWave(context,options){
 ctxOf(context,'PeriodicWave');
 var o=dict(options,'PeriodicWave'),re=o.real,im=o.imag;
 var r=re!==undefined?Float32Array.from(re):null,i=im!==undefined?Float32Array.from(im):null;
 if(r&&i&&r.length!==i.length)throw ex('IndexSizeError',"Failed to construct 'PeriodicWave': real and imag arrays must have the same length");
 if(!r&&!i){r=new Float32Array(2);i=new Float32Array([0,1]);}
 if(!r)r=new Float32Array(i.length);
 if(!i)i=new Float32Array(r.length);
 if(r.length<2)throw ex('IndexSizeError',"Failed to construct 'PeriodicWave': The length of the arrays must be at least 2.");
 r[0]=0;i[0]=0;
 S.set(this,{is:{PeriodicWave:1},re:r,im:i,norm:!o.disableNormalization});}

/* ---- AudioParam ---- */
var AudioParam=iface('AudioParam',Object.prototype);
function mkParam(node,nid,idx,def,min,max,rate,fixed){
 var p=Object.create(AudioParam.prototype),n=S.get(node);
 def=Math.fround(def);min=Math.fround(min);max=Math.fround(max);
 S.set(p,{is:{AudioParam:1},node:node,c:n.c,nid:nid,idx:idx,def:def,min:min,max:max,
  rate:rate,fixed:fixed,ev:[]});
 nParam(n.c.id,nid,idx,def,min,max,rate==='a-rate');
 return p;}
function now(c){return c.state==='closed'||!c.id?c.time:nTime(c.id,0);}
/* NotSupportedError where an event would fall inside a value curve, or
   a curve would cover other events (1.6.2) */
function curveClash(s,t,d,iscurve){
 var i,e,nowt=now(s.c);
 s.ev=s.ev.filter(function(e){return (e.end||e.t)>=nowt-1;});
 for(i=0;i<s.ev.length;i++){
  e=s.ev[i];
  if(e.end!==undefined&&t>e.t&&t<e.end)return true;
  if(iscurve&&e.t>t&&e.t<t+d)return true;
  if(iscurve&&e.end!==undefined&&e.t>=t&&e.t<t+d)return true;}
 return false;}
function paramEvent(p,op,type,value,time,tau,curve,dur){
 var s=self(p,'AudioParam');
 if(time<0)throw new RangeError("Failed to execute '"+op+"' on 'AudioParam': The "+
  (op==='cancelScheduledValues'||op==='cancelAndHoldAtTime'?'cancelTime':op==='linearRampToValueAtTime'||
   op==='exponentialRampToValueAtTime'?'endTime':'startTime')+" provided ("+time+") is less than the minimum bound (0).");
 if(type<=4&&curveClash(s,time,dur||0,type===4))
  throw ex('NotSupportedError',"Failed to execute '"+op+"' on 'AudioParam': "+
   (type===4?'setValueCurveAtTime overlaps another event':'the time ('+time+') overlaps a setValueCurveAtTime')+".");
 if(type===5||type===6)s.ev=s.ev.filter(function(e){return e.t<time;});
 else s.ev.push(type===4?{t:time,end:time+dur}:{t:time});
 if(s.c.id)nEvent(s.c.id,s.nid,s.idx,type,time,value,type===4?dur:tau,curve);
 return p;}
members(AudioParam.prototype,{
 get value(){var s=self(this,'AudioParam');
  return s.c.id?Math.fround(nValue(s.c.id,s.nid,s.idx)):s.def;},
 set value(v){var s=self(this,'AudioParam');
  var n=Math.fround(setFinite(v,'AudioParam','value'));
  paramEvent(this,'value',0,n,now(s.c));},
 get automationRate(){return self(this,'AudioParam').rate;},
 set automationRate(v){var s=self(this,'AudioParam');
  var r=String(v);
  if(r!=='a-rate'&&r!=='k-rate')return;
  if(s.fixed&&r!==s.rate)throw ex('InvalidStateError',
   "Failed to set the 'automationRate' property on 'AudioParam': automationRate cannot be changed from "+s.rate+" to "+r);
  s.rate=r;if(s.c.id)nOp(s.c.id,6,s.nid,s.idx,r==='a-rate'?1:0);},
 get defaultValue(){return self(this,'AudioParam').def;},
 get minValue(){return self(this,'AudioParam').min;},
 get maxValue(){return self(this,'AudioParam').max;},
 setValueAtTime:function(value,startTime){
  if(arguments.length<2)throw fail('AudioParam','setValueAtTime','2 arguments required, but only '+arguments.length+' present.');
  return paramEvent(this,'setValueAtTime',0,Math.fround(finite(value,'AudioParam','setValueAtTime')),
   finite(startTime,'AudioParam','setValueAtTime'));},
 linearRampToValueAtTime:function(value,endTime){
  if(arguments.length<2)throw fail('AudioParam','linearRampToValueAtTime','2 arguments required, but only '+arguments.length+' present.');
  return paramEvent(this,'linearRampToValueAtTime',1,Math.fround(finite(value,'AudioParam','linearRampToValueAtTime')),
   finite(endTime,'AudioParam','linearRampToValueAtTime'));},
 exponentialRampToValueAtTime:function(value,endTime){
  if(arguments.length<2)throw fail('AudioParam','exponentialRampToValueAtTime','2 arguments required, but only '+arguments.length+' present.');
  var v=Math.fround(finite(value,'AudioParam','exponentialRampToValueAtTime'));
  if(v===0)throw new RangeError("Failed to execute 'exponentialRampToValueAtTime' on 'AudioParam': The float target value provided (0) should not be in the range (-1.40130e-45, 1.40130e-45).");
  return paramEvent(this,'exponentialRampToValueAtTime',2,v,finite(endTime,'AudioParam','exponentialRampToValueAtTime'));},
 setTargetAtTime:function(target,startTime,timeConstant){
  if(arguments.length<3)throw fail('AudioParam','setTargetAtTime','3 arguments required, but only '+arguments.length+' present.');
  var v=Math.fround(finite(target,'AudioParam','setTargetAtTime')),t=finite(startTime,'AudioParam','setTargetAtTime'),
   k=Math.fround(finite(timeConstant,'AudioParam','setTargetAtTime'));
  if(k<0)throw new RangeError("Failed to execute 'setTargetAtTime' on 'AudioParam': Time constant must be non-negative ("+k+").");
  return paramEvent(this,'setTargetAtTime',k===0?0:3,v,t,k);},
 setValueCurveAtTime:function(values,startTime,duration){
  if(arguments.length<3)throw fail('AudioParam','setValueCurveAtTime','3 arguments required, but only '+arguments.length+' present.');
  if(values===null||typeof values!=='object'||typeof values[Symbol.iterator]!=='function')
   throw fail('AudioParam','setValueCurveAtTime','The provided value cannot be converted to a sequence.');
  var a=Float32Array.from(values,function(x){var n=+x;
   if(!isFinite(n))throw fail('AudioParam','setValueCurveAtTime','The provided float value is non-finite.');return n;});
  var t=finite(startTime,'AudioParam','setValueCurveAtTime'),d=finite(duration,'AudioParam','setValueCurveAtTime');
  if(a.length<2)throw ex('InvalidStateError',"Failed to execute 'setValueCurveAtTime' on 'AudioParam': There must be a minimum of 2 values in the values array");
  if(d<=0)throw new RangeError("Failed to execute 'setValueCurveAtTime' on 'AudioParam': The duration provided ("+d+") is less than or equal to the minimum bound (0).");
  return paramEvent(this,'setValueCurveAtTime',4,a[a.length-1],t,0,a,d);},
 cancelScheduledValues:function(cancelTime){
  if(arguments.length<1)throw fail('AudioParam','cancelScheduledValues','1 argument required, but only 0 present.');
  return paramEvent(this,'cancelScheduledValues',5,0,finite(cancelTime,'AudioParam','cancelScheduledValues'));},
 cancelAndHoldAtTime:function(cancelTime){
  if(arguments.length<1)throw fail('AudioParam','cancelAndHoldAtTime','1 argument required, but only 0 present.');
  return paramEvent(this,'cancelAndHoldAtTime',6,0,finite(cancelTime,'AudioParam','cancelAndHoldAtTime'));}});

/* ---- AudioNode ---- */
var AudioNode=iface('AudioNode',ET);
var MODES=['max','clamped-max','explicit'],INTERPS=['speakers','discrete'];
function ctxOf(context,iface){
 var c=S.get(context);
 if(!c||!c.is.BaseAudioContext)throw new TypeError("Failed to construct '"+iface+
  "': parameter 1 is not of type 'BaseAudioContext'.");
 return c;}
/* a node of the graph: type, inputs, outputs and its channel
   configuration (count, mode, interpretation) with what may not change */
function nodeInit(o,context,ifc,type,nIn,nOut,count,mode,interp,lim,iname){
 var c=ctxOf(context,iname||ifc);
 var id=c.id&&type>=0?nNode(c.id,type,nIn,nOut,count):0;
 var s={is:{AudioNode:1},ctx:context,c:c,id:id,type:type,nIn:nIn,nOut:nOut,
  count:count,mode:mode,interp:interp,lim:lim||{},iface:ifc,conns:[],params:{}};
 s.is[ifc]=1;
 S.set(o,s);
 if(id){
  nOp(c.id,5,id,count,MODES.indexOf(mode),INTERPS.indexOf(interp));
  if(reg)reg.register(o,[c.id,id]);}
 return s;}
/* the AudioNodeOptions in a constructor's dictionary, through the
   attributes' setters, but an enum value it does not know throws */
function nodeOpts(o,opts){
 if(opts.channelCount!==undefined)o.channelCount=opts.channelCount;
 if(opts.channelCountMode!==undefined){
  enumIn(opts.channelCountMode,MODES,'ChannelCountMode');o.channelCountMode=opts.channelCountMode;}
 if(opts.channelInterpretation!==undefined){
  enumIn(opts.channelInterpretation,INTERPS,'ChannelInterpretation');
  o.channelInterpretation=opts.channelInterpretation;}}
function setCount(s,n){
 var l=s.lim,msg="Failed to set the 'channelCount' property on '"+s.iface+"': ";
 if(l.countFixed!==undefined&&n!==l.countFixed)
  throw ex(l.countErr||'InvalidStateError',msg+'channelCount cannot be changed from '+s.count+' to '+n);
 if(n<1||n>32)throw ex('NotSupportedError',msg+'The channel count provided ('+n+') is outside the range [1, 32].');
 if(l.countMax&&n>l.countMax)throw ex(l.countMaxErr||'NotSupportedError',
  msg+'The channel count provided ('+n+') is outside the range [1, '+l.countMax+'].');
 s.count=n;}
function sync(s){if(s.id)nOp(s.c.id,5,s.id,s.count,MODES.indexOf(s.mode),INTERPS.indexOf(s.interp));}
function connectTarget(v){
 var t=S.get(v);
 return t&&(t.is.AudioNode||t.is.AudioParam)?t:null;}
members(AudioNode.prototype,{
 get context(){return self(this,'AudioNode').ctx;},
 get numberOfInputs(){return self(this,'AudioNode').nIn;},
 get numberOfOutputs(){return self(this,'AudioNode').nOut;},
 get channelCount(){return self(this,'AudioNode').count;},
 set channelCount(v){var s=self(this,'AudioNode');setCount(s,ulong(v));sync(s);},
 get channelCountMode(){return self(this,'AudioNode').mode;},
 set channelCountMode(v){var s=self(this,'AudioNode'),m=String(v),l=s.lim;
  if(MODES.indexOf(m)<0)return;
  if(l.modeFixed&&m!==l.modeFixed)throw ex(l.modeErr||'InvalidStateError',
   "Failed to set the 'channelCountMode' property on '"+s.iface+"': channelCountMode cannot be changed from '"+s.mode+"' to '"+m+"'");
  if(l.noMax&&m==='max')throw ex('NotSupportedError',
   "Failed to set the 'channelCountMode' property on '"+s.iface+"': Panner and convolver nodes cannot have their channelCountMode set to 'max'");
  s.mode=m;sync(s);},
 get channelInterpretation(){return self(this,'AudioNode').interp;},
 set channelInterpretation(v){var s=self(this,'AudioNode'),m=String(v),l=s.lim;
  if(INTERPS.indexOf(m)<0)return;
  if(l.interpFixed&&m!==l.interpFixed)throw ex('InvalidStateError',
   "Failed to set the 'channelInterpretation' property on '"+s.iface+"': channelInterpretation cannot be changed from '"+s.interp+"' to '"+m+"'");
  s.interp=m;sync(s);},
 connect:function(destination,output,input){
  var s=self(this,'AudioNode');
  if(arguments.length<1)throw fail('AudioNode','connect','1 argument required, but only 0 present.');
  var t=connectTarget(destination);
  if(!t)throw fail('AudioNode','connect',"Overload resolution failed.");
  var out=output===undefined?0:ulong(output);
  if(t.c!==s.c)throw ex('InvalidAccessError',"Failed to execute 'connect' on 'AudioNode': cannot connect to an AudioNode belonging to a different audio context.");
  if(out>=s.nOut)throw ex('IndexSizeError',"Failed to execute 'connect' on 'AudioNode': output index ("+out+
   ") exceeds number of outputs ("+s.nOut+").");
  if(t.is.AudioParam){
   if(s.id&&s.c.id)nOp(s.c.id,3,s.id,out,t.nid,t.idx);
   if(!s.conns.some(function(k){return k.to===destination&&k.out===out;}))
    s.conns.push({to:destination,out:out,param:true});
   return undefined;}
  var inp=input===undefined?0:ulong(input);
  if(inp>=t.nIn)throw ex('IndexSizeError',"Failed to execute 'connect' on 'AudioNode': input index ("+inp+
   ") exceeds number of inputs ("+t.nIn+").");
  if(s.id&&t.id&&s.c.id)nOp(s.c.id,2,s.id,out,t.id,inp);
  if(!s.conns.some(function(k){return k.to===destination&&k.out===out&&k.in===inp;}))
   s.conns.push({to:destination,out:out,in:inp});
  return destination;},
 disconnect:function(a,b,c){
  var s=self(this,'AudioNode'),n=arguments.length,keep=[],hit=false,out=-1,inp=-1,t=null;
  if(n===0){
   if(s.id&&s.c.id)nOp(s.c.id,4,s.id,-1,0,-1,-1);
   s.conns=[];return;}
  if(typeof a==='number'||!connectTarget(a)){
   if(connectTarget(a)===null&&typeof a==='object'&&a!==null)
    throw fail('AudioNode','disconnect','Overload resolution failed.');
   out=ulong(a);
   if(out>=s.nOut)throw ex('IndexSizeError',"Failed to execute 'disconnect' on 'AudioNode': The output index provided ("+
    out+") is outside the range [0, "+(s.nOut-1)+"].");
   s.conns=s.conns.filter(function(k){
    if(k.out!==out)return true;
    if(s.c.id){var tt=S.get(k.to);
     nOp(s.c.id,4,s.id,out,k.param?tt.nid:tt.id,k.param?-1:k.in,k.param?tt.idx:-1);}
    return false;});
   return;}
  t=connectTarget(a);
  if(n>=2){out=ulong(b);
   if(out>=s.nOut)throw ex('IndexSizeError',"Failed to execute 'disconnect' on 'AudioNode': The output index provided ("+
    out+") is outside the range [0, "+(s.nOut-1)+"].");}
  if(n>=3){inp=ulong(c);
   if(inp>=t.nIn)throw ex('IndexSizeError',"Failed to execute 'disconnect' on 'AudioNode': The input index provided ("+
    inp+") is outside the range [0, "+(t.nIn-1)+"].");}
  s.conns.forEach(function(k){
   if(k.to===a&&(out<0||k.out===out)&&(inp<0||k.in===inp))hit=true;else keep.push(k);});
  if(!hit)throw ex('InvalidAccessError',"Failed to execute 'disconnect' on 'AudioNode': the given destination is not connected.");
  s.conns=keep;
  if(s.id&&s.c.id){
   if(t.is.AudioParam)nOp(s.c.id,4,s.id,out,t.nid,-1,t.idx);
   else nOp(s.c.id,4,s.id,out,t.id,inp,-1);}}});

/* ---- the scheduled sources ---- */
var AudioScheduledSourceNode=iface('AudioScheduledSourceNode',AudioNode.prototype);
function srcInit(s){s.started=false;s.stopped=false;s.c.sched.set(s.id,null);}
members(AudioScheduledSourceNode.prototype,{
 start:function(when){
  var s=self(this,'AudioScheduledSourceNode');
  var w=when===undefined?0:finite(when,s.iface,'start');
  if(w<0)throw new RangeError("Failed to execute 'start' on '"+s.iface+"': The start time provided ("+w+") is less than the minimum bound (0).");
  if(s.started)throw ex('InvalidStateError',"Failed to execute 'start' on '"+s.iface+"': cannot call start more than once.");
  s.started=true;
  if(s.id){s.c.sched.set(s.id,this);if(s.acquire)s.acquire();nStart(s.c.id,s.id,w,0,-1);}},
 stop:function(when){
  var s=self(this,'AudioScheduledSourceNode');
  var w=when===undefined?0:finite(when,s.iface,'stop');
  if(w<0)throw new RangeError("Failed to execute 'stop' on '"+s.iface+"': The stop time provided ("+w+") is less than the minimum bound (0).");
  if(!s.started)throw ex('InvalidStateError',"Failed to execute 'stop' on '"+s.iface+"': cannot call stop without calling start first.");
  if(s.id)nStop(s.c.id,s.id,w);}});
defH(AudioScheduledSourceNode.prototype,['ended']);

/* a parameter given in a node's options: through its value */
function optParam(p,v,name,ifc){
 if(v===undefined)return;
 var n=+v;
 if(!isFinite(n))throw new TypeError("Failed to construct '"+ifc+"': Failed to read the '"+name+
  "' property from '"+ifc.replace(/Node$/,'')+"Options': The provided float value is non-finite.");
 p.value=n;}

function AudioBufferSourceNode(context,options){
 var o=dict(options,'AudioBufferSourceNode');
 var s=nodeInit(this,context,'AudioBufferSourceNode',2,0,1,2,'max','speakers');
 s.is.AudioScheduledSourceNode=1;srcInit(s);
 s.buffer=null;s.loop=false;s.ls=0;s.le=0;
 s.params.playbackRate=mkParam(this,s.id,0,1,-FLT_MAX,FLT_MAX,'k-rate',true);
 s.params.detune=mkParam(this,s.id,1,0,-FLT_MAX,FLT_MAX,'k-rate',true);
 var me=this;
 s.acquire=function(){
  var b=s.buffer&&S.get(s.buffer);
  if(b&&s.id)nData(s.c.id,s.id,0,b.ch.map(function(a){return a.slice();}),b.len,b.rate);};
 if(o.buffer!==undefined)this.buffer=o.buffer;
 if(o.loop!==undefined)this.loop=o.loop;
 if(o.loopStart!==undefined)this.loopStart=o.loopStart;
 if(o.loopEnd!==undefined)this.loopEnd=o.loopEnd;
 optParam(s.params.playbackRate,o.playbackRate,'playbackRate','AudioBufferSourceNode');
 optParam(s.params.detune,o.detune,'detune','AudioBufferSourceNode');
 nodeOpts(me,o);}
AudioBufferSourceNode.prototype=Object.create(AudioScheduledSourceNode.prototype,
 {constructor:{value:AudioBufferSourceNode,writable:true,configurable:true}});
members(AudioBufferSourceNode.prototype,{
 get buffer(){return self(this,'AudioBufferSourceNode').buffer;},
 set buffer(v){var s=self(this,'AudioBufferSourceNode');
  if(v!==null&&!(S.get(v)||{is:{}}).is.AudioBuffer)
   throw new TypeError("Failed to set the 'buffer' property on 'AudioBufferSourceNode': The provided value is not of type 'AudioBuffer'.");
  if(v!==null&&s.hadBuffer)throw ex('InvalidStateError',
   "Failed to set the 'buffer' property on 'AudioBufferSourceNode': Cannot set buffer to non-null after it has been already been set to a non-null buffer");
  if(v!==null)s.hadBuffer=true;
  s.buffer=v;
  if(s.started)s.acquire();},
 get playbackRate(){return self(this,'AudioBufferSourceNode').params.playbackRate;},
 get detune(){return self(this,'AudioBufferSourceNode').params.detune;},
 get loop(){return self(this,'AudioBufferSourceNode').loop;},
 set loop(v){var s=self(this,'AudioBufferSourceNode');s.loop=!!v;if(s.id)nSet(s.c.id,s.id,1,s.loop?1:0);},
 get loopStart(){return self(this,'AudioBufferSourceNode').ls;},
 set loopStart(v){var s=self(this,'AudioBufferSourceNode');
  s.ls=setFinite(v,'AudioBufferSourceNode','loopStart');if(s.id)nSet(s.c.id,s.id,2,s.ls);},
 get loopEnd(){return self(this,'AudioBufferSourceNode').le;},
 set loopEnd(v){var s=self(this,'AudioBufferSourceNode');
  s.le=setFinite(v,'AudioBufferSourceNode','loopEnd');if(s.id)nSet(s.c.id,s.id,3,s.le);},
 start:function(when,offset,duration){
  var s=self(this,'AudioBufferSourceNode');
  var w=when===undefined?0:finite(when,'AudioBufferSourceNode','start');
  var off=offset===undefined?0:finite(offset,'AudioBufferSourceNode','start');
  var d=duration===undefined?-1:finite(duration,'AudioBufferSourceNode','start');
  if(w<0)throw new RangeError("Failed to execute 'start' on 'AudioBufferSourceNode': The start time provided ("+w+") is less than the minimum bound (0).");
  if(off<0)throw new RangeError("Failed to execute 'start' on 'AudioBufferSourceNode': The offset provided ("+off+") is less than the minimum bound (0).");
  if(duration!==undefined&&d<0)throw new RangeError("Failed to execute 'start' on 'AudioBufferSourceNode': The duration provided ("+d+") is less than the minimum bound (0).");
  if(s.started)throw ex('InvalidStateError',"Failed to execute 'start' on 'AudioBufferSourceNode': cannot call start more than once.");
  s.started=true;
  if(s.id){s.c.sched.set(s.id,this);s.acquire();nStart(s.c.id,s.id,w,off,d);}}});

var WAVES=['sine','square','sawtooth','triangle','custom'];
function OscillatorNode(context,options){
 var o=dict(options,'OscillatorNode');
 var s=nodeInit(this,context,'OscillatorNode',3,0,1,2,'max','speakers');
 s.is.AudioScheduledSourceNode=1;srcInit(s);
 var nyq=s.c.rate/2;
 s.params.frequency=mkParam(this,s.id,0,440,-nyq,nyq,'a-rate',false);
 s.params.detune=mkParam(this,s.id,1,0,-DETUNE_MAX,DETUNE_MAX,'a-rate',false);
 var type=o.type===undefined?'sine':enumIn(o.type,WAVES,'OscillatorType');
 if(type==='custom'&&o.periodicWave===undefined)throw ex('InvalidStateError',
  "Failed to construct 'OscillatorNode': A PeriodicWave must be specified if the type is set to \"custom\"");
 optParam(s.params.frequency,o.frequency,'frequency','OscillatorNode');
 optParam(s.params.detune,o.detune,'detune','OscillatorNode');
 if(o.periodicWave!==undefined)this.setPeriodicWave(o.periodicWave);
 else{s.wave=type;if(s.id)nSet(s.c.id,s.id,4,WAVES.indexOf(type));}
 nodeOpts(this,o);}
OscillatorNode.prototype=Object.create(AudioScheduledSourceNode.prototype,
 {constructor:{value:OscillatorNode,writable:true,configurable:true}});
members(OscillatorNode.prototype,{
 get type(){return self(this,'OscillatorNode').wave;},
 set type(v){var s=self(this,'OscillatorNode'),t=String(v);
  if(WAVES.indexOf(t)<0)return;
  if(t==='custom')throw ex('InvalidStateError',
   "Failed to set the 'type' property on 'OscillatorNode': 'type' cannot be set directly to 'custom'.  Use setPeriodicWave() to create a custom Oscillator type.");
  s.wave=t;if(s.id)nSet(s.c.id,s.id,4,WAVES.indexOf(t));},
 get frequency(){return self(this,'OscillatorNode').params.frequency;},
 get detune(){return self(this,'OscillatorNode').params.detune;},
 setPeriodicWave:function(periodicWave){
  var s=self(this,'OscillatorNode'),w=S.get(periodicWave);
  if(!w||!w.is.PeriodicWave)throw fail('OscillatorNode','setPeriodicWave',"parameter 1 is not of type 'PeriodicWave'.");
  s.wave='custom';
  if(s.id)nData(s.c.id,s.id,2,[w.re,w.im],w.re.length,w.norm?1:-1);}});

function ConstantSourceNode(context,options){
 var o=dict(options,'ConstantSourceNode');
 var s=nodeInit(this,context,'ConstantSourceNode',4,0,1,2,'max','speakers');
 s.is.AudioScheduledSourceNode=1;srcInit(s);
 s.params.offset=mkParam(this,s.id,0,1,-FLT_MAX,FLT_MAX,'a-rate',false);
 optParam(s.params.offset,o.offset,'offset','ConstantSourceNode');
 nodeOpts(this,o);}
ConstantSourceNode.prototype=Object.create(AudioScheduledSourceNode.prototype,
 {constructor:{value:ConstantSourceNode,writable:true,configurable:true}});
members(ConstantSourceNode.prototype,{
 get offset(){return self(this,'ConstantSourceNode').params.offset;}});

/* ---- the processing nodes ---- */
function plain(name,type,setup,props){
 var F=function(context,options){
  var o=dict(options,name);
  var s=nodeInit(this,context,name,type,1,1,2,'max','speakers');
  if(setup)setup.call(this,s,o);
  nodeOpts(this,o);};
 Object.defineProperty(F,'name',{value:name});
 F.prototype=Object.create(AudioNode.prototype,{constructor:{value:F,writable:true,configurable:true}});
 if(props)members(F.prototype,props(name));
 return F;}
function paramGetter(name,p){
 return {get:function(){return self(this,name).params[p];}};}
function getters(name,list){
 var o={};
 list.forEach(function(p){Object.defineProperty(o,p,{get:paramGetter(name,p).get,enumerable:true,configurable:true});});
 return o;}

var GainNode=plain('GainNode',1,function(s,o){
 s.params.gain=mkParam(this,s.id,0,1,-FLT_MAX,FLT_MAX,'a-rate',false);
 optParam(s.params.gain,o.gain,'gain','GainNode');},
 function(n){return getters(n,['gain']);});

var DelayNode=plain('DelayNode',6,function(s,o){
 var max=o.maxDelayTime===undefined?1:finite(o.maxDelayTime,'DelayNode','maxDelayTime');
 if(!(max>0&&max<180))throw ex('NotSupportedError',"Failed to construct 'DelayNode': The max delay time provided ("+max+") is outside the range (0, 180).");
 if(s.id)nSet(s.c.id,s.id,6,max);
 s.params.delayTime=mkParam(this,s.id,0,0,0,max,'a-rate',false);
 optParam(s.params.delayTime,o.delayTime,'delayTime','DelayNode');},
 function(n){return getters(n,['delayTime']);});

var FILTERS=['lowpass','highpass','bandpass','lowshelf','highshelf','peaking','notch','allpass'];
function response(name){
 return function(frequencyHz,magResponse,phaseResponse){
  var s=self(this,name);
  if(arguments.length<3)throw fail(name,'getFrequencyResponse','3 arguments required, but only '+arguments.length+' present.');
  [frequencyHz,magResponse,phaseResponse].forEach(function(a,i){
   if(!isF32(a))throw fail(name,'getFrequencyResponse','parameter '+(i+1)+" is not of type 'Float32Array'.");});
  if(magResponse.length!==frequencyHz.length||phaseResponse.length!==frequencyHz.length)
   throw ex('InvalidAccessError',"Failed to execute 'getFrequencyResponse' on '"+name+"': "+
    (magResponse.length!==frequencyHz.length?'magResponse':'phaseResponse')+" length ("+
    (magResponse.length!==frequencyHz.length?magResponse.length:phaseResponse.length)+
    ") must match frequencyHz length ("+frequencyHz.length+")");
  if(s.id)nResp(s.c.id,s.id,frequencyHz,magResponse,phaseResponse);};}
var BiquadFilterNode=plain('BiquadFilterNode',5,function(s,o){
 var nyq=s.c.rate/2;
 s.params.frequency=mkParam(this,s.id,0,350,0,nyq,'a-rate',false);
 s.params.detune=mkParam(this,s.id,1,0,-DETUNE_MAX,DETUNE_MAX,'a-rate',false);
 s.params.Q=mkParam(this,s.id,2,1,-FLT_MAX,FLT_MAX,'a-rate',false);
 s.params.gain=mkParam(this,s.id,3,0,-FLT_MAX,GAIN_MAX,'a-rate',false);
 s.ftype=o.type===undefined?'lowpass':enumIn(o.type,FILTERS,'BiquadFilterType');
 if(s.id)nSet(s.c.id,s.id,5,FILTERS.indexOf(s.ftype));
 optParam(s.params.Q,o.Q,'Q','BiquadFilterNode');
 optParam(s.params.detune,o.detune,'detune','BiquadFilterNode');
 optParam(s.params.frequency,o.frequency,'frequency','BiquadFilterNode');
 optParam(s.params.gain,o.gain,'gain','BiquadFilterNode');},
 function(n){var g=getters(n,['frequency','detune','Q','gain']);
  members(g,{get type(){return self(this,n).ftype;},
   set type(v){var s=self(this,n),t=String(v);
    if(FILTERS.indexOf(t)<0)return;
    s.ftype=t;if(s.id)nSet(s.c.id,s.id,5,FILTERS.indexOf(t));},
   getFrequencyResponse:response(n)});
  return g;});

function IIRFilterNode(context,options){
 if(arguments.length<2)throw new TypeError("Failed to construct 'IIRFilterNode': 2 arguments required, but only "+arguments.length+" present.");
 var o=dict(options,'IIRFilterNode');
 if(o.feedforward===undefined||o.feedback===undefined)throw new TypeError("Failed to construct 'IIRFilterNode': Failed to read the '"+
  (o.feedforward===undefined?'feedforward':'feedback')+"' property from 'IIRFilterOptions': Required member is undefined.");
 iirInit(this,context,o.feedforward,o.feedback,'construct');
 nodeOpts(this,o);}
function iirInit(node,context,ff,fb,op){
 var a=Array.from(ff,Number),b=Array.from(fb,Number);
 var where=op==='construct'?"Failed to construct 'IIRFilterNode': ":"Failed to execute 'createIIRFilter' on 'BaseAudioContext': ";
 if(a.length<1||a.length>20)throw ex('NotSupportedError',where+'Feedforward array length ('+a.length+') must be in the range [1, 20].');
 if(b.length<1||b.length>20)throw ex('NotSupportedError',where+'Feedback array length ('+b.length+') must be in the range [1, 20].');
 if(a.every(function(x){return x===0;}))throw ex('InvalidStateError',where+'At least one feedforward coefficient must be non-zero.');
 if(b[0]===0)throw ex('InvalidStateError',where+'First feedback coefficient cannot be zero.');
 var s=nodeInit(node,context,'IIRFilterNode',14,1,1,2,'max','speakers');
 var pa=new Float32Array(40),pb=new Float32Array(40);
 pa.set(a);pb.set(b);
 if(s.id)nData(s.c.id,s.id,4,[pa,pb],a.length+b.length,a.length);
 return s;}
IIRFilterNode.prototype=Object.create(AudioNode.prototype,{constructor:{value:IIRFilterNode,writable:true,configurable:true}});
members(IIRFilterNode.prototype,{getFrequencyResponse:response('IIRFilterNode')});

var StereoPannerNode=plain('StereoPannerNode',7,function(s,o){
 s.mode='clamped-max';s.lim={countMax:2,noMax:true};sync(s);
 s.params.pan=mkParam(this,s.id,0,0,-1,1,'a-rate',false);
 optParam(s.params.pan,o.pan,'pan','StereoPannerNode');},
 function(n){return getters(n,['pan']);});

var MODELS=['equalpower','HRTF'],DISTS=['linear','inverse','exponential'];
var PannerNode=plain('PannerNode',8,function(s,o){
 s.mode='clamped-max';s.lim={countMax:2,noMax:true};sync(s);
 var me=this;
 ['positionX','positionY','positionZ','orientationX','orientationY','orientationZ'].forEach(function(p,i){
  s.params[p]=mkParam(me,s.id,i,i===3?1:0,-FLT_MAX,FLT_MAX,'a-rate',false);
  optParam(s.params[p],o[p],p,'PannerNode');});
 s.pm='equalpower';s.dm='inverse';s.ref=1;s.max=10000;s.roll=1;s.ci=360;s.co=360;s.cg=0;
 if(o.panningModel!==undefined){enumIn(o.panningModel,MODELS,'PanningModelType');this.panningModel=o.panningModel;}
 if(o.distanceModel!==undefined){enumIn(o.distanceModel,DISTS,'DistanceModelType');this.distanceModel=o.distanceModel;}
 ['refDistance','maxDistance','rolloffFactor','coneInnerAngle','coneOuterAngle','coneOuterGain'].forEach(function(k){
  if(o[k]!==undefined)me[k]=o[k];});},
 function(n){
  var g=getters(n,['positionX','positionY','positionZ','orientationX','orientationY','orientationZ']);
  function num(key,what,check){
   return {get:function(){return self(this,n)[key];},
    set:function(v){var s=self(this,n),x=setFinite(v,n,what);
     if(check)check(x,what);
     s[key]=x;if(s.id)nSet(s.c.id,s.id,{ref:9,max:10,roll:11,ci:12,co:13,cg:14}[key],x);},
    enumerable:true,configurable:true};}
  function ge0(x,what){if(x<0)throw new RangeError("Failed to set the '"+what+"' property on 'PannerNode': The "+
   what+" provided ("+x+") is less than the minimum bound (0).");}
  Object.defineProperties(g,{
   refDistance:num('ref','refDistance',ge0),
   maxDistance:num('max','maxDistance',function(x){if(x<=0)throw new RangeError(
    "Failed to set the 'maxDistance' property on 'PannerNode': The maxDistance provided ("+x+") is less than or equal to the minimum bound (0).");}),
   rolloffFactor:num('roll','rolloffFactor',ge0),
   coneInnerAngle:num('ci','coneInnerAngle'),coneOuterAngle:num('co','coneOuterAngle'),
   coneOuterGain:num('cg','coneOuterGain',function(x){if(x<0||x>1)throw ex('InvalidStateError',
    "Failed to set the 'coneOuterGain' property on 'PannerNode': The coneOuterGain provided ("+x+") is outside the range [0, 1].");})});
  members(g,{
   get panningModel(){return self(this,n).pm;},
   set panningModel(v){var s=self(this,n),m=String(v);if(MODELS.indexOf(m)<0)return;
    s.pm=m;if(s.id)nSet(s.c.id,s.id,7,MODELS.indexOf(m));},
   get distanceModel(){return self(this,n).dm;},
   set distanceModel(v){var s=self(this,n),m=String(v);if(DISTS.indexOf(m)<0)return;
    s.dm=m;if(s.id)nSet(s.c.id,s.id,8,DISTS.indexOf(m));},
   setPosition:function(x,y,z){var s=self(this,n);
    s.params.positionX.value=x;s.params.positionY.value=y;s.params.positionZ.value=z;},
   setOrientation:function(x,y,z){var s=self(this,n);
    s.params.orientationX.value=x;s.params.orientationY.value=y;s.params.orientationZ.value=z;}});
  return g;});

function ChannelSplitterNode(context,options){
 var o=dict(options,'ChannelSplitterNode');
 var k=o.numberOfOutputs===undefined?6:ulong(o.numberOfOutputs);
 if(k<1||k>32)throw ex('IndexSizeError',"Failed to construct 'ChannelSplitterNode': The number of outputs provided ("+k+") is outside the range [1, 32].");
 nodeInit(this,context,'ChannelSplitterNode',9,1,k,k,'explicit','discrete',
  {countFixed:k,modeFixed:'explicit',interpFixed:'discrete'});
 nodeOpts(this,o);}
ChannelSplitterNode.prototype=Object.create(AudioNode.prototype,{constructor:{value:ChannelSplitterNode,writable:true,configurable:true}});
function ChannelMergerNode(context,options){
 var o=dict(options,'ChannelMergerNode');
 var k=o.numberOfInputs===undefined?6:ulong(o.numberOfInputs);
 if(k<1||k>32)throw ex('IndexSizeError',"Failed to construct 'ChannelMergerNode': The number of inputs provided ("+k+") is outside the range [1, 32].");
 nodeInit(this,context,'ChannelMergerNode',10,k,1,1,'explicit','speakers',
  {countFixed:1,modeFixed:'explicit'});
 nodeOpts(this,o);}
ChannelMergerNode.prototype=Object.create(AudioNode.prototype,{constructor:{value:ChannelMergerNode,writable:true,configurable:true}});

var AnalyserNode=plain('AnalyserNode',11,function(s,o){
 s.fft=2048;s.minDb=-100;s.maxDb=-30;s.smooth=0.8;
 if(o.fftSize!==undefined)this.fftSize=o.fftSize;
 var mn=o.minDecibels===undefined?-100:finite(o.minDecibels,'AnalyserNode','minDecibels');
 var mx=o.maxDecibels===undefined?-30:finite(o.maxDecibels,'AnalyserNode','maxDecibels');
 if(mn>=mx)throw ex('IndexSizeError',"Failed to construct 'AnalyserNode': minDecibels ("+mn+") must be less than maxDecibels ("+mx+").");
 s.minDb=mn;s.maxDb=mx;
 if(s.id){nSet(s.c.id,s.id,16,mn);nSet(s.c.id,s.id,17,mx);nSet(s.c.id,s.id,18,0.8);}
 if(o.smoothingTimeConstant!==undefined)this.smoothingTimeConstant=o.smoothingTimeConstant;},
 function(n){
  function read(what,isF){
   return function(array){var s=self(this,n);
    if(arguments.length<1)throw fail(n,['getFloatTimeDomainData','getFloatFrequencyData','getByteTimeDomainData','getByteFrequencyData'][what],'1 argument required, but only 0 present.');
    if(isF?!isF32(array):!isU8(array))throw fail(n,['getFloatTimeDomainData','getFloatFrequencyData','getByteTimeDomainData','getByteFrequencyData'][what],
     "parameter 1 is not of type '"+(isF?'Float32Array':'Uint8Array')+"'.");
    if(s.id&&s.c.id)nRead(s.c.id,s.id,what,array);
    else array.fill(what&1?(isF?-Infinity:0):(isF?0:128),0,Math.min(array.length,what&1?s.fft/2:s.fft));};}
  return {
   get fftSize(){return self(this,n).fft;},
   set fftSize(v){var s=self(this,n),k=ulong(v);
    if(k<32||k>32768||(k&(k-1)))throw ex('IndexSizeError',"Failed to set the 'fftSize' property on 'AnalyserNode': The value provided ("+
     k+") is not a power of two"+(k<32||k>32768?' in the range [32, 32768]':'')+".");
    s.fft=k;if(s.id)nSet(s.c.id,s.id,15,k);},
   get frequencyBinCount(){return self(this,n).fft/2;},
   get minDecibels(){return self(this,n).minDb;},
   set minDecibels(v){var s=self(this,n),x=setFinite(v,n,'minDecibels');
    if(x>=s.maxDb)throw ex('IndexSizeError',"Failed to set the 'minDecibels' property on 'AnalyserNode': The minDecibels provided ("+
     x+") is greater than or equal to the maximum bound ("+s.maxDb+").");
    s.minDb=x;if(s.id)nSet(s.c.id,s.id,16,x);},
   get maxDecibels(){return self(this,n).maxDb;},
   set maxDecibels(v){var s=self(this,n),x=setFinite(v,n,'maxDecibels');
    if(x<=s.minDb)throw ex('IndexSizeError',"Failed to set the 'maxDecibels' property on 'AnalyserNode': The maxDecibels provided ("+
     x+") is less than or equal to the minimum bound ("+s.minDb+").");
    s.maxDb=x;if(s.id)nSet(s.c.id,s.id,17,x);},
   get smoothingTimeConstant(){return self(this,n).smooth;},
   set smoothingTimeConstant(v){var s=self(this,n),x=setFinite(v,n,'smoothingTimeConstant');
    if(x<0||x>1)throw ex('IndexSizeError',"Failed to set the 'smoothingTimeConstant' property on 'AnalyserNode': The smoothing value provided ("+
     x+") is outside the range [0, 1].");
    s.smooth=x;if(s.id)nSet(s.c.id,s.id,18,x);},
   getFloatFrequencyData:read(1,true),getByteFrequencyData:read(3,false),
   getFloatTimeDomainData:read(0,true),getByteTimeDomainData:read(2,false)};});

var OVERSAMPLE=['none','2x','4x'];
var WaveShaperNode=plain('WaveShaperNode',12,function(s,o){
 s.curve=null;s.os='none';
 if(o.curve!==undefined&&o.curve!==null)this.curve=Float32Array.from(o.curve);
 if(o.oversample!==undefined)s.os=enumIn(o.oversample,OVERSAMPLE,'OverSampleType');},
 function(n){return {
  get curve(){return self(this,n).curve;},
  set curve(v){var s=self(this,n);
   if(v!==null&&!isF32(v))throw new TypeError("Failed to set the 'curve' property on 'WaveShaperNode': The provided value is not of type 'Float32Array'.");
   if(v!==null&&v.length<2)throw ex('InvalidAccessError',"Failed to set the 'curve' property on 'WaveShaperNode': The curve length provided ("+
    v.length+") is less than the minimum bound (2).");
   s.curve=v===null?null:v.slice();
   if(s.id)nData(s.c.id,s.id,1,v===null?[]:[s.curve],v===null?0:v.length,0);},
  get oversample(){return self(this,n).os;},
  set oversample(v){var s=self(this,n),m=String(v);if(OVERSAMPLE.indexOf(m)>=0)s.os=m;}};});

var DynamicsCompressorNode=plain('DynamicsCompressorNode',13,function(s,o){
 s.mode='clamped-max';s.lim={countMax:2,noMax:true};sync(s);
 var me=this;
 [['threshold',-24,-100,0],['knee',30,0,40],['ratio',12,1,20],['attack',0.003,0,1],['release',0.25,0,1]].forEach(function(r,i){
  s.params[r[0]]=mkParam(me,s.id,i,r[1],r[2],r[3],'k-rate',true);
  optParam(s.params[r[0]],o[r[0]],r[0],'DynamicsCompressorNode');});},
 function(n){var g=getters(n,['threshold','knee','ratio','attack','release']);
  members(g,{get reduction(){var s=self(this,n);
   return s.id&&s.c.id?Math.fround(nRead(s.c.id,s.id,4)):0;}});
  return g;});

var ConvolverNode=plain('ConvolverNode',15,function(s,o){
 s.mode='clamped-max';s.lim={countMax:2,noMax:true};sync(s);
 s.buffer=null;s.norm=!o.disableNormalization;
 if(o.buffer!==undefined&&o.buffer!==null)this.buffer=o.buffer;},
 function(n){return {
  get buffer(){return self(this,n).buffer;},
  set buffer(v){var s=self(this,n);
   var b=v===null?null:S.get(v);
   if(v!==null&&(!b||!b.is.AudioBuffer))throw new TypeError("Failed to set the 'buffer' property on 'ConvolverNode': The provided value is not of type 'AudioBuffer'.");
   if(b&&[1,2,4].indexOf(b.ch.length)<0)throw ex('NotSupportedError',"Failed to set the 'buffer' property on 'ConvolverNode': The buffer must have 1, 2, or 4 channels, not "+b.ch.length);
   if(b&&b.rate!==s.c.rate)throw ex('NotSupportedError',"Failed to set the 'buffer' property on 'ConvolverNode': The buffer sample rate "+
    b.rate+" does not match the context rate "+s.c.rate);
   s.buffer=v;
   if(s.id){nSet(s.c.id,s.id,19,s.norm?1:0);
    nData(s.c.id,s.id,3,b?b.ch.map(function(a){return a.slice();}):[],b?b.len:0,b?b.rate:0);}},
  get normalize(){return self(this,n).norm;},
  set normalize(v){self(this,n).norm=!!v;}};});

/* ---- ScriptProcessorNode ---- */
var ScriptProcessorNode=iface('ScriptProcessorNode',AudioNode.prototype);
function mkScript(context,size,inCh,outCh){
 var o=Object.create(ScriptProcessorNode.prototype);
 var s=nodeInit(o,context,'ScriptProcessorNode',16,1,1,inCh||1,'explicit','speakers',
  {countFixed:inCh||1,countErr:'NotSupportedError',modeFixed:'explicit',modeErr:'NotSupportedError'});
 s.size=size;s.inCh=inCh;s.outCh=outCh;
 if(s.id){nSet(s.c.id,s.id,20,outCh||1);s.c.scripts.add(o);}
 return o;}
members(ScriptProcessorNode.prototype,{
 get bufferSize(){return self(this,'ScriptProcessorNode').size;}});
defH(ScriptProcessorNode.prototype,['audioprocess']);
function AudioProcessingEvent(type,init){
 if(arguments.length<2)throw new TypeError("Failed to construct 'AudioProcessingEvent': 2 arguments required, but only "+arguments.length+" present.");
 if(init===null||typeof init!=='object')throw new TypeError("Failed to construct 'AudioProcessingEvent': The provided value is not of type 'AudioProcessingEventInit'.");
 ['playbackTime','inputBuffer','outputBuffer'].forEach(function(k){
  if(init[k]===undefined)throw new TypeError("Failed to construct 'AudioProcessingEvent': Failed to read the '"+k+
   "' property from 'AudioProcessingEventInit': Required member is undefined.");});
 var e=Reflect.construct(EV,[type,init],new.target||AudioProcessingEvent);
 S.set(e,{is:{AudioProcessingEvent:1},pt:finite(init.playbackTime,'AudioProcessingEvent','playbackTime'),
  ib:init.inputBuffer,ob:init.outputBuffer});
 return e;}
AudioProcessingEvent.prototype=Object.create(EV.prototype,{constructor:{value:AudioProcessingEvent,writable:true,configurable:true}});
members(AudioProcessingEvent.prototype,{
 get playbackTime(){return self(this,'AudioProcessingEvent').pt;},
 get inputBuffer(){return self(this,'AudioProcessingEvent').ib;},
 get outputBuffer(){return self(this,'AudioProcessingEvent').ob;}});
function runScripts(c){
 c.scripts.forEach(function(node){
  var s=S.get(node),k;
  for(k=0;k<4;k++){
   var ins=[],outs=[],i;
   for(i=0;i<Math.max(1,s.inCh);i++)ins.push(new Float32Array(s.size));
   if(!nScript(c.id,s.id,1,ins))break;
   for(i=0;i<Math.max(1,s.outCh);i++)outs.push(new Float32Array(s.size));
   var e=new AudioProcessingEvent('audioprocess',{playbackTime:c.time,
    inputBuffer:bufferFrom(s.inCh?ins:[],s.size,c.rate),outputBuffer:bufferFrom(outs,s.size,c.rate)});
   ua(e);
   try{node.dispatchEvent(e);}catch(x){}
   nScript(c.id,s.id,2,outs);}});}

/* ---- MediaElementAudioSourceNode ---- */
function MediaElementAudioSourceNode(context,options){
 if(arguments.length<2)throw new TypeError("Failed to construct 'MediaElementAudioSourceNode': 2 arguments required, but only "+arguments.length+" present.");
 var c=S.get(context);
 if(!c||!c.is.AudioContext)throw new TypeError("Failed to construct 'MediaElementAudioSourceNode': parameter 1 is not of type 'AudioContext'.");
 var o=dict(options,'MediaElementAudioSourceNode'),el=o.mediaElement;
 if(!(el instanceof REAL.HTMLMediaElement))throw new TypeError("Failed to construct 'MediaElementAudioSourceNode': Failed to read the 'mediaElement' property from 'MediaElementAudioSourceOptions': Required member is undefined.");
 if(MEDIA_SRC.has(el))throw ex('InvalidStateError',"Failed to construct 'MediaElementAudioSourceNode': HTMLMediaElement already connected previously to a different MediaElementSourceNode.");
 var s=nodeInit(this,context,'MediaElementAudioSourceNode',17,0,1,2,'max','speakers');
 s.el=el;MEDIA_SRC.set(el,this);
 if(s.id&&typeof NV.__vitaMediaRoute==='function')
  NV.__vitaMediaRoute(el,function(mid){if(s.c.id)nMedia(s.c.id,s.id,mid);});}
MediaElementAudioSourceNode.prototype=Object.create(AudioNode.prototype,{constructor:{value:MediaElementAudioSourceNode,writable:true,configurable:true}});
members(MediaElementAudioSourceNode.prototype,{
 get mediaElement(){return self(this,'MediaElementAudioSourceNode').el;}});

/* ---- the destination and the listener ---- */
var AudioDestinationNode=iface('AudioDestinationNode',AudioNode.prototype);
members(AudioDestinationNode.prototype,{
 get maxChannelCount(){return self(this,'AudioDestinationNode').maxCh;}});
var AudioListener=iface('AudioListener',Object.prototype);
var LISTENER=['positionX','positionY','positionZ','forwardX','forwardY','forwardZ','upX','upY','upZ'];
(function(){
 var g={};
 LISTENER.forEach(function(p){Object.defineProperty(g,p,{get:function(){return self(this,'AudioListener').params[p];},
  enumerable:true,configurable:true});});
 members(AudioListener.prototype,g);
 members(AudioListener.prototype,{
  setPosition:function(x,y,z){var s=self(this,'AudioListener');
   s.params.positionX.value=x;s.params.positionY.value=y;s.params.positionZ.value=z;},
  setOrientation:function(x,y,z,xUp,yUp,zUp){var s=self(this,'AudioListener');
   s.params.forwardX.value=x;s.params.forwardY.value=y;s.params.forwardZ.value=z;
   s.params.upX.value=xUp;s.params.upY.value=yUp;s.params.upZ.value=zUp;}});})();

/* ---- the contexts ---- */
var BaseAudioContext=iface('BaseAudioContext',ET);
function ctxInit(o,rate,offline,chans,len){
 var c={is:{BaseAudioContext:1},rate:Math.fround(rate),offline:offline,state:'suspended',time:0,
  sched:new Map(),scripts:new Set(),pending:[],registry:new Map(),wkNodes:new Map()};
 c.is[offline?'OfflineAudioContext':'AudioContext']=1;
 c.id=nNew(rate,offline,chans,len)||0;
 S.set(o,c);
 if(c.id)CTX.set(c.id,c);
 c.self=o;
 var d=Object.create(AudioDestinationNode.prototype);
 var ds=nodeInit(d,o,'AudioDestinationNode',-1,1,0,chans,'explicit','speakers',
  offline?{countFixed:chans,modeFixed:'explicit'}:{countMax:2,countMaxErr:'IndexSizeError'});
 /* the graph made the destination itself, as node 1 */
 ds.id=c.id?1:0;ds.maxCh=offline?chans:2;ds.nOut=0;
 c.dest=d;
 var l=Object.create(AudioListener.prototype),ls={is:{AudioListener:1},c:c,params:{}};
 S.set(l,ls);
 LISTENER.forEach(function(p,i){
  ls.params[p]=mkParamOn(l,c,-1,i,i===5?-1:(i===7?1:0),-FLT_MAX,FLT_MAX,'a-rate');});
 c.listener=l;
 return c;}
function mkParamOn(owner,c,nid,idx,def,min,max,rate){
 var p=Object.create(AudioParam.prototype);
 def=Math.fround(def);min=Math.fround(min);max=Math.fround(max);
 S.set(p,{is:{AudioParam:1},node:owner,c:c,nid:nid,idx:idx,def:def,min:min,max:max,rate:rate,fixed:false,ev:[]});
 if(c.id)nParam(c.id,nid,idx,def,min,max,rate==='a-rate');
 return p;}
function setState(c,st){
 if(c.state===st)return;
 c.state=st;fire(c.self,'statechange');}
function bctx(t){return self(t,'BaseAudioContext');}
function make(F,ctx,args){return Reflect.construct(F,[ctx].concat(args||[]));}
members(BaseAudioContext.prototype,{
 get destination(){return bctx(this).dest;},
 get sampleRate(){return bctx(this).rate;},
 get currentTime(){var c=bctx(this);return now(c);},
 get listener(){return bctx(this).listener;},
 get state(){return bctx(this).state;},
 createBuffer:function(numberOfChannels,length,sampleRate){
  bctx(this);
  if(arguments.length<3)throw fail('BaseAudioContext','createBuffer','3 arguments required, but only '+arguments.length+' present.');
  return bufferInit(Object.create(AudioBuffer.prototype),ulong(numberOfChannels),ulong(length),
   finite(sampleRate,'BaseAudioContext','createBuffer'),'BaseAudioContext','execute \'createBuffer\' on');},
 decodeAudioData:function(audioData,successCallback,errorCallback){
  var c=bctx(this);
  if(!(audioData instanceof ArrayBuffer))
   return Promise.reject(fail('BaseAudioContext','decodeAudioData',"parameter 1 is not of type 'ArrayBuffer'."));
  if(audioData.detached)
   return Promise.reject(ex('DataCloneError',"Failed to execute 'decodeAudioData' on 'BaseAudioContext': Cannot decode detached ArrayBuffer"));
  var data;
  try{data=typeof audioData.transfer==='function'?audioData.transfer():audioData.slice(0);}
  catch(e){data=audioData.slice(0);}
  return new Promise(function(resolve,reject){
   var job={resolve:resolve,reject:reject,ok:successCallback,err:errorCallback,rate:c.rate};
   var id=nDecode(data,c.rate);
   if(!id){task(function(){decoded(job,null);});return;}
   DECODES.set(id,job);});},
 createBufferSource:function(){return make(AudioBufferSourceNode,this);},
 createConstantSource:function(){return make(ConstantSourceNode,this);},
 createGain:function(){return make(GainNode,this);},
 createDelay:function(maxDelayTime){
  return make(DelayNode,this,[maxDelayTime===undefined?{}:{maxDelayTime:maxDelayTime}]);},
 createBiquadFilter:function(){return make(BiquadFilterNode,this);},
 createIIRFilter:function(feedforward,feedback){
  bctx(this);
  if(arguments.length<2)throw fail('BaseAudioContext','createIIRFilter','2 arguments required, but only '+arguments.length+' present.');
  var o=Object.create(IIRFilterNode.prototype);iirInit(o,this,feedforward,feedback,'create');return o;},
 createWaveShaper:function(){return make(WaveShaperNode,this);},
 createPanner:function(){return make(PannerNode,this);},
 createStereoPanner:function(){return make(StereoPannerNode,this);},
 createDynamicsCompressor:function(){return make(DynamicsCompressorNode,this);},
 createAnalyser:function(){return make(AnalyserNode,this);},
 createScriptProcessor:function(bufferSize,numberOfInputChannels,numberOfOutputChannels){
  bctx(this);
  var size=bufferSize===undefined?0:ulong(bufferSize);
  var ic=numberOfInputChannels===undefined?2:ulong(numberOfInputChannels);
  var oc=numberOfOutputChannels===undefined?2:ulong(numberOfOutputChannels);
  if(size===0)size=1024;
  if([256,512,1024,2048,4096,8192,16384].indexOf(size)<0)throw ex('IndexSizeError',
   "Failed to execute 'createScriptProcessor' on 'BaseAudioContext': buffer size ("+size+") must be 0 or a power of two between 256 and 16384.");
  if(ic===0&&oc===0)throw ex('IndexSizeError',"Failed to execute 'createScriptProcessor' on 'BaseAudioContext': number of input channels and output channels cannot both be zero.");
  if(ic>32)throw ex('IndexSizeError',"Failed to execute 'createScriptProcessor' on 'BaseAudioContext': number of input channels ("+ic+") exceeds maximum (32).");
  if(oc>32)throw ex('IndexSizeError',"Failed to execute 'createScriptProcessor' on 'BaseAudioContext': number of output channels ("+oc+") exceeds maximum (32).");
  return mkScript(this,size,ic,oc);},
 createChannelSplitter:function(numberOfOutputs){
  return make(ChannelSplitterNode,this,[numberOfOutputs===undefined?{}:{numberOfOutputs:numberOfOutputs}]);},
 createChannelMerger:function(numberOfInputs){
  return make(ChannelMergerNode,this,[numberOfInputs===undefined?{}:{numberOfInputs:numberOfInputs}]);},
 createConvolver:function(){return make(ConvolverNode,this);},
 createOscillator:function(){return make(OscillatorNode,this);},
 createPeriodicWave:function(real,imag,constraints){
  bctx(this);
  if(arguments.length<2)throw fail('BaseAudioContext','createPeriodicWave','2 arguments required, but only '+arguments.length+' present.');
  var r=Float32Array.from(real),i=Float32Array.from(imag);
  if(r.length!==i.length)throw ex('IndexSizeError',"Failed to execute 'createPeriodicWave' on 'BaseAudioContext': length of real array ("+
   r.length+") and length of imaginary array ("+i.length+") must match.");
  return make(PeriodicWave,this,[{real:r,imag:i,disableNormalization:!!(constraints&&constraints.disableNormalization)}]);}});
defH(BaseAudioContext.prototype,['statechange']);

function decoded(job,chans,why){
 var buf=null,err=null;
 if(chans&&chans.length){
  var arrays=chans.map(function(ab){return new Float32Array(ab);});
  buf=bufferFrom(arrays,arrays[0].length,job.rate);}
 else err=ex('EncodingError','Unable to decode audio data');
 if(buf){if(typeof job.ok==='function')try{job.ok.call(null,buf);}catch(e){}
  job.resolve(buf);}
 else{if(typeof job.err==='function')try{job.err.call(null,err);}catch(e){}
  job.reject(err);}}
Object.defineProperty(NV,'__vitaWaDecoded',{configurable:true,value:function(id,chans,why){
 var job=DECODES.get(id);
 if(!job)return;
 DECODES.delete(id);
 decoded(job,chans,why);}});

function endedOf(c,list){
 list.forEach(function(id){
  var node=c.sched.get(id);
  c.sched.delete(id);
  if(node)try{node.dispatchEvent(ua(new EV('ended')));}catch(e){}});}
Object.defineProperty(NV,'__vitaWaTick',{configurable:true,value:function(id,ended,time){
 var c=CTX.get(id);
 if(!c)return;
 c.time=time;
 if(ended.length)endedOf(c,ended);
 if(c.scripts.size&&c.state==='running')runScripts(c);}});

var LATENCY=['balanced','interactive','playback'];
function AudioContext(options){
 var o=dict(options,'AudioContext'),rate=48000;
 if(o.latencyHint!==undefined&&typeof o.latencyHint!=='number')enumIn(o.latencyHint,LATENCY,'AudioContextLatencyCategory');
 if(o.sampleRate!==undefined){
  rate=finite(o.sampleRate,'AudioContext','sampleRate');
  if(!(rate>=3000&&rate<=768000))throw ex('NotSupportedError',"Failed to construct 'AudioContext': The sample rate provided ("+
   rate+") is outside the range [3000, 768000].");}
 var c=ctxInit(this,rate,false,2,0);
 c.sink='';
 /* running at once only after the user has activated the page */
 if(c.id&&nActive(true)){nRun(c.id,true);c.state='running';fire(this,'statechange');}}
AudioContext.prototype=Object.create(BaseAudioContext.prototype,{constructor:{value:AudioContext,writable:true,configurable:true}});
function actx(t){return self(t,'AudioContext');}
members(AudioContext.prototype,{
 get baseLatency(){var c=actx(this);return 256/c.rate;},
 get outputLatency(){var c=actx(this);return c.id&&c.state!=='closed'?nTime(c.id,1):0;},
 get sinkId(){return actx(this).sink;},
 getOutputTimestamp:function(){var c=actx(this);
  return {contextTime:now(c),performanceTime:W.performance?W.performance.now():0};},
 resume:function(){
  var c=actx(this),me=this;
  return new Promise(function(resolve,reject){
   if(c.state==='closed'){reject(ex('InvalidStateError',"Failed to execute 'resume' on 'AudioContext': Cannot resume a closed AudioContext."));return;}
   c.pending.push({resolve:resolve,reject:reject});
   if(!nActive(true))return;
   if(c.id)nRun(c.id,true);
   var p=c.pending;c.pending=[];
   task(function(){setStateNow(c,'running');p.forEach(function(x){x.resolve();});});});},
 suspend:function(){
  var c=actx(this);
  return new Promise(function(resolve,reject){
   if(c.state==='closed'){reject(ex('InvalidStateError',"Failed to execute 'suspend' on 'AudioContext': Cannot suspend a closed AudioContext."));return;}
   if(c.id)nRun(c.id,false);
   task(function(){setStateNow(c,'suspended');resolve();});});},
 close:function(){
  var c=actx(this);
  return new Promise(function(resolve,reject){
   if(c.state==='closed'||c.closing){reject(ex('InvalidStateError',"Failed to execute 'close' on 'AudioContext': Cannot close a closed AudioContext."));return;}
   c.closing=true;
   c.time=now(c);
   if(c.id){nClose(c.id);CTX.delete(c.id);c.id=0;}
   var p=c.pending;c.pending=[];
   task(function(){setStateNow(c,'closed');
    p.forEach(function(x){x.reject(ex('InvalidStateError','The AudioContext was closed.'));});
    resolve();});});},
 setSinkId:function(sinkId){
  var c=actx(this);
  if(arguments.length<1)return Promise.reject(fail('AudioContext','setSinkId','1 argument required, but only 0 present.'));
  var id=typeof sinkId==='object'&&sinkId!==null?'none':String(sinkId);
  if(id!==''&&id!=='default')return Promise.reject(ex('NotFoundError',"Failed to execute 'setSinkId' on 'AudioContext': Invalid sinkId: '"+id+"'"));
  return Promise.resolve();},
 createMediaElementSource:function(mediaElement){
  actx(this);
  if(arguments.length<1)throw fail('AudioContext','createMediaElementSource','1 argument required, but only 0 present.');
  if(!(mediaElement instanceof REAL.HTMLMediaElement))throw fail('AudioContext','createMediaElementSource',"parameter 1 is not of type 'HTMLMediaElement'.");
  return Reflect.construct(MediaElementAudioSourceNode,[this,{mediaElement:mediaElement}]);}});
function setStateNow(c,st){
 if(c.state===st)return;
 c.state=st;
 try{c.self.dispatchEvent(ua(new EV('statechange')));}catch(e){}}
defH(AudioContext.prototype,['sinkchange','error']);

function OfflineAudioContext(a,b,c3){
 var n,len,rate;
 if(arguments.length===1&&a!==null&&typeof a==='object'){
  if(a.length===undefined)throw new TypeError("Failed to construct 'OfflineAudioContext': Failed to read the 'length' property from 'OfflineAudioContextOptions': Required member is undefined.");
  if(a.sampleRate===undefined)throw new TypeError("Failed to construct 'OfflineAudioContext': Failed to read the 'sampleRate' property from 'OfflineAudioContextOptions': Required member is undefined.");
  n=a.numberOfChannels===undefined?1:ulong(a.numberOfChannels);len=ulong(a.length);
  rate=finite(a.sampleRate,'OfflineAudioContext','sampleRate');}
 else{
  if(arguments.length<3)throw new TypeError("Failed to construct 'OfflineAudioContext': 3 arguments required, but only "+arguments.length+" present.");
  n=ulong(a);len=ulong(b);rate=finite(c3,'OfflineAudioContext','sampleRate');}
 if(n<1||n>32)throw ex('NotSupportedError',"Failed to construct 'OfflineAudioContext': The number of channels provided ("+n+") is outside the range [1, 32].");
 if(len<1)throw ex('NotSupportedError',"Failed to construct 'OfflineAudioContext': The number of frames provided ("+len+") is less than the minimum bound (1).");
 if(!(rate>=3000&&rate<=768000))throw ex('NotSupportedError',"Failed to construct 'OfflineAudioContext': The sampleRate provided ("+rate+") is outside the range [3000, 768000].");
 var c=ctxInit(this,rate,true,n,len);
 c.len=len;c.chans=n;c.started=false;c.at=0;c.suspends=new Map();}
OfflineAudioContext.prototype=Object.create(BaseAudioContext.prototype,{constructor:{value:OfflineAudioContext,writable:true,configurable:true}});
function octx(t){return self(t,'OfflineAudioContext');}
/* rendered a slice at a time from tasks, stopping where a suspend()
   asked, then the buffer, statechange, the promise and complete */
function renderStep(c){
 if(c.state!=='running')return;
 var end=c.len,stop=-1;
 c.suspends.forEach(function(v,f){if(f>=c.at&&f<end){end=f;stop=f;}});
 end=Math.min(end,c.at+16384);
 if(end>c.at&&c.id){
  var parts=c.out.map(function(a){return a.subarray(c.at,end);});
  nRender(c.id,parts);
  c.at=end;
  var ended=nOp(c.id,7);
  if(ended&&ended.length)endedOf(c,ended);}
 else c.at=end;
 if(stop>=0&&c.at===stop){
  var r=c.suspends.get(stop);c.suspends.delete(stop);
  setStateNow(c,'suspended');r.resolve();return;}
 if(c.at>=c.len){
  var buf=bufferFrom(c.out,c.len,c.rate),sent=c.worklet&&c.id?nOp(c.id,8):null;
  c.time=c.len/c.rate;
  if(c.id){nClose(c.id);CTX.delete(c.id);c.id=0;}
  /* what its processors sent before it closed still arrives */
  if(sent&&sent.length)task(function(){
   sent.forEach(function(m){wkMessage(c,m[0],m[1],m[2]);});});
  setStateNow(c,'closed');
  c.done.resolve(buf);
  var ev=new OfflineAudioCompletionEvent('complete',{renderedBuffer:buf});
  ua(ev);
  try{c.self.dispatchEvent(ev);}catch(e){}
  return;}
 task(function(){renderStep(c);});}
members(OfflineAudioContext.prototype,{
 get length(){return octx(this).len;},
 startRendering:function(){
  var c=octx(this);
  if(c.started)return Promise.reject(ex('InvalidStateError',"Failed to execute 'startRendering' on 'OfflineAudioContext': cannot call startRendering more than once"));
  c.started=true;
  return new Promise(function(resolve,reject){
   c.done={resolve:resolve,reject:reject};
   try{c.out=[];for(var i=0;i<c.chans;i++)c.out.push(new Float32Array(c.len));}
   catch(e){reject(ex('NotSupportedError','The rendered buffer could not be made.'));return;}
   task(function(){setStateNow(c,'running');renderStep(c);});});},
 resume:function(){
  var c=octx(this);
  return new Promise(function(resolve,reject){
   if(c.state==='closed'){reject(ex('InvalidStateError',"Failed to execute 'resume' on 'OfflineAudioContext': cannot resume a closed offline context"));return;}
   if(!c.started){reject(ex('InvalidStateError',"Failed to execute 'resume' on 'OfflineAudioContext': cannot resume an offline context that has not started"));return;}
   task(function(){if(c.state==='suspended'){setStateNow(c,'running');renderStep(c);}resolve();});});},
 suspend:function(suspendTime){
  var c=octx(this);
  if(arguments.length<1)return Promise.reject(fail('OfflineAudioContext','suspend','1 argument required, but only 0 present.'));
  var t=+suspendTime;
  if(!isFinite(t))return Promise.reject(fail('OfflineAudioContext','suspend','The provided double value is non-finite.'));
  var f=Math.floor(t*c.rate/128)*128;
  if(t<0)return Promise.reject(ex('InvalidStateError',"Failed to execute 'suspend' on 'OfflineAudioContext': negative suspend time ("+t+") is not allowed"));
  if(f<c.at||(c.started&&f<=c.at&&c.state!=='suspended'))return Promise.reject(ex('InvalidStateError',
   "Failed to execute 'suspend' on 'OfflineAudioContext': cannot schedule a suspend at frame "+f+" ("+t+" seconds) because the current frame is "+c.at+" ("+(c.at/c.rate)+" seconds)"));
  if(f>=c.len)return Promise.reject(ex('InvalidStateError',"Failed to execute 'suspend' on 'OfflineAudioContext': cannot schedule a suspend at "+t+
   " seconds because it is greater than or equal to the total render duration of "+c.len+" frames ("+(c.len/c.rate)+" seconds)"));
  if(c.suspends.has(f))return Promise.reject(ex('InvalidStateError',"Failed to execute 'suspend' on 'OfflineAudioContext': cannot schedule more than one suspend at frame "+f+" ("+t+" seconds)"));
  return new Promise(function(resolve,reject){c.suspends.set(f,{resolve:resolve,reject:reject});});}});
defH(OfflineAudioContext.prototype,['complete']);

function OfflineAudioCompletionEvent(type,init){
 if(arguments.length<2)throw new TypeError("Failed to construct 'OfflineAudioCompletionEvent': 2 arguments required, but only "+arguments.length+" present.");
 if(init===null||typeof init!=='object'||init.renderedBuffer===undefined)
  throw new TypeError("Failed to construct 'OfflineAudioCompletionEvent': Failed to read the 'renderedBuffer' property from 'OfflineAudioCompletionEventInit': Required member is undefined.");
 var b=S.get(init.renderedBuffer);
 if(!b||!b.is.AudioBuffer)throw new TypeError("Failed to construct 'OfflineAudioCompletionEvent': Failed to read the 'renderedBuffer' property from 'OfflineAudioCompletionEventInit': Failed to convert value to 'AudioBuffer'.");
 var e=Reflect.construct(EV,[type,init],new.target||OfflineAudioCompletionEvent);
 S.set(e,{is:{OfflineAudioCompletionEvent:1},rb:init.renderedBuffer});
 return e;}
OfflineAudioCompletionEvent.prototype=Object.create(EV.prototype,{constructor:{value:OfflineAudioCompletionEvent,writable:true,configurable:true}});
members(OfflineAudioCompletionEvent.prototype,{
 get renderedBuffer(){return self(this,'OfflineAudioCompletionEvent').rb;}});

/* ---- AudioWorklet ----
   The scope is a runtime of its own (worklet.c): addModule fetches the
   module and what it imports here, hands their text over and has the
   scope evaluate it; what it registered comes back with the parameter
   descriptors, which an AudioWorkletNode's parameters are made from. */
var Worklet=iface('Worklet',Object.prototype);
var AudioWorklet=iface('AudioWorklet',Worklet.prototype);
function workletOf(c){
 if(!c.worklet){
  var w=Object.create(AudioWorklet.prototype);
  S.set(w,{is:{Worklet:1,AudioWorklet:1},c:c,chain:Promise.resolve()});
  c.worklet=w;}
 return c.worklet;}
members(BaseAudioContext.prototype,{
 get audioWorklet(){return workletOf(bctx(this));}});
function moduleText(u){
 var local=typeof NV.__vitaLocalModule==='function'?NV.__vitaLocalModule(u):null;
 if(local!==null&&local!==undefined)return Promise.resolve(String(local));
 return W.fetch(u,{credentials:'same-origin'}).then(function(r){
  if(!r.ok)throw new TypeError('the module answered '+r.status);
  return r.text();});}
/* the specifiers a module imports statically, or names to import() */
var IMPORTS=/(?:^|[;}\n])\s*(?:import|export)\s*(?:[\w$*{}\s,]*?\bfrom\s*)?(['"])([^'"\n]+)\1|\bimport\s*\(\s*(['"])([^'"\n]+)\3\s*\)/g;
function specifiers(src){
 var out=[],m;
 IMPORTS.lastIndex=0;
 while((m=IMPORTS.exec(src)))out.push(m[2]||m[4]);
 return out;}
function relative(spec){return /^(\.{0,2}\/|[a-z][a-z0-9+.-]*:)/i.test(spec);}
function moduleGraph(root){
 var srcs=new Map(),links=[];
 function visit(u,isRoot){
  if(srcs.has(u))return Promise.resolve();
  srcs.set(u,null);
  return moduleText(u).then(function(t){
   srcs.set(u,t);
   return Promise.all(specifiers(t).filter(relative).map(function(sp){
    var to;
    try{to=new REAL.URL(sp,u).href;}catch(e){return null;}
    links.push([u,sp,to]);
    return visit(to,false).catch(function(){});}));},
   function(e){srcs.delete(u);if(isRoot)throw e;});}
 return visit(root,true).then(function(){
  var list=[];
  srcs.forEach(function(t,u){if(t!==null)list.push([u,t]);});
  return {srcs:list,links:links};});}
members(Worklet.prototype,{
 addModule:function(moduleURL,options){
  var w=self(this,'Worklet'),c=w.c,url;
  if(arguments.length<1)return Promise.reject(fail('Worklet','addModule','1 argument required, but only 0 present.'));
  try{url=new REAL.URL(String(moduleURL),document.baseURI).href;}
  catch(e){return Promise.reject(ex('SyntaxError',"Failed to execute 'addModule' on 'Worklet': '"+moduleURL+"' is not a valid URL."));}
  /* modules go in the order they were asked for */
  var p=w.chain.then(function(){return moduleGraph(url);}).then(function(g){
   if(!c.id)throw ex('InvalidStateError',"Failed to execute 'addModule' on 'Worklet': The context has been closed.");
   var r=nWkAdd(c.id,url,g.srcs,g.links);
   if(!r)throw ex('AbortError',"Unable to load a worklet's module.");
   try{JSON.parse(r[1]).forEach(function(e){c.registry.set(e[0],e[1]);});}catch(x){}
   if(r[0]!==null){
    var kind=r[0].charAt(0),msg=r[0].slice(1).split(' | ')[0].replace(/^\w*Error: /,'');
    try{console.error(r[0].slice(1));}catch(x){}
    /* as Chrome has them: a syntax error rejects with it, an import
       that would not load with a TypeError, and an error as the module
       ran is reported while the promise resolves */
    if(kind==='S')throw new SyntaxError(msg);
    if(kind==='T')throw new TypeError(msg);}},
   function(e){
    if(e instanceof REAL.DOMException)throw e;
    throw ex('AbortError',"Unable to load a worklet's module.");});
  w.chain=p.catch(function(){});
  return p;}});

/* AudioParamMap: maplike, read-only, in the descriptors' order */
var AudioParamMap=iface('AudioParamMap',Object.prototype);
function mkParamMap(map){
 var m=Object.create(AudioParamMap.prototype);
 S.set(m,{is:{AudioParamMap:1},map:map});
 return m;}
function pm(t){return self(t,'AudioParamMap').map;}
members(AudioParamMap.prototype,{
 get size(){return pm(this).size;},
 get:function(k){return pm(this).get(String(k));},
 has:function(k){return pm(this).has(String(k));},
 keys:function(){return pm(this).keys();},
 values:function(){return pm(this).values();},
 entries:function(){return pm(this).entries();},
 forEach:function(cb,thisArg){var me=this;
  if(typeof cb!=='function')throw fail('AudioParamMap','forEach',"The callback provided as parameter 1 is not a function.");
  pm(this).forEach(function(v,k){cb.call(thisArg,v,k,me);});}});
Object.defineProperty(AudioParamMap.prototype,Symbol.iterator,{value:AudioParamMap.prototype.entries,
 writable:true,configurable:true});

function AudioWorkletNode(context,name,options){
 if(arguments.length<2)throw new TypeError("Failed to construct 'AudioWorkletNode': 2 arguments required, but only "+arguments.length+" present.");
 var c=ctxOf(context,'AudioWorkletNode'),n=String(name),o=dict(options,'AudioWorkletNode');
 var nIn=o.numberOfInputs===undefined?1:ulong(o.numberOfInputs);
 var nOut=o.numberOfOutputs===undefined?1:ulong(o.numberOfOutputs);
 var where="Failed to construct 'AudioWorkletNode': ";
 if(nIn===0&&nOut===0)throw ex('NotSupportedError',where+'AudioWorkletNode cannot be created: Number of inputs and outputs cannot be both zero.');
 if(nIn>32||nOut>32)throw ex('NotSupportedError',where+'AudioWorkletNode cannot be created: The number of inputs or outputs is greater than 32.');
 var occ=null;
 if(o.outputChannelCount!==undefined){
  occ=Array.from(o.outputChannelCount,ulong);
  occ.forEach(function(k){if(k<1||k>32)throw ex('NotSupportedError',where+
   'AudioWorkletNode cannot be created: Invalid channel count requested: '+k);});
  if(occ.length!==nOut)throw ex('IndexSizeError',where+"AudioWorkletNode cannot be created: Length of specified 'outputChannelCount' ("+
   occ.length+") does not match the given number of outputs ("+nOut+").");}
 var desc=c.registry.get(n);
 if(!desc)throw ex('InvalidStateError',where+"AudioWorkletNode cannot be created: The node name '"+n+
  "' is not defined in AudioWorkletGlobalScope.");
 var pd=o.parameterData===undefined?{}:o.parameterData;
 if(pd===null||typeof pd!=='object')throw new TypeError(where+"Failed to read the 'parameterData' property from 'AudioWorkletNodeOptions': The provided value is not of type 'record<DOMString, double>'.");
 var popts={numberOfInputs:nIn,numberOfOutputs:nOut,parameterData:{},channelCount:2,
  channelCountMode:'max',channelInterpretation:'speakers'};
 Object.keys(pd).forEach(function(k){popts.parameterData[k]=finite(pd[k],'AudioWorkletNode','parameterData');});
 if(occ)popts.outputChannelCount=occ;
 if(o.processorOptions!==undefined){
  try{popts.processorOptions=W.structuredClone(o.processorOptions);}
  catch(e){throw ex('DataCloneError',where+(e&&e.message||'the processorOptions could not be cloned.'));}}
 var s=nodeInit(this,context,'AudioWorkletNode',18,nIn,nOut,2,'max','speakers');
 var outCh=occ||(nIn===1&&nOut===1?[0]:new Array(nOut).fill(1));
 var me=this,map=new Map();
 s.events=[];
 var err=s.id?nWkNode(c.id,s.id,n,popts,desc.map(function(d){return d.name;}),outCh):null;
 desc.forEach(function(d,i){
  var p=mkParam(me,s.id,i,d.defaultValue,d.minValue,d.maxValue,d.automationRate,false);
  if(Object.prototype.hasOwnProperty.call(popts.parameterData,d.name))p.value=popts.parameterData[d.name];
  map.set(d.name,p);});
 s.paramMap=mkParamMap(map);
 /* the node's end of the port: a page MessagePort whose messages go to
    the processor, cloned into the scope's runtime */
 var port=new REAL.MessageChannel().port1;
 Object.defineProperty(port,'postMessage',{configurable:true,writable:true,value:function(message){
  if(arguments.length<1)throw fail('MessagePort','postMessage','1 argument required, but only 0 present.');
  if(s.id&&c.id&&!nWkPost(c.id,s.id,message))
   throw ex('DataCloneError',"Failed to execute 'postMessage' on 'MessagePort': The object could not be cloned.");}});
 s.port=port;
 if(s.id)c.wkNodes.set(s.id,this);
 nodeOpts(this,o);
 if(err!==null&&err!==undefined)task(function(){processorError(me,err);});}
AudioWorkletNode.prototype=Object.create(AudioNode.prototype,{constructor:{value:AudioWorkletNode,writable:true,configurable:true}});
members(AudioWorkletNode.prototype,{
 get parameters(){return self(this,'AudioWorkletNode').paramMap;},
 get port(){return self(this,'AudioWorkletNode').port;}});
defH(AudioWorkletNode.prototype,['processorerror']);
function processorError(node,text){
 try{console.error(String(text));}catch(x){}
 var e=REAL.ErrorEvent?new REAL.ErrorEvent('processorerror',{message:String(text).split(' | ')[0]}):new EV('processorerror');
 ua(e);
 try{node.dispatchEvent(e);}catch(x){}}
Object.defineProperty(NV,'__vitaWkMessage',{configurable:true,value:function(id,port,kind,value){
 var c=CTX.get(id);
 if(c)wkMessage(c,port,kind,value);}});
function wkMessage(c,port,kind,value){
 var node=c.wkNodes.get(port);
 if(!node)return;
 if(kind===1){processorError(node,value);return;}
 var p=S.get(node).port;
 p._q.push({data:value,ports:[]});
 p._flush();}

/* ---- the interface objects, which interfaces.js shapes ---- */
var ALL={BaseAudioContext:BaseAudioContext,AudioContext:AudioContext,OfflineAudioContext:OfflineAudioContext,
 AudioNode:AudioNode,AudioScheduledSourceNode:AudioScheduledSourceNode,AudioDestinationNode:AudioDestinationNode,
 AudioParam:AudioParam,AudioListener:AudioListener,AudioBuffer:AudioBuffer,PeriodicWave:PeriodicWave,
 AudioBufferSourceNode:AudioBufferSourceNode,OscillatorNode:OscillatorNode,ConstantSourceNode:ConstantSourceNode,
 GainNode:GainNode,DelayNode:DelayNode,BiquadFilterNode:BiquadFilterNode,IIRFilterNode:IIRFilterNode,
 StereoPannerNode:StereoPannerNode,PannerNode:PannerNode,ChannelSplitterNode:ChannelSplitterNode,
 ChannelMergerNode:ChannelMergerNode,AnalyserNode:AnalyserNode,WaveShaperNode:WaveShaperNode,
 DynamicsCompressorNode:DynamicsCompressorNode,ConvolverNode:ConvolverNode,ScriptProcessorNode:ScriptProcessorNode,
 MediaElementAudioSourceNode:MediaElementAudioSourceNode,AudioProcessingEvent:AudioProcessingEvent,
 OfflineAudioCompletionEvent:OfflineAudioCompletionEvent,Worklet:Worklet,AudioWorklet:AudioWorklet,
 AudioWorkletNode:AudioWorkletNode,AudioParamMap:AudioParamMap};
Object.keys(ALL).forEach(function(k){
 if(!ALL[k].prototype.constructor||ALL[k].prototype.constructor!==ALL[k])
  Object.defineProperty(ALL[k].prototype,'constructor',{value:ALL[k],writable:true,configurable:true});
 Object.defineProperty(W,k,{value:ALL[k],writable:true,configurable:true,enumerable:false});});
})();
