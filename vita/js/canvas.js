/*
 * Copyright 2026 VitaSurf contributors
 *
 * This file is part of VitaSurf, a PS Vita port of NetSurf.
 * Licensed under the GNU General Public License version 2.
 */

/*
 * The 2D canvas (VitaSurf), a unit that runs the first time a page gets a
 * context or touches one of these interfaces (lazy.js):
 * CanvasRenderingContext2D and OffscreenCanvas's, CanvasGradient,
 * CanvasPattern, Path2D, TextMetrics, ImageData, ImageBitmap,
 * ImageBitmapRenderingContext, OffscreenCanvas and createImageBitmap.
 *
 * It keeps a context's state, turns curves into lines, and hands paths,
 * text and pictures to vita/js/canvas.c, which draws them into the bitmap
 * the renderer paints for the element. A path is kept in the canvas's own
 * pixels, the transform applied as each part of it is added, as the
 * standard has it; a Path2D keeps what was asked for and becomes such a
 * path when it is drawn. An OffscreenCanvas and an ImageBitmap are canvas
 * elements the page never sees.
 */
(function(){
'use strict';
var W=window,D=W.document;
var nPath=NV.__vitaCanvasPath,nClip=NV.__vitaCanvasClip,nHit=NV.__vitaCanvasHit,
 nText=NV.__vitaCanvasText,nMeasure=NV.__vitaCanvasMeasure,
 nImage=NV.__vitaCanvasImage,nSize=NV.__vitaCanvasImageSize,
 nRead=NV.__vitaCanvasRead,nWrite=NV.__vitaCanvasWrite,
 nEncode=NV.__vitaCanvasEncode,nDrop=NV.__vitaCanvasDrop,
 nColour=NV.__vitaCssColour;
var make=NV.__vitaCanvasMake,ET=REAL.EventTarget,Blob=REAL.Blob,DOMException=REAL.DOMException;
var getAttr=REAL.Element.prototype.getAttribute,setAttr=REAL.Element.prototype.setAttribute;
var computed=W.getComputedStyle,later=W.setTimeout;
var PI2=2*Math.PI;

/* What an object holds, in a private field put on it from outside: a page
   sees none of it, and it is quicker to reach than a WeakMap. */
var hold,held;
(function(){
 class Same{constructor(o){return o;}}
 class Holder extends Same{
  #v;
  constructor(o,v){super(o);this.#v=v;}
  static of(o){return typeof o==='object'&&o!==null&&#v in o?o.#v:undefined;}}
 hold=function(o,v){new Holder(o,v);return o;};
 held=Holder.of;})();

/* ---- WebIDL ---- */
function members(proto,obj){
 Object.getOwnPropertyNames(obj).forEach(function(k){
  var d=Object.getOwnPropertyDescriptor(obj,k);
  d.enumerable=true;d.configurable=true;
  if(d.get)Object.defineProperty(d.get,'name',{value:'get '+k});
  if(d.set)Object.defineProperty(d.set,'name',{value:'set '+k});
  Object.defineProperty(proto,k,d);});}
function iface(name,parent){
 var F=function(){throw new TypeError('Illegal constructor');};
 Object.defineProperty(F,'name',{value:name});
 if(parent)F.prototype=Object.create(parent,{constructor:{value:F,writable:true,configurable:true}});
 return F;}
function self(o,kind){
 var p=held(o);
 if(!p||p.kind!==kind)throw new TypeError('Illegal invocation');
 return p;}
function fail(name,on,msg){return "Failed to execute '"+name+"' on '"+on+"': "+msg;}
function need(args,n,name,on){
 if(args.length<n)throw new TypeError(fail(name,on,n+' argument'+(n===1?'':'s')+
  ' required, but only '+args.length+' present.'));}
function ex(name,msg){return new DOMException(msg,name);}
function long(v){v=+v;return isFinite(v)?v|0:0;}

/* ---- colours ---- */
var COLOURS=new Map();
/* a colour as the rasteriser takes one, 0xRRGGBBAA, or -1 */
function colourOf(text){
 var c=COLOURS.get(text);
 if(c!==undefined)return c;
 c=/^\s*transparent\s*$/i.test(text)?0:nColour(text,true);
 c=c<0?-1:(c%16777216)*256+Math.floor(c/16777216);
 if(COLOURS.size>=512)COLOURS.clear();
 COLOURS.set(text,c);
 return c;}
function hex2(n){return (n<16?'0':'')+n.toString(16);}
/* and back as fillStyle gives it */
function colourText(c){
 var a=c%256,r=Math.floor(c/16777216),g=Math.floor(c/65536)%256,b=Math.floor(c/256)%256,t;
 if(a===255)return '#'+hex2(r)+hex2(g)+hex2(b);
 t=Math.round(a/255*100)/100;
 if(Math.round(t*255)!==a)t=Math.round(a/255*1000)/1000;
 return 'rgba('+r+', '+g+', '+b+', '+t+')';}

/* ---- paths ---- */
/*
 * Points in canvas pixels, one subpath after another, and how many each
 * has, negative once closed. Kept in arrays that grow, as a page that
 * never begins a new path draws all of it each time.
 */
function Path(){
 this.pts=new Float64Array(64);this.np=0;
 this.cnt=new Int32Array(8);this.ns=0;
 this.open=false;	/* the last subpath takes more points */
 this.has=false;	/* there is a subpath, perhaps of no point yet */
 this.sx=0;this.sy=0;	/* where it began */
 this.x=0;this.y=0;}	/* and where it is */
Path.prototype={
 clear:function(){this.np=0;this.ns=0;this.open=false;this.has=false;},
 point:function(x,y){
  var n=this.np,a;
  if(n+2>this.pts.length){a=new Float64Array(this.pts.length*2);a.set(this.pts);this.pts=a;}
  this.pts[n]=x;this.pts[n+1]=y;this.np=n+2;
  this.cnt[this.ns-1]++;},
 move:function(x,y){this.open=false;this.has=true;this.sx=this.x=x;this.sy=this.y=y;},
 begin:function(){
  var a;
  if(this.ns===this.cnt.length){a=new Int32Array(this.ns*2);a.set(this.cnt);this.cnt=a;}
  this.cnt[this.ns++]=0;this.open=true;
  this.point(this.sx,this.sy);},
 line:function(x,y){
  if(!this.has){this.move(x,y);return;}
  if(!this.open)this.begin();
  this.point(x,y);this.x=x;this.y=y;},
 quad:function(x1,y1,x,y){
  if(!this.has)this.move(x1,y1);
  var x0=this.x,y0=this.y,i,t,u,
   n=Math.ceil(Math.sqrt(Math.hypot(x0-2*x1+x,y0-2*y1+y)*5));
  if(n>128)n=128;
  for(i=0;i<=n;i++){t=i===0?0.002/n:i===n?1-0.002/n:i/n;u=1-t;
   this.line(u*u*x0+2*u*t*x1+t*t*x,u*u*y0+2*u*t*y1+t*t*y);}
  this.line(x,y);},
 cubic:function(x1,y1,x2,y2,x,y){
  if(!this.has)this.move(x1,y1);
  var x0=this.x,y0=this.y,i,t,u,a,b,c,d,
   n=Math.ceil(Math.sqrt(15*Math.max(Math.hypot(x0-2*x1+x2,y0-2*y1+y2),
    Math.hypot(x1-2*x2+x,y1-2*y2+y))));
  if(n>160)n=160;
  for(i=0;i<=n;i++){t=i===0?0.002/n:i===n?1-0.002/n:i/n;u=1-t;a=u*u*u;b=3*u*u*t;c=3*u*t*t;d=t*t*t;
   this.line(a*x0+b*x1+c*x2+d*x,a*y0+b*y1+c*y2+d*y);}
  this.line(x,y);},
 close:function(){
  if(this.open){this.cnt[this.ns-1]*=-1;this.open=false;}
  this.x=this.sx;this.y=this.sy;},
 points:function(){return this.pts.subarray(0,this.np);},
 counts:function(){return this.cnt.subarray(0,this.ns);}};

/* What a context and a Path2D both have: each part of a path, put into
   the path p through the matrix m. */
function sweep(a0,a1,ccw){
 /* how far round an arc goes, as the standard has it */
 var d=a1-a0;
 if(!ccw&&d>=PI2)return PI2;
 if(ccw&&-d>=PI2)return -PI2;
 d%=PI2;
 if(!ccw&&d<0)d+=PI2;
 if(ccw&&d>0)d-=PI2;
 return d;}
function arcTo2(p,m,x,y,rx,ry,rot,a0,span,skip){
 var co=rot?Math.cos(rot):1,si=rot?Math.sin(rot):0,i,t,u,v,X,Y,n,
  r=Math.max(Math.abs(rx)*Math.hypot(m[0],m[1]),Math.abs(ry)*Math.hypot(m[2],m[3]));
 n=r>0.2?Math.ceil(Math.abs(span)/(2*Math.acos(1-Math.min(0.04/r,0.5)))):1;
 if(n>720)n=720;if(n<1)n=1;
 /* a point just in from each end, so a wide line leaves and joins an arc
    the way the arc goes there and not its first chord */
 for(i=skip?1:0;i<=n+2;i++){
  t=a0+span*(i===0?0:i===1?0.002/n:i===n+1?1-0.002/n:i===n+2?1:(i-1)/n);
  u=rx*Math.cos(t);v=ry*Math.sin(t);
  X=x+u*co-v*si;Y=y+u*si+v*co;
  p.line(m[0]*X+m[2]*Y+m[4],m[1]*X+m[3]*Y+m[5]);}}
function undo(m){
 var d=m[0]*m[3]-m[1]*m[2];
 if(!(Math.abs(d)>1e-12))return null;
 return [m[3]/d,-m[1]/d,-m[2]/d,m[0]/d,(m[2]*m[5]-m[3]*m[4])/d,(m[1]*m[4]-m[0]*m[5])/d];}
var PARTS={
 M:function(p,m,x,y){p.move(m[0]*x+m[2]*y+m[4],m[1]*x+m[3]*y+m[5]);},
 L:function(p,m,x,y){p.line(m[0]*x+m[2]*y+m[4],m[1]*x+m[3]*y+m[5]);},
 Q:function(p,m,a,b,x,y){p.quad(m[0]*a+m[2]*b+m[4],m[1]*a+m[3]*b+m[5],
  m[0]*x+m[2]*y+m[4],m[1]*x+m[3]*y+m[5]);},
 C:function(p,m,a,b,c,d,x,y){p.cubic(m[0]*a+m[2]*b+m[4],m[1]*a+m[3]*b+m[5],
  m[0]*c+m[2]*d+m[4],m[1]*c+m[3]*d+m[5],m[0]*x+m[2]*y+m[4],m[1]*x+m[3]*y+m[5]);},
 Z:function(p){p.close();},
 E:function(p,m,x,y,rx,ry,rot,a0,a1,ccw){arcTo2(p,m,x,y,rx,ry,rot,a0,sweep(a0,a1,ccw),false);},
 R:function(p,m,x,y,w,h){
  PARTS.M(p,m,x,y);
  PARTS.L(p,m,x+w,y);PARTS.L(p,m,x+w,y+h);PARTS.L(p,m,x,y+h);
  p.close();},
 T:function(p,m,x1,y1,x2,y2,r){
  var i=undo(m),x0,y0;
  if(!p.has)PARTS.M(p,m,x1,y1);
  if(!i)return;
  x0=i[0]*p.x+i[2]*p.y+i[4];y0=i[1]*p.x+i[3]*p.y+i[5];
  var ax=x0-x1,ay=y0-y1,bx=x2-x1,by=y2-y1,la=Math.hypot(ax,ay),lb=Math.hypot(bx,by),
   cross=ax*by-ay*bx,dot,half,t,cx,cy,d,a0,a1;
  if(!(la>1e-9&&lb>1e-9&&r>0)||Math.abs(cross)<1e-9*la*lb){PARTS.L(p,m,x1,y1);return;}
  ax/=la;ay/=la;bx/=lb;by/=lb;
  dot=Math.max(-1,Math.min(1,ax*bx+ay*by));half=Math.acos(dot)/2;
  t=r/Math.tan(half);d=r/Math.sin(half);
  cx=ax+bx;cy=ay+by;la=Math.hypot(cx,cy);
  cx=x1+cx/la*d;cy=y1+cy/la*d;
  a0=Math.atan2(y1+ay*t-cy,x1+ax*t-cx);a1=Math.atan2(y1+by*t-cy,x1+bx*t-cx);
  arcTo2(p,m,cx,cy,r,r,0,a0,sweep(a0,a1,cross>0),false);},
 O:function(p,m,x,y,w,h,r){
  /* r: eight radii, across and down of each corner clockwise from the
     top left, for w and h that are not negative */
  var q=Math.PI/2;
  PARTS.M(p,m,x+r[0],y);
  PARTS.L(p,m,x+w-r[2],y);
  if(r[2]>0&&r[3]>0)arcTo2(p,m,x+w-r[2],y+r[3],r[2],r[3],0,-q,q,true);
  PARTS.L(p,m,x+w,y+h-r[5]);
  if(r[4]>0&&r[5]>0)arcTo2(p,m,x+w-r[4],y+h-r[5],r[4],r[5],0,0,q,true);
  PARTS.L(p,m,x+r[6],y+h);
  if(r[6]>0&&r[7]>0)arcTo2(p,m,x+r[6],y+h-r[7],r[6],r[7],0,q,q,true);
  PARTS.L(p,m,x,y+r[1]);
  if(r[0]>0&&r[1]>0)arcTo2(p,m,x+r[0],y+r[1],r[0],r[1],0,2*q,q,true);
  p.close();PARTS.M(p,m,x,y);}};

function radii(v,on){
 var list=v===undefined?[0]:typeof v==='object'&&v!==null&&typeof v[Symbol.iterator]==='function'?
  arrayFrom(v):[v],out=[],i,a,b,q;
 if(list.length<1||list.length>4)throw new RangeError(fail('roundRect',on,
  list.length+' radii provided. Between one and four radii are necessary.'));
 for(i=0;i<list.length;i++){
  q=list[i];
  if(typeof q==='object'&&q!==null){a=q.x===undefined?0:+q.x;b=q.y===undefined?0:+q.y;}
  else a=b=+q;
  if(!isFinite(a)||!isFinite(b))return null;
  if(a<0||b<0)throw new RangeError(fail('roundRect',on,'Radius value '+(a<0?a:b)+' is negative.'));
  out.push([a,b]);}
 if(out.length===1)out=[out[0],out[0],out[0],out[0]];
 else if(out.length===2)out=[out[0],out[1],out[0],out[1]];
 else if(out.length===3)out=[out[0],out[1],out[2],out[1]];
 return out;}

/* The path methods, for a prototype whose objects put(this) gives a
   function to add a part with. */
function pathMethods(on,add){
 function finite(a,n){
  for(var i=0;i<n;i++)if(!isFinite(a[i]))return false;
  return true;}
 return {
 closePath:function(){add(this,'Z',[]);},
 moveTo:function(x,y){need(arguments,2,'moveTo',on);
  x=+x;y=+y;if(isFinite(x)&&isFinite(y))add(this,'M',[x,y]);},
 lineTo:function(x,y){need(arguments,2,'lineTo',on);
  x=+x;y=+y;if(isFinite(x)&&isFinite(y))add(this,'L',[x,y]);},
 quadraticCurveTo:function(cpx,cpy,x,y){need(arguments,4,'quadraticCurveTo',on);
  var a=[+cpx,+cpy,+x,+y];if(finite(a,4))add(this,'Q',a);},
 bezierCurveTo:function(cp1x,cp1y,cp2x,cp2y,x,y){need(arguments,6,'bezierCurveTo',on);
  var a=[+cp1x,+cp1y,+cp2x,+cp2y,+x,+y];if(finite(a,6))add(this,'C',a);},
 arcTo:function(x1,y1,x2,y2,radius){need(arguments,5,'arcTo',on);
  var a=[+x1,+y1,+x2,+y2,+radius];if(!finite(a,5))return;
  if(a[4]<0)throw ex('IndexSizeError',fail('arcTo',on,'The radius provided ('+a[4]+') is negative.'));
  add(this,'T',a);},
 rect:function(x,y,w,h){need(arguments,4,'rect',on);
  var a=[+x,+y,+w,+h];if(finite(a,4))add(this,'R',a);},
 roundRect:function(x,y,w,h){need(arguments,4,'roundRect',on);
  var a=[+x,+y,+w,+h],r=radii(arguments[4],on),t,s,i;
  if(!r||!finite(a,4))return;
  /* the corners the right way round, whichever way it is drawn */
  if(a[2]<0){a[0]+=a[2];a[2]=-a[2];t=r[0];r[0]=r[1];r[1]=t;t=r[2];r[2]=r[3];r[3]=t;}
  if(a[3]<0){a[1]+=a[3];a[3]=-a[3];t=r[0];r[0]=r[3];r[3]=t;t=r[1];r[1]=r[2];r[2]=t;}
  s=Math.min(1,a[2]/(r[0][0]+r[1][0]),a[2]/(r[3][0]+r[2][0]),
   a[3]/(r[0][1]+r[3][1]),a[3]/(r[1][1]+r[2][1]));
  if(!(s<1))s=1;
  t=[];for(i=0;i<4;i++)t.push(r[i][0]*s,r[i][1]*s);
  add(this,'O',[a[0],a[1],a[2],a[3],t]);},
 arc:function(x,y,radius,startAngle,endAngle){need(arguments,5,'arc',on);
  var a=[+x,+y,+radius,+radius,0,+startAngle,+endAngle,!!arguments[5]];
  if(!finite(a,7))return;
  if(a[2]<0)throw ex('IndexSizeError',fail('arc',on,'The radius provided ('+a[2]+') is negative.'));
  add(this,'E',a);},
 ellipse:function(x,y,radiusX,radiusY,rotation,startAngle,endAngle){need(arguments,7,'ellipse',on);
  var a=[+x,+y,+radiusX,+radiusY,+rotation,+startAngle,+endAngle,!!arguments[7]];
  if(!finite(a,7))return;
  if(a[2]<0)throw ex('IndexSizeError',fail('ellipse',on,'The major-axis radius provided ('+a[2]+') is negative.'));
  if(a[3]<0)throw ex('IndexSizeError',fail('ellipse',on,'The minor-axis radius provided ('+a[3]+') is negative.'));
  add(this,'E',a);}};}

/* ---- Path2D ---- */
/* its parts: [name, arguments], and [] and a matrix for a path added */
var SAME=[1,0,0,1,0,0];
/* SVG's path data, as far as it is good */
function svgParts(d,out){
 var at=0,len=d.length,cmd='',x=0,y=0,sx=0,sy=0,px=0,py=0,last='',n,a,rel,up;
 var NUM=/[\s,]*([-+]?(?:\d+\.?\d*|\.\d+)(?:[eE][-+]?\d+)?)/y,FLAG=/[\s,]*([01])/y,
  CMD=/[\s,]*([MmLlHhVvCcSsQqTtAaZz])/y;
 var COUNT={M:2,L:2,H:1,V:1,C:6,S:4,Q:4,T:2,A:7,Z:0};
 function num(re){re.lastIndex=at;var r=re.exec(d);if(!r)return null;at=re.lastIndex;return +r[1];}
 while(at<len){
  CMD.lastIndex=at;n=CMD.exec(d);
  if(n){cmd=n[1];at=CMD.lastIndex;}
  else{
   if(!cmd||cmd==='Z'||cmd==='z')return;
   if(cmd==='M')cmd='L';else if(cmd==='m')cmd='l';}
  up=cmd.toUpperCase();rel=cmd!==up;
  if(!last&&up!=='M')return;
  a=[];
  for(n=0;n<COUNT[up];n++){
   var v=num(up==='A'&&(n===3||n===4)?FLAG:NUM);
   if(v===null)return;
   a.push(v);}
  if(rel){
   if(up==='H')a[0]+=x;else if(up==='V')a[0]+=y;
   else if(up==='A'){a[5]+=x;a[6]+=y;}
   else for(n=0;n<a.length;n+=2){a[n]+=x;a[n+1]+=y;}}
  switch(up){
  case 'M':out.push(['M',a]);sx=a[0];sy=a[1];x=sx;y=sy;break;
  case 'L':out.push(['L',a]);x=a[0];y=a[1];break;
  case 'H':x=a[0];out.push(['L',[x,y]]);break;
  case 'V':y=a[0];out.push(['L',[x,y]]);break;
  case 'S':a=last==='C'||last==='S'?[2*x-px,2*y-py].concat(a):[x,y].concat(a);
   /* falls through */
  case 'C':out.push(['C',a]);px=a[2];py=a[3];x=a[4];y=a[5];break;
  case 'T':a=last==='Q'||last==='T'?[2*x-px,2*y-py].concat(a):[x,y].concat(a);
   /* falls through */
  case 'Q':out.push(['Q',a]);px=a[0];py=a[1];x=a[2];y=a[3];break;
  case 'A':svgArc(x,y,a,out);x=a[5];y=a[6];break;
  case 'Z':out.push(['Z',[]]);x=sx;y=sy;break;}
  last=up;}}
function svgArc(x0,y0,a,out){
 var rx=Math.abs(a[0]),ry=Math.abs(a[1]),phi=a[2]*Math.PI/180,x=a[5],y=a[6];
 if(x===x0&&y===y0)return;
 if(!(rx>0&&ry>0)){out.push(['L',[x,y]]);return;}
 var co=Math.cos(phi),si=Math.sin(phi),dx=(x0-x)/2,dy=(y0-y)/2,
  u=co*dx+si*dy,v=-si*dx+co*dy,l=u*u/(rx*rx)+v*v/(ry*ry),k,cu,cv,cx,cy,t0,t1;
 if(l>1){l=Math.sqrt(l);rx*=l;ry*=l;}
 k=(rx*rx*ry*ry-rx*rx*v*v-ry*ry*u*u)/(rx*rx*v*v+ry*ry*u*u);
 k=Math.sqrt(Math.max(0,k))*(!!a[3]===!!a[4]?-1:1);
 cu=k*rx*v/ry;cv=-k*ry*u/rx;
 cx=co*cu-si*cv+(x0+x)/2;cy=si*cu+co*cv+(y0+y)/2;
 t0=Math.atan2((v-cv)/ry,(u-cu)/rx);t1=Math.atan2((-v-cv)/ry,(-u-cu)/rx);
 out.push(['E',[cx,cy,rx,ry,phi,t0,t1,!a[4]]]);
 out.push(['L',[x,y]]);}
function Path2D(path){
 if(!new.target)throw new TypeError("Failed to construct 'Path2D': Please use the 'new' operator, this DOM object constructor cannot be called as a function.");
 var p={kind:'Path2D',parts:[],path:null,m:null},from;
 if(path!==undefined){
  from=held(path);
  if(from&&from.kind==='Path2D')p.parts=from.parts.slice();
  else svgParts(String(path),p.parts);}
 hold(this,p);}
function partAdd(o,k,a){var p=self(o,'Path2D');p.parts.push([k,a]);p.path=null;}
members(Path2D.prototype,{
 addPath:function(path){
  need(arguments,1,'addPath','Path2D');
  var p=self(this,'Path2D'),from=held(path),m=matrixOf(arguments[1]);
  if(!from||from.kind!=='Path2D')throw new TypeError(fail('addPath','Path2D',"parameter 1 is not of type 'Path2D'."));
  if(!m.every(isFinite))return;
  p.parts.push([null,m,from.parts.slice()]);p.path=null;}});
members(Path2D.prototype,pathMethods('Path2D',partAdd));
function times(m,n){
 return [m[0]*n[0]+m[2]*n[1],m[1]*n[0]+m[3]*n[1],m[0]*n[2]+m[2]*n[3],m[1]*n[2]+m[3]*n[3],
  m[0]*n[4]+m[2]*n[5]+m[4],m[1]*n[4]+m[3]*n[5]+m[5]];}
function trace(parts,path,m){
 var i,q,a;
 for(i=0;i<parts.length;i++){
  q=parts[i];a=q[1];
  if(q[0]===null){trace(q[2],path,times(m,a));continue;}
  PARTS[q[0]](path,m,a[0],a[1],a[2],a[3],a[4],a[5],a[6],a[7]);}}
/* a Path2D through a context's transform, kept for the next time */
function traced(p,m){
 if(p.path&&p.m.every(function(v,i){return v===m[i];}))return p.path;
 p.path=new Path();p.m=m.slice();
 trace(p.parts,p.path,m);
 return p.path;}
/* a DOMMatrixInit as six numbers */
function matrixOf(o){
 if(o===undefined||o===null)return SAME.slice();
 if(typeof o!=='object')throw new TypeError("The provided value is not of type 'DOMMatrixInit'.");
 function v(a,b,d){var x=o[a];if(x===undefined)x=o[b];return x===undefined?d:+x;}
 return [v('a','m11',1),v('b','m12',0),v('c','m21',0),v('d','m22',1),v('e','m41',0),v('f','m42',0)];}

/* ---- gradients and patterns ---- */
var CanvasGradient=iface('CanvasGradient'),CanvasPattern=iface('CanvasPattern');
members(CanvasGradient.prototype,{
 addColorStop:function(offset,color){
  need(arguments,2,'addColorStop','CanvasGradient');
  var p=self(this,'gradient'),o=+offset,c,i;
  if(!isFinite(o))throw new TypeError(fail('addColorStop','CanvasGradient','The provided double value is non-finite.'));
  if(o<0||o>1)throw ex('IndexSizeError',fail('addColorStop','CanvasGradient','The provided value ('+o+') is outside the range (0.0, 1.0).'));
  c=colourOf(String(color));
  if(c<0)throw ex('SyntaxError',fail('addColorStop','CanvasGradient',"The value provided ('"+color+"') could not be parsed as a color."));
  for(i=p.stops.length;i>0&&p.stops[i-2]>o;i-=2);
  p.stops.splice(i,0,o,c);}});
members(CanvasPattern.prototype,{
 setTransform:function(){
  var p=self(this,'pattern'),m=matrixOf(arguments[0]);
  p.m=m;}});
function gradient(kind,g){
 return hold(Object.create(CanvasGradient.prototype),{kind:'gradient',g:[kind].concat(g),stops:[]});}

/* ---- where a picture comes from ---- */
var TAINTED='The canvas has been tainted by cross-origin data.';
/* what to draw for a source: {node, w, h, tainted}, or null for nothing
   yet; what is no picture, or a broken one, throws */
function source(v,name,on,odd){
 var p=heldAny(v),t,w,h,size;
 if(p&&(p.kind==='ImageBitmap'||p.kind==='OffscreenCanvas')){
  if(!p.node)throw ex('InvalidStateError',fail(name,on,p.kind==='ImageBitmap'?'The image source is detached.':
   'The image source is detached.'));
  w=num(p.node,'width',0);h=num(p.node,'height',0);
  if(!(w>0&&h>0))throw ex('InvalidStateError',fail(name,on,'The image argument is a canvas element with a width or height of 0.'));
  return {node:p.node,w:w,h:h,tainted:p.stained(),copy:p.kind!=='ImageBitmap'};}
 t=v&&typeof v==='object'?v.tagName:undefined;
 if(t==='CANVAS'){
  w=v.width;h=v.height;
  if(!(w>0&&h>0))throw ex('InvalidStateError',fail(name,on,'The image argument is a canvas element with a width or height of 0.'));
  return {node:v,w:w,h:h,tainted:isTainted(v),copy:true};}
 if(t==='VIDEO'){
  size=nSize(v);
  if(!size||!(v.videoWidth>0))return null;
  return {node:v,w:v.videoWidth,h:v.videoHeight,tainted:foreign(v,v.currentSrc),copy:true};}
 if(t==='IMG'||(typeof t==='string'&&t.toLowerCase()==='image'&&'href' in v)){
  if(t==='IMG'){
   if(!v.complete)return null;
   w=v.naturalWidth;h=v.naturalHeight;
   if(w===0&&v.getAttribute('src'))
    throw ex('InvalidStateError',fail(name,on,'The HTMLImageElement provided is in the \'broken\' state.'));}
  size=nSize(v);
  if(!size)return null;
  if(!(w>0)){w=size[0];h=size[1];}
  return {node:v,w:w,h:h,tainted:foreign(v,t==='IMG'?v.currentSrc:v.href.baseVal),copy:false};}
 throw new TypeError(odd||fail(name,on,"The provided value is not of type '(CSSImageValue or HTMLCanvasElement or HTMLImageElement or HTMLVideoElement or ImageBitmap or OffscreenCanvas or SVGImageElement or VideoFrame)'."));}
/* whether a picture is another origin's, and did not say it may be read */
function foreign(e,url){
 if(getAttr.call(e,'crossorigin')!==null)return false;
 url=String(url||'');
 if(!url||/^(?:data|blob):/i.test(url))return false;
 try{return new REAL.URL(url,D.baseURI).origin!==W.origin&&W.origin!=='null';}
 catch(x){return true;}}
var TAINT=new WeakSet();
function isTainted(node){return TAINT.has(node);}
function num(node,a,d){
 var v=parseInt(getAttr.call(node,a),10);
 return v>=0&&v<=2147483647?v:d;}
function copyOf(src,sx,sy,sw,sh,w,h,flip,smooth){
 /* a canvas of its own with that part of a source drawn over it */
 var c=make(w,h);
 nImage(c,src.node,sx/src.w,sy/src.h,sw/src.w,sh/src.h,
  flip?[w,0,0,-h,0,h]:[w,0,0,h,0,0],smooth!==false,null);
 if(src.tainted)TAINT.add(c);
 return c;}

/* ---- fonts ---- */
var FONTS=new Map(),GENERIC={'sans-serif':0,'serif':1,'monospace':2,'cursive':3,
 'fantasy':4,'system-ui':0,'ui-sans-serif':0,'ui-serif':1,'ui-monospace':2,'ui-rounded':0,'math':1,'emoji':0};
var SIZES={'xx-small':9,'x-small':10,small:13,medium:16,large:18,'x-large':24,'xx-large':32,'xxx-large':48};
var UNITS={px:1,pt:4/3,pc:16,'in':96,cm:96/2.54,mm:96/25.4,q:96/101.6};
var FONT=/^((?:[a-z0-9.+-]+(?:\s+-?[\d.]+(?:deg|rad|grad|turn))?\s+)*?)(xx-small|x-small|small|medium|large|x-large|xx-large|xxx-large|smaller|larger|\+?(?:\d+\.?\d*|\.\d+)(?:e[-+]?\d+)?(?:[a-z]+|%))(\s*\/\s*[a-z0-9.%+-]+)?(?:\s+|(?=["']))(\S.*)$/i;
function families(text){
 /* each family, a quoted one's quotes gone, or null if it is no list */
 var out=[],re=/\s*(?:"((?:[^"\\]|\\.)*)"|'((?:[^'\\]|\\.)*)'|((?:[\w-]|[^\x00-\x7f]|\\.)+(?:\s+(?:[\w-]|[^\x00-\x7f]|\\.)+)*))\s*(,|$)/y,r,at=0;
 do{
  re.lastIndex=at;r=re.exec(text);
  if(!r)return null;
  at=re.lastIndex;
  if(r[3]!==undefined){
   if(/(?:^|\s)(?:\d|-\d|--)/.test(r[3]))return null;
   out.push({name:r[3].replace(/\s+/g,' '),quoted:false});}
  else out.push({name:r[1]!==undefined?r[1]:r[2],quoted:true});
 }while(r[4]===',');
 return at===text.length?out:null;}
function fontOf(text,base){
 var key=text+'|'+base,f=FONTS.get(key),r,q,words,i,w,size,unit,style='',weight='',variant='',stretch='',fam;
 if(f!==undefined)return f;
 f=null;
 r=FONT.exec(text.trim());
 parse:if(r&&(fam=families(r[4]))){
  words=r[1].trim();words=words?words.split(/\s+/):[];
  for(i=0;i<words.length;i++){
   w=words[i].toLowerCase();
   if(w==='normal')continue;
   if((w==='italic'||w==='oblique')&&!style)style=w;
   else if(style==='oblique'&&/^-?[\d.]+(deg|rad|grad|turn)$/.test(w))continue;
   else if(w==='small-caps'&&!variant)variant=w;
   else if(/^(?:bold|bolder|lighter)$/.test(w)&&!weight)weight=w==='lighter'?'100':w==='bolder'?'bold':w;
   else if(/^\d+(?:\.\d+)?$/.test(w)&&+w>=1&&+w<=1000&&!weight)weight=+w===700?'bold':+w===400?'normal':w;
   else if(/^(?:ultra-|extra-|semi-)?(?:condensed|expanded)$/.test(w)&&!stretch)stretch=w;
   else break parse;}
  w=r[2].toLowerCase();
  if(SIZES[w]!==undefined)size=SIZES[w];
  else if(w==='smaller')size=base/1.2;
  else if(w==='larger')size=base*1.2;
  else{
   q=/^\+?([\d.]+(?:e[-+]?\d+(?![a-z]))?)([a-z%]+)$/.exec(w);
   if(!q)break parse;
   unit=q[2];size=+q[1];
   if(UNITS[unit])size*=UNITS[unit];
   else if(unit==='em')size*=base;
   else if(unit==='%')size*=base/100;
   else if(unit==='rem')size*=parseFloat(computed(D.documentElement).fontSize)||16;
   else if(unit==='ex'||unit==='ch')size*=base/2;
   else if(unit==='vw')size*=W.innerWidth/100;
   else if(unit==='vh')size*=W.innerHeight/100;
   else break parse;}
  if(!isFinite(size))break parse;
  size=Math.round(size*1e4)/1e4;
  f={size:size,names:[],family:1,weight:weight==='bold'?700:weight&&weight!=='normal'?+weight:400,
   italic:style?1:0,
   text:(style?'italic ':'')+(weight&&weight!=='normal'?weight+' ':'')+(variant?variant+' ':'')+
    size+'px '+fam.map(function(n){
     return !/^-?(?:[a-z_]|[^\x00-\x7f])(?:[\w-]|[^\x00-\x7f])*$/i.test(n.name)?JSON.stringify(n.name):
      n.quoted&&GENERIC[n.name.toLowerCase()]!==undefined?JSON.stringify(n.name):n.name;}).join(', ')};
  for(i=0;i<fam.length;i++){
   w=fam[i].name.toLowerCase();
   if(!fam[i].quoted&&GENERIC[w]!==undefined){f.family=GENERIC[w];break;}
   f.names.push(fam[i].name);}
  if(i===fam.length){
   /* no generic one: what a page's own style falls back to */
   w=f.names.join(' ');
   f.family=/mono|courier|consolas|menlo/i.test(w)?2:/times|georgia|serif/i.test(w)&&!/sans/i.test(w)?1:0;}
  f.names=f.names.join('\n');}
 if(FONTS.size>=256)FONTS.clear();
 FONTS.set(key,f);
 return f;}

/* ---- the context ---- */
var OPS=['source-over','source-in','source-out','source-atop','destination-over',
 'destination-in','destination-out','destination-atop','xor','copy','lighter',
 'multiply','screen','overlay','darken','lighten','color-dodge','color-burn',
 'hard-light','soft-light','difference','exclusion','hue','saturation','color',
 'luminosity'],OP_CLEAR=OPS.length;
var OP_OF=Object.create(null);
OPS.forEach(function(n,i){OP_OF[n]=i;});
var CAPS={butt:0,round:1,square:2},JOINS={miter:0,round:1,bevel:2},
 ALIGNS={start:0,left:0,center:1,right:2,end:2},
 BASES={alphabetic:0,top:1,middle:2,bottom:3,hanging:4,ideographic:5};
var BASE_FONT;
function State(){
 this.m=SAME;this.fill='#000000';this.fillC=0xff;this.stroke='#000000';this.strokeC=0xff;
 this.alpha=1;this.op=0;this.clip=null;
 this.shadow=0;this.shadowText='rgba(0, 0, 0, 0)';this.shadowX=0;this.shadowY=0;this.shadowBlur=0;
 this.width=1;this.cap='butt';this.join='miter';this.miter=10;this.dash=null;this.dashAt=0;
 this.font=BASE_FONT||(BASE_FONT=fontOf('10px sans-serif',10));
 this.align='start';this.base='alphabetic';this.dir='inherit';
 this.letter='0px';this.word='0px';this.letterN=0;this.wordN=0;
 this.smooth=true;this.quality='low';this.filter='none';
 this.kerning='auto';this.stretch='normal';this.caps='normal';this.rendering='auto';this.lang='inherit';}
function same(s){
 var n=new State(),k;
 for(k in s)if(HAS.call(s,k))n[k]=s[k];
 return n;}

var CanvasRenderingContext2D=iface('CanvasRenderingContext2D'),
 OffscreenCanvasRenderingContext2D=iface('OffscreenCanvasRenderingContext2D');
function ctx(o){
 var p=held(o);
 if(!p||p.kind!=='2d')throw new TypeError('Illegal invocation');
 return p;}
function newContext(canvas,node,proto,options){
 var p={kind:'2d',canvas:canvas,node:node,s:new State(),stack:[],path:new Path(),st:null,
  attrs:{alpha:!(options&&options.alpha===false),colorSpace:options&&options.colorSpace==='display-p3'?'display-p3':'srgb',
   desynchronized:!!(options&&options.desynchronized),
   willReadFrequently:!!(options&&options.willReadFrequently)}};
 if(!p.attrs.alpha)blacken(p);
 return hold(Object.create(proto),p);}
/* everything back as it was, and the canvas clear */
function resetContext(p){
 p.s=new State();p.stack=[];p.path.clear();p.st=null;
 TAINT.delete(p.node);
 nDrop(p.node,true);
 if(!p.attrs.alpha)blacken(p);}
function blacken(p){box(p,0,0,num(p.node,'width',300),num(p.node,'height',150),0xff,null);}
/* what canvas_state_of in qjs.c reads: null while it is a new context's */
function stateOf(p){
 var s=p.s,st=p.st;
 if(st!==null)return st===0?null:st;
 if(s.alpha===1&&s.op===0&&s.clip===null&&s.shadow%256===0){p.st=0;return null;}
 return p.st=[s.alpha,s.op,s.shadow,s.shadowX,s.shadowY,s.shadowBlur,s.clip];}
function penOf(s){
 var m=s.m,a=[s.width,s.miter,CAPS[s.cap],JOINS[s.join],s.dashAt,m[0],m[1],m[2],m[3],m[4],m[5]];
 return s.dash?a.concat(s.dash):a;}
/* what canvas_paint_of reads for a fill or stroke style, or null for
   one that paints nothing */
function paintOf(p,style,colour){
 var s,q,g;
 if(colour>=0)return colour;
 s=p.s;q=held(style);
 if(q.kind==='gradient')return q.stops.length?q.g.concat(s.m,q.stops):null;
 g=times(s.m,q.m);
 if(q.tainted)TAINT.add(p.node);
 return [4,q.node,q.x,q.y,s.smooth?1:0].concat(g);}
var RECT=new Float64Array(8),ONE=new Int32Array([-4]);
function rectOf(m,x,y,w,h){
 var a=m[0]*x+m[2]*y+m[4],b=m[1]*x+m[3]*y+m[5];
 RECT[0]=a;RECT[1]=b;
 RECT[2]=a+m[0]*w;RECT[3]=b+m[1]*w;
 RECT[4]=a+m[0]*w+m[2]*h;RECT[5]=b+m[1]*w+m[3]*h;
 RECT[6]=a+m[2]*h;RECT[7]=b+m[3]*h;
 return RECT;}
function box(p,x,y,w,h,paint,st){nPath(p.node,rectOf(p.s.m,x,y,w,h),ONE,paint,0,null,st);}
/* the path a drawing call means, and its rule, from its arguments */
function which(p,args,name,on){
 var a=args[0],q=held(a),i=0,rule,path=p.path;
 if(q&&q.kind==='Path2D'){path=traced(q,p.s.m);i=1;}
 else if(a!==undefined&&a!==null&&typeof a==='object'&&args.length>1)
  throw new TypeError(fail(name,on,"parameter 1 is not of type 'Path2D'."));
 return {path:path,at:i};}
function ruleOf(v,name,on){
 if(v===undefined)return 0;
 v=String(v);
 if(v==='nonzero')return 0;
 if(v==='evenodd')return 1;
 throw new TypeError(fail(name,on,"The provided value '"+v+"' is not a valid enum value of type CanvasFillRule."));}
function fontBase(p){
 var v;
 if(p.node!==p.canvas||!p.canvas.isConnected)return 10;
 v=parseFloat(computed(p.canvas).fontSize);
 return v>0?v:10;}
function fontArg(s){
 var f=s.font;
 return [f.size,f.family,f.names,f.weight,f.italic,s.letterN,s.wordN];}
function alignOf(p){
 var a=p.s.align,d;
 if(a==='center')return 1;
 if(a==='left')return 0;
 if(a==='right')return 2;
 d=p.s.dir;
 if(d==='inherit')d=p.node===p.canvas&&p.canvas.isConnected&&computed(p.canvas).direction==='rtl'?'rtl':'ltr';
 return (a==='end')===(d==='ltr')?2:0;}
function lengthOf(text,s){
 /* letterSpacing's and wordSpacing's: a length, or undefined */
 var r=/^\s*([-+]?(?:\d+\.?\d*|\.\d+)(?:e[-+]?\d+)?)([a-z]*)\s*$/i.exec(text),u;
 if(!r)return undefined;
 u=r[2].toLowerCase();
 if(!u)return +r[1]===0?[0,'0px']:undefined;
 return UNITS[u]?[+r[1]*UNITS[u],+r[1]+u]:u==='em'?[+r[1]*s.font.size,+r[1]+u]:
  u==='rem'?[+r[1]*16,+r[1]+u]:undefined;}
function readable(p,name,on){
 if(isTainted(p.node))throw ex('SecurityError',fail(name,on,TAINTED));}

function contextMembers(on){
 function style(paint,colour){
  return {get:function(){return ctx(this).s[paint];},
   set:function(v){
    var p=ctx(this),s=p.s,q=typeof v==='object'?held(v):undefined,c;
    if(q&&(q.kind==='gradient'||q.kind==='pattern')){s[paint]=v;s[colour]=-1;return;}
    v=String(v);
    c=colourOf(v);
    if(c<0){
     if(!/^\s*currentcolor\s*$/i.test(v))return;
     c=p.node===p.canvas&&p.canvas.isConnected?colourOf(computed(p.canvas).color):0xff;}
    s[colour]=c;s[paint]=colourText(c);}};}
 function number(k,ok){
  return {get:function(){return ctx(this).s[k];},
   set:function(v){var p=ctx(this);v=+v;if(isFinite(v)&&(!ok||ok(v))){p.s[k]=v;p.st=null;}}};}
 function word(k,list){
  return {get:function(){return ctx(this).s[k];},
   set:function(v){var p=ctx(this);v=String(v);if(list[v]!==undefined)p.s[k]=v;}};}
 function set(list){var o=Object.create(null);list.split(' ').forEach(function(w){o[w]=1;});return o;}
 function spacing(k){
  return {get:function(){return ctx(this).s[k];},
   set:function(v){var s=ctx(this).s,l=lengthOf(String(v),s);
    if(l){s[k+'N']=l[0];s[k]=l[1];}}};}
 var A={
  globalAlpha:number('alpha',function(v){return v>=0&&v<=1;}),
  globalCompositeOperation:{get:function(){return OPS[ctx(this).s.op];},
   set:function(v){var p=ctx(this),i=OP_OF[String(v)];if(i!==undefined){p.s.op=i;p.st=null;}}},
  imageSmoothingEnabled:{get:function(){return ctx(this).s.smooth;},
   set:function(v){ctx(this).s.smooth=!!v;}},
  imageSmoothingQuality:word('quality',set('low medium high')),
  strokeStyle:style('stroke','strokeC'),
  fillStyle:style('fill','fillC'),
  shadowOffsetX:number('shadowX'),shadowOffsetY:number('shadowY'),
  shadowBlur:number('shadowBlur',function(v){return v>=0;}),
  shadowColor:{get:function(){return ctx(this).s.shadowText;},
   set:function(v){var p=ctx(this),c=colourOf(String(v));
    if(c>=0){p.s.shadow=c;p.s.shadowText=colourText(c);p.st=null;}}},
  /* no filter is drawn, so none is taken */
  filter:word('filter',set('none')),
  lineWidth:number('width',function(v){return v>0;}),
  lineCap:word('cap',CAPS),lineJoin:word('join',JOINS),
  miterLimit:number('miter',function(v){return v>0;}),
  lineDashOffset:number('dashAt'),
  font:{get:function(){return ctx(this).s.font.text;},
   set:function(v){var p=ctx(this),f;
    v=String(v);
    f=fontOf(v,/em|ex|ch|%|smaller|larger/i.test(v)?fontBase(p):10);
    if(f)p.s.font=f;}},
  textAlign:word('align',ALIGNS),textBaseline:word('base',BASES),
  direction:word('dir',set('ltr rtl inherit')),
  letterSpacing:spacing('letter'),fontKerning:word('kerning',set('auto normal none')),
  fontStretch:word('stretch',set('ultra-condensed extra-condensed condensed semi-condensed normal semi-expanded expanded extra-expanded ultra-expanded')),
  fontVariantCaps:word('caps',set('normal small-caps all-small-caps petite-caps all-petite-caps unicase titling-caps')),
  textRendering:word('rendering',set('auto optimizeSpeed optimizeLegibility geometricPrecision')),
  wordSpacing:spacing('word'),
  lang:{get:function(){return ctx(this).s.lang;},set:function(v){ctx(this).s.lang=String(v);}}};
 var M={
  save:function(){var p=ctx(this);
   /* a page that saves in a loop and never restores */
   if(p.stack.length>=4096)p.stack.shift();
   p.stack.push(p.s);p.s=same(p.s);},
  restore:function(){var p=ctx(this);if(p.stack.length){p.s=p.stack.pop();p.st=null;}},
  reset:function(){resetContext(ctx(this));},
  isContextLost:function(){ctx(this);return false;},
  scale:function(x,y){need(arguments,2,'scale',on);
   var s=ctx(this).s,m=s.m;x=+x;y=+y;if(!isFinite(x+y))return;
   s.m=[m[0]*x,m[1]*x,m[2]*y,m[3]*y,m[4],m[5]];},
  rotate:function(angle){need(arguments,1,'rotate',on);
   var s=ctx(this).s;angle=+angle;if(!isFinite(angle))return;
   var c=Math.cos(angle),i=Math.sin(angle);
   s.m=times(s.m,[c,i,-i,c,0,0]);},
  translate:function(x,y){need(arguments,2,'translate',on);
   var s=ctx(this).s,m=s.m;x=+x;y=+y;if(!isFinite(x+y))return;
   s.m=[m[0],m[1],m[2],m[3],m[0]*x+m[2]*y+m[4],m[1]*x+m[3]*y+m[5]];},
  transform:function(a,b,c,d,e,f){need(arguments,6,'transform',on);
   var s=ctx(this).s,n=[+a,+b,+c,+d,+e,+f];if(n.every(isFinite))s.m=times(s.m,n);},
  setTransform:function(){
   var s=ctx(this).s,n;
   if(arguments.length<2)n=matrixOf(arguments[0]);
   else{need(arguments,6,'setTransform',on);n=Array.prototype.slice.call(arguments,0,6).map(Number);}
   if(n.every(isFinite))s.m=n;},
  getTransform:function(){return new REAL.DOMMatrix(ctx(this).s.m);},
  resetTransform:function(){ctx(this).s.m=SAME;},
  beginPath:function(){ctx(this).path.clear();},
  fill:function(){var p=ctx(this),w=which(p,arguments,'fill',on),r=ruleOf(arguments[w.at],'fill',on),
    q=w.path.np?paintOf(p,p.s.fill,p.s.fillC):null;
   if(q!==null||(w.path.np&&p.s.op))
    nPath(p.node,w.path.points(),w.path.counts(),q===null?0:q,r,null,stateOf(p));},
  stroke:function(){var p=ctx(this),w=which(p,arguments,'stroke',on),
    q=w.path.np?paintOf(p,p.s.stroke,p.s.strokeC):null;
   if(arguments.length&&w.at===0)throw new TypeError(fail('stroke',on,"parameter 1 is not of type 'Path2D'."));
   if(q!==null)nPath(p.node,w.path.points(),w.path.counts(),q,2,penOf(p.s),stateOf(p));},
  clip:function(){var p=ctx(this),w=which(p,arguments,'clip',on),r=ruleOf(arguments[w.at],'clip',on);
   p.s.clip=nClip(p.node,w.path.points(),w.path.counts(),r===1,p.s.clip);p.st=null;},
  isPointInPath:function(){var p=ctx(this),w=which(p,arguments,'isPointInPath',on),i=w.at;
   need(arguments,2+i,'isPointInPath',on);
   var x=+arguments[i],y=+arguments[i+1],r=ruleOf(arguments[i+2],'isPointInPath',on);
   return isFinite(x+y)&&nHit(w.path.points(),w.path.counts(),r===1,null,x,y);},
  isPointInStroke:function(){var p=ctx(this),w=which(p,arguments,'isPointInStroke',on),i=w.at;
   need(arguments,2+i,'isPointInStroke',on);
   var x=+arguments[i],y=+arguments[i+1];
   return isFinite(x+y)&&nHit(w.path.points(),w.path.counts(),false,penOf(p.s),x,y);},
  clearRect:function(x,y,w,h){need(arguments,4,'clearRect',on);
   var p=ctx(this),s=p.s;x=+x;y=+y;w=+w;h=+h;
   if(!isFinite(x+y+w+h)||w===0||h===0)return;
   box(p,x,y,w,h,0xff,s.clip===null&&p.attrs.alpha?CLEAR:
    [1,p.attrs.alpha?OP_CLEAR:0,0,0,0,0,s.clip]);},
  fillRect:function(x,y,w,h){need(arguments,4,'fillRect',on);
   var p=ctx(this),q;x=+x;y=+y;w=+w;h=+h;
   if(!isFinite(x+y+w+h)||w===0||h===0)return;
   q=paintOf(p,p.s.fill,p.s.fillC);
   if(q!==null)box(p,x,y,w,h,q,stateOf(p));},
  strokeRect:function(x,y,w,h){need(arguments,4,'strokeRect',on);
   var p=ctx(this),s=p.s,q;x=+x;y=+y;w=+w;h=+h;
   if(!isFinite(x+y+w+h)||(w===0&&h===0))return;
   q=paintOf(p,s.stroke,s.strokeC);
   if(q===null)return;
   if(w===0||h===0){
    nPath(p.node,rectOf(s.m,x,y,w,h).slice(0,6),new Int32Array([-3]),q,2,penOf(s),stateOf(p));return;}
   nPath(p.node,rectOf(s.m,x,y,w,h),ONE,q,2,penOf(s),stateOf(p));},
  fillText:function(text,x,y){need(arguments,3,'fillText',on);
   letters(ctx(this),text,x,y,arguments[3],false);},
  strokeText:function(text,x,y){need(arguments,3,'strokeText',on);
   letters(ctx(this),text,x,y,arguments[3],true);},
  measureText:function(text){need(arguments,1,'measureText',on);
   var p=ctx(this),s=p.s,b=nMeasure(plain(text),fontArg(s)),em=s.font.size,
    a=alignOf(p),dx=a===1?b[0]/2:a===2?b[0]:0,all=b[5]+b[6]||1,
    top=b[5]/all*em,bottom=b[6]/all*em,
    y=[0,top,(top-bottom)/2,-bottom,b[5]*0.8,-b[6]][BASES[s.base]];
   return hold(Object.create(TextMetrics.prototype),{kind:'TextMetrics',
    width:b[0],actualBoundingBoxLeft:dx-b[1],actualBoundingBoxRight:b[2]-dx,
    fontBoundingBoxAscent:b[5]-y,fontBoundingBoxDescent:b[6]+y,
    actualBoundingBoxAscent:b[3]-y,actualBoundingBoxDescent:y-b[4],
    emHeightAscent:top-y,emHeightDescent:bottom+y,
    hangingBaseline:b[5]*0.8-y,alphabeticBaseline:0-y,ideographicBaseline:-b[6]-y});},
  drawImage:function(image,dx,dy){need(arguments,3,'drawImage',on);
   var p=ctx(this),n=arguments.length,a=Array.prototype.slice.call(arguments,1).map(Number),src,m=p.s.m,
    sx=0,sy=0,sw,sh,x=a[0],y=a[1],w,h;
   if(n===4||(n>5&&n<9))throw new TypeError(fail('drawImage',on,'Overload resolution failed.'));
   src=source(image,'drawImage',on);
   if(!src||!a.every(isFinite))return;
   sw=src.w;sh=src.h;w=sw;h=sh;
   if(n>=9){sx=a[0];sy=a[1];sw=a[2];sh=a[3];x=a[4];y=a[5];w=a[6];h=a[7];}
   else if(n>=5){w=a[2];h=a[3];}
   if(sw<0){sx+=sw;sw=-sw;}if(sh<0){sy+=sh;sh=-sh;}
   if(w<0){x+=w;w=-w;}if(h<0){y+=h;h=-h;}
   if(sw===0||sh===0||w===0||h===0)return;
   nImage(p.node,src.node,sx/src.w,sy/src.h,sw/src.w,sh/src.h,
    [m[0]*w,m[1]*w,m[2]*h,m[3]*h,m[0]*x+m[2]*y+m[4],m[1]*x+m[3]*y+m[5]],p.s.smooth,stateOf(p));
   if(src.tainted)TAINT.add(p.node);},
  createLinearGradient:function(x0,y0,x1,y1){need(arguments,4,'createLinearGradient',on);
   ctx(this);var a=[+x0,+y0,+x1,+y1];finite(a,'createLinearGradient');
   return gradient(1,[a[0],a[1],0,a[2],a[3],0,0]);},
  createRadialGradient:function(x0,y0,r0,x1,y1,r1){need(arguments,6,'createRadialGradient',on);
   ctx(this);var a=[+x0,+y0,+r0,+x1,+y1,+r1];finite(a,'createRadialGradient');
   if(a[2]<0||a[5]<0)throw ex('IndexSizeError',fail('createRadialGradient',on,'The '+(a[2]<0?'r0':'r1')+' provided is less than 0.'));
   return gradient(2,a.concat(0));},
  createConicGradient:function(startAngle,x,y){need(arguments,3,'createConicGradient',on);
   ctx(this);var a=[+startAngle,+x,+y];finite(a,'createConicGradient');
   return gradient(3,[a[1],a[2],0,a[1],a[2],0,a[0]]);},
  createPattern:function(image,repetition){need(arguments,2,'createPattern',on);
   ctx(this);
   var src=source(image,'createPattern',on),
    r=repetition===null?'':String(repetition),node;
   if(r!==''&&r!=='repeat'&&r!=='repeat-x'&&r!=='repeat-y'&&r!=='no-repeat')
    throw ex('SyntaxError',fail('createPattern',on,"The provided type ('"+r+"') is not one of 'repeat', 'no-repeat', 'repeat-x', or 'repeat-y'."));
   if(!src)return null;
   /* what a canvas or a video shows now is what the pattern stays */
   node=src.copy?copyOf(src,0,0,src.w,src.h,src.w,src.h):src.node;
   var s=nSize(node),k=s?[src.w/s[0],0,0,src.h/s[1],0,0]:SAME,
    q={kind:'pattern',node:node,x:r===''||r==='repeat'||r==='repeat-x'?1:0,
     y:r===''||r==='repeat'||r==='repeat-y'?1:0,k:k,tainted:src.tainted,t:SAME};
   Object.defineProperty(q,'m',{get:function(){return times(this.t,this.k);},set:function(v){this.t=v;}});
   return hold(Object.create(CanvasPattern.prototype),q);},
  createImageData:function(sw,sh){need(arguments,1,'createImageData',on);
   ctx(this);
   if(arguments.length===1){var d=held(sw);
    if(!d||d.kind!=='ImageData')throw new TypeError(fail('createImageData',on,"parameter 1 is not of type 'ImageData'."));
    return newImageData(d.width,d.height);}
   sw=Math.abs(long(sw));sh=Math.abs(long(sh));
   if(!sw||!sh)throw ex('IndexSizeError',fail('createImageData',on,'The source '+(sw?'height':'width')+' is zero or not a number.'));
   return newImageData(sw,sh);},
  getImageData:function(sx,sy,sw,sh){need(arguments,4,'getImageData',on);
   var p=ctx(this),b;sx=long(sx);sy=long(sy);sw=long(sw);sh=long(sh);
   if(!sw||!sh)throw ex('IndexSizeError',fail('getImageData',on,'The source '+(sw?'height':'width')+' is 0.'));
   readable(p,'getImageData',on);
   if(sw<0){sx+=sw;sw=-sw;}if(sh<0){sy+=sh;sh=-sh;}
   b=nRead(p.node,sx,sy,sw,sh);
   if(!b)return newImageData(sw,sh);
   return wrapImageData(new Uint8ClampedArray(b),sw,sh);},
  putImageData:function(imagedata,dx,dy){need(arguments,3,'putImageData',on);
   var p=ctx(this),d=held(imagedata),n=arguments.length,x=0,y=0,w,h;
   if(!d||d.kind!=='ImageData')throw new TypeError(fail('putImageData',on,"parameter 1 is not of type 'ImageData'."));
   if(n>3&&n<7)throw new TypeError(fail('putImageData',on,'Overload resolution failed.'));
   dx=long(dx);dy=long(dy);w=d.width;h=d.height;
   if(n>=7){x=long(arguments[3]);y=long(arguments[4]);w=long(arguments[5]);h=long(arguments[6]);
    if(w<0){x+=w;w=-w;}if(h<0){y+=h;h=-h;}}
   nWrite(p.node,d.data,d.width,d.height,x,y,w,h,dx+x,dy+y);},
  setLineDash:function(segments){need(arguments,1,'setLineDash',on);
   var s=ctx(this).s,a;
   if(typeof segments!=='object'||segments===null)
    throw new TypeError(fail('setLineDash',on,'The provided value cannot be converted to a sequence.'));
   a=arrayFrom(segments,Number);
   if(!a.every(function(v){return isFinite(v)&&v>=0;}))return;
   if(a.length%2)a=a.concat(a);
   s.dash=a.length?a:null;},
  getLineDash:function(){var d=ctx(this).s.dash;return d?d.slice():[];},
  getContextAttributes:function(){return Object.assign({},ctx(this).attrs);}};
 function finite(a,name){
  if(!a.every(isFinite))throw new TypeError(fail(name,on,'The provided double value is non-finite.'));}
 Object.keys(A).forEach(function(k){Object.defineProperty(M,k,{get:A[k].get,set:A[k].set,enumerable:true,configurable:true});});
 return M;}
var CLEAR=[1,OP_CLEAR,0,0,0,0,null];
function plain(text){return String(text).replace(/[\t\n\f\r\v]/g,' ');}
function letters(p,text,x,y,max,stroke){
 var s=p.s,q;
 x=+x;y=+y;
 if(!isFinite(x+y))return;
 if(max===undefined)max=0;
 else{max=+max;if(!(max>0&&isFinite(max)))return;}
 q=stroke?paintOf(p,s.stroke,s.strokeC):paintOf(p,s.fill,s.fillC);
 if(q===null)return;
 nText(p.node,x,y,plain(text),fontArg(s),q,alignOf(p),BASES[s.base],max,s.m,
  stroke?penOf(s):null,stateOf(p));}
[[CanvasRenderingContext2D,'CanvasRenderingContext2D'],
 [OffscreenCanvasRenderingContext2D,'OffscreenCanvasRenderingContext2D']].forEach(function(c){
 var proto=c[0].prototype;
 members(proto,{get canvas(){return ctx(this).canvas;}});
 members(proto,contextMembers(c[1]));
 members(proto,pathMethods(c[1],function(o,k,a){
  var p=ctx(o);
  PARTS[k](p.path,p.s.m,a[0],a[1],a[2],a[3],a[4],a[5],a[6],a[7]);}));});
/* the three most used, without an array to pass each one's numbers in */
[CanvasRenderingContext2D,OffscreenCanvasRenderingContext2D].forEach(function(C){
 var move=C.prototype.moveTo,line=C.prototype.lineTo;
 members(C.prototype,{
  moveTo:function(x,y){
   if(arguments.length<2)return move.apply(this,arguments);
   var p=ctx(this),m=p.s.m;x=+x;y=+y;
   if(isFinite(x)&&isFinite(y))p.path.move(m[0]*x+m[2]*y+m[4],m[1]*x+m[3]*y+m[5]);},
  lineTo:function(x,y){
   if(arguments.length<2)return line.apply(this,arguments);
   var p=ctx(this),m=p.s.m;x=+x;y=+y;
   if(isFinite(x)&&isFinite(y))p.path.line(m[0]*x+m[2]*y+m[4],m[1]*x+m[3]*y+m[5]);}});});
members(CanvasRenderingContext2D.prototype,{
 drawFocusIfNeeded:function(){
  var on='CanvasRenderingContext2D';need(arguments,1,'drawFocusIfNeeded',on);
  var p=ctx(this),q=held(arguments[0]),e=arguments[q?1:0],path=q?traced(q,p.s.m):p.path;
  if(e&&D.activeElement===e&&path.np)
   nPath(p.node,path.points(),path.counts(),0x101010ff,2,[2,10,0,0,0,1,0,0,1,0,0],null);}});

/* ---- TextMetrics ---- */
var TextMetrics=iface('TextMetrics');
['width','actualBoundingBoxLeft','actualBoundingBoxRight','fontBoundingBoxAscent',
 'fontBoundingBoxDescent','actualBoundingBoxAscent','actualBoundingBoxDescent',
 'emHeightAscent','emHeightDescent','hangingBaseline','alphabeticBaseline',
 'ideographicBaseline'].forEach(function(k){
 Object.defineProperty(TextMetrics.prototype,k,{configurable:true,enumerable:true,
  get:function(){return self(this,'TextMetrics')[k];}});});

/* ---- ImageData ---- */
/* the most pixels one holds: as large a canvas as there can be */
var PIXELS=4096*4096;
function wrapImageData(data,w,h,space,o){
 o=o||Object.create(ImageData.prototype);
 /* its own, as in Chrome, and so quick to read in a loop over it */
 Object.defineProperty(o,'data',{value:data,enumerable:true,configurable:true});
 return hold(o,{kind:'ImageData',data:data,width:w,height:h,
  space:space==='display-p3'?space:'srgb'});}
function newImageData(w,h,o,space){
 if(w*h>PIXELS)throw new RangeError("Failed to construct 'ImageData': Out of memory at ImageData creation.");
 return wrapImageData(new Uint8ClampedArray(w*h*4),w,h,space,o);}
function ImageData(sw,sh){
 var bad="Failed to construct 'ImageData': ",n=arguments.length,d,w,h,s;
 if(!new.target)throw new TypeError(bad+"Please use the 'new' operator, this DOM object constructor cannot be called as a function.");
 if(n<2)throw new TypeError(bad+'2 arguments required, but only '+n+' present.');
 if(typeof sw==='object'&&sw!==null){
  d=sw;
  if(!ArrayBuffer.isView(d)||Object.prototype.toString.call(d)!=='[object Uint8ClampedArray]')
   throw new TypeError(bad+"parameter 1 is not of type 'Uint8ClampedArray'.");
  w=long(sh)>>>0;
  s=typeof arguments[2]==='object'?arguments[2]:arguments[3];
  if(d.length===0)throw ex('InvalidStateError',bad+'The input data has zero elements.');
  if(d.length%4)throw ex('InvalidStateError',bad+'The input data length is not a multiple of 4.');
  if(w===0)throw ex('IndexSizeError',bad+'The source width is zero or not a number.');
  if(d.length/4%w)throw ex('IndexSizeError',bad+'The input data length is not a multiple of (4 * width).');
  h=d.length/4/w;
  if(arguments[2]!==undefined&&typeof arguments[2]!=='object'&&long(arguments[2])>>>0!==h)
   throw ex('IndexSizeError',bad+'The input data length is not equal to (4 * width * height).');
  wrapImageData(d,w,h,s&&s.colorSpace,this);return;}
 w=long(sw)>>>0;h=long(sh)>>>0;s=arguments[2];
 if(!w||!h)throw ex('IndexSizeError',bad+'The source '+(w?'height':'width')+' is zero or not a number.');
 newImageData(w,h,this,s&&s.colorSpace);}
members(ImageData.prototype,{
 get width(){return self(this,'ImageData').width;},
 get height(){return self(this,'ImageData').height;},
 get data(){return self(this,'ImageData').data;},
 get colorSpace(){return self(this,'ImageData').space;},
 get pixelFormat(){self(this,'ImageData');return 'rgba-unorm8';}});

/* ---- ImageBitmap ---- */
var ImageBitmap=iface('ImageBitmap'),ImageBitmapRenderingContext=iface('ImageBitmapRenderingContext');
/* one of these two may be another window's or a worker's own, which its
   private field is out of reach of here: it carries what it holds too */
function carry(o,p){
 p.stained=function(){return isTainted(p.node);};
 Object.defineProperty(o,'__vsCanvas',{value:p});
 return hold(o,p);}
function heldAny(o){return held(o)||(o&&typeof o==='object'?o.__vsCanvas:undefined);}
function newBitmap(node){
 return carry(Object.create(ImageBitmap.prototype),{kind:'ImageBitmap',node:node});}
members(ImageBitmap.prototype,{
 get width(){var n=self(this,'ImageBitmap').node;return n?num(n,'width',0):0;},
 get height(){var n=self(this,'ImageBitmap').node;return n?num(n,'height',0):0;},
 close:function(){var p=self(this,'ImageBitmap');if(p.node){nDrop(p.node,false);p.node=null;}}});
/* what another object of the kind would hold: for a structured clone, or
   with take true for a transfer, which leaves this one with nothing */
Object.defineProperty(NV,'__vitaCanvasClone',{value:function(v,take){
 var p=heldAny(v),node;
 if(!p||(p.kind!=='ImageBitmap'&&p.kind!=='OffscreenCanvas'))return undefined;
 if(!p.node)throw ex('DataCloneError','An '+p.kind+' is detached and could not be cloned.');
 if(p.stained())TAINT.add(p.node);
 if(p.kind==='OffscreenCanvas'){
  if(!take)throw ex('DataCloneError','An OffscreenCanvas could not be cloned because it was not transferred.');
  if(p.ctx)throw ex('InvalidStateError','An OffscreenCanvas could not be cloned because it had a rendering context.');
  node=p.node;p.node=null;
  return newOffscreen(node);}
 if(take){node=p.node;p.node=null;return newBitmap(node);}
 return newBitmap(copyOf({node:p.node,w:num(p.node,'width',1),h:num(p.node,'height',1),tainted:isTainted(p.node)},
  0,0,num(p.node,'width',1),num(p.node,'height',1),num(p.node,'width',1),num(p.node,'height',1)));}});
/* a method, so with no prototype and nothing `new` takes, as an operation of
   the window is */
var createImageBitmap=({createImageBitmap(image){
 var a=arguments,on='Window';
 return new Promise(function(done){
  need(a,1,'createImageBitmap',on);
  var part=a.length>=5,o=(part?a[5]:a[1])||{},sx=long(a[1]),sy=long(a[2]),sw=long(a[3]),sh=long(a[4]),d,src;
  if(part&&(sw===0||sh===0))throw new RangeError(fail('createImageBitmap',on,'The crop rect '+(sw===0?'width':'height')+' is 0.'));
  ['resizeWidth','resizeHeight'].forEach(function(k){
   if(o[k]!==undefined&&!(long(o[k])>0))throw ex('InvalidStateError',fail('createImageBitmap',on,'The resize '+(k==='resizeWidth'?'width':'height')+' is 0.'));});
  function finish(src){
   var x=0,y=0,w=src.w,h=src.h,rw=o.resizeWidth,rh=o.resizeHeight;
   if(part){x=sx;y=sy;w=sw;h=sh;if(w<0){x+=w;w=-w;}if(h<0){y+=h;h=-h;}}
   if(rw===undefined)rw=rh===undefined?w:Math.ceil(w*long(rh)/h);else rw=long(rw);
   if(rh===undefined)rh=o.resizeWidth===undefined?h:Math.ceil(h*rw/w);else rh=long(rh);
   return newBitmap(copyOf(src,x,y,w,h,rw,rh,o.imageOrientation==='flipY',o.resizeQuality!=='pixelated'));}
  if(image instanceof Blob){done(blobPicture(image).then(finish));return;}
  d=held(image);
  if(d&&d.kind==='ImageData'){
   src=make(d.width,d.height);
   nWrite(src,d.data,d.width,d.height,0,0,d.width,d.height,0,0);
   done(finish({node:src,w:d.width,h:d.height,tainted:false}));return;}
  src=source(image,'createImageBitmap',on,fail('createImageBitmap',on,"The provided value is not of type '(Blob or HTMLCanvasElement or HTMLImageElement or HTMLVideoElement or ImageBitmap or ImageData or OffscreenCanvas or SVGImageElement or VideoFrame)'."));
  if(!src)throw ex('InvalidStateError',fail('createImageBitmap',on,'The image source is not usable.'));
  done(finish(src));});}}).createImageBitmap;
function blobPicture(blob){
 return new REAL.Response(blob).arrayBuffer().then(function(b){
  return new Promise(function(done,no){
   var i=make.image();
   function bad(){no(ex('InvalidStateError','The source image could not be decoded.'));}
   i.onload=function(){
    var s=nSize(i);
    if(!s)return bad();
    done({node:i,w:i.naturalWidth||s[0],h:i.naturalHeight||s[1],tainted:false});};
   i.onerror=bad;
   i.src='data:'+(blob.type||'image/png')+';base64,'+new Uint8Array(b).toBase64();});});}
function contextFor(p,canvas,node,kind,options,protos){
 /* the one context a canvas has, whatever kind it was first asked for */
 kind=String(kind);
 if(kind!=='2d'&&kind!=='bitmaprenderer')return null;
 if(!p.ctx){
  p.as=kind;
  p.ctx=kind==='2d'?newContext(canvas,node,protos,options):
   hold(Object.create(ImageBitmapRenderingContext.prototype),{kind:'bitmaprenderer',canvas:canvas,node:node});}
 return p.as===kind?p.ctx:null;}
members(ImageBitmapRenderingContext.prototype,{
 get canvas(){return self(this,'bitmaprenderer').canvas;},
 transferFromImageBitmap:function(bitmap){
  var on='ImageBitmapRenderingContext';need(arguments,1,'transferFromImageBitmap',on);
  var p=self(this,'bitmaprenderer'),b=bitmap===null?null:heldAny(bitmap),w,h;
  if(bitmap!==null&&(!b||b.kind!=='ImageBitmap'))
   throw new TypeError(fail('transferFromImageBitmap',on,"parameter 1 is not of type 'ImageBitmap'."));
  if(b&&!b.node)throw ex('InvalidStateError',fail('transferFromImageBitmap',on,'The input ImageBitmap has been detached'));
  nDrop(p.node,true);
  if(!b)return;
  w=num(p.node,'width',300);h=num(p.node,'height',150);
  nImage(p.node,b.node,0,0,1,1,[w,0,0,h,0,0],true,null);
  if(b.stained())TAINT.add(p.node);
  nDrop(b.node,false);b.node=null;}});

/* ---- a canvas as a file ---- */
function fileOf(node,type,quality){
 type=type===undefined?'image/png':String(type).toLowerCase();
 if(type!=='image/jpeg')type='image/png';
 var q=typeof quality==='number'&&quality>=0&&quality<=1?quality:0.92,b;
 if(!(num(node,'width',300)>0&&num(node,'height',150)>0))return null;
 if(!nSize(node))return null;
 b=nEncode(node,type==='image/jpeg'?1:0,q);
 return b?{type:type,bytes:new Uint8Array(b)}:null;}

/* ---- OffscreenCanvas ---- */
function OffscreenCanvas(width,height){
 var bad="Failed to construct 'OffscreenCanvas': ",a=[+width,+height],o,i;
 if(!new.target)throw new TypeError(bad+"Please use the 'new' operator, this DOM object constructor cannot be called as a function.");
 if(arguments.length<2)throw new TypeError(bad+'2 arguments required, but only '+arguments.length+' present.');
 for(i=0;i<2;i++)if(!isFinite(a[i])||a[i]<0)
  throw new TypeError(bad+"Value is "+(isFinite(a[i])?"outside the 'unsigned long' value range.":"not of type 'unsigned long'."));
 o=Reflect.construct(ET,[],new.target);
 return carry(o,{kind:'OffscreenCanvas',node:make(Math.trunc(a[0]),Math.trunc(a[1])),ctx:null,as:''});}
OffscreenCanvas.prototype=Object.create(ET.prototype,{constructor:{value:OffscreenCanvas,writable:true,configurable:true}});
function newOffscreen(node){
 var o=Reflect.construct(ET,[],OffscreenCanvas);
 return carry(o,{kind:'OffscreenCanvas',node:node,ctx:null,as:''});}
function side(k){
 return {get:function(){var n=self(this,'OffscreenCanvas').node;return n?num(n,k,0):0;},
  set:function(v){var p=self(this,'OffscreenCanvas');v=+v;
   if(!p.node)return;
   setAttr.call(p.node,k,String(isFinite(v)&&v>0?Math.trunc(v):0));
   nDrop(p.node,true);
   if(p.ctx&&p.as==='2d')resetContext(held(p.ctx));}};}
Object.defineProperty(OffscreenCanvas.prototype,'width',Object.assign({configurable:true,enumerable:true},side('width')));
Object.defineProperty(OffscreenCanvas.prototype,'height',Object.assign({configurable:true,enumerable:true},side('height')));
members(OffscreenCanvas.prototype,{
 getContext:function(contextId){
  var on='OffscreenCanvas';need(arguments,1,'getContext',on);
  var p=self(this,on),k=String(contextId);
  if('2d webgl webgl2 bitmaprenderer webgpu'.split(' ').indexOf(k)<0)
   throw new TypeError(fail('getContext',on,"The provided value '"+k+"' is not a valid enum value of type OffscreenRenderingContextType."));
  if(!p.node)throw ex('InvalidStateError',fail('getContext',on,'OffscreenCanvas object is detached'));
  return contextFor(p,this,p.node,k,arguments[1],OffscreenCanvasRenderingContext2D.prototype);},
 transferToImageBitmap:function(){
  var on='OffscreenCanvas',p=self(this,on),w,h,b;
  if(!p.node)throw ex('InvalidStateError',fail('transferToImageBitmap',on,'Cannot transfer an ImageBitmap from a detached OffscreenCanvas'));
  if(!p.ctx)throw ex('InvalidStateError',fail('transferToImageBitmap',on,'Cannot transfer an ImageBitmap from an OffscreenCanvas with no context'));
  w=num(p.node,'width',0);h=num(p.node,'height',0);
  if(!(w>0&&h>0))throw ex('InvalidStateError',fail('transferToImageBitmap',on,'ImageBitmap construction failed'));
  b=newBitmap(copyOf({node:p.node,w:w,h:h,tainted:isTainted(p.node)},0,0,w,h,w,h));
  nDrop(p.node,true);
  if(p.as==='2d'&&!held(p.ctx).attrs.alpha)blacken(held(p.ctx));
  return b;},
 convertToBlob:function(){
  var o=arguments[0]||{},me=this;
  return new Promise(function(done){
   var on='OffscreenCanvas',p=self(me,on),f;
   if(!p.node)throw ex('InvalidStateError',fail('convertToBlob',on,'OffscreenCanvas object is detached'));
   if(isTainted(p.node))throw ex('SecurityError',fail('convertToBlob',on,'Tainted "OffscreenCanvas" may not be exported.'));
   if(!(num(p.node,'width',0)>0&&num(p.node,'height',0)>0))
    throw ex('IndexSizeError',fail('convertToBlob',on,'The size of the OffscreenCanvas is zero.'));
   if(!p.ctx)throw ex('InvalidStateError',fail('convertToBlob',on,'The OffscreenCanvas has no rendering context.'));
   f=fileOf(p.node,o.type,o.quality);
   if(!f)throw ex('EncodingError',fail('convertToBlob',on,'Encoding of the source image has failed.'));
   done(new Blob([f.bytes],{type:f.type}));});}});
(NV.__vitaEventSlots||function(){})(OffscreenCanvas.prototype,['oncontextlost','oncontextrestored'],true);

/* ---- the canvas element's own, which prelude.js's methods call ---- */
var CANVAS=new WeakMap();	/* each element's {ctx, as, away} */
function slotOf(e){
 var p=CANVAS.get(e);
 if(!p)CANVAS.set(e,p={ctx:null,as:'',away:false});
 return p;}
Object.defineProperty(NV,'__vitaCanvasEl',{value:{
 context:function(e,kind,options){
  var p=slotOf(e);
  if(p.away)throw ex('InvalidStateError',fail('getContext','HTMLCanvasElement','Cannot get context from a canvas that has transferred its control to offscreen.'));
  return contextFor(p,e,e,kind,options,CanvasRenderingContext2D.prototype);},
 url:function(e,type,quality){
  if(isTainted(e))throw ex('SecurityError',fail('toDataURL','HTMLCanvasElement','Tainted canvases may not be exported.'));
  var f=fileOf(e,type,quality);
  return f?'data:'+f.type+';base64,'+f.bytes.toBase64():blank(e,type);},
 blob:function(e,done,type,quality){
  if(isTainted(e))throw ex('SecurityError',fail('toBlob','HTMLCanvasElement','Tainted canvases may not be exported.'));
  later.call(W,function(){
   var f=fileOf(e,type,quality);
   done(f?new Blob([f.bytes],{type:f.type}):null);},0);},
 offscreen:function(e){
  var p=slotOf(e),on='HTMLCanvasElement';
  if(p.away)throw ex('InvalidStateError',fail('transferControlToOffscreen',on,'Cannot transfer control from a canvas for more than one time.'));
  if(p.ctx)throw ex('InvalidStateError',fail('transferControlToOffscreen',on,'Cannot transfer control from a canvas that has a rendering context.'));
  p.away=true;
  if(getAttr.call(e,'width')===null)setAttr.call(e,'width','300');
  if(getAttr.call(e,'height')===null)setAttr.call(e,'height','150');
  return newOffscreen(e);}}});
function blank(e){
 /* a size of 0, or too large a one to have been made */
 return 'data:,';}
/* the bindings call this when a canvas's width or height is set */
Object.defineProperty(NV,'__vitaCanvasReset',{value:function(e){
 var p=CANVAS.get(e);
 TAINT.delete(e);
 if(p&&p.ctx&&p.as==='2d')resetContext(held(p.ctx));}});

/* ---- the interface objects, which interfaces.js shapes ---- */
var ALL={CanvasRenderingContext2D:CanvasRenderingContext2D,
 OffscreenCanvasRenderingContext2D:OffscreenCanvasRenderingContext2D,
 CanvasGradient:CanvasGradient,CanvasPattern:CanvasPattern,Path2D:Path2D,
 TextMetrics:TextMetrics,ImageData:ImageData,ImageBitmap:ImageBitmap,
 ImageBitmapRenderingContext:ImageBitmapRenderingContext,OffscreenCanvas:OffscreenCanvas};
Object.keys(ALL).forEach(function(k){
 Object.defineProperty(W,k,{value:ALL[k],writable:true,configurable:true,enumerable:false});});
Object.defineProperty(W,'createImageBitmap',{value:createImageBitmap,writable:true,configurable:true,enumerable:true});
})();
