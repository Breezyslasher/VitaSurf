/*
 * Copyright 2026 VitaSurf contributors
 *
 * This file is part of VitaSurf, a PS Vita port of NetSurf.
 * Licensed under the GNU General Public License version 2.
 */

/*
 * XPath 1.0 (VitaSurf), a unit that runs the first time an expression is
 * evaluated (lazy.js): NV.__vitaXPath compiles one, which prelude.js's
 * document.evaluate, XPathExpression and XPathEvaluator are built on.
 *
 * An expression becomes a function of its context, {n: the node, i: its
 * place, l: how many there are}, with what it gives (t: 'set', 'n', 's' or
 * 'b') and whether it asks where the node is (p), which keeps //x from
 * being the search for every x in the document that it can be. A set is an
 * array in document order, each node once.
 */
(function(){
'use strict';
var W=window,D=W.document,HTML='http://www.w3.org/1999/xhtml';
var AXES={'ancestor':1,'ancestor-or-self':1,'attribute':1,'child':1,
 'descendant':1,'descendant-or-self':1,'following':1,'following-sibling':1,
 'namespace':1,'parent':1,'preceding':1,'preceding-sibling':1,'self':1};
var REVERSE={'ancestor':1,'ancestor-or-self':1,'preceding':1,
 'preceding-sibling':1};
var TYPES={'comment':8,'text':3,'processing-instruction':7,'node':0};
/* deepest nesting of brackets an expression may have */
var DEEP=200;

function bad(){throw 'syntax';}

/* ---- tokens: [kind, value], kind one of name num str op end ---- */
var NAME='[A-Za-z_\\u00c0-\\uffff][-.\\w\\u00b7-\\uffff]*';
var TOKEN=new RegExp('[ \\t\\r\\n]*(?:(\\d+(?:\\.\\d*)?|\\.\\d+)|"([^"]*)"|\'([^\']*)\'|'+
 '((?:'+NAME+':)?(?:'+NAME+'|\\*(?=[^:]|$))(?!:[^:])|'+NAME+'(?=::))|'+
 '(\\.\\.|::|//|!=|<=|>=|[()\\[\\].@,/|+=<>$*-]))','y');
function tokens(s){
 var out=[],m,prev,k,v;
 TOKEN.lastIndex=0;
 while(/[^ \t\r\n]/.test(s.slice(TOKEN.lastIndex))){
  m=TOKEN.exec(s);
  if(!m)bad();
  if(m[1]!==undefined)out.push(['num',Number(m[1])]);
  else if(m[2]!==undefined)out.push(['str',m[2]]);
  else if(m[3]!==undefined)out.push(['str',m[3]]);
  else if(m[5]!==undefined)out.push(['op',m[5]]);
  else{
   v=m[4];k='name';prev=out[out.length-1];
   /* after something it can follow, * multiplies and these names are
      operators */
   if(prev&&!(prev[0]==='op'&&!/^([)\].]|\.\.)$/.test(prev[1]))&&prev[0]!=='oper'){
    if(v==='*'||v==='and'||v==='or'||v==='div'||v==='mod')k='oper';
    else bad();}
   out.push([k,v]);}}
 out.push(['end','']);
 return out;}

/* ---- values ---- */
function textOf(n){
 var t=n.nodeType,e;
 if(t===2)return String(n.value);
 if(t===9){e=n.documentElement;return e?String(e.textContent):'';}
 if(t===7||t===8)return String(n.nodeValue||'');
 return String(n.textContent||'');}
function isSet(v){return typeof v==='object';}
function str(v){
 if(isSet(v))return v.length?textOf(v[0]):'';
 if(typeof v==='number'){
  if(v!==v)return 'NaN';
  if(v===0)return '0';
  if(v===Infinity)return 'Infinity';
  if(v===-Infinity)return '-Infinity';
  v=String(v);
  /* never with an exponent */
  return /e/.test(v)?plain(Number(v)):v;}
 return String(v);}
function plain(v){
 var m=/^(-?)(\d)(?:\.(\d+))?e([+-]\d+)$/.exec(String(v)),d,e;
 if(!m)return String(v);
 d=m[2]+(m[3]||'');e=Number(m[4]);
 if(e<0)return m[1]+'0.'+'0'.repeat(-e-1)+d;
 return m[1]+d+'0'.repeat(e-d.length+1);}
function num(v){
 if(typeof v==='number')return v;
 if(typeof v==='boolean')return v?1:0;
 v=str(v).replace(/^[ \t\r\n]+|[ \t\r\n]+$/g,'');
 return /^-?(\d+(\.\d*)?|\.\d+)$/.test(v)?Number(v):NaN;}
