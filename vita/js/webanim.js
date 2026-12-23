/*
 * Copyright 2026 VitaSurf contributors
 *
 * This file is part of VitaSurf, a PS Vita port of NetSurf.
 * Licensed under the GNU General Public License version 2.
 */

/*
 * Web Animations (VitaSurf), a unit that runs the first time a page
 * animates an element, asks what runs on one or touches an interface here
 * (lazy.js): Animation, CSSAnimation, CSSTransition, AnimationEffect,
 * KeyframeEffect, AnimationTimeline and DocumentTimeline.
 *
 * An animation's times are kept here, and the browser draws it: it is given
 * the keyframes as an @keyframes rule and how they run
 * (__vitaMotionEffect), and puts them on the element's style at each frame
 * (html/motion.c). One of CSS's is the browser's own, and what is kept here
 * is only the object that stands for it.
 */
(function(){
'use strict';
var W=window,D=W.document;
var nSet=NV.__vitaMotionEffect,nDrop=NV.__vitaMotionDrop,nList=NV.__vitaMotionList,
 nSeek=NV.__vitaMotionSeek,ease=NV.__vitaMotionEase,
 ua=NV.__vitaUaEvent||function(e){return e;};
var ET=W.EventTarget,DOMException=W.DOMException,perf=W.performance;
var computed=W.getComputedStyle,setT=W.setTimeout,clearT=W.clearTimeout;
var dispatch=ET.prototype.dispatchEvent;
var A=new WeakMap(),E=new WeakMap();
var PSEUDO=['','::first-line','::first-letter','::before','::after','::marker','::placeholder'];
var DIRS=['normal','reverse','alternate','alternate-reverse'],FILLS=['none','forwards','backwards','both'];
var NEXT=1;
function now(){return perf.now();}
function get(m,o){var x=m.get(o);if(!x)throw new TypeError('Illegal invocation');return x;}
function define(C,name,Base){
 Object.defineProperty(C,'prototype',{writable:false,value:Object.create(Base?Base.prototype:Object.prototype,{
  constructor:{value:C,writable:true,configurable:true}})});
 if(Base)Object.setPrototypeOf(C,Base);
 Object.defineProperty(C.prototype,Symbol.toStringTag,{configurable:true,value:name});
 return C.prototype;}
function acc(p,k,g,s){Object.defineProperty(p,k,{configurable:true,enumerable:true,get:g,set:s});}
function meth(p,k,f){Object.defineProperty(p,k,{configurable:true,enumerable:true,writable:true,value:f});}
function handler(p,m,k){acc(p,'on'+k,function(){return get(m,this)['on'+k]||null;},
 function(v){get(m,this)['on'+k]=typeof v==='function'?v:null;});}

/* --- timelines */
function AnimationTimeline(){throw new TypeError('Illegal constructor');}
var tp=define(AnimationTimeline,'AnimationTimeline');
var TL=new WeakMap();
acc(tp,'currentTime',function(){return now()-get(TL,this).origin;});
acc(tp,'duration',function(){get(TL,this);return null;});
function DocumentTimeline(){
 if(!new.target)throw new TypeError("Failed to construct 'DocumentTimeline': Please use the 'new' operator, this DOM object constructor cannot be called as a function.");
 var o=arguments[0],t=Object.create(new.target.prototype);
 TL.set(t,{origin:o&&o.originTime!==undefined?Number(o.originTime):0});
 return t;}
define(DocumentTimeline,'DocumentTimeline',AnimationTimeline);
var timeline=new DocumentTimeline();

/* --- timing functions: CSS's to the browser's own text for them, or null */
var CURVES={'linear':'','ease':'b,250,100,250,1000','ease-in':'b,420,0,1000,1000',
 'ease-out':'b,0,0,580,1000','ease-in-out':'b,420,0,580,1000','step-start':'s,1,1','step-end':'s,1,0'};
var NUM='[-+]?(?:\\d+\\.?\\d*|\\.\\d+)(?:e[-+]?\\d+)?';
var BEZIER=new RegExp('^cubic-bezier\\(\\s*('+NUM+')\\s*,\\s*('+NUM+')\\s*,\\s*('+NUM+')\\s*,\\s*('+NUM+')\\s*\\)$');
var STEPS=/^steps\(\s*(\d+)\s*(?:,\s*([a-z-]+)\s*)?\)$/,ATS={'end':0,'jump-end':0,'start':1,'jump-start':1,'jump-both':2,'jump-none':3};
function easing(text){
 var t=String(text).trim().toLowerCase(),m,i,in_,out,last,parts;
 if(Object.prototype.hasOwnProperty.call(CURVES,t))return CURVES[t];
 if((m=BEZIER.exec(t))){
  if(+m[1]<0||+m[1]>1||+m[3]<0||+m[3]>1)return null;
  return 'b,'+[1,2,3,4].map(function(i){return Math.round(+m[i]*1000);}).join(',');}
 if((m=STEPS.exec(t))){
  if(m[2]!==undefined&&!Object.prototype.hasOwnProperty.call(ATS,m[2]))return null;
  i=m[2]===undefined?0:ATS[m[2]];
  if(+m[1]<(i===3?2:1))return null;
  return 's,'+Number(m[1])+','+i;}
 if(!/^linear\(.*\)$/.test(t))return null;
 in_=[];out=[];
 parts=t.slice(7,-1).split(',');
 for(i=0;i<parts.length;i++){
  m=parts[i].trim().split(/\s+/);
  var v=null,at=[];
  for(var j=0;j<m.length;j++){
   if(/%$/.test(m[j])&&!isNaN(parseFloat(m[j])))at.push(parseFloat(m[j])/100);
   else if(v===null&&m[j]!==''&&!isNaN(m[j]))v=Number(m[j]);
   else return null;}
  if(v===null||at.length>2)return null;
  out.push(v);in_.push(at.length?at[0]:null);
  if(at.length===2){out.push(v);in_.push(at[1]);}}
 if(out.length<2)return null;
 if(in_[0]===null)in_[0]=0;
 if(in_[in_.length-1]===null)in_[in_.length-1]=1;
 for(i=1,last=0;i<in_.length;i++){
  if(in_[i]===null)continue;
  if(in_[i]<in_[last])in_[i]=in_[last];
  for(j=last+1;j<i;j++)in_[j]=in_[last]+(in_[i]-in_[last])*(j-last)/(i-last);
  last=i;}
 return 'l,'+in_.map(function(x,i){return Math.round(x*10000)+','+Math.round(out[i]*10000);}).join(',');}
function goodEasing(v){
 v=String(v);
 if(easing(v)===null)throw new TypeError("'"+v+"' is not a valid value for easing");
 return v;}

/* --- keyframes */
function cssName(k){
 if(k==='cssOffset')return 'offset';
 if(k==='cssFloat')return 'float';
 if(k.slice(0,2)==='--')return k;
 return k.replace(/[A-Z]/g,function(c){return '-'+c.toLowerCase();}).replace(/^webkit-/,'-webkit-');}
var OWN={offset:1,easing:1,composite:1,computedOffset:1};
function offsetOf(v){
 if(v===null||v===undefined)return null;
 v=Number(v);
 if(!isFinite(v))throw new TypeError("Failed to read the 'offset' property from 'BasePropertyIndexedKeyframe': The provided double value is non-finite.");
 return v;}
function list(v){return Array.isArray(v)?v:v!==null&&typeof v==='object'&&typeof v[Symbol.iterator]==='function'?Array.from(v):[v];}
var COMPOSITE={replace:1,add:1,accumulate:1,auto:1};
function goodComposite(v){v=String(v);
 if(!Object.prototype.hasOwnProperty.call(COMPOSITE,v))throw new TypeError("The provided value '"+v+"' is not a valid enum value of type CompositeOperationOrAuto.");
 return v;}
function keyframes(k){
 var frames=[],i,j;
 if(k===null||k===undefined)return frames;
 if(typeof k!=='object'&&typeof k!=='function')throw new TypeError("Failed to execute 'animate' on 'Element': Keyframes must be specified as an object.");
 if(typeof k[Symbol.iterator]==='function'){
  Array.from(k).forEach(function(f){
   if(f===null||f===undefined)f={};
   if(typeof f!=='object'&&typeof f!=='function')throw new TypeError('Keyframes must be objects.');
   var o={offset:offsetOf(f.offset),easing:f.easing===undefined?'linear':goodEasing(f.easing),
    composite:f.composite===undefined?'auto':goodComposite(f.composite),props:{}};
   Object.keys(f).sort().forEach(function(p){
    if(!OWN[p]&&f[p]!==null&&f[p]!==undefined)o.props[p]=String(f[p]);});
   frames.push(o);});
 }else{
  var at={};
  Object.keys(k).sort().forEach(function(p){
   if(OWN[p]||k[p]===null||k[p]===undefined)return;
   var v=list(k[p]);
   v.forEach(function(x,i){
    var o=v.length===1?1:i/(v.length-1),key=String(o);
    if(!at[key]){at[key]={offset:null,easing:'linear',composite:'auto',props:{},place:o};frames.push(at[key]);}
    at[key].props[p]=String(x);});});
  frames.sort(function(a,b){return a.place-b.place;});
  var offs=k.offset===undefined?[]:list(k.offset).map(offsetOf);
  var eas=k.easing===undefined?['linear']:list(k.easing).map(goodEasing);
  var comp=k.composite===undefined?['auto']:list(k.composite).map(goodComposite);
  frames.forEach(function(f,i){
   if(i<offs.length)f.offset=offs[i];
   if(eas.length)f.easing=eas[i%eas.length];
   if(comp.length)f.composite=comp[i%comp.length];
   delete f.place;});}
 for(i=0,j=-Infinity;i<frames.length;i++){
  var o=frames[i].offset;
  if(o===null)continue;
  if(o<0||o>1)throw new TypeError('Offsets must be null or in the range [0,1].');
  if(o<j)throw new TypeError('Offsets must be monotonically non-decreasing.');
  j=o;}
 return frames;}
/* where each one is, those with no offset spread between the others */
function places(frames){
 var n=frames.length,at=frames.map(function(f){return f.offset;}),i,j,last=0;
 if(!n)return at;
 if(at[n-1]===null)at[n-1]=1;
 if(n>1&&at[0]===null)at[0]=0;
 for(i=1;i<n;i++){
  if(at[i]===null)continue;
  for(j=last+1;j<i;j++)at[j]=at[last]+(at[i]-at[last])*(j-last)/(i-last);
  last=i;}
 return at;}
/* a value that would end its declaration is none */
function plain(v){return !/[;{}]/.test(v.replace(/"[^"]*"|'[^']*'|url\([^)]*\)/g,''));}
function rule(frames){
 var at=places(frames);
 return '@keyframes a{'+frames.map(function(f,i){
  var s=Number((at[i]*100).toFixed(4))+'%{';
  Object.keys(f.props).forEach(function(p){
   if(plain(f.props[p]))s+=cssName(p)+':'+f.props[p]+';';});
  return s+'animation-timing-function:'+f.easing+'}';}).join('')+'}';}

/* --- effects */
var TIMING={delay:0,direction:'normal',duration:'auto',easing:'linear',endDelay:0,fill:'auto',iterationStart:0,iterations:1};
function timing(o,base){
 var t={},k;
 for(k in TIMING)t[k]=base?base[k]:TIMING[k];
 if(o===undefined||o===null)return t;
 if(typeof o!=='object'&&typeof o!=='function')o={duration:o};
 ['delay','endDelay','iterationStart','iterations'].forEach(function(k){
  if(o[k]===undefined)return;
  var v=Number(o[k]);
  if(isNaN(v)||(k!=='iterations'&&!isFinite(v)))
   throw new TypeError("Failed to read the '"+k+"' property from 'EffectTiming': The provided double value is non-finite.");
  if(k.slice(0,9)==='iteration'&&v<0)throw new TypeError(k+' must be non-negative.');
  t[k]=v;});
 if(o.duration!==undefined){
  if(typeof o.duration==='string'){
   if(o.duration!=='auto')throw new TypeError('duration must be non-negative or auto.');
   t.duration='auto';
  }else{
   k=Number(o.duration);
   if(isNaN(k)||k<0)throw new TypeError('duration must be non-negative or auto.');
   t.duration=k;}}
 if(o.fill!==undefined){t.fill=String(o.fill);
  if(t.fill!=='auto'&&FILLS.indexOf(t.fill)<0)throw new TypeError("The provided value '"+t.fill+"' is not a valid enum value of type FillMode.");}
 if(o.direction!==undefined){t.direction=String(o.direction);
  if(DIRS.indexOf(t.direction)<0)throw new TypeError("The provided value '"+t.direction+"' is not a valid enum value of type PlaybackDirection.");}
 if(o.easing!==undefined)t.easing=goodEasing(o.easing);
 return t;}
function duration(t){return t.duration==='auto'?0:t.duration;}
function active(t){var d=duration(t);return d===0||t.iterations===0?0:d*t.iterations;}
function endOf(t){return Math.max(0,t.delay+active(t)+t.endDelay);}
/* what getComputedTiming says at a time */
function progress(t,time,rate){
 var act=active(t),end=endOf(t),d=duration(t),r={delay:t.delay,direction:t.direction,duration:d,easing:t.easing,
  endDelay:t.endDelay,fill:t.fill==='auto'?'none':t.fill,iterationStart:t.iterationStart,iterations:t.iterations,
  activeDuration:act,currentIteration:null,endTime:end,localTime:time,progress:null};
 if(time===null)return r;
 var fill=FILLS.indexOf(r.fill),b=Math.max(Math.min(t.delay,end),0),e=Math.max(Math.min(t.delay+act,end),0);
 var before=time<b||(rate<0&&time===b),after=!before&&(time>e||(rate>=0&&time===e)),at;
 if(before){if(!(fill&2))return r;at=Math.max(time-t.delay,0);}
 else if(after){if(!(fill&1))return r;at=Math.max(Math.min(time-t.delay,act),0);}
 else at=time-t.delay;
 var overall=d===0?(before?0:t.iterations):at/d,it,p;
 overall+=t.iterationStart;
 p=overall===Infinity?t.iterationStart%1:overall%1;
 if(p===0&&after&&t.iterations!==0&&(at!==0||d===0||act===0))p=1;
 it=after&&t.iterations===Infinity?Infinity:p===1?Math.floor(overall)-1:Math.floor(overall);
 r.currentIteration=it;
 if(t.direction==='reverse'||(t.direction==='alternate'&&it%2===1)||(t.direction==='alternate-reverse'&&it%2===0))p=1-p;
 r.progress=ease(easing(t.easing),p);
 return r;}
function AnimationEffect(){throw new TypeError('Illegal constructor');}
var ep=define(AnimationEffect,'AnimationEffect');
meth(ep,'getTiming',function(){var t=get(E,this).timing,o={},k;for(k in t)o[k]=t[k];return o;});
meth(ep,'getComputedTiming',function(){var x=get(E,this),a=x.anim&&A.get(x.anim);
 return progress(x.timing,a?current(a):null,a?a.rate:1);});
meth(ep,'updateTiming',function(){var x=get(E,this);x.timing=timing(arguments[0],x.timing);
 if(x.anim)touch(A.get(x.anim));});
function pseudoOf(v){
 if(v===null||v===undefined)return null;
 v=String(v);
 if(/^:(before|after|first-line|first-letter)$/.test(v))v=':'+v;
 if(PSEUDO.indexOf(v)<1)throw new DOMException("Failed to set the 'pseudoElement' property on 'KeyframeEffect': '"+v+"' is not a valid pseudo-element.",'SyntaxError');
 return v;}
function KeyframeEffect(target,frames){
 if(!new.target)throw new TypeError("Failed to construct 'KeyframeEffect': Please use the 'new' operator, this DOM object constructor cannot be called as a function.");
 var e=Object.create(new.target.prototype),o=arguments[2],src=E.get(target);
 if(arguments.length===1&&src){
  E.set(e,{target:src.target,pseudo:src.pseudo,frames:src.frames.slice(),timing:timing(null,src.timing),composite:src.composite,anim:null});
  return e;}
 if(arguments.length<2)throw new TypeError("Failed to construct 'KeyframeEffect': 2 arguments required, but only "+arguments.length+' present.');
 if(target!==null&&!(target instanceof W.Element))throw new TypeError("Failed to construct 'KeyframeEffect': parameter 1 is not of type 'Element'.");
 var obj=o!==null&&typeof o==='object';
 E.set(e,{target:target,pseudo:obj?pseudoOf(o.pseudoElement):null,frames:keyframes(frames),timing:timing(o),
  composite:obj&&o.composite!==undefined?String(o.composite):'replace',anim:null});
 return e;}
var kp=define(KeyframeEffect,'KeyframeEffect',AnimationEffect);
Object.defineProperty(KeyframeEffect,'length',{configurable:true,value:1});
acc(kp,'target',function(){return get(E,this).target;},function(v){var x=get(E,this),a=x.anim&&A.get(x.anim);
 if(a)undraw(a);x.target=v===undefined?null:v;if(a)touch(a);});
acc(kp,'pseudoElement',function(){return get(E,this).pseudo;},function(v){var x=get(E,this),a=x.anim&&A.get(x.anim);
 v=pseudoOf(v);if(a)undraw(a);x.pseudo=v;if(a)touch(a);});
acc(kp,'composite',function(){return get(E,this).composite;},function(v){var x=get(E,this);
 if(COMPOSITE[v]&&v!=='auto')x.composite=String(v);});
meth(kp,'getKeyframes',function(){var f=get(E,this).frames,at=places(f);
 return f.map(function(k,i){var o={offset:k.offset,easing:k.easing,composite:k.composite};
  Object.keys(k.props).forEach(function(p){o[p]=k.props[p];});
  o.computedOffset=at[i];return o;});});
meth(kp,'setKeyframes',function(k){var x=get(E,this),a=x.anim&&A.get(x.anim);x.frames=keyframes(k);
 if(a){a.given=null;touch(a);}});

/* --- animations: start is when its time was 0 and hold its time while it
   does not go on, each null when it is the other */
function Animation(){
 if(!new.target)throw new TypeError("Failed to construct 'Animation': Please use the 'new' operator, this DOM object constructor cannot be called as a function.");
 var a=Object.create(new.target.prototype),x=fresh(a);
 x.timeline=arguments.length>1?arguments[1]||null:timeline;
 if(arguments[0])setEffect(a,x,arguments[0]);
 return a;}
var ap=define(Animation,'Animation',ET);
Object.defineProperty(Animation,'length',{configurable:true,value:0});
function fresh(a){
 var x={self:a,effect:null,timeline:timeline,start:null,hold:null,rate:1,id:'',num:0,given:null,timer:0,
  pending:'',replace:'active',css:null,ready:null,readyDone:null,fin:null,finDone:null,finFail:null,over:false,drawn:null};
 A.set(a,x);
 return x;}
function setEffect(a,x,e){
 var s=e===null?null:get(E,e);
 if(x.effect){undraw(x);E.get(x.effect).anim=null;}
 if(s){if(s.anim&&s.anim!==a){var o=A.get(s.anim);undraw(o);o.effect=null;}s.anim=a;}
 x.effect=e;x.given=null;}
function tm(x){return x.effect?E.get(x.effect).timing:TIMING;}
function info(x){ /* what the browser says of one of CSS's */
 var c=x.css,l,i;
 l=nList(c.el)||[];
 for(i=0;i<l.length;i++)if(l[i][1]===c.transition&&l[i][2]===c.pe&&l[i][3]===c.name)return l[i];
 return null;}
function current(x){
 var i;
 if(x.css){
  if(x.state==='idle')return null;
  i=x.state?null:info(x);
  return i&&!i[9]?i[4]:x.state==='idle'?null:x.end;}
 if(x.hold!==null)return x.hold;
 if(x.start===null||!x.timeline)return null;
 return (x.timeline.currentTime-x.start)*x.rate;}
function state(x){
 var c,i;
 if(x.css){
  if(x.state)return x.state;
  i=info(x);
  return !i||i[9]?'finished':i[8]?'paused':'running';}
 c=current(x);
 if(c===null&&!x.pending)return 'idle';
 if(x.pending==='pause'||(x.start===null&&x.pending!=='play'))return 'paused';
 if(c!==null&&((x.rate>0&&c>=endOf(tm(x)))||(x.rate<0&&c<=0)))return 'finished';
 return 'running';}
function promise(x,k){
 if(!x[k]){
  x[k]=new Promise(function(ok,no){if(k==='ready')x.readyDone=ok;else{x.finDone=ok;x.finFail=no;}});
  if(k==='ready'){if(!x.pending){x.readyDone(x.self);x.readyDone=null;}}
  else if(state(x)==='finished'){x.finDone(x.self);x.finDone=null;}}
 return x[k];}
function fire(x,type){
 var e=new W.AnimationPlaybackEvent(type,{currentTime:type==='cancel'?null:current(x),
  timelineTime:x.timeline?x.timeline.currentTime:null}),h=x['on'+type];
 ua(e);
 if(typeof h==='function'){
  var f=function(ev){h.call(x.self,ev);};
  x.self.addEventListener(type,f,{once:true});}
 dispatch.call(x.self,e);
 if(f)x.self.removeEventListener(type,f);}
/* play or pause is done a task later, as it is with the next frame */
function settle(x,what){
 x.pending=what;
 if(x.readyDone===null)x.ready=null;
 setT(function(){
  if(x.pending!==what)return;
  x.pending='';
  if(x.readyDone){x.readyDone(x.self);x.readyDone=null;}},0);}
function undraw(x){
 clearT(x.timer);x.timer=0;
 if(x.drawn){nDrop(x.drawn,x.num);x.drawn=null;}}
/* give the browser how it runs now, and be there when it ends */
function draw(x){
 var s=x.effect&&E.get(x.effect),c=current(x),t,css=null,st=state(x);
 clearT(x.timer);x.timer=0;
 if(!s||!s.target||c===null||x.replace==='removed'){undraw(x);return;}
 t=s.timing;
 if(st==='finished'&&progress(t,c,x.rate).progress===null)undraw(x);
 else if(s.frames.length){
  if(!x.num)x.num=NEXT++;
  if(!x.given){css=rule(s.frames);x.given=true;}
  if(x.drawn&&x.drawn!==s.target)undraw(x);
  if(!x.drawn&&css===null)css=rule(s.frames);
  if(nSet(s.target,s.pseudo?PSEUDO.indexOf(s.pseudo):0,x.num,css,
   [t.delay,t.endDelay,duration(t),t.iterations,t.iterationStart,DIRS.indexOf(t.direction),
    Math.max(0,FILLS.indexOf(t.fill))],easing(t.easing),c,x.rate,st==='running'))x.drawn=s.target;}
 if(st==='running'&&x.rate!==0){
  var left=(x.rate>0?endOf(t)-c:c)/Math.abs(x.rate);
  if(isFinite(left))x.timer=setT(function(){x.timer=0;finishing(x);},Math.max(0,Math.ceil(left)));}}
function finishing(x){
 var c=current(x),end=endOf(tm(x));
 if(c===null||x.start===null)return;
 if(x.rate>0?c<end:c>0){draw(x);return;}
 x.hold=x.rate>0?end:0;
 finished(x);}
function finished(x){
 if(x.over)return;
 x.over=true;
 draw(x);
 if(x.finDone){x.finDone(x.self);x.finDone=null;}
 setT(function(){if(!x.over)return;fire(x,'finish');retire(x);},0);}
/* a finished one that fills, under a later one that has all it sets, goes */
var FILLING=new WeakMap();
function retire(x){
 var s=x.effect&&E.get(x.effect),l,mine;
 if(!s||!x.drawn)return;
 l=(FILLING.get(s.target)||[]).filter(function(y){return y.drawn&&y!==x;});
 mine={};
 s.frames.forEach(function(f){Object.keys(f.props).forEach(function(p){mine[p]=1;});});
 l=l.filter(function(y){
  var o=E.get(y.effect);
  if(!y.over||y.num>x.num||o.pseudo!==s.pseudo||y.replace!=='active'||
   !o.frames.every(function(f){return Object.keys(f.props).every(function(p){return mine[p];});}))return true;
  y.replace='removed';undraw(y);
  setT(function(){fire(y,'remove');},0);
  return false;});
 l.push(x);
 FILLING.set(s.target,l);}
/* something about it changed */
function touch(x){
 var st;
 if(x.css)return;
 st=state(x);
 if(st==='finished'&&x.start!==null){
  x.hold=x.rate>0?endOf(tm(x)):0;finished(x);return;}
 if(x.over&&st!=='finished'){x.over=false;x.fin=null;x.finDone=null;
  if(x.start!==null)x.hold=null;}
 draw(x);}
function play(x,rewind){
 var c=current(x),end=endOf(tm(x));
 if(x.rate>=0&&rewind&&(c===null||c<0||c>=end))c=0;
 else if(x.rate<0&&rewind&&(c===null||c<=0||c>end)){
  if(end===Infinity)throw new DOMException("Failed to execute 'reverse' on 'Animation': Cannot play reversed Animation with infinite target effect end.",'InvalidStateError');
  c=end;}
 if(c===null)c=0;
 if(x.over){x.over=false;x.fin=null;x.finDone=null;}
 x.replace='active';
 x.hold=null;
 if(x.timeline)x.start=x.rate===0?x.timeline.currentTime:x.timeline.currentTime-c/x.rate;
 if(x.rate===0)x.hold=c;
 settle(x,'play');
 draw(x);
 if(state(x)==='finished')finishing(x);}
acc(ap,'effect',function(){return get(A,this).effect;},function(v){var x=get(A,this);setEffect(this,x,v||null);touch(x);});
acc(ap,'timeline',function(){return get(A,this).timeline;},function(v){get(A,this).timeline=v||null;});
acc(ap,'startTime',function(){var x=get(A,this),c;
 if(x.css){c=current(x);return c===null||state(x)==='paused'?null:now()-c;}
 return x.pending==='play'?null:x.start;},
 function(v){var x=get(A,this),c;
  v=v===null?null:Number(v);
  if(x.css){if(v!==null)seek(x,now()-v);return;}
  x.pending='';
  if(v===null){c=current(x);x.start=null;x.hold=c;}else{x.start=v;x.hold=null;}
  touch(x);});
acc(ap,'currentTime',function(){return current(get(A,this));},function(v){
 var x=get(A,this);
 if(v===null||v===undefined){
  if(current(x)!==null)throw new TypeError("Failed to set the 'currentTime' property on 'Animation': currentTime may not be changed from resolved to unresolved");
  return;}
 v=Number(v);
 if(!isFinite(v))throw new TypeError("Failed to set the 'currentTime' property on 'Animation': The provided double value is non-finite.");
 if(x.css){seek(x,v);return;}
 if(x.start!==null&&x.pending!=='pause'&&x.rate!==0&&x.timeline){
  x.start=x.timeline.currentTime-v/x.rate;x.hold=null;
 }else x.hold=v;
 x.over=false;
 if(x.start===null&&!x.pending&&x.hold!==null){x.fin=x.finDone?x.fin:null;}
 touch(x);});
acc(ap,'playbackRate',function(){return get(A,this).rate;},function(v){rate(get(A,this),v);});
function rate(x,v){
 var c=current(x);
 v=Number(v);
 if(!isFinite(v))throw new TypeError("Failed to set the 'playbackRate' property on 'Animation': The provided double value is non-finite.");
 x.rate=v;
 if(x.css||c===null)return;
 if(x.start!==null&&v!==0){x.start=x.timeline.currentTime-c/v;x.hold=null;}else x.hold=c;
 touch(x);}
acc(ap,'playState',function(){return state(get(A,this));});
acc(ap,'pending',function(){return get(A,this).pending!=='';});
acc(ap,'replaceState',function(){return get(A,this).replace;});
acc(ap,'id',function(){return get(A,this).id;},function(v){get(A,this).id=String(v);});
acc(ap,'ready',function(){return promise(get(A,this),'ready');});
acc(ap,'finished',function(){return promise(get(A,this),'fin');});
handler(ap,A,'finish');handler(ap,A,'cancel');handler(ap,A,'remove');
/* one of CSS's, moved along, or held */
function seek(x,time,hold){
 var c=x.css;
 nSeek(c.el,c.pe,c.transition,c.name,time===undefined?NaN:time,hold===undefined?-1:hold?1:0);}
meth(ap,'play',function(){var x=get(A,this);
 if(x.css){seek(x,undefined,false);return;}
 play(x,true);});
meth(ap,'pause',function(){var x=get(A,this),c;
 if(x.css){seek(x,undefined,true);return;}
 c=current(x);
 if(c===null){
  c=x.rate>=0?0:endOf(tm(x));
  if(c===Infinity)throw new DOMException("Failed to execute 'pause' on 'Animation': Cannot play reversed Animation with infinite target effect end.",'InvalidStateError');}
 if(x.pending==='pause'||(x.start===null&&x.hold!==null&&!x.pending))return;
 x.hold=c;x.start=null;
 if(x.over){x.over=false;x.fin=null;x.finDone=null;}
 settle(x,'pause');draw(x);});
meth(ap,'reverse',function(){var x=get(A,this),c=current(x);
 if(x.css)return;
 x.rate=-x.rate;
 if(c!==null&&x.start!==null&&x.rate!==0)x.start=x.timeline.currentTime-c/x.rate;
 try{x.over=false;play(x,true);}catch(e){x.rate=-x.rate;throw e;}});
meth(ap,'updatePlaybackRate',function(v){rate(get(A,this),v);});
meth(ap,'finish',function(){var x=get(A,this),end=endOf(tm(x)),i;
 if(x.css){
  i=info(x);
  if(i&&i[7]<0)throw new DOMException("Failed to execute 'finish' on 'Animation': Cannot finish Animation with an infinite target effect end.",'InvalidStateError');
  if(i)seek(x,i[5]+i[6]*Math.max(i[7],0));
  return;}
 if(x.rate===0)throw new DOMException("Failed to execute 'finish' on 'Animation': Cannot finish Animation with a playbackRate of 0.",'InvalidStateError');
 if(x.rate>0&&end===Infinity)throw new DOMException("Failed to execute 'finish' on 'Animation': Cannot finish Animation with an infinite target effect end.",'InvalidStateError');
 x.hold=x.rate>0?end:0;
 x.start=x.timeline?x.timeline.currentTime-x.hold/x.rate:null;
 x.pending='';
 if(x.readyDone){x.readyDone(this);x.readyDone=null;}
 finished(x);});
meth(ap,'cancel',function(){var x=get(A,this),was;
 if(x.css){
  if(state(x)==='finished'&&x.state)return;
  nSeek(x.css.el,x.css.pe,x.css.transition,x.css.name,-Infinity,-1);
  ended(x,'idle');return;}
 was=state(x);
 undraw(x);
 x.start=x.hold=null;x.pending='';x.over=false;
 if(was==='idle')return;
 if(x.finDone){x.fin.catch(function(){});
  x.finFail(new DOMException('The user aborted a request.','AbortError'));}
 x.fin=null;x.finDone=null;
 setT(function(){fire(x,'cancel');},0);});
meth(ap,'persist',function(){var x=get(A,this);if(x.replace==='active'||x.replace==='removed'){x.replace='persisted';draw(x);}});
meth(ap,'commitStyles',function(){var x=get(A,this),s=x.effect&&E.get(x.effect),cs,seen={};
 if(!s||!s.target||!s.target.style)throw new DOMException("Failed to execute 'commitStyles' on 'Animation': Animation has no target to commit to.",'NoModificationAllowedError');
 if(x.replace==='removed'){x.replace='active';draw(x);x.replace='removed';}
 cs=computed(s.target);
 s.frames.forEach(function(f){Object.keys(f.props).forEach(function(p){
  p=cssName(p);if(seen[p])return;seen[p]=cs.getPropertyValue(p);});});
 if(x.replace==='removed')undraw(x);
 Object.keys(seen).forEach(function(p){if(seen[p]!=='')s.target.style.setProperty(p,seen[p]);});});

/* --- CSS's own */
function CSSAnimation(){throw new TypeError('Illegal constructor');}
acc(define(CSSAnimation,'CSSAnimation',Animation),'animationName',function(){return get(A,this).css.name;});
function CSSTransition(){throw new TypeError('Illegal constructor');}
acc(define(CSSTransition,'CSSTransition',Animation),'transitionProperty',function(){return get(A,this).css.name;});
var CSS=new WeakMap();	/* element to what runs on it, by name */
function ofCss(i){
 var el=i[0],map=CSS.get(el),key=(i[1]?'t':'a')+i[2]+':'+i[3],x,a,e;
 if(!map)CSS.set(el,map={});
 x=map[key];
 if(x&&!x.state)return x.self;
 a=Object.create((i[1]?CSSTransition:CSSAnimation).prototype);
 x=fresh(a);
 x.css={el:el,pe:i[2],transition:i[1],name:i[3]};
 x.end=i[5]+i[6]*Math.max(i[7],0);
 e=Object.create(kp);
 E.set(e,{target:el,pseudo:PSEUDO[i[2]]||null,frames:[],composite:'replace',anim:a,
  timing:timing({delay:i[5],duration:i[6],iterations:i[7]<0?Infinity:i[7],fill:FILLS[i[10]],direction:DIRS[i[11]]})});
 x.effect=e;
 map[key]=x;
 return a;}
function ended(x,how){
 if(x.state)return;
 x.state=how;
 if(how==='finished'){if(x.finDone){x.finDone(x.self);x.finDone=null;}fire(x,'finish');return;}
 if(x.finDone){x.fin.catch(function(){});x.finFail(new DOMException('The user aborted a request.','AbortError'));}
 x.fin=null;x.finDone=null;
 fire(x,'cancel');}

var SCRIPT=new Set();	/* those a script made that are on an element */
function animations(el,opts){
 var out=[],sub=!!(opts&&opts.subtree),l,dead=[];
 l=nList(el,sub)||[];
 /* transitions first, and each kind in the order of the page */
 l.sort(function(a,b){return a[1]!==b[1]?(a[1]?-1:1):a[0]===b[0]?0:a[0].compareDocumentPosition(b[0])&4?-1:1;});
 l.forEach(function(i){if(!i[9]&&(i[2]===0||sub))out.push(ofCss(i));});
 SCRIPT.forEach(function(x){
  var s=x.effect&&E.get(x.effect),t=s&&s.target;
  if(!x.drawn){if(state(x)==='finished'||state(x)==='idle')dead.push(x);if(state(x)!=='paused')return;}
  if(!t||x.replace==='removed')return;
  if(el?t!==el&&!(sub&&el.contains(t)):!t.isConnected)return;
  if(el&&!sub&&s.pseudo)return;
  out.push(x.self);});
 dead.forEach(function(x){SCRIPT.delete(x);});
 return out;}

Object.defineProperty(NV,'__vitaAnim',{value:{
 timeline:timeline,
 animate:function(el,frames,opts){
  var e=new KeyframeEffect(el,frames,opts),a=new Animation(e),x=A.get(a);
  if(opts!==null&&typeof opts==='object'&&opts.id!==undefined)x.id=String(opts.id);
  SCRIPT.add(x);
  play(x,true);
  return a;},
 list:animations,
 told:function(el,pe,type,name){
  var map=CSS.get(el),x=map&&map[(type.charAt(0)==='t'?'t':'a')+pe+':'+name];
  if(!x)return;
  if(/end$/.test(type))ended(x,'finished');
  else if(/cancel$/.test(type))ended(x,'idle');}}});
[['AnimationTimeline',AnimationTimeline],['DocumentTimeline',DocumentTimeline],['AnimationEffect',AnimationEffect],
 ['KeyframeEffect',KeyframeEffect],['Animation',Animation],['CSSAnimation',CSSAnimation],['CSSTransition',CSSTransition]
].forEach(function(p){
 Object.defineProperty(W,p[0],{configurable:true,writable:true,enumerable:false,value:p[1]});});
})();
