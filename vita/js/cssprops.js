/*
 * Copyright 2026 VitaSurf contributors
 *
 * This file is part of VitaSurf, a PS Vita port of NetSurf.
 * Licensed under the GNU General Public License version 2.
 */

/*
 * Custom properties registered with a type (VitaSurf), a unit run the first
 * time CSS.registerProperty is called or the computed value of one that has
 * a syntax is read (lazy.js). libcss judges a value by its syntax and gives
 * the initial one for one that does not fit (its parse/syntax.c); here is
 * how the one it has reads: lengths in pixels, colours as rgb(), arithmetic
 * done.
 */
(function(){
'use strict';
var DIM=/^([-+]?(?:\d+\.?\d*|\.\d+)(?:e[-+]?\d+)?)([a-z%]*)$/i;
/* a unit by the one its kind is written in, and how much of it it is */
var IN={px:['px',1],'%':['%',1],'':['',1],deg:['deg',1],grad:['deg',0.9],
 rad:['deg',180/Math.PI],turn:['deg',360],s:['s',1],ms:['s',0.001],
 dppx:['dppx',1],x:['dppx',1],dpi:['dppx',1/96],dpcm:['dppx',2.54/96]};
var TOKEN=/\s*(?:([-+]?(?:\d+\.?\d*|\.\d+)(?:e[-+]?\d+)?(?:%|[a-z]+)?)|([a-z][-a-z0-9]*)(\()?|([-+*\/(),]))/gi;

function round(n){
 var a=Math.abs(n);
 return a<1e6?+n.toPrecision(6):Math.round(n);}

/* the parts of a value that a separator parts, brackets and strings whole */
function parts(v,sep){
 var out=[],depth=0,from=0,q='',i,c;
 for(i=0;i<v.length;i++){
  c=v[i];
  if(q){if(c==='\\')i++;else if(c===q)q='';continue;}
  if(c==='"'||c==="'")q=c;
  else if(c==='(')depth++;
  else if(c===')')depth--;
  else if(!depth&&c===sep){out.push(v.slice(from,i));from=i+1;}}
 out.push(v.slice(from));
 return out.map(function(p){return p.trim();}).filter(function(p){return p!=='';});}

/* A sum by unit, {px:3,'%':50}, of an expression, or null where it is not
   one of these: a minimum of lengths and percentages, a function unknown. */
function sum(text){
 var t=[],i=0,m,at=0;
 TOKEN.lastIndex=0;
 text=text.trim();
 while(at<text.length){
  TOKEN.lastIndex=at;m=TOKEN.exec(text);
  if(!m||m.index!==at)return null;
  at=TOKEN.lastIndex;
  /* "1 -2" is no number after another, and "1 - 2" has its sign apart */
  t.push(m[1]!==undefined?{n:m[1]}:m[2]!==undefined?{f:m[2].toLowerCase(),call:!!m[3]}:{c:m[4]});}
 function is(c){return i<t.length&&t[i].c===c;}
 function only(v,u){
  var k=Object.keys(v);
  return k.length===0||k.length===1&&(u===undefined||k[0]===u);}
 function scale(v,by){var r={},k;for(k in v)r[k]=v[k]*by;return r;}
 function add(a,b,by){
  var r={},k;
  for(k in a)r[k]=a[k];
  for(k in b)r[k]=(r[k]||0)+b[k]*by;
  return r;}
 function expr(){
  var a=term(),b,by;
  while(a&&(is('+')||is('-'))){
   by=t[i++].c==='+'?1:-1;b=term();
   a=b&&add(a,b,by);}
  return a;}
 function term(){
  var a=factor(),b,times;
  while(a&&(is('*')||is('/'))){
   times=t[i++].c==='*';b=factor();
   if(!b)return null;
   if(times)a=only(b,'')?scale(a,b['']||0):only(a,'')?scale(b,a['']||0):null;
   else a=only(b,'')?scale(a,1/(b['']||0)):null;}
  return a;}
 function args(){
  var out=[],v;
  for(;;){
   v=expr();
   if(!v)return null;
   out.push(v);
   if(is(',')){i++;continue;}
   if(!is(')'))return null;
   i++;return out;}}
 function factor(){
  var x=t[i++],m,a,r={},f,u;
  if(!x)return null;
  if(x.n!==undefined){
   m=DIM.exec(x.n);u=m&&IN[m[2].toLowerCase()];
   if(!u)return null;
   r[u[0]]=m[1]*u[1];
   return r;}
  if(x.c==='('){a=args();return a&&a.length===1?a[0]:null;}
  if(!x.f)return null;
  if(!x.call)return x.f==='pi'?{'':Math.PI}:x.f==='e'?{'':Math.E}:null;
  a=args();
  if(!a)return null;
  f=x.f;
  if(f==='calc'||f==='-webkit-calc')return a.length===1?a[0]:null;
  /* the rest are of one unit, whichever it is */
  u=undefined;
  if(!a.every(function(v){
   var k=Object.keys(v);
   if(k.length!==1||u!==undefined&&k[0]!==u)return false;
   u=k[0];return true;}))return null;
  a=a.map(function(v){return v[u];});
  switch(f){
  case 'min':r[u]=Math.min.apply(null,a);break;
  case 'max':r[u]=Math.max.apply(null,a);break;
  case 'clamp':r[u]=Math.max(a[0],Math.min(a[1],a[2]));break;
  case 'abs':r[u]=Math.abs(a[0]);break;
  case 'sign':r['']=Math.sign(a[0]);break;
  case 'mod':r[u]=a[0]-a[1]*Math.floor(a[0]/a[1]);break;
  case 'rem':r[u]=a[0]%a[1];break;
  case 'hypot':r[u]=Math.hypot.apply(null,a);break;
  case 'pow':r['']=Math.pow(a[0],a[1]);break;
  case 'sqrt':r['']=Math.sqrt(a[0]);break;
  case 'exp':r['']=Math.exp(a[0]);break;
  case 'sin':case 'cos':case 'tan':
   r['']=Math[f](u==='deg'?a[0]*Math.PI/180:a[0]);break;
  default:return null;}
  return r;}
 m=expr();
 return m&&i===t.length?m:null;}

/* one value of a syntax's types, as it computes */
function one(v,types,how){
 var s,k,c;
 if(types.color){
  if(/^currentcolor$/i.test(v))return 'currentcolor';
  if(/^transparent$/i.test(v))return 'rgba(0, 0, 0, 0)';
  if(!/^(?:ok|lab|lch|color\()/i.test(v)){c=how.colour(v);if(c)return c;}
  if(types.color===2)return v;}
 if(types.url&&(c=/^url\((["']?)(.*)\1\)$/i.exec(v))){
  try{return 'url("'+new REAL.URL(c[2],window.document.baseURI).href+'")';}
  catch(e){return v;}}
 v=how.px(v);
 if(!types.num||!/^(?:[-+.\d]|-?[a-z][a-z-]*\()/i.test(v))return v;
 s=sum(v);
 if(!s)return v;
 k=Object.keys(s);
 if(types.integer&&!types.number&&k[0]==='')return String(Math.round(s['']));
 if(k.length===1)return round(s[k[0]])+(k[0]===''&&s['']===0&&types.length&&
  !types.number&&!types.integer?'px':k[0]);
 return 'calc('+round(s['%']||0)+'%'+(s.px<0?' - ':' + ')+round(Math.abs(s.px||0))+'px)';}

/* a value as getComputedStyle gives it: how has the element's px(text) and
   colour(text) */
function value(v,syntax,how){
 var types={},n=0;
 syntax.replace(/<([a-z-]+)>/g,function(m,k){
  n++;
  if(k==='length'||k==='length-percentage')types.length=1;
  if(k==='color')types.color=1;
  else if(k==='url')types.url=1;
  else if(k==='number'||k==='integer')types[k]=1;
  if(/^(?:length|number|percentage|integer|angle|time|resolution)/.test(k))types.num=1;
  if(/^(?:transform|image|length)/.test(k))types.px=1;});
 if(!n)return v;
 if(types.color&&n===1)types.color=2;
 return parts(v,',').map(function(list){
  return parts(list,' ').map(function(x){return one(x,types,how);}).join(' ');})
  .join(', ');}

var TOLD="Failed to execute 'registerProperty' on 'CSS': ",names=new Set();
function register(d){
 var inherits,init,name,syntax,rule,any;
 function need(k){
  var v=d===undefined||d===null?undefined:d[k];
  if(v===undefined)throw new TypeError(TOLD+"Failed to read the '"+k+
   "' property from 'PropertyDefinition': Required member is undefined.");
  return v;}
 function no(why,kind){throw new REAL.DOMException(TOLD+why,kind||'SyntaxError');}
 if(d!==undefined&&d!==null&&typeof d!=='object'&&typeof d!=='function')
  throw new TypeError(TOLD+"The provided value is not of type 'PropertyDefinition'.");
 inherits=!!need('inherits');
 init=d.initialValue;if(init!==undefined)init=String(init);
 name=String(need('name'));
 syntax=d.syntax;syntax=syntax===undefined?'*':String(syntax);
 if(!/^--(?:[-\w\u0080-\uffff]|\\[^\n])+$/.test(name))no("Custom property names must start with '--'.");
 any=/^\s*\*\s*$/.test(syntax);
 function rules(s,v){
  return '@property '+name+'{syntax:"'+s+'";inherits:'+inherits+
   (v===undefined?'':';initial-value:'+v)+'}';}
 if(!NV.__vitaCSSRegisters(syntax,true))
  no('The syntax provided is not a valid custom property syntax.');
 if(init===undefined&&!any)no("An initial value must be provided if the syntax is not '*'");
 if(init!==undefined){
  init=init.trim();
  if(NV.__vitaCloseValue(init)!==init||parts(init,';').length>1||/^!|[^\\]!\s*important\s*$/i.test(init))
   no('The initial value provided does not parse for the given syntax.');
  if(any&&/(^|[^-\w])var\(/i.test(init)||!any&&/[\d.](?:r?(?:em|ex|ch|cap|ic|lh)|cq\w+)\b/i.test(init)&&
     !NV.__vitaCSSRegisters(rules(syntax,init)))
   no('The initial value provided is not computationally independent.');}
 rule=rules(syntax,init);
 if(!NV.__vitaCSSRegisters(rule))
  no('The initial value provided does not parse for the given syntax.');
 if(names.has(name))no('The name provided has already been registered.','InvalidModificationError');
 names.add(name);
 NV.__vitaCssRegister(rule+'\n');}

NV.__vitaCssProps={value:value,register:register};
})();