function bool(v){return isSet(v)?v.length>0:typeof v==='number'?v===v&&v!==0:!!v;}
function cmp(op,a,b){
 return op==='='?a===b:op==='!='?a!==b:op==='<'?a<b:op==='>'?a>b:
  op==='<='?a<=b:a>=b;}
function compare(op,a,b){
 var eq=op==='='||op==='!=',i,j,flip,s;
 if(isSet(a)&&isSet(b)){
  s=b.map(textOf);
  if(!eq)s=s.map(num);
  for(i=0;i<a.length;i++){
   j=textOf(a[i]);if(!eq)j=num(j);
   if(s.some(function(x){return cmp(op,j,x);}))return true;}
  return false;}
 if(isSet(a)||isSet(b)){
  flip=isSet(b);s=flip?b:a;j=flip?a:b;
  if(typeof j==='boolean'){
   s=bool(s);
   if(!eq){s=num(s);j=num(j);}
   return flip?cmp(op,j,s):cmp(op,s,j);}
  return s.some(function(n){
   var x=textOf(n),y=j;
   if(!eq||typeof j==='number'){x=num(x);y=num(j);}
   return flip?cmp(op,y,x):cmp(op,x,y);});}
 if(!eq)return cmp(op,num(a),num(b));
 if(typeof a==='boolean'||typeof b==='boolean')return cmp(op,bool(a),bool(b));
 if(typeof a==='number'||typeof b==='number')return cmp(op,num(a),num(b));
 return cmp(op,str(a),str(b));}

/* ---- the tree ---- */
function first(n){
 var t=n.nodeType;
 return t===1||t===9||t===11?n.firstChild||(n===D?D.documentElement:null):null;}
function parent(n){return n.nodeType===2?n.ownerElement:n.parentNode;}
/* every node under one, in document order */
function under(n,f){
 var c=first(n);
 while(c){
  f(c);
  if(first(c)){c=first(c);continue;}
  while(c&&c!==n&&!c.nextSibling)c=parent(c);
  if(!c||c===n)return;
  c=c.nextSibling;}}
function backwards(n,f){	/* the nodes before one, last first */
 var p,c;
 function whole(x){
  var k=x.lastChild;
  for(;k;k=k.previousSibling)whole(k);
  f(x);}
 for(p=n;p;p=parent(p))
  for(c=p.previousSibling;c;c=c.previousSibling)whole(c);}
var WALK={
 'self':function(n,f){f(n);},
 'child':function(n,f){for(var c=first(n);c;c=c.nextSibling)f(c);},
 'parent':function(n,f){var p=parent(n);if(p)f(p);},
 'ancestor':function(n,f){for(n=parent(n);n;n=parent(n))f(n);},
 'ancestor-or-self':function(n,f){for(;n;n=parent(n))f(n);},
 'descendant':under,
 'descendant-or-self':function(n,f){f(n);under(n,f);},
 'following-sibling':function(n,f){
  if(n.nodeType!==2)while((n=n.nextSibling))f(n);},
 'preceding-sibling':function(n,f){
  if(n.nodeType!==2)while((n=n.previousSibling))f(n);},
 'following':function(n,f){
  if(n.nodeType===2){n=parent(n);if(n)under(n,f);}
  for(;n;n=parent(n))
   for(var c=n.nextSibling;c;c=c.nextSibling){f(c);under(c,f);}},
 'preceding':function(n,f){backwards(n.nodeType===2?parent(n):n,f);},
 'attribute':function(n,f){
  if(n.nodeType!==1)return;
  var a=n.attributes,i;
  for(i=0;i<a.length;i++)
   if(!/^xmlns(:|$)/.test(a[i].name))f(a[i]);},
 'namespace':function(){}};
function before(a,b){
 var x=a.nodeType===2?a.ownerElement:a,y=b.nodeType===2?b.ownerElement:b,l;
 if(x===y){
  if(a.nodeType!==2)return true;
  if(b.nodeType!==2)return false;
  l=[].slice.call(x.attributes).map(function(k){return k.name;});
  return l.indexOf(a.name)<=l.indexOf(b.name);}
 return !!(x.compareDocumentPosition(y)&4);}
/* nodes from several places as a set: each once, in document order */
function order(l){
 var i,seen=new W.Set(l);
 if(seen.size!==l.length)l=Array.from(seen);
 for(i=1;i<l.length;i++)if(!before(l[i-1],l[i])){
  l.sort(function(a,b){return a===b?0:before(a,b)?-1:1;});break;}
 return l;}

/* ---- the parser ---- */
function compile(text,resolve){
 var T=tokens(text),at=0,deep=0;
 function is(v){return T[at][0]==='op'&&T[at][1]===v;}
 function take(v){if(is(v)){at++;return true;}return false;}
 function need(v){if(!take(v))bad();}
 function oper(v){return T[at][0]==='oper'&&T[at][1]===v?(at++,true):false;}
 function made(f,t,p){f.t=t;f.p=!!p;return f;}
 function set(e){if(e.t!=='set')bad();return e;}

 function or(){
  if(++deep>DEEP)bad();
  var a=and(),e;
  while(oper('or')){e=and();a=either(a,e);}
  deep--;
  return a;}
 function either(a,b){return made(function(c){return bool(a(c))||bool(b(c));},'b',a.p||b.p);}
 function both(a,b){return made(function(c){return bool(a(c))&&bool(b(c));},'b',a.p||b.p);}
 function and(){
  var a=equal();
  while(oper('and'))a=both(a,equal());
  return a;}
 function compared(op,a,b){
  return made(function(c){return compare(op,a(c),b(c));},'b',a.p||b.p);}
 function equal(){
  var a=order2();
  for(;;){
   if(take('='))a=compared('=',a,order2());
   else if(take('!='))a=compared('!=',a,order2());
   else return a;}}
 function order2(){
  var a=add(),o;
  for(;;){
   o=T[at][1];
   if(T[at][0]!=='op'||!/^[<>]=?$/.test(o))return a;
   at++;a=compared(o,a,add());}}
 function sum(o,a,b){
  return made(o==='+'?function(c){return num(a(c))+num(b(c));}:
   o==='-'?function(c){return num(a(c))-num(b(c));}:
   o==='*'?function(c){return num(a(c))*num(b(c));}:
   o==='div'?function(c){return num(a(c))/num(b(c));}:
   function(c){return num(a(c))%num(b(c));},'n',a.p||b.p);}
 function add(){
  var a=times();
  for(;;){
   if(take('+'))a=sum('+',a,times());
   else if(take('-'))a=sum('-',a,times());
   else return a;}}
 function times(){
  var a=minus();
  for(;;){
   if(oper('*'))a=sum('*',a,minus());
   else if(oper('div'))a=sum('div',a,minus());
   else if(oper('mod'))a=sum('mod',a,minus());
   else return a;}}
 function minus(){
  var n=0,a;
  while(take('-'))n++;
  a=union();
  return n?made(function(c){var v=num(a(c));return n%2?-v:v;},'n',a.p):a;}
 function joined(a,b){
  set(a);set(b);
  return made(function(c){return order(a(c).concat(b(c)));},'set',a.p||b.p);}
 function union(){
  var a=path();
  while(take('|'))a=joined(a,path());
  return a;}

 /* a path: from the root, the context or a primary expression */
 function starts(){	/* of a step */
  var t=T[at];
  return t[0]==='name'||t[0]==='op'&&/^(@|\.|\.\.|\*)$/.test(t[1]);}
 function primary(){
  var t=T[at],n=T[at+1];
  return t[0]==='num'||t[0]==='str'||t[0]==='op'&&(t[1]==='('||t[1]==='$')||
   t[0]==='name'&&n[0]==='op'&&n[1]==='('&&!own.call(TYPES,t[1]);}
 function path(){
  var from=null,steps=[],root=false,e,l;
  if(primary()){
   e=filtered(value());
   if(!is('/')&&!is('//'))return e;
   from=set(e);
  }else if(is('/')||is('//')){
   root=true;
   if(is('/')){
    at++;
    if(!starts())return made(function(c){return [top(c.n)];},'set');
    steps.push(step());}
  }else if(starts())steps.push(step());
  else bad();
  for(;;){
   if(take('/'))steps.push(step());
   else if(take('//')){
    l=step();
    /* //x is every x below, unless a predicate asks for its place among
       its parent's children */
    if(l.axis==='child'&&!l.preds.some(places))l.axis='descendant';
    else steps.push({axis:'descendant-or-self',test:any,preds:[]});
    steps.push(l);}
   else break;}
  return made(function(c){
   var s=from?from(c):[root?top(c.n):c.n],i;
   for(i=0;i<steps.length&&s.length;i++)s=walk(s,steps[i]);
   return s;},'set',!!from&&from.p);}
 function top(n){
  var p;
  while((p=parent(n)))n=p;
  return n;}
 function places(e){return e.p||e.t==='n';}
 function any(){return true;}
 function preds(){
  var l=[],e;
  while(take('[')){e=or();need(']');l.push(e);}
  return l;}
 function step(){
  var axis='child',t,test,name,i;
  if(take('.'))return {axis:'self',test:any,preds:preds0()};
  if(take('..'))return {axis:'parent',test:any,preds:preds0()};
  if(take('@'))axis='attribute';
  else if(T[at][0]==='name'&&T[at+1][0]==='op'&&T[at+1][1]==='::'){
   axis=T[at][1];at+=2;
   if(!own.call(AXES,axis))bad();}
  t=T[at];
  if(t[0]!=='name')bad();
  at++;
  if(is('(')&&own.call(TYPES,t[1])){
   at++;i=TYPES[t[1]];name=null;
   if(i===7&&T[at][0]==='str')name=T[at++][1];
   need(')');
   test=i===0?any:i===3?function(n){
     var k=n.nodeType;return k===3||k===4;}:
    function(n){return n.nodeType===i&&(name===null||n.nodeName===name);};
  }else test=named(t[1],axis);
  return {axis:axis,test:test,preds:preds()};}
 /* . and .. take no predicate */
 function preds0(){if(is('['))bad();return [];}
 function named(q,axis){
  var kind=axis==='attribute'?2:axis==='namespace'?13:1,i=q.indexOf(':'),
   ns=null,local=q,low,f;
  if(q==='*')return function(n){return n.nodeType===kind;};
  if(i>0){ns=resolve(q.slice(0,i));local=q.slice(i+1);}
  if(local==='*')return function(n){
   return n.nodeType===kind&&(n.namespaceURI||null)===ns;};
  if(kind===2)return function(n){
   return n.nodeType===2&&(n.localName||n.name)===local&&
    (n.namespaceURI||null)===ns;};
  low=local.toLowerCase();
  f=function(n){
   if(n.nodeType!==kind)return false;
   var u=n.namespaceURI;
   /* with no prefix a name is an HTML element's, in an HTML document */
   if(ns===null&&u===HTML)return n.localName===low&&!inXml(n);
   return u===ns&&n.localName===local;};
  f.name1=ns===null?local:null;
  return f;}
 function inXml(n){return (NV.__vitaDocKind(n)&7)>1;}

 function walk(from,s){
  var out=[],i,l,rev=own.call(REVERSE,s.axis),go=WALK[s.axis],n;
  for(i=0;i<from.length;i++){
   n=from[i];
   if(s.axis==='descendant'&&s.test.name1)
    /* the bindings' own search, in C */
    l=[].slice.call(n.getElementsByTagName?
     n.getElementsByTagName(s.test.name1):[]).filter(s.test);
   else{
    l=[];
    go(n,function(x){if(s.test(x))l.push(x);});}
   l=picked(l,s.preds);
   out=i?out.concat(rev?l.reverse():l):rev?l.reverse():l;}
  return from.length>1?order(out):out;}
 function picked(l,ps){
  var i,j,o,v,e;
  for(i=0;i<ps.length&&l.length;i++){
   e=ps[i];o=[];
   for(j=0;j<l.length;j++){
    v=e({n:l[j],i:j+1,l:l.length});
    if(typeof v==='number'?v===j+1:bool(v))o.push(l[j]);}
   l=o;}
  return l;}
 function filtered(e){
  var ps=preds();
  if(!ps.length)return e;
  set(e);
  return made(function(c){return picked(e(c),ps);},'set',e.p);}
 function value(){
  var t=T[at++],e,args;
  if(t[0]==='num'||t[0]==='str')
   return made(function(){return t[1];},t[0]==='num'?'n':'s');
  if(t[1]==='('){e=or();need(')');return e;}
  /* nothing can give a variable a value, and it is the empty string */
  if(t[1]==='$'){
   if(T[at++][0]!=='name')bad();
   return made(function(){return '';},'s');}
  need('(');args=[];
  if(!take(')')){
   do args.push(or());while(take(','));
   need(')');}
  return call(t[1],args);}

 /* ---- functions: what they give, how many arguments, the work ---- */
 function call(name,a){
  var d=own.call(FN,name)?FN[name]:null,f,p;
  if(!d||a.length<d[1]||a.length>d[2])bad();
  if(d[3])a.forEach(set);
  f=d[4];
  p=name==='position'||name==='last'||a.some(function(e){return e.p;});
  return made(function(c){
   return f(c,a.map(function(e){return e(c);}));},d[0],p);}

 var e=or();
 if(T[at][0]!=='end')bad();
 return e;}
var own=Object.prototype.hasOwnProperty;
function one(c,v){return v.length?v[0]:[c.n];}
function nameOf(k){return function(c,v){
 var s=one(c,v),n=s.length?s[0]:null,t=n?n.nodeType:0;
 if(t===7)return k==='namespaceURI'?'':String(n.nodeName);
 if(t!==1&&t!==2)return '';
 if(k==='name')return String(t===2?n.name:
  n.prefix?n.prefix+':'+n.localName:n.localName);
 return String(n[k]||'');};}
function round(x){	/* halves go up */
 return x!==x||!isFinite(x)?x:Math.floor(x+0.5);}
function squash(s){return s.replace(/[ \t\r\n]+/g,' ').replace(/^ | $/g,'');}
var FN={
 'last':['n',0,0,0,function(c){return c.l;}],
 'position':['n',0,0,0,function(c){return c.i;}],
 'count':['n',1,1,1,function(c,v){return v[0].length;}],
 'id':['set',1,1,0,function(c,v){
  var d=c.n.nodeType===9?c.n:c.n.ownerDocument,out=[];
  (isSet(v[0])?v[0].map(textOf).join(' '):str(v[0])).split(/[ \t\r\n]+/)
   .forEach(function(i){var e=i?d.getElementById(i):null;if(e)out.push(e);});
  return order(out);}],
 'local-name':['s',0,1,1,nameOf('localName')],
 'namespace-uri':['s',0,1,1,nameOf('namespaceURI')],
 'name':['s',0,1,1,nameOf('name')],
 'string':['s',0,1,0,function(c,v){return str(one(c,v));}],
 'concat':['s',2,Infinity,0,function(c,v){return v.map(str).join('');}],
 'starts-with':['b',2,2,0,function(c,v){return str(v[0]).indexOf(str(v[1]))===0;}],
 'contains':['b',2,2,0,function(c,v){return str(v[0]).indexOf(str(v[1]))>=0;}],
 'substring-before':['s',2,2,0,function(c,v){
  var s=str(v[0]),i=s.indexOf(str(v[1]));return i>0?s.slice(0,i):'';}],
 'substring-after':['s',2,2,0,function(c,v){
  var s=str(v[0]),t=str(v[1]),i=s.indexOf(t);return i<0?'':s.slice(i+t.length);}],
 'substring':['s',2,3,0,function(c,v){
  var from=round(num(v[1])),to=v.length>2?from+round(num(v[2])):Infinity;
  return Array.from(str(v[0])).filter(function(x,i){
   return i+1>=from&&i+1<to;}).join('');}],
 'string-length':['n',0,1,0,function(c,v){return Array.from(str(one(c,v))).length;}],
 'normalize-space':['s',0,1,0,function(c,v){return squash(str(one(c,v)));}],
 'translate':['s',3,3,0,function(c,v){
  var f=Array.from(str(v[1])),t=Array.from(str(v[2]));
  return Array.from(str(v[0])).map(function(x){
   var i=f.indexOf(x);return i<0?x:i<t.length?t[i]:'';}).join('');}],
 'boolean':['b',1,1,0,function(c,v){return bool(v[0]);}],
 'not':['b',1,1,0,function(c,v){return !bool(v[0]);}],
 'true':['b',0,0,0,function(){return true;}],
 'false':['b',0,0,0,function(){return false;}],
 'lang':['b',1,1,0,function(c,v){
  var w=str(v[0]).toLowerCase(),n=c.n,l;
  for(;n;n=parent(n))if(n.nodeType===1){
   l=n.getAttribute('xml:lang');
   if(l!==null){l=l.toLowerCase();return l===w||l.indexOf(w+'-')===0;}}
  return false;}],
 'number':['n',0,1,0,function(c,v){return num(one(c,v));}],
 'sum':['n',1,1,1,function(c,v){
  return v[0].reduce(function(a,n){return a+num(textOf(n));},0);}],
 'floor':['n',1,1,0,function(c,v){return Math.floor(num(v[0]));}],
 'ceiling':['n',1,1,0,function(c,v){return Math.ceil(num(v[0]));}],
 'round':['n',1,1,0,function(c,v){return round(num(v[0]));}]};

/* compile(text, resolve): a function of a node; it throws 'syntax' where the
   text is no expression, and what resolve throws for a prefix. num, str and
   bool are its conversions. */
NV.__vitaXPath={compile:function(text,resolve){
 var e=compile(text,resolve);
 return function(n){return e({n:n,i:1,l:1});};},
 num:num,str:str,bool:bool};
})();
