/*
 * JavaScript side of the QuickJS bindings: shims that are simplest to
 * express in JS. CMake embeds this file as prelude_js.h and qjs.c runs it
 * once per page context, after the C bindings are installed. Node is a
 * good place to test it: mock Node, document and window and load it.
 *
 * This file is part of VitaSurf, a PS Vita port of NetSurf.
 * Licensed under the GNU General Public License version 2.
 */
/* URL and URLSearchParams are vita/js/url.js's, on the URL Standard's
   parser in C; the prelude's own uses reach them here, not through the
   interface object a page sees */
var URL=REAL.URL,URLSearchParams=REAL.URLSearchParams;
/* the browser's own timers, which a page that replaces window.setTimeout
   (a test's fake clock, zone.js) does not see or change (VitaSurf) */
var setTimeout=window.setTimeout,clearTimeout=window.clearTimeout,
    setInterval=window.setInterval,clearInterval=window.clearInterval;
/*
 * A window's function called on another window is that one's (VitaSurf), as
 * the timers are (timer_window in qjs.c): scripts take fetch out of a frame
 * they made for it, so as to have the browser's own, and call it on theirs.
 * Gives the other window's, or nothing for one called on its own or on none.
 */
NV.__vitaOwnCalls={__proto__:null};
function otherCall(self,name){
 if(self===undefined||self===null||self===window)return null;
 var n=typeof self==='object'&&NV.__vitaNativesOf(self);
 return n&&n!==NV&&n.__vitaOwnCalls&&n.__vitaOwnCalls[name]||null;}
/* The DOM's own methods, for the prelude's own calls (VitaSurf): what a page
   puts in their place it means for its own code. Osano's consent script has
   its own setAttribute, which sets a script's async, whose setter here called
   setAttribute, until there was no stack left. Until the prelude has run each
   is whatever has its name by then, as the layers below replace them;
   ownMethods() keeps the last ones. Call one as OWN_GET.call(el,'src'). */
function ownLater(name){return function(){return this[name].apply(this,arguments);};}
var OWN_GET=ownLater('getAttribute'),OWN_SET=ownLater('setAttribute'),
    OWN_HAS=ownLater('hasAttribute'),OWN_DROP=ownLater('removeAttribute'),
    OWN_APPEND=ownLater('appendChild'),OWN_INSERT=ownLater('insertBefore'),
    OWN_REMOVE=ownLater('removeChild'),OWN_REPLACE=ownLater('replaceChild'),
    OWN_MAKE=ownLater('createElement'),OWN_TEXT=ownLater('createTextNode');
function ownMethods(){
 var E=REAL.Element.prototype,D=window.document;
 OWN_GET=E.getAttribute;OWN_SET=E.setAttribute;OWN_HAS=E.hasAttribute;
 OWN_DROP=E.removeAttribute;OWN_APPEND=E.appendChild;OWN_INSERT=E.insertBefore;
 OWN_REMOVE=E.removeChild;OWN_REPLACE=E.replaceChild;
 OWN_MAKE=D.createElement;OWN_TEXT=D.createTextNode;}
(function(){
var P=REAL.Node.prototype;
function priv(o,k,make){if(!Object.prototype.hasOwnProperty.call(o,k))Object.defineProperty(o,k,{value:make(),writable:true});return o[k];}
/*
 * Every property below is on Node.prototype, because every node here
 * shares one prototype. A component that keeps its own state in a
 * property whose name happens to match an HTML attribute -- data, list,
 * label, index, mode, clear -- would have that state stringified into an
 * attribute and read back as a string, and then fail somewhere else
 * entirely when it called what it had stored. So a reflected property
 * that is handed a function or an object stops reflecting on that node
 * and becomes an ordinary own property, which is what the component
 * meant. Strings, numbers and booleans still reflect, which is every use
 * the attribute itself has.
 */
function shadowProp(o,k,v){
 Object.defineProperty(o,k,{configurable:true,writable:true,enumerable:true,value:v});
 return v;}
function isOwnState(v){return typeof v==='function'||(v!==null&&typeof v==='object');}
/* That stands only where the property is still the shared one's: one
   nodes.js has placed on its interface (a script's src, an input's
   value), or a global attribute, is the element's own, and WebIDL makes
   the object a string, as a TrustedScriptURL is made its URL (VitaSurf;
   youtube.com sets every script's src so, and the script it loads next
   was given no src and never fetched) */
function ownStateFor(p,v){
 return isOwnState(v)&&Object.prototype.hasOwnProperty.call(P,p)&&
  GLOBAL_ATTRS.indexOf(' '+p+' ')<0;}
/*
 * The other half of the same problem. A reflected property belongs to
 * the elements the specification gives it to, and a custom element is
 * not one of them: <x-thing>.label is the component's own property, and
 * a browser makes it an ordinary one. Here every property sits on the
 * one shared prototype, so label on a custom element was writing an
 * attribute and reading a string back -- and a framework that rescues
 * the properties set before its definition loaded found nothing to
 * rescue, because hasOwnProperty said the value was never there.
 *
 * So the reflected properties apply on the HTML elements that have them
 * and behave as ordinary properties everywhere else. The global
 * attributes -- the ones HTMLElement itself defines -- keep applying
 * everywhere, custom elements included, because that is where the
 * specification puts them too.
 */
var HTML_TAGS=(' A ABBR ACRONYM ADDRESS APPLET AREA ARTICLE ASIDE AUDIO B BASE '+
 'BASEFONT BDI BDO BIG BLOCKQUOTE BODY BR BUTTON CANVAS CAPTION CENTER CITE '+
 'CODE COL COLGROUP DATA DATALIST DD DEL DETAILS DFN DIALOG DIR DIV DL DT EM '+
 'EMBED FIELDSET FIGCAPTION FIGURE FONT FOOTER FORM FRAME FRAMESET H1 H2 H3 H4 '+
 'H5 H6 HEAD HEADER HGROUP HR HTML I IFRAME IMG INPUT INS ISINDEX KBD KEYGEN '+
 'LABEL LEGEND LI LINK MAIN MAP MARK MARQUEE MENU META METER NAV NOBR NOFRAMES '+
 'NOSCRIPT OBJECT OL OPTGROUP OPTION OUTPUT P PARAM PICTURE PLAINTEXT PRE '+
 'PROGRESS Q RP RT RUBY S SAMP SCRIPT SEARCH SECTION SELECT SLOT SMALL SOURCE '+
 'SPAN STRIKE STRONG STYLE SUB SUMMARY SUP TABLE TBODY TD TEMPLATE TEXTAREA '+
 'TFOOT TH THEAD TIME TITLE TR TRACK TT U UL VAR VIDEO WBR XMP ');
var GLOBAL_ATTRS=(' accessKey autocapitalize autocorrect autofocus contentEditable '+
 'dir draggable enterKeyHint hidden inert inputMode lang nonce popover slot '+
 'spellcheck tabIndex title translate writingSuggestions itemScope ');
/* A call the engine only pretends to answer is counted and named in the
   log, so a page that comes out wrong says what it wanted rather than
   leaving it to be guessed at. */
function GAP(name,fn){return function(){
 try{if(typeof NV.__vitaGap==='function')NV.__vitaGap(name);}catch(e){}
 return fn?fn.apply(this,arguments):undefined;};}
/* both answers kept by name (VitaSurf): each was a search of a long
   string, at every read of href or src */
var REFLECT_PROP=Object.create(null),REFLECT_TAG=Object.create(null);
function reflectsOn(el,prop){
 var r=REFLECT_PROP[prop];
 if(r===undefined)r=REFLECT_PROP[prop]=GLOBAL_ATTRS.indexOf(' '+prop+' ')>=0;
 if(r)return true;
 var t=el.tagName;
 if(t===undefined)return false;
 r=REFLECT_TAG[t];
 if(r===undefined)r=REFLECT_TAG[t]=HTML_TAGS.indexOf(' '+t+' ')>=0;
 return r;}
/* An address with its query in the document's encoding, as the HTML standard
   resolves those a document gives (VitaSurf): only where it is not ASCII
   can that be another address */
function docQuery(u){
 u=String(u);
 return /\?[^#]*[^\x00-\x7f]/.test(u)?NV.__vitaDocQuery(u):u;}
/* A URL attribute's value resolved against the base, kept while the base
 * is the same (VitaSurf). A module preloader compares each module with
 * every <link>'s href, and each read parsed the URL again: nytimes.com
 * read hrefs for a fifth of its script. At most 4096 kept. */
var URL_RESOLVED=new Map(),URL_RESOLVED_BASE=null;
/* A document made by script has a base of its own (VitaSurf): its first
   <base>'s, else the page's. Asked for only once there has been one. */
var OTHER_DOCS=false;
function otherBase(d){
 var b=d.querySelector&&d.querySelector('base[href]'),h=d.URL||'about:blank';
 if(b)try{return new URL(OWN_GET.call(b,'href'),h).href;}catch(e){}
 return h;}
function resolveURL(v,el){
 var b=D.baseURI,r,d;
 if(OTHER_DOCS&&el&&(d=el.ownerDocument)&&d!==D&&(d=otherBase(d))!==b)
  try{return new URL(docQuery(v),d).href;}catch(e){return v;}
 if(b!==URL_RESOLVED_BASE){URL_RESOLVED.clear();URL_RESOLVED_BASE=b;}
 r=URL_RESOLVED.get(v);
 if(r!==undefined)return r;
 try{r=new URL(docQuery(v),b).href;}catch(e){r=v;}
 if(URL_RESOLVED.size>=4096)URL_RESOLVED.clear();
 URL_RESOLVED.set(v,r);
 return r;}
Object.defineProperty(P,'style',{configurable:true,get:function(){return priv(this,'__style',function(){return {getPropertyValue:function(){return '';},setProperty:function(){},removeProperty:function(){},cssText:''};});}});
Object.defineProperty(P,'dataset',{configurable:true,get:function(){return priv(this,'__dataset',function(){return {};});}});
Object.defineProperty(P,'classList',{configurable:true,get:function(){var el=this;return {contains:function(c){return (' '+el.className+' ').indexOf(' '+c+' ')>=0;},add:function(){for(var i=0;i<arguments.length;i++){if(!this.contains(arguments[i]))el.className=(el.className?el.className+' ':'')+arguments[i];}},remove:function(){for(var i=0;i<arguments.length;i++){el.className=(' '+el.className+' ').split(' '+arguments[i]+' ').join(' ').trim();}},toggle:function(c,f){var h=this.contains(c);if(f===undefined)f=!h;if(f&&!h)this.add(c);else if(!f&&h)this.remove(c);return f;},get length(){return el.className?el.className.split(/\s+/).length:0;}};}});
Object.defineProperty(P,'children',{configurable:true,get:function(){return kidsOf(this).filter(function(n){return n.nodeType===1;});}});
Object.defineProperty(P,'firstElementChild',{configurable:true,get:function(){var c=this.children;return c.length?c[0]:null;}});
Object.defineProperty(P,'lastElementChild',{configurable:true,get:function(){var c=this.children;return c.length?c[c.length-1]:null;}});
Object.defineProperty(P,'parentElement',{configurable:true,get:function(){var p=this.parentNode;return p&&p.nodeType===1?p:null;}});
/* as it shows (__vitaShownText); of what does not show, all of it */
Object.defineProperty(P,'innerText',{configurable:true,
 get:function(){
  var t=NV.__vitaShownText(this);
  return t===null?this.textContent:t;},
 set:function(v){
  var d,f,l,i;
  v=v===null?'':String(v);
  if(!/[\r\n]/.test(v)){this.textContent=v;return;}
  d=this.ownerDocument||D;f=d.createDocumentFragment();l=v.split(/\r\n|\r|\n/);
  for(i=0;i<l.length;i++){
   if(i)OWN_APPEND.call(f,d.createElement('br'));
   if(l[i])OWN_APPEND.call(f,d.createTextNode(l[i]));}
  this.replaceChildren(f);}});
Object.defineProperty(P,'outerHTML',{configurable:true,get:function(){return '';}});
['value','type','name','title','alt','rel','target','method','placeholder','lang','dir','htmlFor','content','charset','width','height'].forEach(function(a){var attr=a==='htmlFor'?'for':a;
 Object.defineProperty(P,a,{configurable:true,get:function(){
  if(!reflectsOn(this,a))return undefined;var v=OWN_GET.call(this,attr);return v===null?'':v;},set:function(v){if(ownStateFor(a,v)||!reflectsOn(this,a))return shadowProp(this,a,v);OWN_SET.call(this,attr,String(v));}});});
/* The URL-valued attributes reflect as resolved absolute URLs, not as
 * written. getAttribute still gives what the document said. Code tests
 * these against a scheme -- webpack decides its public path by matching
 * a script's src against /^https?:/ -- and a relative one fails that
 * test where the browser it was written for would have passed. */
['href','src','action','formaction','poster','cite','data','longDesc','lowsrc','codeBase'].forEach(function(p){
 var a=p==='longDesc'||p==='codeBase'?p.toLowerCase():p;
 Object.defineProperty(P,p,{configurable:true,get:function(){
  if(!reflectsOn(this,a))return undefined;
  var v=OWN_GET.call(this,a),t;
  /* a form's address is the document's when it gives none */
  if(v===null){
   t=this.tagName;
   if(OTHER_DOCS&&this.ownerDocument!==D)return t==='FORM'&&a==='action'&&this.ownerDocument.URL!=='about:blank'?this.ownerDocument.URL:'';
   return t==='FORM'&&a==='action'||t==='BASE'&&a==='href'?D.URL:'';}
  /* a base's own is not resolved against itself */
  if(this.tagName==='BASE')try{return new URL(v,D.URL).href;}catch(e){return v;}
  return resolveURL(v,this);
 },set:function(v){if(ownStateFor(a,v)||!reflectsOn(this,a))return shadowProp(this,a,v);OWN_SET.call(this,a,String(v));}});});
['disabled','checked','hidden','readOnly','selected','multiple','required'].forEach(function(a){var attr=a.toLowerCase();Object.defineProperty(P,a,{configurable:true,get:function(){if(!reflectsOn(this,a))return undefined;return OWN_HAS.call(this,attr);},set:function(v){if(ownStateFor(a,v)||!reflectsOn(this,a))return shadowProp(this,a,v);if(v)OWN_SET.call(this,attr,'');else OWN_DROP.call(this,attr);}});});
/* Layout geometry. NV.__vitaBox(node) (qjs.c) returns the element's laid-out
   box as [x,y,width,height,clientWidth,clientHeight,clientLeft,clientTop,
   scrollWidth,scrollHeight,scrollLeft,scrollTop] in CSS px, document
   coordinates, border box; null when the element has no box. viewport()
   returns [scrollX,scrollY,viewportWidth,viewportHeight]. */
function boxOf(el){var b=NV.__vitaBox(el);return b||[0,0,0,0,0,0,0,0,0,0,0,0];}
function viewport(){return NV.__vitaScroll()||(NV.__vitaGone?[0,0,0,0]:[0,0,960,544]);}
/* the element whose client box is the window: the root, or the body in
   quirks mode */
function isViewportEl(el){return el===D.documentElement?!NV.__vitaQuirks():el===D.body&&NV.__vitaQuirks();}
/* the element that scrolls the page: that one, but not a body that scrolls
   its own content */
function scrollsPage(el){
 if(!isViewportEl(el))return false;
 if(el===D.documentElement)return true;
 function own(e){var o=getComputedStyle(e).overflowY;return o!=='visible'&&o!=='clip';}
 return !(own(el)&&own(D.documentElement));}
var BOXIDX={offsetWidth:2,offsetHeight:3,clientLeft:6,clientTop:7,scrollWidth:8,scrollHeight:9};
Object.keys(BOXIDX).forEach(function(a){var i=BOXIDX[a];Object.defineProperty(P,a,{configurable:true,get:i<8?function(){return NV.__vitaBoxSide(this,i);}:function(){return boxOf(this)[i];}});});
['clientWidth','clientHeight'].forEach(function(a,n){Object.defineProperty(P,a,{configurable:true,get:function(){if(isViewportEl(this)){return viewport()[2+n];}return NV.__vitaBoxSide(this,4+n);}});});
/* offsetParent and the offsets from it, as CSSOM View has them, worked
   out natively: the nearest positioned ancestor, or a td, th or table
   for a static element, or the body (VitaSurf; it had been the body for
   every element, and each offset read two boxes in script) */
Object.defineProperty(P,'offsetParent',{configurable:true,get:function(){var o=NV.__vitaOffset(this);return o?o[0]:null;}});
['offsetTop','offsetLeft'].forEach(function(a,n){Object.defineProperty(P,a,{configurable:true,get:function(){var o=NV.__vitaOffset(this);return o?o[1+n]:0;}});});
['scrollTop','scrollLeft'].forEach(function(a,n){Object.defineProperty(P,a,{configurable:true,get:function(){if(scrollsPage(this)){return viewport()[1-n];}return boxOf(this)[11-n];},set:function(v){v=Number(v)||0;
 /* a box that scrolls its own content, or the page (VitaSurf) */
 scrollGo(scrollsPage(this)?W:this,n===1?v:null,n===1?null:v);}});});
P.tabIndex=0;
['onclick','onchange','onsubmit','oninput','onkeydown','onkeyup','onkeypress','onmousedown','onmouseup','onmouseover','onmouseout','onfocus','onblur','onload','onerror','ontouchstart','ontouchend'].forEach(function(h){Object.defineProperty(P,h,{configurable:true,get:function(){return this['__'+h]||null;},set:function(f){this['__'+h]=f;if(typeof f==='function')this.addEventListener(h.slice(2),function(e){return f.call(this,e);});}});});
/* a box's rectangle as it is painted, its transforms and all, x, y, width
   and height, in the window */
/* a shape's inside a graphic, which has no box (VitaSurf) */
function svgRect(el){
 var r=el.namespaceURI==='http://www.w3.org/2000/svg'&&NV.__vitaSvgRect?NV.__vitaSvgRect(el):null;
 return r?{svg:r}:null;}
function seenRect(b){var s=b[12]?[0,0]:viewport();return [b[17]-s[0],b[18]-s[1],b[19],b[20]];}
P.getBoundingClientRect=function(){var b=NV.__vitaBox(this)||svgRect(this);if(!b)return {top:0,left:0,right:0,bottom:0,width:0,height:0,x:0,y:0};b=b.svg?b.svg:seenRect(b);return {x:b[0],y:b[1],left:b[0],top:b[1],width:b[2],height:b[3],right:b[0]+b[2],bottom:b[1]+b[3]};};
/* rectangles from a native's x, y, width and height on the page */
function pageRects(a){
 var s=viewport(),out=[],i;
 for(i=0;a&&i<a.length;i+=4)out.push(new REAL.DOMRect(a[i]-s[0],a[i+1]-s[1],a[i+2],a[i+3]));
 return out;}
P.getClientRects=function(){
 /* one for each line of an inline that is on several */
 var a=NV.__vitaInlineRects(this),r;
 if(a)return pageRects(a);
 if((r=svgRect(this)))return [this.getBoundingClientRect()];
 /* one of no size too, for a box of none: jQuery's :visible goes by it */
 r=this.getBoundingClientRect();return r.width||r.height||NV.__vitaBox(this)?[r]:[];};
P.focus=P.blur=P.select=function(){};
/* CSSOM View's scroll into view: each box around the element that scrolls,
   then the page, by as much as puts the element where it is asked for, less
   its scroll-margin and their scroll-padding. page(dx,dy) scrolls the page. */
function ivBy(how,a0,a1,p0,p1){
 var big=a1-a0>p1-p0;
 if(how==='start')return a0-p0;
 if(how==='end')return a1-p1;
 if(how==='center')return (a0+a1-p0-p1)/2;
 if(a0>=p0&&a1<=p1||a0<=p0&&a1>=p1)return 0;
 return (a0<p0)!==big?a0-p0:a1-p1;}
function ivSides(cs,name){
 return ['Top','Right','Bottom','Left'].map(function(k){return parseFloat(cs[name+k])||0;});}
/* at is a part of the element to bring there instead of all of it */
function intoView(el,block,inline,page,how,at){
 var b=NV.__vitaBox(el),cs,m,r,p,b2,q,o,pad,x,y,dx,dy,pos,own,root=D.documentElement;
 if(!b&&!at)return;
 cs=computedStyle(el);m=at?[0,0,0,0]:ivSides(cs,'scrollMargin');pos=cs.position;
 r=at||el.getBoundingClientRect();
 r={t:r.top-m[0],r:r.right+m[1],b:r.bottom+m[2],l:r.left-m[3]};
 for(p=el.parentNode||shadowHost(el);p&&pos!=='fixed';p=p.parentNode||shadowHost(p)){
  if(p.nodeType!==1||p===root)continue;
  if(p===D.body&&scrollsPage(p))continue;
  cs=computedStyle(p);
  own=cs.position;
  if(pos==='absolute'&&own==='static')continue;
  pos=own;
  b2=boxOf(p);
  if(b2[8]<=b2[4]&&b2[9]<=b2[5])continue;
  if(/^(visible|clip)$/.test(cs.overflowX)&&/^(visible|clip)$/.test(cs.overflowY))continue;
  q=p.getBoundingClientRect();pad=ivSides(cs,'scrollPadding');
  x=q.left+b2[6];y=q.top+b2[7];
  dx=ivBy(inline,r.l,r.r,x+pad[3],x+b2[4]-pad[1]);
  dy=ivBy(block,r.t,r.b,y+pad[0],y+b2[5]-pad[2]);
  if(!dx&&!dy)continue;
  /* one that goes there smoothly will be there for the ones around it */
  o=scrollGo(p,dx?Math.round(b2[10]+dx):null,dy?Math.round(b2[11]+dy):null,how);
  if(o)o=[,,,,,,,,,,o[0],o[1]];else o=boxOf(p);
  dx=o[10]-b2[10];dy=o[11]-b2[11];
  r.l-=dx;r.r-=dx;r.t-=dy;r.b-=dy;}
 if(pos==='fixed')return;
 pad=ivSides(computedStyle(root),'scrollPadding');q=viewport();
 page(ivBy(inline,r.l,r.r,pad[3],q[2]-pad[1]),ivBy(block,r.t,r.b,pad[0],q[3]-pad[2]));}
function ivPage(how){return function(dx,dy){
 var s;
 if(dx||dy){s=viewport();scrollGo(W,Math.max(0,Math.round(s[0]+dx)),Math.max(0,Math.round(s[1]+dy)),how);}};}
var IV={start:1,center:1,end:1,nearest:1};
P.scrollIntoView=function(arg){
 var block='start',inline='nearest',how;
 if(arg===false)block='end';
 else if(arg&&typeof arg==='object'){
  how=arg.behavior;
  if(arg.block!==undefined)block=String(arg.block);
  if(arg.inline!==undefined)inline=String(arg.inline);
  if(!IV[block]||!IV[inline])
   throw new TypeError("Failed to execute 'scrollIntoView' on 'Element': The provided value is not a valid enum value of type ScrollLogicalPosition.");}
 intoView(this,block,inline,ivPage(how),how);};
/* where a link to a place in the page goes: the element at the top, less
   what the page keeps for its header */
NV.__vitaFragmentOffset=function(el){
 var s=viewport(),to=null;
 intoView(el,'start','nearest',function(dx,dy){to=[s[0]+dx,s[1]+dy];},'instant');
 return to;};
/* A disabled form control is not clickable: click() on one dispatches
   nothing at all. Dispatching a click at it explicitly still works,
   which is the difference the tests turn on. */
/* The events this browser fires itself are trusted, as a browser's are,
   and the ones a page makes are not (VitaSurf). isTrusted said false for
   every event, so a page that only answers the browser -- the claude.ai
   challenge's widget takes no message a page could have forged -- heard
   nothing. Kept here, where no page can add to it. */
var TRUSTED=new WeakSet();
function uaEvent(e){try{TRUSTED.add(e);}catch(x){}return e;}
/* each event's own, and not to be redefined, as [LegacyUnforgeable] has
   it: a page cannot make its own event claim to be the browser's */
var TRUST_GET=Object.getOwnPropertyDescriptor({get isTrusted(){
 return TRUSTED.has(this);}},'isTrusted').get;
function ownTrust(e){
 try{Object.defineProperty(e,'isTrusted',{get:TRUST_GET,enumerable:true,
  configurable:false});}catch(x){}}

var FORM_CONTROLS=' BUTTON INPUT SELECT TEXTAREA FIELDSET OPTGROUP OPTION ';
function isDisabledControl(el){
 return !!el&&el.nodeType===1&&
  FORM_CONTROLS.indexOf(' '+el.tagName+' ')>=0&&!!el.disabled;}
/* the elements whose click() is under way: another of theirs meanwhile does
   nothing, by the HTML standard. A button whose handler clicks the link in it,
   and hears that click too, as Google's do, went round until the stack ended */
var CLICKING=new WeakSet();
P.click=function(){
 if(isDisabledControl(this)||CLICKING.has(this))return;
 /* the HTML standard's synthetic pointer event, whose view is the
    node document's window */
 var d=this.ownerDocument,e=new REAL.PointerEvent('click',{bubbles:true,
  cancelable:true,composed:true,view:d&&d.defaultView||null,pointerId:-1,
  pointerType:'',isPrimary:false});
 CLICKING.add(this);
 try{this.dispatchEvent(e);}finally{CLICKING.delete(this);}};
P.contains=function(n){
 var f=typeof NV.__vitaIsAncestor==='function'?NV.__vitaIsAncestor(this,n):undefined;
 if(f!==undefined)return f;
 while(n){if(n===this)return true;n=n.parentNode;}return false;};
/* jQuery sorts selector results with this, so a missing one takes out
   every script that uses jQuery's own selector engine. */
var TREE_RANK=new WeakMap(),treeRanks=0;
function treeRank(n){
 var r=TREE_RANK.get(n);
 if(r===undefined)TREE_RANK.set(n,r=++treeRanks);
 return r;}
P.compareDocumentPosition=function(other){
 if(other===this)return 0;
 if(!other||other.nodeType===undefined)return 1;
 /* the DOM standard's steps, an attribute standing at its element:
    after it, and before its element's children (VitaSurf) */
 var n1=other,n2=this,a1=null,a2=null,c1=[],c2=[],n,i;
 if(n1.nodeType===2){a1=n1;n1=a1.ownerElement;}
 if(n2.nodeType===2){a2=n2;n2=a2.ownerElement;
  if(a1&&n1&&n2===n1){
   var at=n2.attributes;
   for(i=0;i<at.length;i++){
    if(at[i]===a1)return 32+2;
    if(at[i]===a2)return 32+4;}}}
 if(!n1||!n2)return 1+32+(n1?2:4);
 for(n=n1;n;n=n.parentNode)c1.unshift(n);
 for(n=n2;n;n=n.parentNode)c2.unshift(n);
 /* in no one tree, and in the order they were first asked about */
 if(c1[0]!==c2[0])return 1+32+(treeRank(c1[0])<treeRank(c2[0])?2:4);
 if(n1===n2)return a2?8+2:16+4;
 if(!a1&&c2.indexOf(n1)>=0)return 8+2;
 if(!a2&&c1.indexOf(n2)>=0)return 16+4;
 i=0;while(c1[i]&&c2[i]&&c1[i]===c2[i])i++;
 if(!c1[i])return 2;
 if(!c2[i])return 4;
 for(n=c1[i];n;n=n.nextSibling)if(n===c2[i])return 2;
 return 4;};
P.hasChildNodes=function(){return this.firstChild!==null;};
P.remove=function(){var p=this.parentNode;if(p)OWN_REMOVE.call(p,this);};
P.getElementsByClassName=function(c){return this.querySelectorAll('.'+c);};
/* Selector engine. Matching walks upwards from a candidate rather than
   down from the root, and the candidates come from getElementsByTagName,
   which is a single call into libdom. A tree walk in JavaScript over a
   document the size of a Wikipedia article costs seconds on the Vita. */
/* An identifier may carry CSS escapes: a backslash and up to six hex
   digits for a code point, or a backslash and any one character taken
   literally. Tailwind's own class names need this -- md:w-1/2 is written
   .md\:w-1\/2 in a selector -- and without it the whole compound failed
   to parse and matched nothing. */
/* Anything above ASCII is an identifier character in CSS with no escape
   needed, which is how a class name in another script is written. */
var ICH='(?:[\\w-]|[^\\x00-\\x7f]|'+
 '\\\\[0-9a-fA-F]{1,6}(?:\\r\\n|[ \\t\\r\\n\\f])?|\\\\[^\\n])';
/* How many characters the escape starting at i occupies. A hex escape
   swallows one whitespace character after its digits, and that space is
   part of the escape rather than a separator -- reading it as one split
   #\\30 nextIsWhiteSpace in half. */
function escLen(t,i){
 var j=i+1,n=0;
 while(j<t.length&&n<6&&/[0-9a-fA-F]/.test(t.charAt(j))){j++;n++;}
 if(n===0)return 2;
 if(j<t.length&&/[ \t\r\n\f]/.test(t.charAt(j))){
  if(t.charAt(j)==='\r'&&t.charAt(j+1)==='\n')j++;
  j++;}
 return j-i;}
function unescapeIdent(t){
 if(String(t).indexOf('\\')<0)return String(t);
 return String(t).replace(
  /\\([0-9a-fA-F]{1,6})(?:\r\n|[ \t\r\n\f])?|\\([^\n])/g,
  function(m,hex,ch){
   if(hex===undefined)return ch;
   var cp=parseInt(hex,16);
   if(cp===0||cp>0x10FFFF||(cp>=0xD800&&cp<=0xDFFF))return '�';
   return String.fromCodePoint?String.fromCodePoint(cp):String.fromCharCode(cp);});}
/* What each piece of a selector is, read where the last one ended. An
   identifier starts with a letter, an underscore, an escape or a character
   past ASCII, a hyphen before it or not, or with two hyphens: #1a and .-1
   are no selectors, and were taken as some (VitaSurf). */
var IDENT='(?:--|-?(?:[a-zA-Z_]|[^\\x00-\\x7f]|\\\\[0-9a-fA-F]{1,6}(?:\\r\\n|[ \\t\\r\\n\\f])?|'+
 '\\\\[^\\n0-9a-fA-F]))'+ICH+'*';
var NAME_AT=new RegExp(IDENT,'y');
/* a type, with the namespaces a selector can name without a declaration
   of them, any and none */
var TYPE_AT=new RegExp('(\\*?\\|(?!=))?('+IDENT+'|\\*)','y');
/* an attribute test, with Selectors 4's i or s flag after its value; the
   end of the text closes what is open */
var ATTR_AT=new RegExp('\\[\\s*(?:\\*?\\|(?!=))?('+IDENT+')\\s*(?:([~^$*|]?=)\\s*'+
 '("(?:[^"\\\\\\n]|\\\\[^])*(?:"|$)|\'(?:[^\'\\\\\\n]|\\\\[^])*(?:\'|$)|'+IDENT+
 ')\\s*([iIsS])?\\s*)?(?:\\]|$)','y');
var NTH_RE=/^\s*(even|odd|[+-]?\d+|[+-]?\d*n(?:\s*[+-]\s*\d+)?)(?:\s+of\s+([^]+?))?\s*$/i;
function readAt(re,t,i){re.lastIndex=i;return re.exec(t);}
/* Where the parenthesis open at i closes, or the text's end. */
function closeParen(t,i){
 var depth=0,quote=null,ch;
 for(;i<t.length;i++){
  ch=t.charAt(i);
  if(ch==='\\'){i+=escLen(t,i)-1;continue;}
  if(quote!==null){if(ch===quote)quote=null;continue;}
  if(ch==='"'||ch==="'")quote=ch;
  else if(ch==='('||ch==='[')depth++;
  else if((ch===')'||ch===']')&&--depth===0)return i;}
 return t.length;}
/* The pseudo-classes Chrome knows; one it does not makes the selector
   invalid. jQuery's own, :visible and :contains() among them, had each
   matched every element, where jQuery reads the error and answers itself
   (VitaSurf). */
var PCLASS=' active active-view-transition any-link autofill buffering checked current default defined '+
 'disabled empty enabled first-child first-of-type focus focus-visible focus-within fullscreen future host '+
 'hover in-range indeterminate interest-source interest-target invalid last-child last-of-type link modal '+
 'muted only-child only-of-type open optional out-of-range past paused picture-in-picture '+
 'placeholder-shown playing popover-open read-only read-write required root scope seeking stalled target '+
 'target-current target-before target-after user-invalid user-valid valid visited volume-locked '+
 'window-inactive xr-overlay -webkit-any-link -webkit-autofill -webkit-drag -webkit-full-page-media '+
 '-webkit-full-screen -webkit-full-screen-ancestor vertical horizontal corner-present increment decrement '+
 'start end double-button single-button no-button ';
/* A pseudo-element selects no element, so a selector carrying one matches
   nothing, which is what a browser returns for it. */
var PELEM=' before after first-line first-letter selection placeholder marker backdrop '+
 'file-selector-button cue grammar-error spelling-error target-text view-transition details-content '+
 'scroll-marker scroll-marker-group checkmark picker-icon search-text column ';
var PELEM_FN=' cue slotted part highlight view-transition-group view-transition-image-pair '+
 'view-transition-old view-transition-new scroll-button picker ';
/* One pseudo-class or element's own part of a compound: what it is asked
   with, or null for one that is none. NEST says what it is in: 1 any
   argument, 2 a :has(). */
function parsePseudo(two,name,arg,nest){
 var sub=null,g,m;
 if(two||(arg===null&&/^(?:before|after|first-line|first-letter)$/.test(name))){
  if(nest)return null;
  if(arg===null?PELEM.indexOf(' '+name+' ')<0&&name.slice(0,8)!=='-webkit-':
   PELEM_FN.indexOf(' '+name+' ')<0||/^\s*$/.test(arg))return null;
  return {name:name,arg:arg,sub:null,element:true};}
 if(arg===null)return PCLASS.indexOf(' '+name+' ')<0?null:{name:name,arg:null,sub:null,element:false};
 switch(name){
 case 'is':case 'where':
  /* a list whose items that are no selectors are left out */
  sub=parseList(arg,nest||1,false,true);break;
 case 'not':case '-webkit-any':
  sub=parseList(arg,nest||1,false,false);if(sub.bad)return null;
  break;
 case 'has':
  if(nest===2)return null;
  sub=parseList(arg,2,true,false);if(sub.bad)return null;
  break;
 case 'nth-child':case 'nth-last-child':case 'nth-of-type':case 'nth-last-of-type':
  m=NTH_RE.exec(arg);if(!m||(m[2]!==undefined&&name.slice(-5)!=='child'))return null;
  /* An+B of S: counted among the siblings S matches (VitaSurf) */
  if(m[2]!==undefined){sub=parseList(m[2],nest||1,false,false);if(sub.bad)return null;}
  arg=m[1];break;
 case 'lang':case 'dir':case 'state':
  arg=arg.trim();g=readAt(NAME_AT,arg,0);
  if(!g||g[0].length!==arg.length)return null;
  arg=unescapeIdent(arg);break;
 case 'host':case 'host-context':
  sub=parseList(arg,nest||1,false,false);if(sub.bad||sub.length!==1||sub[0].length!==1)return null;
  break;
 default:return null;}
 return {name:name,arg:arg,sub:sub,element:false};}
/* The compound at i of t: {q, end}, or null where there is none that is
   valid. */
function parseCompound(t,i,nest){
 var q={tag:null,tagUpper:null,id:null,classes:[],attrs:[],pseudos:[]},from=i,m,ch,two,name,arg,end,p,elem=false;
 if((m=readAt(TYPE_AT,t,i))){
  i+=m[0].length;
  /* A type selector is case insensitive only for HTML elements, so both
     spellings are kept: tagName is upper case for HTML and as written for
     foreign elements such as those inside an inline <svg>. */
  if(m[2]!=='*'){q.tag=unescapeIdent(m[2]);q.tagUpper=q.tag.toUpperCase();}
  /* |a is one in no namespace, and every element has one */
  if(m[1]==='|')q.pseudos.push({name:'never',arg:null,sub:null,element:true});}
 for(;i<t.length;){
  ch=t.charAt(i);
  if(ch==='#'||ch==='.'){
   m=readAt(NAME_AT,t,i+1);if(!m||elem)return null;
   name=unescapeIdent(m[0]);i+=1+m[0].length;
   if(ch==='.')q.classes.push(name);
   else if(q.id===null)q.id=name;
   else q.attrs.push({name:'id',op:'=',val:name,ci:false});
   continue;}
  if(ch==='['){
   m=readAt(ATTR_AT,t,i);if(!m||elem)return null;
   i+=m[0].length;arg=m[3];
   if(arg!==undefined&&(arg.charAt(0)==='"'||arg.charAt(0)==="'"))
    arg=arg.length>1&&arg.charAt(arg.length-1)===arg.charAt(0)?arg.slice(1,-1):arg.slice(1);
   q.attrs.push({name:unescapeIdent(m[1]),op:m[2]||null,val:arg===undefined?null:unescapeIdent(arg),
    ci:m[4]==='i'||m[4]==='I'});
   continue;}
  /* the nesting selector outside a style rule is :scope */
  if(ch==='&'){if(elem)return null;q.pseudos.push({name:'scope',arg:null,sub:null,element:false});i++;continue;}
  if(ch!==':')break;
  two=t.charAt(i+1)===':';i+=two?2:1;
  m=readAt(NAME_AT,t,i);if(!m)return null;
  i+=m[0].length;name=asciiLower(unescapeIdent(m[0]));arg=null;
  if(t.charAt(i)==='('){end=closeParen(t,i);arg=t.slice(i+1,end);i=Math.min(end+1,t.length);}
  p=parsePseudo(two,name,arg,nest);
  /* after a pseudo-element, only what can be asked of one */
  if(!p||(elem&&elem!==2))return null;
  if(p.element)elem=/^(?:-webkit-|part$|slotted$|file-selector-button$)/.test(name)?2:1;
  q.pseudos.push(p);}
 return i===from?null:{q:q,end:i};}
/* A selector list: groups, each a list of compounds with the combinator
   that joins it to the one before, the first's being the one that leads an
   argument of :has(). bad is set for one that is not valid, and one where
   items may be dropped (LAX) is what is left. */
function parseList(t,nest,rel,lax){
 var out=[],i=0,n=t.length,parts,comb,m,c,from,ws=/[ \t\r\n\f]*/y,bad;
 out.bad=false;
 for(;;){
  parts=[];comb=null;bad=false;from=i;
  for(;;){
   m=readAt(ws,t,i)[0].length;i+=m;c=t.charAt(i);
   if(i>=n||c===','){if(!parts.length||comb!==null)bad=true;break;}
   if(c==='>'||c==='+'||c==='~'){
    if(comb!==null||(!parts.length&&!rel)){bad=true;break;}
    comb=c;i++;continue;}
   if(parts.length&&comb===null&&!m){bad=true;break;}
   m=parseCompound(t,i,nest);
   if(!m){bad=true;break;}
   parts.push({sel:m.q,comb:comb});comb=null;i=m.end;}
  if(!bad)out.push(parts);
  else{
   if(!lax){out.bad=true;return out;}
   /* on to the next item */
   for(i=from;i<n&&t.charAt(i)!==',';i++){
    c=t.charAt(i);
    if(c==='\\')i++;
    else if(c==='('||c==='[')i=closeParen(t,i);}}
  if(i>=n)return out;
  i++;}}
var HTML_NS='http://www.w3.org/1999/xhtml';
function attrOk(el,q){var v=OWN_GET.call(el,q.name);if(v===null)return false;if(!q.op)return true;
 /* the i flag compares ASCII letters without case */
 if(q.ci)return attrValOk(v.replace(/[A-Z]+/g,lowerAscii),{op:q.op,val:q.val.replace(/[A-Z]+/g,lowerAscii)});
 return attrValOk(v,q);}
function lowerAscii(s){return s.toLowerCase();}
function attrValOk(v,q){
 switch(q.op){case '=':return v===q.val;case '^=':return v.indexOf(q.val)===0;
 case '$=':return q.val.length<=v.length&&v.indexOf(q.val,v.length-q.val.length)>=0;
 case '*=':return v.indexOf(q.val)>=0;
 case '~=':return (' '+v+' ').indexOf(' '+q.val+' ')>=0;
 case '|=':return v===q.val||v.indexOf(q.val+'-')===0;default:return false;}}
/* A class attribute is split on ASCII whitespace, not on the space
   character alone: a tab or a newline between two names separates them
   too. */
var CLASS_WS=/[ \t\r\n\f]+/;
function classSet(el){
 var cn=el.getAttribute?OWN_GET.call(el,'class'):null;
 return cn?String(cn).split(CLASS_WS).filter(function(x){return x!=='';}):[];}
function prevEl(n){for(n=n.previousSibling;n;n=n.previousSibling)if(n.nodeType===1)return n;return null;}
function nextEl(n){for(n=n.nextSibling;n;n=n.nextSibling)if(n.nodeType===1)return n;return null;}
/* An element's place among its siblings, kept while the tree keeps its
   shape (VitaSurf): each was counted by walking every sibling before it,
   so :nth-child over a list of 3000 walked four and a half million
   siblings a query, and a page's querySelectorAll ran out its time. A
   place is found from the nearest sibling already placed. */
var IDX={g:-2,c:null,ce:null,t:null,te:null};
function idxMaps(){var g=treeGen();if(g<0)return null;
 if(g!==IDX.g){IDX.g=g;IDX.c=new WeakMap();IDX.ce=new WeakMap();IDX.t=new WeakMap();IDX.te=new WeakMap();}
 return IDX;}
function anyEl(){return true;}
function sameType(n,el){return n.tagName===el.tagName;}
function placeOf(el,map,step,same){
 var path=[],n=el,i=0,v;
 while(n){v=map.get(n);if(v!==undefined){i=v;break;}path.push(n);
  do{n=step(n);}while(n&&!same(n,el));}
 for(var k=path.length-1;k>=0;k--)map.set(path[k],++i);
 return i;}
function elIndex(el){var m=idxMaps();if(m)return placeOf(el,m.c,prevEl,anyEl);
 var i=1,n=prevEl(el);while(n){i++;n=prevEl(n);}return i;}
function elIndexEnd(el){var m=idxMaps();if(m)return placeOf(el,m.ce,nextEl,anyEl);
 var i=1,n=nextEl(el);while(n){i++;n=nextEl(n);}return i;}
function typeIndex(el,back){var m=idxMaps();
 if(m)return placeOf(el,back?m.te:m.t,back?nextEl:prevEl,sameType);
 var i=1,n=back?nextEl(el):prevEl(el);
 while(n){if(n.tagName===el.tagName)i++;n=back?nextEl(n):prevEl(n);}return i;}
/* :nth-child(An+B of S): the element matches S and its place is among
   the siblings that match S */
function ofIndex(el,sub,back,arg){
 if(!anyGroup(el,sub))return false;
 var i=1,n=back?nextEl(el):prevEl(el);
 while(n){if(anyGroup(n,sub))i++;n=back?nextEl(n):prevEl(n);}
 return nthOk(arg,i);}
/* an+b, and the odd and even that stand for 2n+1 and 2n. */
function nthOk(arg,i){
 arg=String(arg===null||arg===undefined?'':arg).replace(/\s+/g,'').toLowerCase();
 if(arg==='odd')return i%2===1;
 if(arg==='even')return i%2===0;
 var m=/^([+-]?\d*)n([+-]\d+)?$/.exec(arg);
 if(m){
  var a=(m[1]===''||m[1]==='+')?1:(m[1]==='-'?-1:parseInt(m[1],10));
  var b=m[2]?parseInt(m[2],10):0;
  if(a===0)return i===b;
  var k=(i-b)/a;
  return k>=0&&k===Math.floor(k);}
 var n=parseInt(arg,10);
 return !isNaN(n)&&i===n;}
function anyGroup(el,groups){
 for(var i=0;i<groups.length;i++)if(matchAt(el,groups[i],groups[i].length-1))return true;
 return false;}
/* :has(): whether an argument finds an element below el, or after it for
   one led by + or ~ (VitaSurf). An argument's first compound is placed by
   the combinator that leads it, a descendant of el without one, and what
   is left of the found element in the argument is below or after el too:
   the leading combinators had been dropped, and :has(.a .b) took an .a
   above el. */
function hasMatch(el,groups){
 var i,g,lead,n,below=null;
 for(i=0;i<groups.length;i++){
  g=groups[i];lead=g[0].comb;
  if(lead==='+'||lead==='~'){
   for(n=nextEl(el);n;n=nextEl(n)){
    if(hasAt(n,g,g.length-1,el,lead)||(g.length>1&&hasBelow(n,g,el,lead)))return true;
    if(lead==='+'&&g.length===1)break;}
   continue;}
  if(lead==='>'&&g.length===1){
   for(n=el.firstChild;n;n=n.nextSibling)
    if(n.nodeType===1&&matchSimple(n,g[0].sel))return true;
   continue;}
  if(hasBelow(el,g,el,lead))return true;}
 return false;}
function hasBelow(at,g,el,lead){
 for(var c=at.firstChild;c;c=c.nextSibling)
  if(c.nodeType===1&&(hasAt(c,g,g.length-1,el,lead)||hasBelow(c,g,el,lead)))return true;
 return false;}
function hasAt(n,parts,i,el,lead){
 if(!matchSimple(n,parts[i].sel))return false;
 var p;
 if(i===0){
  if(lead==='>')return n.parentNode===el;
  if(lead==='+')return prevEl(n)===el;
  if(lead==='~'){for(p=prevEl(n);p;p=prevEl(p))if(p===el)return true;return false;}
  for(p=n.parentNode;p;p=p.parentNode)if(p===el)return true;
  return false;}
 var comb=parts[i].comb;
 if(comb==='>'){p=n.parentNode;return !!p&&p!==el&&p.nodeType===1&&hasAt(p,parts,i-1,el,lead);}
 if(comb==='+'){p=prevEl(n);return !!p&&p!==el&&hasAt(p,parts,i-1,el,lead);}
 if(comb==='~'){for(p=prevEl(n);p&&p!==el;p=prevEl(p))if(hasAt(p,parts,i-1,el,lead))return true;return false;}
 for(p=n.parentNode;p&&p!==el&&p.nodeType===1;p=p.parentNode)if(hasAt(p,parts,i-1,el,lead))return true;
 return false;}
/* Whether a popover is shown: the element's own state, kept in C where
   :popover-open in the style sheets reads it too (VitaSurf). */
var POPQ=typeof window!=='undefined'&&typeof NV.__vitaPopover==='function'?
 NV.__vitaPopover:null;
function focusIn(el,within){
 var f=typeof focused!=='undefined'?focused:null,n,p,h;
 if(!f||!ceInDoc(f))return false;
 if(f===el)return true;
 for(n=f;n;){
  /* what is in a slot is within the tree the slot is in as well */
  p=within&&slotAround(n)||n.parentNode;
  if(!p){h=shadowHost(n);if(h===el)return true;n=h;continue;}
  if(within&&p===el)return true;
  n=p;}
 return false;}
/* the slot an element is in, whether its tree is open or closed, or null */
function slotAround(n){
 var h=n.parentNode,r=h&&h.nodeType===1&&n.nodeType===1?SH_ROOT(h):null,ss,j,name;
 if(!r)return null;
 name=OWN_GET.call(n,'slot')||'';ss=r.querySelectorAll('slot');
 for(j=0;j<ss.length;j++)
  if((OWN_GET.call(ss[j],'name')||'')===name)return ss[j];
 return null;}
function popoverShown(el){
 return !!POPQ&&OWN_HAS.call(el,'popover')&&POPQ(el)===true;}
function pseudoOk(el,p){
 if(p.element)return false;
 switch(p.name){
 case 'not':return !anyGroup(el,p.sub);
 case 'is':case '-webkit-any':case 'where':return anyGroup(el,p.sub);
 case 'has':return hasMatch(el,p.sub);
 case 'first-child':return prevEl(el)===null;
 case 'last-child':return nextEl(el)===null;
 case 'only-child':return prevEl(el)===null&&nextEl(el)===null;
 case 'first-of-type':return typeIndex(el)===1;
 case 'last-of-type':return typeIndex(el,true)===1;
 case 'only-of-type':return typeIndex(el)===1&&typeIndex(el,true)===1;
 case 'nth-child':return p.sub?ofIndex(el,p.sub,false,p.arg):nthOk(p.arg,elIndex(el));
 case 'nth-last-child':return p.sub?ofIndex(el,p.sub,true,p.arg):nthOk(p.arg,elIndexEnd(el));
 case 'nth-of-type':return nthOk(p.arg,typeIndex(el));
 case 'nth-last-of-type':return nthOk(p.arg,typeIndex(el,true));
 case 'empty':
  for(var i=0,c=kidsOf(el);i<c.length;i++){
   if(c[i].nodeType===1)return false;
   if(c[i].nodeType===3&&String(c[i].textContent)!=='')return false;}
  return true;
 case 'root':return el===D.documentElement;
 case 'checked':return el.tagName==='OPTION'?NV.__vitaSelected(el):
  el.tagName==='INPUT'&&/^(checkbox|radio)$/i.test(OWN_GET.call(el,'type')||'')&&NV.__vitaChecked(el);
 case 'disabled':return DISABLEABLE.indexOf(' '+el.tagName+' ')>=0&&stateDisabled(el);
 case 'enabled':return DISABLEABLE.indexOf(' '+el.tagName+' ')>=0&&!stateDisabled(el);
 case 'required':return REQUIRABLE.test(el.tagName)&&OWN_HAS.call(el,'required');
 case 'optional':return el.tagName==='BUTTON'||(REQUIRABLE.test(el.tagName)&&!OWN_HAS.call(el,'required'));
 case 'read-only':return !stateWritable(el);
 case 'read-write':return stateWritable(el);
 case 'valid':case 'invalid':return stateValid(el)===(p.name==='valid');
 case 'in-range':case 'out-of-range':
  if(el.tagName!=='INPUT'||!NUMERIC_TYPES[inputType(el)]||barred(el)||
   !(OWN_HAS.call(el,'min')||OWN_HAS.call(el,'max')||inputType(el)==='range'))return false;
  return (el.validity.rangeUnderflow||el.validity.rangeOverflow)===(p.name==='out-of-range');
 case 'placeholder-shown':
  return (el.tagName==='INPUT'?SELECTION_TYPES[inputType(el)]===1||/^(?:email|number)$/.test(inputType(el)):
   el.tagName==='TEXTAREA')&&OWN_HAS.call(el,'placeholder')&&el.value==='';
 case 'default':return stateDefault(el);
 case 'lang':return langOf(el,asciiLower(p.arg));
 case 'dir':return dirOf(el)===asciiLower(p.arg);
 case 'modal':return (NV.__vitaTopLayer(el)&2)!==0;
 case 'fullscreen':case '-webkit-full-screen':return (NV.__vitaTopLayer(el)&4)!==0;
 case 'playing':case 'paused':
  return (el.tagName==='VIDEO'||el.tagName==='AUDIO')&&el.paused===(p.name==='paused');
 case 'muted':return (el.tagName==='VIDEO'||el.tagName==='AUDIO')&&el.muted;
 case 'link':case 'any-link':case '-webkit-any-link':
  return (el.tagName==='A'||el.tagName==='AREA')&&OWN_HAS.call(el,'href');
 case 'defined':return el.__ceState===2||!ceMayBe(el);
 case 'state':return !!el.__ceStates&&el.__ceStates.has(p.arg);
 case 'scope':return el===SCOPE;
 case 'popover-open':return popoverShown(el);
 case 'open':
  return (el.tagName==='DETAILS'||el.tagName==='DIALOG')&&OWN_HAS.call(el,'open');
 /* what has focus, which a shadow host matches :focus for while it is
    in its tree, as the style sheets have it */
 case 'focus':return focusIn(el,false);
 case 'focus-within':return focusIn(el,true);
 case 'focus-visible':
  return focusIn(el,false)&&focused===el&&focusSeen;
 /* Nothing here has a pointer or a history. */
 case 'indeterminate':
  if(el.tagName==='PROGRESS')return !OWN_HAS.call(el,'value');
  if(el.tagName!=='INPUT')return false;
  if(inputType(el)==='radio')
   return radioGroup(el).every(function(r){return !NV.__vitaChecked(r);});
  return inputType(el)==='checkbox'&&NV.__vitaIndeterminate(el);
 case 'target':
  return el===(aimed===undefined?fragmentOf(AIM0):aimed);
 /* and the rest name what nothing here is in: :hover, :visited, the
    parts of a scroll bar */
 default:return false;}}
var DISABLEABLE=' BUTTON INPUT SELECT TEXTAREA OPTGROUP OPTION FIELDSET ';
var REQUIRABLE=/^(?:INPUT|SELECT|TEXTAREA)$/;
/* The element a fragment names, by its id or as an anchor, and the page's
   :target (VitaSurf): what the address it was opened with names until it
   goes to another of itself. replaceState and pushState leave it. */
function fragmentOf(url){
 var i=url.indexOf('#'),t=i<0?'':url.slice(i+1),e,l,k;
 if(!t)return null;
 for(k=0;k<2;k++){
  if(e=D.getElementById(t))return e;
  l=D.getElementsByName(t);
  for(i=0;i<l.length;i++)if(l[i].tagName==='A')return l[i];
  try{t=decodeURIComponent(t);}catch(x){return null;}}
 return null;}
var AIM0=location.href,aimed;
function aimAt(url){aimed=fragmentOf(url);NV.__vitaSetTarget(aimed);return aimed;}
function stateDisabled(el){
 if(el.tagName==='OPTION')return OWN_HAS.call(el,'disabled')||
  (!!el.parentNode&&el.parentNode.tagName==='OPTGROUP'&&OWN_HAS.call(el.parentNode,'disabled'));
 if(el.tagName==='OPTGROUP')return OWN_HAS.call(el,'disabled');
 return controlDisabled(el);}
function stateWritable(el){
 if(el.tagName==='TEXTAREA'||(el.tagName==='INPUT'&&(SELECTION_TYPES[inputType(el)]===1||
  inputType(el)==='email'||(NUMERIC_TYPES[inputType(el)]===1&&inputType(el)!=='range'))))
  return !OWN_HAS.call(el,'readonly')&&!controlDisabled(el);
 return el.isContentEditable===true;}
/* true or false for what is checked, null for what is not; a form or a
   fieldset is as its controls are */
function stateValid(el){
 var t=el.tagName;
 if(t==='FORM')return !formControls(el,true).some(function(c){return c.tagName!=='FIELDSET'&&stateValid(c)===false;});
 if(t==='FIELDSET')return !listOf(el.querySelectorAll('input,select,textarea,button')).some(function(c){
  return stateValid(c)===false;});
 return barred(el)?null:el.validity.valid;}
function stateDefault(el){
 var t=el.tagName;
 if(t==='OPTION')return OWN_HAS.call(el,'selected');
 if(t==='INPUT'&&/^(?:checkbox|radio)$/.test(inputType(el)))return OWN_HAS.call(el,'checked');
 if(t!=='BUTTON'&&t!=='INPUT')return false;
 function submits(c){return c.tagName==='BUTTON'?c.type==='submit':
  c.tagName==='INPUT'&&/^(?:submit|image)$/.test(inputType(c));}
 return submits(el)&&!!el.form&&formControls(el.form,true).filter(submits)[0]===el;}
function langOf(el,want){
 for(var n=el,v;n&&n.nodeType===1;n=n.parentNode){
  v=OWN_GET.call(n,'lang');
  if(v!==null){v=asciiLower(v);return v===want||v.indexOf(want+'-')===0;}}
 return false;}
function dirOf(el){
 for(var n=el,v;n&&n.nodeType===1;n=n.parentNode){
  v=asciiLower(OWN_GET.call(n,'dir')||'');
  if(v==='ltr'||v==='rtl')return v;
  if(v==='auto')return /^[^A-Za-z\u00c0-\u058f]*[\u0590-\u08ff\ufb1d-\ufdff\ufe70-\ufefc]/.test(n.textContent)?'rtl':'ltr';}
 return 'ltr';}
/* What :scope stands for in the query being answered (VitaSurf): the
   element asked, a document's root element, or a fragment or shadow
   root, the virtual scope the DOM gives them. It matched every element,
   so ":scope > p" found every p below. */
var SCOPE=null;
function scopeOf(n){return n&&n.nodeType===9?n.documentElement:n;}
function scopeOnly(q){return !q.tag&&!q.id&&!q.classes.length&&!q.attrs.length&&
 q.pseudos.length===1&&q.pseudos[0].name==='scope';}
function matchSimple(el,q){if(el.nodeType!==1)return el===SCOPE&&scopeOnly(q);
 if(q.tag){var ns=el.namespaceURI;
  if(ns===HTML_NS){
   if(el.tagName!==q.tagUpper&&el.tagName!==q.tag)return false;
  }else if(el.localName!==q.tag){return false;}}
 if(q.id&&el.id!==q.id)return false;
 if(q.classes.length){
  var set=classSet(el);
  if(!set.length)return false;
  for(var i=0;i<q.classes.length;i++)if(set.indexOf(q.classes[i])<0)return false;}
 for(var j=0;j<q.attrs.length;j++)if(!attrOk(el,q.attrs[j]))return false;
 for(var k=0;k<q.pseudos.length;k++)if(!pseudoOk(el,q.pseudos[k]))return false;
 return true;}
/* Does el match parts[0..i], with parts[i] applying to el? The walk goes
   right to left and backtracks, because a descendant or sibling step that
   matches the nearest candidate is not always the one that lets the rest
   of the selector match. */
function matchAt(el,parts,i){
 if(!matchSimple(el,parts[i].sel))return false;
 if(i===0)return true;
 var comb=parts[i].comb,n;
 if(comb==='>'){n=el.parentNode;return !!n&&(n.nodeType===1||n===SCOPE)&&matchAt(n,parts,i-1);}
 if(comb==='+'){n=prevEl(el);return !!n&&matchAt(n,parts,i-1);}
 if(comb==='~'){for(n=prevEl(el);n;n=prevEl(n))if(matchAt(n,parts,i-1))return true;return false;}
 for(n=el.parentNode;n&&(n.nodeType===1||n===SCOPE);n=n.parentNode)if(matchAt(n,parts,i-1))return true;
 return false;}
/* Compiled selectors, by their text (VitaSurf). Every querySelector,
   matches and closest used to parse its selector afresh, and closest
   did so once per ancestor; a GitHub hydration job spent 7.8 seconds
   of its 20 in this parser and was stopped by the budget. Nothing
   writes into a compiled selector after compile returns, so one copy
   serves every call. Bounded, and simply emptied when full: a page
   uses a few hundred distinct selectors, not thousands. A selector
   that fails to parse is cached as its empty result too, so it keeps
   failing the same way. */
var compiled={},compiledCount=0,compiledHits=0;
/* Cache hits are counted here and handed to C in batches: a crossing
   per call was a real share of a call that finds its answer in C. */
function countHits(){
 if(compiledHits&&typeof NV.__vitaSelector==='function')NV.__vitaSelector(1,compiledHits);
 compiledHits=0;}
/* A selector the general path keeps being asked for is named in the
   log at 1024 uses and each doubling after, so the next fast path is
   chosen from a log rather than guessed (VitaSurf). */
function noteSlow(g,text){
 var n=g.slow=(g.slow|0)+1;
 if(n>=1024&&(n&(n-1))===0&&typeof NV.__vitaSelector==='function')NV.__vitaSelector(6,n,text);}
function compile(selector){
 var text=String(selector),hit=compiled[text];
 if(hit!==undefined){
  if(++compiledHits>=256)countHits();
  if(!hit.bare)noteSlow(hit,text);
  return hit;}
 countHits();
 if(typeof NV.__vitaSelector==='function')NV.__vitaSelector(0);
 if(compiledCount>=512){compiled={};compiledCount=0;}
 hit=compileUncached(text);
 hit.bare=bareTag(hit);
 compiled[text]=hit;compiledCount++;
 return hit;}
/* The one simple selector of a selector that is nothing but an ASCII
   tag name, or null. Those are answered by NV.__vitaTagQuery in C. */
function bareTag(groups){
 if(groups.length!==1||groups[0].length!==1)return null;
 var q=groups[0][0].sel;
 if(!q.tag||q.tag==='*'||q.id||q.classes.length||q.attrs.length||q.pseudos.length)return null;
 return /^[A-Za-z][A-Za-z0-9_-]*$/.test(q.tag)?q:null;}
/* The C answer for a bare tag selector already compiled, or undefined
   to take the general path: mode 0 matches, 1 first, 2 all. */
var tagQuery=typeof NV.__vitaTagQuery==='function'?NV.__vitaTagQuery:null;
function tagFast(el,sel,mode){
 if(tagQuery===null)return undefined;
 var g=compiled[typeof sel==='string'?sel:String(sel)];
 if(g===undefined||!g.bare)return undefined;
 if(++compiledHits>=256)countHits();
 return tagQuery(el,g.bare.tag,mode);}
function compileUncached(text){
 if(text.indexOf('/*')>=0)text=text.replace(/"(?:[^"\\]|\\[^])*"|'(?:[^'\\]|\\[^])*'|\/\*[^]*?(?:\*\/|$)/g,
  function(m){return m.charAt(0)==='/'?'':m;});
 return parseList(text,0,false,false);}
/* What a selector that is none throws, from the method asked. */
function badSelector(sel,method,root){
 var t=root.nodeType;
 return new REAL.DOMException("Failed to execute '"+method+"' on '"+
  (t===9?'Document':t===11?'DocumentFragment':'Element')+"': "+
  (/^\s*$/.test(sel)?'The provided selector is empty.':"'"+sel+"' is not a valid selector."),'SyntaxError');}
function isInside(root,el){if(root.nodeType===9)return true;var n=el.parentNode;while(n){if(n===root)return true;n=n.parentNode;}return false;}
/* Whether the tree under root is the document's. getElementById and the
   C-side tree walk both search the document, so a detached subtree -- a
   template's content, a fragment a component is building -- has to be
   walked here instead, or querySelector on it finds nothing. */
function isPageRoot(n){
 return n===D||(!!n&&n.nodeType===9&&n.documentElement===D.documentElement);}
function inDocument(n){
 /* in C: the climb crossed into C once per ancestor (VitaSurf) */
 if(typeof NV.__vitaConnected==='function')return NV.__vitaConnected(n);
 while(n){
  if(n===D.documentElement)return true;
  if(n.nodeType===9)return isPageRoot(n);
  n=n.parentNode;}
 return false;}
function walkElements(root,out){var c=kidsOf(root),i;
 for(i=0;i<c.length;i++){if(c[i].nodeType===1){out.push(c[i]);walkElements(c[i],out);}}
 return out;}
function select(root,sel,all){
 var groups=compile(String(sel)),out=[];
 if(groups.bad)throw badSelector(String(sel),all?'querySelectorAll':'querySelector',root);
 SCOPE=scopeOf(root);
 var live=isPageRoot(root)||inDocument(root);
 /* one group ending in an id: ask the document directly */
 if(live&&groups.length===1){var key=groups[0][groups[0].length-1].sel;
  if(key.id&&!key.classes.length&&!key.pseudos.length){
   var el=document.getElementById(key.id);
   if(el&&isInside(root,el)&&matchAt(el,groups[0],groups[0].length-1))out.push(el);
   return out;}}
 /* candidates for the right-hand simple selector of every group, found
    in one pass through the tree in C (qjs.c) */
 var keys=groups.map(function(g){return g[g.length-1].sel;});
 var cand=live?NV.__vitaFind(root.nodeType===9?null:root,keys):walkElements(root,[]);
 for(var i=0;i<cand.length;i++){var c=cand[i];
  for(var g=0;g<groups.length;g++){
   if(matchAt(c,groups[g],groups[g].length-1)){out.push(c);break;}}
  if(!all&&out.length)return out;}
 return out;}
var selCount=typeof NV.__vitaSelector==='function'?NV.__vitaSelector:function(){};
P.querySelectorAll=function(sel){
 var f=tagFast(this,sel,2);if(f!==undefined)return f;
 selCount(2);return NV.__vitaStaticList(select(this,sel,true));};
P.querySelector=function(sel){
 var f=tagFast(this,sel,1);if(f!==undefined)return f;
 selCount(3);var r=select(this,sel,false);return r.length?r[0]:null;};
function matchesAny(el,groups){
 for(var g=0;g<groups.length;g++)if(matchAt(el,groups[g],groups[g].length-1))return true;
 return false;}
P.matches=function(sel){
 var f=tagFast(this,sel,0);if(f!==undefined)return f;
 selCount(4);
 var groups=compile(String(sel));
 if(groups.bad)throw badSelector(String(sel),'matches',this);
 SCOPE=this;return matchesAny(this,groups);};
/* closest compiles once and walks up in place (VitaSurf); it called
   matches per ancestor, a cache lookup and a crossing into C each. A
   bare tag -- closest('details'), GitHub's components asking for their
   own element -- is walked in C without a wrapper per ancestor. */
P.closest=function(sel){
 var groups=compile(String(sel)),n=this,steps=0;
 if(groups.bad)throw badSelector(String(sel),'closest',this);
 SCOPE=this;
 if(groups.bare&&typeof NV.__vitaClosestTag==='function')
  return NV.__vitaClosestTag(this,groups.bare.tag,groups.bare.tagUpper);
 while(n&&n.nodeType===1){steps++;if(matchesAny(n,groups)){selCount(5,steps);return n;}n=n.parentNode;}
 selCount(5,steps);
 return null;};
/* The rest of the modern node surface. Polyfills walk these names and
 * read a descriptor for each, so a missing one is not a shim gap to fill
 * later: it throws where the polyfill patches, and takes the page with
 * it. They are ordinary DOM besides. */
Object.defineProperty(P,'nextElementSibling',{configurable:true,get:function(){var n=this.nextSibling;while(n&&n.nodeType!==1)n=n.nextSibling;return n||null;}});
Object.defineProperty(P,'previousElementSibling',{configurable:true,get:function(){var n=this.previousSibling;while(n&&n.nodeType!==1)n=n.previousSibling;return n||null;}});
Object.defineProperty(P,'childElementCount',{configurable:true,get:function(){return this.children.length;}});
/* the four element steps in C when the bindings have them (VitaSurf);
   the getters above stay behind them for anything that is not a node */
if(typeof NV.__vitaElementStep==='function')
 ['firstElementChild','lastElementChild','nextElementSibling',
  'previousElementSibling','parentElement'].forEach(function(k,i){
  var d=Object.getOwnPropertyDescriptor(P,k);
  Object.defineProperty(P,k,{configurable:true,
   get:NV.__vitaElementStep(i,d.get)});});
/* localName, prefix and namespaceURI come from libdom now (qjs.c). An
   SVG clipPath keeps its capital P and an element made with a prefix
   keeps it, neither of which can be guessed from the tag name. These
   stand in only if the C side has no answer -- a node type that has no
   local name at all. */
/* HTML lower-cases ASCII letters and leaves everything else alone, so
   toLowerCase is too much: createElement("\u00c4") keeps its capital. */
function asciiLower(t){
 return String(t).replace(/[A-Z]/g,function(c){
  return String.fromCharCode(c.charCodeAt(0)+32);});}
/* the window's document's, once Node's is what answers for it */
var DOC_BASE=null;
Object.defineProperty(P,'baseURI',{configurable:true,get:function(){
 var d=OTHER_DOCS?this.nodeType===9?this:this.ownerDocument:D;
 return d&&d!==D?otherBase(d):DOC_BASE!==null?DOC_BASE():D.baseURI;}});
Object.defineProperty(P,'assignedSlot',{configurable:true,get:function(){return null;}});
Object.defineProperty(P,'slot',{configurable:true,get:function(){var v=OWN_GET.call(this,'slot');return v===null?'':v;},set:function(v){OWN_SET.call(this,'slot',String(v));}});
/* Turn each argument into a node: a string becomes a text node. */
function toNodes(args){var out=[];for(var i=0;i<args.length;i++){var a=args[i];out.push(a&&a.nodeType?a:OWN_TEXT.call(D,String(a)));}return out;}
P.append=function(){
 var n=toNodes(arguments),i;
 if(n.length===1){OWN_APPEND.call(this,n[0]);return;}
 CEhold++;
 try{for(i=0;i<n.length;i++)OWN_APPEND.call(this,n[i]);}finally{ceClose();}};
P.prepend=function(){
 var n=toNodes(arguments),f=this.firstChild,i;
 CEhold++;
 try{for(i=0;i<n.length;i++){if(f)OWN_INSERT.call(this,n[i],f);else OWN_APPEND.call(this,n[i]);}}
 finally{ceClose();}};
P.replaceChildren=function(){
 var c=kidsOf(this).slice(),i;
 CEhold++;
 try{for(i=0;i<c.length;i++)OWN_REMOVE.call(this,c[i]);P.append.apply(this,arguments);}
 finally{ceClose();}};
/* a select's remove(index) takes out that option (VitaSurf): it had taken
   out the select */
P.remove=function(i){
 if(arguments.length&&this.tagName==='SELECT'){optionRemove(this,i);return;}
 var p=this.parentNode;if(p)OWN_REMOVE.call(p,this);};
P.before=function(){var p=this.parentNode;if(!p)return;var n=toNodes(arguments);for(var i=0;i<n.length;i++)OWN_INSERT.call(p,n[i],this);};
P.after=function(){var p=this.parentNode;if(!p)return;var n=toNodes(arguments),ref=this.nextSibling;for(var i=0;i<n.length;i++){if(ref)OWN_INSERT.call(p,n[i],ref);else OWN_APPEND.call(p,n[i]);}};
P.replaceWith=function(){P.before.apply(this,arguments);this.remove();};
/* Merge adjacent text nodes and drop empty ones. Code that walks text
 * nodes after building a subtree expects one node per run of text, and a
 * no-op here left it with as many nodes as there were appends. */
P.normalize=function(){
 var c=kidsOf(this).slice(),i,n,prev=null;
 for(i=0;i<c.length;i++){
  n=c[i];
  if(n.nodeType===3){
   if(String(n.textContent)===''){n.remove();continue;}
   if(prev){
    var was=cdText(prev).length;
    prev.appendData(cdText(n));
    if(liveOn)rangesMerged(n,prev,was);
    n.remove();continue;}
   prev=n;continue;}
  prev=null;
  if(n.nodeType===1)n.normalize();
 }};
function attrList(el){
 var m=el&&el.attributes,a=[],i;
 if(!m)return a;
 for(i=0;i<m.length;i++)a.push(m[i]);
 return a;}
P.hasAttributes=NV.__vitaHasAttributes;
P.getAttributeNode=function(n){var v=OWN_GET.call(this,n);return v===null?null:{name:String(n),value:v,specified:true};};
/* getAttributeNS and the rest of the namespaced set come from the C
   side now, which asks libdom for the namespace it was given. */
P.getElementsByTagNameNS=function(ns,t){return inNamespace(this,ns,t);};
/* by namespace and local name; "*" is any */
function inNamespace(root,ns,t){
 ns=ns===undefined||ns===null||ns===''?null:String(ns);t=String(t);
 return listOf(root.getElementsByTagName('*')).filter(function(e){
  return (t==='*'||e.localName===t)&&(ns==='*'||e.namespaceURI===ns);});}
P.insertAdjacentElement=function(where,el){
 needArgs(arguments.length,2,'insertAdjacentElement');
 var w=String(where).toLowerCase(),parent=this.parentNode;
 if(w!=='beforebegin'&&w!=='afterbegin'&&w!=='beforeend'&&w!=='afterend')
  throw new DOMException("The value provided ('"+String(where)+
   "') is not one of 'beforeBegin', 'afterBegin', 'beforeEnd', or "+
   "'afterEnd'.",'SyntaxError');
 if(w==='beforebegin'||w==='afterend'){
  /* with no parent there is nowhere to put it, and the answer is null
     rather than an error */
  if(parent===null||parent===undefined)return null;
  if(w==='beforebegin')OWN_INSERT.call(parent,el,this);
  else OWN_INSERT.call(parent,el,this.nextSibling);
  return el;}
 if(w==='afterbegin')OWN_INSERT.call(this,el,this.firstChild);
 else OWN_APPEND.call(this,el);
 return el;
};
P.insertAdjacentText=function(where,t){
 needArgs(arguments.length,2,'insertAdjacentText');
 P.insertAdjacentElement.call(this,where,OWN_TEXT.call(D,String(t)));};
/* The rest of the element surface. Every one of these was reached by a
 * real page: catalyst calls toggleAttribute as the first thing in its
 * connectedCallback, and a missing method there is not a gap that
 * degrades, it is a TypeError that stops the component. */
/* Scrolling an element. There is one scrollable area here, the page, so
 * scrolling an element that is not the root scrolls what actually
 * scrolls rather than doing nothing. scrollIntoViewIfNeeded is the old
 * WebKit spelling of a method we already have. */
/* the page's scrolling element scrolls the page, and any other what is in
   it, if it scrolls at all */
function elScrollArgs(a,b){if(a&&typeof a==='object')return [a.left,a.top,a.behavior];return [a,b];}
P.scroll=function(a,b){var p=elScrollArgs(a,b);
 if(scrollsPage(this))window.scrollTo(a,b);
 else scrollGo(this,p[0]===undefined?null:Number(p[0])||0,p[1]===undefined?null:Number(p[1])||0,p[2]);};
(function(scroll){P.scrollTo=function(a,b){return scroll.call(this,a,b);};})(P.scroll);
P.scrollBy=function(a,b){var p=elScrollArgs(a,b);
 if(scrollsPage(this))window.scrollBy(a,b);
 else scrollGo(this,p[0]===undefined?null:this.scrollLeft+(Number(p[0])||0),p[1]===undefined?null:this.scrollTop+(Number(p[1])||0),p[2]);};
P.scrollIntoViewIfNeeded=function(centre){return this.scrollIntoView(centre===false?{block:'nearest'}:true);};
P.toggleAttribute=function(n,force){
 checkAttrName(n);
 var has=OWN_HAS.call(this,n);
 var on=force===undefined?!has:!!force;
 if(on){if(!has)OWN_SET.call(this,n,'');}else if(has)OWN_DROP.call(this,n);
 return on;
};
P.getAttributeNames=function(){return attrList(this).map(function(a){return a.name;});};
P.hasChildNodes=function(){return kidsOf(this).length>0;};
P.isSameNode=function(o){return this===o;};
P.isEqualNode=function(o){
 if(this===o)return true;
 if(!o||o.nodeType!==this.nodeType)return false;
 if(this.nodeType===1)return this.tagName===o.tagName&&this.outerHTML===o.outerHTML;
 return this.textContent===o.textContent;
};
/* Namespaces as a node sees them, by the DOM standard: its element's own
   name and declarations, then its ancestors'. */
var XMLNS_NS='http://www.w3.org/2000/xmlns/';
function nsElement(n){
 var t=n.nodeType;
 return t===1?n:t===9?n.documentElement:t===10||t===11?null:
  t===2?n.ownerElement:n.parentElement;}
function nsDeclared(e,f){
 var a=e.attributes,i,r;
 for(i=0;i<a.length;i++)if(a[i].namespaceURI===XMLNS_NS){
  r=f(a[i].prefix==='xmlns'?a[i].localName:null,a[i].value);
  if(r!==undefined)return r;}}
function nsLocate(n,prefix){
 var e,r;
 function own(p,v){return p===prefix?v||null:undefined;}
 for(e=nsElement(n);e;e=e.parentElement){
  if(prefix==='xml')return 'http://www.w3.org/XML/1998/namespace';
  if(prefix==='xmlns')return XMLNS_NS;
  if(e.namespaceURI!==null&&e.prefix===prefix)return e.namespaceURI;
  r=nsDeclared(e,own);
  if(r!==undefined)return r;}
 return null;}
P.lookupPrefix=function(ns){
 var e,r;
 if(ns===null||ns===undefined||ns==='')return null;
 ns=String(ns);
 function own(p,v){return p!==null&&v===ns?p:undefined;}
 for(e=nsElement(this);e;e=e.parentElement){
  if(e.namespaceURI===ns&&e.prefix!==null)return e.prefix;
  r=nsDeclared(e,own);
  if(r!==undefined)return r;}
 return null;};
P.lookupNamespaceURI=function(p){
 return nsLocate(this,p===null||p===undefined||p===''?null:String(p));};
P.isDefaultNamespace=function(ns){
 return nsLocate(this,null)===(ns===null||ns===undefined||ns===''?null:String(ns));};
P.checkVisibility=function(){return this.isConnected&&getComputedStyle(this).display!=='none';};
/* Pointer capture routes events to one element; ours already go to the
 * element under the touch, so there is nothing to redirect. */
P.setPointerCapture=function(){};P.releasePointerCapture=function(){};
P.hasPointerCapture=function(){return false;};
P.computedStyleMap=function(){
 var m=Object.create(REAL.StylePropertyMapReadOnly.prototype);
 STYLE_MAPS.set(m,getComputedStyle(this));return m;};
/* what a computed style has, a value at a time: a number and its unit, or
   the word it is, and its text */
var STYLE_MAPS=new WeakMap();
function styleMapValue(t){
 var m=/^(-?(?:\d+\.?\d*|\.\d+)(?:e[-+]?\d+)?)([a-z]*|%)$/i.exec(t),v=m?
  {value:+m[1],unit:m[2]===''?'number':m[2]==='%'?'percent':m[2]}:{value:t};
 Object.defineProperty(v,'toString',{value:{toString(){return t;}}.toString,writable:true,configurable:true});
 return v;}
/* Web Animations is a unit of its own (webanim.js) */
function webAnim(){
 if(!NV.__vitaAnim&&NV.__vitaRunUnit)NV.__vitaRunUnit('animation','animate');
 return NV.__vitaAnim;}
P.animate=function(keyframes){return webAnim().animate(this,keyframes,arguments[1]);};
P.getAnimations=function(){return webAnim().list(this,arguments[0]);};

/* Markup as it is inside the element that will hold it, in a fragment of
 * that element's document (a fragment made here and filled with nodes of
 * the page's could not go into a document DOMParser made), to go in all at
 * once: inserting the children one at a time through prepend or after put
 * them in backwards. What goes into the html element is a body's, as
 * insertAdjacentHTML's steps have it. */
function parseInContext(host,html){
 if(host&&host.nodeType===1&&host.tagName==='HTML')host=null;
 var own=(host&&host.ownerDocument)||D,
  f=NV.__vitaParseFragment(host&&host.nodeType===1?host:null,String(html),own)||
   D.createDocumentFragment();
 /* its custom elements are made as the method that wanted it ends */
 if(CEn&&own===D&&!(host&&(host.tagName==='TEMPLATE'||ceInert(host))))ceMade(f,false);
 return f;}
/* A method of several steps: the reactions of the custom elements it moves
   run once it is done, in the order they came up (VitaSurf) */
function held(f){
 /* in a list, so that it takes no name but its member's */
 var h=[function(){
  if(!CEn)return f.apply(this,arguments);
  CEhold++;
  try{return f.apply(this,arguments);}finally{ceClose();}}][0];
 if(f.length)Object.defineProperty(h,'length',{configurable:true,value:f.length});
 return h;}
P.insertAdjacentHTML=held(function(where,html){
 needArgs(arguments.length,2,'insertAdjacentHTML');
 var w=String(where).toLowerCase(),parent=this.parentNode,f;
 if(w!=='beforebegin'&&w!=='afterbegin'&&w!=='beforeend'&&w!=='afterend')
  throw new DOMException("The value provided ('"+String(where)+
   "') is not one of 'beforeBegin', 'afterBegin', 'beforeEnd', or "+
   "'afterEnd'.",'SyntaxError');
 if(w==='beforebegin'||w==='afterend'){
  if(parent===null||parent===undefined||parent.nodeType===9)
   throw new DOMException(
    'The element has no parent.','NoModificationAllowedError');
  f=parseInContext(parent,html);
  if(w==='beforebegin')OWN_INSERT.call(parent,f,this);
  else OWN_INSERT.call(parent,f,this.nextSibling);
  return;}
 f=parseInContext(this,html);
 if(w==='afterbegin')OWN_INSERT.call(this,f,this.firstChild);
 else OWN_APPEND.call(this,f);
});
/* --- what a click does to a form control ---------------------------------
 * A click on a checkbox toggles it and then fires input and change; on
 * a radio it checks that one and clears the rest of its group. None of
 * that happened here, so element.click() on a checkbox left it exactly
 * as it was and no listener heard anything.
 *
 * This runs for a click dispatched from script. A click from the user
 * goes through NetSurf's own form handling, which already does it, and
 * doing it here as well would toggle twice.
 */
function preActivate(el){
 var t;
 if(!el||el.nodeType!==1||el.tagName!=='INPUT')return null;
 t=String(el.type||'').toLowerCase();
 if(t==='checkbox'){
  var was={kind:'checkbox',el:el,checked:!!el.checked,
           indeterminate:!!el.indeterminate};
  el.indeterminate=false;
  el.checked=!was.checked;
  return was;}
 if(t==='radio'){
  var group=radioGroup(el),before=[],i;
  for(i=0;i<group.length;i++)before.push(!!group[i].checked);
  if(el.checked)return {kind:'radio',el:el,group:group,before:before,
                        fired:false};
  el.checked=true;
  return {kind:'radio',el:el,group:group,before:before,fired:true};}
 return null;}
/* The rest of the activation behaviours: a submit or reset button acts
   on its form, and a summary opens and closes the details it heads.
   Only the innermost element being clicked has one run, which is what
   dispatching on that element already gives. */
function otherActivation(el){
 var tag,t,form,n;
 if(!el||el.nodeType!==1)return null;
 tag=el.tagName;
 if(tag==='INPUT'||tag==='BUTTON'){
  if(el.disabled)return null;
  t=String(el.type||'').toLowerCase();
  if(tag==='BUTTON'&&t==='')t='submit';
  if(tag==='INPUT'&&t==='file')return {kind:'file',el:el};
  form=el.form;
  /* a button that names a popover shows or hides it, unless it
     submits a form (VitaSurf) */
  if(OWN_HAS.call(el,'popovertarget')&&(tag==='BUTTON'||
     /^(button|submit|reset|image)$/.test(t))&&
     !(form&&(t==='submit'||t==='image'))){
   n=D.getElementById(OWN_GET.call(el,'popovertarget'));
   if(n&&OWN_HAS.call(n,'popover'))return {kind:'popover',el:el,target:n};}
  if(!form)return null;
  if(t==='submit'||t==='image')
   return {kind:'submit',form:form,submitter:el};
  if(t==='reset')return {kind:'reset',form:form,submitter:el};
  return null;}
 if(tag==='SUMMARY'){
  n=el.parentNode;
  if(n&&n.tagName==='DETAILS'&&n.firstElementChild===el)
   return {kind:'details',el:n};
  return null;}
 if(tag==='LABEL'){
  n=labelControl(el);
  return n?{kind:'label',el:el,control:n}:null;}
 if((tag==='A'||tag==='AREA')&&OWN_HAS.call(el,'href'))
  return {kind:'link',el:el};
 return null;}
/* The control a label is for: the one it names, or the first one it
   contains. */
function labelControl(label){
 var id=OWN_GET.call(label,'for'),c,all,i;
 if(id!==null&&id!==''){
  c=D.getElementById(id);
  return c&&LABELABLE.indexOf(' '+c.tagName+' ')>=0?c:null;}
 all=label.getElementsByTagName('*');
 for(i=0;i<all.length;i++)
  if(LABELABLE.indexOf(' '+all[i].tagName+' ')>=0)return all[i];
 return null;}
var LABELABLE=' BUTTON INPUT METER OUTPUT PROGRESS SELECT TEXTAREA ';
/* The element whose activation behaviour a click runs: the nearest one
   from the target upwards that has one. A click on a span inside a
   label activates the label; a click on a button inside that label
   activates the button and not the label, which is why this walks up
   rather than looking only at what was clicked. */
function takesClicks(el){
 switch(el.tagName){
 case 'BUTTON':case 'SELECT':case 'TEXTAREA':case 'DETAILS':case 'EMBED':case 'IFRAME':case 'LABEL':return true;
 case 'A':return OWN_HAS.call(el,'href');
 case 'INPUT':return el.type!=='hidden';
 case 'AUDIO':case 'VIDEO':return OWN_HAS.call(el,'controls');}
 return false;}
function activationTarget(target,up){
 var n=target,a,busy=false;
 /* a text node, and a host's own child drawn in a slot, are activated
    through where they are drawn: the label text of a checkbox sits in
    a slot inside the component's label (VitaSurf) */
 if(n&&n.nodeType===3){if(up===false)return null;n=n.__vsSlot||n.parentNode;}
 while(n&&(n.nodeType===1||n.nodeType===11)){
  if(n.nodeType===11){n=shadowHost(n);continue;}
  a=otherActivation(n);
  /* a label does nothing for a click on something in it that takes
     clicks itself, a button that belongs to no form say */
  if(a)return a.kind==='label'&&busy?null:a;
  if(!busy)busy=takesClicks(n);
  a=preActivate(n);
  if(a)return a;
  /* one that does not bubble activates its target alone */
  if(up===false)return null;
  n=n.__vsSlot||n.parentNode;}
 return null;}
/* Following a link. A href that differs from where we are only in its
   fragment is a same-document navigation: the page does not reload, the
   hash changes, hashchange fires and the target is scrolled to. Anything
   else is a real navigation, deferred like a form submission so it does
   not tear the page down inside its own dispatch. */
function sameDocFragment(from,to){
 var i=from.indexOf('#'),j=to.indexOf('#');
 var a=i<0?from:from.slice(0,i),b=j<0?to:to.slice(0,j);
 return a===b&&j>=0;}
/* the Navigation API's page is asked, once it has one (navigation.js):
   whether it has refused the move or made it its own */
var navAsked=false;
function navAsk(type,url,o){return !!NV.__vitaNavAsk&&NV.__vitaNavAsk(type,url,o);}
NV.__vitaNavTap=function(url,el){
 var here=NV.__vitaHistoryHref(),same;
 while(el&&!((el.tagName==='A'||el.tagName==='AREA')&&el.href))el=el.parentNode;
 /* as the link reads now: what was laid out is of the address the page had */
 if(el)url=el.href;
 same=sameDocFragment(here,url);
 return navAsk(url===here?'replace':'push',url,{same:same,hash:same,user:true,el:el});};
/* navigation.navigate(): asks for itself, with what it was given */
NV.__vitaGo=function(url,replace){
 if(url===location.href){if(!navAsk('replace',url,{}))location.reload();return;}
 goTo(url,replace);};
function goTo(url,replace,el){
 var here,target;
 if(url===null||url===undefined)return;
 url=String(url);
 /* a javascript: link runs its script where it is; it is not a place to
    go to, and navigating to one tore the page down */
 if(/^\s*javascript:/i.test(url)){
  var src=url.replace(/^\s*javascript:/i,'');
  try{src=decodeURIComponent(src);}catch(e){}
  setTimeout(function(){
   if(!NV.__vitaPolicy('javascript:',src,null))return;
   NV.__vitaOwnCode('text');
   try{(0,eval)(src);}catch(err){
    if(NV.__vitaReportError)NV.__vitaReportError(err,location.href);}},0);
  return;}
 try{here=location.href;}catch(e){return;}
 var abs,i;
 /* a fragment is resolved by hand: URL drops an empty one, so setting
    the hash to "" came out as a different document and navigated */
 if(url.charAt(0)==='#'){
  i=here.indexOf('#');
  abs=(i<0?here:here.slice(0,i))+url;
 }else{
  try{abs=new URL(url,D.baseURI||here).href;}catch(e){return;}}
 /* going where we already are changes nothing and fires nothing: a
    hashchange for a hash that did not change had the page's own
    handler set it again, and round it went */
 if(abs===here)return;
 if(navAsk(replace?'replace':'push',abs,{same:sameDocFragment(here,abs),hash:sameDocFragment(here,abs),el:el}))return;
 if(sameDocFragment(here,abs)){
  NV.__vitaFragment(here,abs,!!replace);
  target=aimed;
  if(target&&target.scrollIntoView)try{target.scrollIntoView();}catch(e){}
  return;}
 setTimeout(function(){navAsked=true;try{if(replace)location.replace(abs);else location.href=abs;}catch(e){}navAsked=false;},0);}
/* The window moved to another fragment by itself (VitaSurf): a link the
   user followed, the address bar or history, which NetSurf scrolls to.
   The page's location reads the new address and hashchange fires, as
   when its script moves it; a hash router waiting on hashchange had
   seen nothing, and location.hash had stayed what it was. Where script
   moved it there already, nothing more. */
NV.__vitaFragmentNavigated=function(abs,replace){
 var here,i;
 try{here=NV.__vitaHistoryHref();}catch(e){return;}
 abs=String(abs);
 /* the document is this one, whatever address it has given itself */
 if(!sameDocFragment(here,abs)){
  i=here.indexOf('#');abs=(i<0?here:here.slice(0,i))+abs.slice(abs.indexOf('#'));}
 if(abs!==here)NV.__vitaFragment(here,abs,!!replace);};
function hashChanged(from,to){
 var ev=uaEvent(new REAL.HashChangeEvent('hashchange',{bubbles:false,cancelable:false}));
 ev.oldURL=from;ev.newURL=to;
 try{W.dispatchEvent?W.dispatchEvent(ev):NV.__vitaDispatch(null,ev);}catch(e){}}
/* location.href reads back what a same-document navigation left. */
(function(){
 var d=Object.getOwnPropertyDescriptor(location,'href');
 if(!d||!d.get)d=Object.getOwnPropertyDescriptor(
  Object.getPrototypeOf(location)||{},'href');
 if(!d||!d.get||!d.set)return;
 /* another window's location, whose own answers for it */
 function elsewhere(o){
  if(o===location)return false;
  if(!o||typeof o!=='object'||Object.prototype.toString.call(o)!=='[object Location]')throw new TypeError('Illegal invocation');
  return true;}
 Object.defineProperty(location,'href',{configurable:true,
  get:function(){return elsewhere(this)?this.href:NV.__vitaHref||d.get.call(location);},
  set:function(v){
   var abs;
   try{abs=new URL(String(v),NV.__vitaHref||d.get.call(location)).href;}
   catch(e){abs=String(v);}
   if(sameDocFragment(NV.__vitaHref||d.get.call(location),abs)){goTo(abs);return;}
   if(!navAsked&&navAsk(abs===location.href?'replace':'push',abs,{}))return;
   NV.__vitaHref=null;d.set.call(location,v);}});
 ['assign','replace'].forEach(function(k){
  var f=location[k];
  if(typeof f!=='function')return;
  Object.defineProperty(location,k,{configurable:true,writable:true,value:function(v){
   if(elsewhere(this))return this[k](v);
   var abs,h=location.href;
   try{abs=new URL(docQuery(v),D.baseURI||h).href;}catch(e){abs='';}
   if(abs&&sameDocFragment(h,abs)){goTo(abs,k==='replace');return;}
   if(abs&&!navAsked&&navAsk(k==='replace'||abs===h?'replace':'push',abs,{}))return;
   NV.__vitaHref=null;return f.call(location,v);}});});
 Object.defineProperty(location,'hash',{configurable:true,
  get:function(){var h=location.href,i=h.indexOf('#');return i<0||i===h.length-1?'':h.slice(i);},
  set:function(v){
   v=String(v);
   goTo(v.charAt(0)==='#'?v:'#'+v);}});})();

function runActivation(a){
 if(!a)return;
 if(a.kind==='submit'){
  /* the state is read again here, after the listeners have run: one of
     them may have disabled the button or changed what it is, and a form
     that is not in a document does not submit at all */
  if(a.submitter&&a.submitter.disabled)return;
  if(!inDocument(a.form))return;
  if(a.form.requestSubmit)a.form.requestSubmit(a.submitter);
  return;}
 if(a.kind==='reset'){
  if(a.submitter&&a.submitter.disabled)return;
  if(a.form.reset)a.form.reset();return;}
 if(a.kind==='details'){
  var open=!OWN_HAS.call(a.el,'open');
  if(open)OWN_SET.call(a.el,'open','');else OWN_DROP.call(a.el,'open');
  return;}
 if(a.kind==='file'){pickFiles(a.el);return;}
 if(a.kind==='label'){
  /* the label passes the click on to the control it names */
  if(a.control&&a.control.click)a.control.click();return;}
 if(a.kind==='popover'){
  /* popovertargetaction: toggle, show or hide */
  var how=String(OWN_GET.call(a.el,'popovertargetaction')||'').toLowerCase(),
      shown=a.target.matches(':popover-open');
  if(how!=='show'&&how!=='hide')how='toggle';
  try{
   if(shown&&how!=='show')a.target.hidePopover();
   else if(!shown&&how!=='hide')a.target.showPopover();}
  catch(err){if(NV.__vitaReportError)NV.__vitaReportError(err);}
  return;}
 if(a.kind==='link')followLink(a.el);}
/* A link followed from script goes where its target says, as the HTML
   standard's "follow the hyperlink" has it (VitaSurf): its own target,
   else the document's <base target>; _self, _parent, _top, or a frame
   of that name anywhere in the page. Every one had gone to the window
   the link was in. A target no frame has, or _blank, would open a new
   window, which the Vita's one window does not have: the link goes
   where it is, as before. */
function namedFrame(win,name,depth){
 var doc,fs,i,f,w,got;
 if(depth>8)return null;
 try{doc=win.document;}catch(e){return null;}
 if(!doc||typeof doc.querySelectorAll!=='function')return null;
 fs=doc.querySelectorAll('iframe,frame');
 for(i=0;i<fs.length;i++){
  f=fs[i];
  try{w=f.contentWindow;}catch(e){w=null;}
  if(!w)continue;
  if(OWN_GET.call(f,'name')===name)return w;
  try{if(w.name===name)return w;}catch(e){}
  if((got=namedFrame(w,name,depth+1)))return got;}
 return null;}
function followLink(el){
 var href=OWN_GET.call(el,'href'),t=OWN_GET.call(el,'target'),b,win,abs;
 if(t===null){b=D.querySelector('base[target]');t=b?OWN_GET.call(b,'target'):'';}
 win=targetWindow(t||'');
 if(win===W||/^\s*javascript:/i.test(String(href))){goTo(href,false,el);return;}
 try{abs=el.href;win.location.href=abs;}
 catch(e){goTo(href);}}
function cancelActivate(was){
 var i;
 if(!was)return;
 if(was.kind==='checkbox'){
  was.el.checked=was.checked;was.el.indeterminate=was.indeterminate;return;}
 for(i=0;i<was.group.length;i++)was.group[i].checked=was.before[i];}
function fireAfterActivate(was){
 if(!was)return;
 if(was.kind==='radio'&&!was.fired)return;
 if(!was.el.isConnected)return;	/* out of a document it only changes */
 fireSimple(was.el,'input');
 fireSimple(was.el,'change');}
function fireSimple(el,type){
 var e=uaEvent(new Event(type,{bubbles:true,cancelable:false,composed:type==='input'}));
 try{el.dispatchEvent(e);}catch(err){}}
P.dispatchEvent=function(e){
 var act=null,r;
 if(e&&String(e.type)==='click'&&e instanceof MouseEventC&&!e.__vsActivated){
  e.__vsActivated=true;
  act=activationTarget(this,e.bubbles);}
 r=NV.__vitaDispatch(this,e);
 /* dispatchEvent answers false when the event was cancelled, which is
    how requestSubmit and every other caller learns it was. */
 if(e&&e._cancelable&&e._defaultPrevented)r=false;
 if(act&&(act.kind==='checkbox'||act.kind==='radio')){
  /* a cancelled click puts the control back, which is what the
     specification calls legacy-canceled-activation behaviour */
  if(e._defaultPrevented)cancelActivate(act);
  else fireAfterActivate(act);}
 else if(act&&!e._defaultPrevented)runActivation(act);
 return r;};
/* Where a tap was, as a pointer or mouse event's fields (VitaSurf): x
   and y come in document coordinates, and the client ones are taken
   from the view's scroll. */
function pointerInit(x,y,button,buttons,detail){
 var sx=W.scrollX||W.pageXOffset||0,sy=W.scrollY||W.pageYOffset||0;
 return {bubbles:true,cancelable:true,composed:true,view:W,detail:detail,
  clientX:x-sx,clientY:y-sy,screenX:x-sx,screenY:y-sy,
  button:button,buttons:buttons,pointerId:1,pointerType:'mouse',
  isPrimary:true,width:1,height:1,pressure:buttons?0.5:0};}
function pointerPlace(e,x,y){
 try{e.pageX=x;e.pageY=y;}catch(err){}
 return e;}
/* What a tap does once nothing cancelled its click, where NetSurf does
   nothing itself (VitaSurf). qjs.c calls this when the click's dispatch
   is over (js_activate), as a browser runs activation behaviour then:
   a label passes the click to its control as a click of the browser's
   own, or focuses it when it is a text field, and a summary or popover
   button does what a script's click of it does. Home Assistant's "Keep
   me logged in" is a label around a checkbox the page keeps invisible
   and untappable. */
Object.defineProperty(NV,'__vitaActivate',{configurable:true,
 value:function(n,x,y){
  var a=activationTarget(n),c,t,ev;
  if(!a)return;
  if(a.kind==='details'||a.kind==='popover'||a.kind==='file'){runActivation(a);return;}
  if(a.kind!=='label'||!(c=a.control)||c===n||c.disabled)return;
  t=String(c.type||'').toLowerCase();
  if(c.tagName==='TEXTAREA'||c.tagName==='SELECT'||(c.tagName==='INPUT'&&
     !/^(checkbox|radio|submit|reset|button|image|file|color|range)$/.test(t))){
   if(c.focus)c.focus();return;}
  ev=uaEvent(pointerPlace(new (REAL.PointerEvent||REAL.MouseEvent)('click',
   pointerInit(x|0,y|0,0,0,1)),x|0,y|0));
  P.dispatchEvent.call(c,ev);}});
/* The pointer moving with no button down, or a finger's tap come to its
   point (VitaSurf): what it left hears so, then what it is over, each with
   its ancestors, and then the move. A tap's are the mouse's alone, its
   finger's having been sent. qjs.c calls this where anything on the page
   has asked for one of them. */
var OVER=null,OVER_XY=null;
function overPath(n){
 var a=[];
 for(;n;n=n.parentNode||shadowHost(n))if(n.nodeType===1)a.push(n);
 return a;}
function hoverSend(C,type,el,rel,x,y){
 var i=pointerInit(x,y,0,0,0),own=/(enter|leave)$/.test(type);
 if(own)i.bubbles=i.cancelable=false;
 /* one that leaves for nowhere, or a move, has no other end */
 i.relatedTarget=rel;
 i.which=0;
 if(C===REAL.PointerEvent)i.button=-1;
 if(/move$/.test(type)&&OVER_XY){i.movementX=x-OVER_XY[0];i.movementY=y-OVER_XY[1];}
 P.dispatchEvent.call(el,uaEvent(pointerPlace(new C(type,i),x,y)));}
function hoverTo(n,x,y,tap){
 var was=OVER,a,b,i;
 while(n&&n.nodeType!==1)n=n.parentNode||shadowHost(n);
 n=n||null;
 if(was&&!was.isConnected)was=null;
 OVER=n;
 a=was!==n?overPath(was):[];b=was!==n?overPath(n):[];
 (tap?[['mouse',REAL.MouseEvent]]:[['pointer',REAL.PointerEvent],['mouse',REAL.MouseEvent]]).forEach(function(k){
  var t=k[0],C=k[1]||REAL.MouseEvent;
  if(was!==n){
   if(was){hoverSend(C,t+'out',was,n,x,y);
    a.forEach(function(e){if(b.indexOf(e)<0)hoverSend(C,t+'leave',e,n,x,y);});}
   if(n){hoverSend(C,t+'over',n,was,x,y);
    for(i=b.length-1;i>=0;i--)if(a.indexOf(b[i])<0)hoverSend(C,t+'enter',b[i],was,x,y);}}});
 if(n&&(!OVER_XY||OVER_XY[0]!==x||OVER_XY[1]!==y||was!==n)){
  if(!tap)hoverSend(REAL.PointerEvent||REAL.MouseEvent,'pointermove',n,null,x,y);
  hoverSend(REAL.MouseEvent,'mousemove',n,null,x,y);}
 OVER_XY=[x,y];}
NV.__vitaHover=function(n,other,x,y){hoverTo(n,x,y,false);};
NV.__vitaHoverTap=function(n,other,x,y){hoverTo(n,x,y,true);};
/* The object an event the browser sends reaches its listeners as
   (VitaSurf): qjs.c reads the event and hands it here once per
   dispatch, and every listener gets what this returns. A click,
   auxclick or contextmenu is a PointerEvent as in Chrome, the mouse's
   own events MouseEvents, keys KeyboardEvents, focus FocusEvents. */
var NATIVE_POINTER=' click auxclick contextmenu pointerdown pointerup pointermove '+
 'pointerover pointerout pointerenter pointerleave pointercancel ';
var NATIVE_MOUSE=' dblclick mousedown mouseup mousemove mouseover mouseout '+
 'mouseenter mouseleave ';
var NATIVE_KEY=' keydown keyup keypress ';
var NATIVE_FOCUS=' focus blur focusin focusout ';
var NATIVE_INPUT=' input beforeinput ';
/* the key of an American keyboard that gives a character: the keyboard here
   is on the screen and has none of its own */
function keyCodeName(k){
 var i;
 if(k.length!==1)return k==='Unidentified'?'':k;
 if(/[a-z]/i.test(k))return 'Key'+k.toUpperCase();
 if(k>='0'&&k<='9')return 'Digit'+k;
 if(k===' ')return 'Space';
 i=')!@#$%^&*('.indexOf(k);
 if(i>=0)return 'Digit'+i;
 i='-_=+[{]}\\|;:\'",<.>/?`~'.indexOf(k);
 return i<0?'':['Minus','Equal','BracketLeft','BracketRight','Backslash','Semicolon',
  'Quote','Comma','Period','Slash','Backquote'][i>>1];}
/* and the number keydown and keyup have for it, which is the key's and not
   the character's: Enter had been 0, and a full stop 46, which is Delete */
var KEY_NUMBERS={Backspace:8,Tab:9,Enter:13,Escape:27,Space:32,PageUp:33,PageDown:34,End:35,Home:36,
 ArrowLeft:37,ArrowUp:38,ArrowRight:39,ArrowDown:40,Delete:46,Semicolon:186,Equal:187,Comma:188,Minus:189,
 Period:190,Slash:191,Backquote:192,BracketLeft:219,Backslash:220,BracketRight:221,Quote:222};
function keyNumber(code){
 var m=/^(?:Key|Digit)(.)$/.exec(code);
 return m?m[1].charCodeAt(0):HAS.call(KEY_NUMBERS,code)?KEY_NUMBERS[code]:0;}
/* A finger's drag, as Chrome sends it (VitaSurf): one Touch, which the
   lists hold until it lifts. */
var NATIVE_TOUCH=' touchstart touchmove touchend touchcancel ';
function touchList(a){return NV.__vitaStaticList(a,REAL.TouchList.prototype);}
Object.defineProperty(NV,'__vitaNativeEvent',{configurable:true,
 value:function(p){
  var t=String(p.type),k=' '+t+' ',q=p.__vsPointer,C,init,e,i,f;
  if(q&&NATIVE_TOUCH.indexOf(k)>=0&&REAL.TouchEvent&&REAL.Touch){
   var sx=W.scrollX||W.pageXOffset||0,sy=W.scrollY||W.pageYOffset||0,
    one=new REAL.Touch({identifier:0,target:p.target||null,clientX:q.x-sx,
     clientY:q.y-sy,pageX:q.x,pageY:q.y,screenX:q.x-sx,screenY:q.y-sy}),
    held=t==='touchend'||t==='touchcancel'?[]:[one];
   e=new REAL.TouchEvent(t,{bubbles:true,cancelable:t!=='touchcancel',
    composed:true,view:W,detail:0,touches:touchList(held),
    targetTouches:touchList(held.slice()),changedTouches:touchList([one])});
   if(p.target)e._target=p.target;
   e.timeStamp=evNow();
   return uaEvent(e);}
  if(q&&(NATIVE_POINTER.indexOf(k)>=0||NATIVE_MOUSE.indexOf(k)>=0)){
   init=pointerInit(q.x,q.y,q.button,q.buttons,q.detail);
   if(q.touch){init.pointerType='touch';init.width=init.height=23;}
   if(t==='pointercancel')init.cancelable=false;
   C=NATIVE_POINTER.indexOf(k)>=0&&REAL.PointerEvent?REAL.PointerEvent:REAL.MouseEvent;
  }else{
   init={bubbles:!!p.bubbles,cancelable:!!p.cancelable,
    composed:NATIVE_KEY.indexOf(k)>=0||NATIVE_FOCUS.indexOf(k)>=0||
     NATIVE_INPUT.indexOf(k)>=0||NATIVE_MOUSE.indexOf(k)>=0||
     NATIVE_POINTER.indexOf(k)>=0};
   if(NATIVE_KEY.indexOf(k)>=0){
    C=REAL.KeyboardEvent;init.view=W;
    f=['key','code','keyCode','which','charCode','ctrlKey','shiftKey',
       'altKey','metaKey','repeat','isComposing'];
    for(i=0;i<f.length;i++)if(p[f[i]]!==undefined)init[f[i]]=p[f[i]];
    if(!init.code)init.code=keyCodeName(String(init.key||''));
    init.cancelable=true;
    /* keypress is of the character, not of the key */
    if(t==='keypress')
     init.keyCode=init.which=init.charCode=init.key==='Enter'?13:String(init.key||'').charCodeAt(0)||0;
    else if(init.key!=='Unidentified')init.keyCode=init.which=keyNumber(init.code);
   }else if(NATIVE_FOCUS.indexOf(k)>=0){C=REAL.FocusEvent;init.view=W;}
   else if(NATIVE_INPUT.indexOf(k)>=0&&REAL.InputEvent){C=REAL.InputEvent;init.view=W;}
   else if(NATIVE_POINTER.indexOf(k)>=0||NATIVE_MOUSE.indexOf(k)>=0){
    C=NATIVE_POINTER.indexOf(k)>=0&&REAL.PointerEvent?REAL.PointerEvent:REAL.MouseEvent;
    init.view=W;}
   else C=Event;}
  if(typeof C!=='function')C=Event;
  e=new C(t,init);
  e.timeStamp=evNow();
  if(q)pointerPlace(e,q.x,q.y);
  /* the legacy key numbers, which a KeyboardEvent built from a
     dictionary does not take */
  if(NATIVE_KEY.indexOf(k)>=0&&p.which!==undefined){
   try{e.which=init.which;}catch(err){}}
  if(p.target)e._target=p.target;
  /* a mutation event's own fields, as DOM Level 3 Events has them */
  if(p.__vsMutation){f=p.__vsMutation;
   for(i in f)if(HAS.call(f,i))Object.defineProperty(e,i,{value:f[i],enumerable:true,configurable:true});}
  return uaEvent(e);}});P.getContext=function(){return null;};
Object.defineProperty(P,'options',{configurable:true,get:function(){return this.getElementsByTagName('option');}});
var D=document;
/* a node's children in an array, for the code here (VitaSurf): childNodes
   is a list that changes under a walk, and is not an array */
var AP=Array.prototype;
function kidsOf(n){
 var c=n.childNodes;return c&&c.__vitaItems?c.__vitaItems():c;}
/* A search from the document includes the document element itself,
   which a search from inside it does not: document.querySelector('html')
   was null. */
D.querySelectorAll=function(s){
 var r=D.documentElement,out;
 if(!r)return NV.__vitaStaticList([]);
 try{out=r.querySelectorAll(s);if(r.matches(s))out=NV.__vitaStaticList([r].concat(listOf(out)));}
 catch(e){throw docSelector(e,s,'querySelectorAll');}
 return out;};
/* the error a search of the document element threw, as the document's */
function docSelector(e,s,method){
 return e instanceof REAL.DOMException?badSelector(String(s),method,D):e;}
D.querySelector=function(s){
 var r=D.documentElement;
 if(!r)return null;
 try{if(r.matches(s))return r;}catch(e){throw docSelector(e,s,'querySelector');}
 return r.querySelector(s);};
D.getElementsByClassName=function(c){return D.querySelectorAll('.'+c);};
/* the root's first head child, as the specification has it: this was a
   walk of the whole document on every read, and Lit and card-mod read
   document.head as they go (VitaSurf) */
Object.defineProperty(D,'head',{configurable:true,get:function(){var r=D.documentElement,c;if(!r)return null;for(c=r.firstElementChild;c;c=c.nextElementSibling)if(c.localName==='head'&&!c.namespaceURI||c.namespaceURI==='http://www.w3.org/1999/xhtml'&&c.localName==='head')return c;return null;}});
Object.defineProperty(D,'forms',{configurable:true,get:function(){return D.getElementsByTagName('form');}});
Object.defineProperty(D,'images',{configurable:true,get:function(){return D.getElementsByTagName('img');}});
/* links is defined further down: it is the a and area elements that
   have an href, not every a. */
Object.defineProperty(D,'scripts',{configurable:true,get:function(){return D.getElementsByTagName('script');}});
D.defaultView=window;D.nodeType=9;D.nodeName='#document';D.documentMode=undefined;D.hidden=false;D.visibilityState='visible';
/* createEvent takes a fixed set of legacy names, case insensitively, and
   refuses everything else. It used to answer every name with a plain
   Event, so a page that made a MouseEvent this way and then called
   initMouseEvent on it stopped there. */
var EVENT_ALIASES={
 beforeunloadevent:'BeforeUnloadEvent',compositionevent:'CompositionEvent',
 customevent:'CustomEvent',devicemotionevent:'DeviceMotionEvent',
 deviceorientationevent:'DeviceOrientationEvent',dragevent:'DragEvent',
 event:'Event',events:'Event',focusevent:'FocusEvent',
 hashchangeevent:'HashChangeEvent',htmlevents:'Event',
 keyboardevent:'KeyboardEvent',messageevent:'MessageEvent',
 mouseevent:'MouseEvent',mouseevents:'MouseEvent',
 storageevent:'StorageEvent',svgevents:'Event',textevent:'TextEvent',
 touchevent:'TouchEvent',uievent:'UIEvent',uievents:'UIEvent'};
D.createEvent=function(t){
 needArgs(arguments.length,1,'createEvent');
 var iface=EVENT_ALIASES[String(t).toLowerCase()],C=iface?W[iface]:null,ev;
 if(typeof C!=='function')throw new DOMException(
  "The provided event type ('"+String(t)+"') is invalid.",'NotSupportedError');
 ev=new C('');
 /* an event made this way is uninitialised until initEvent is called */
 ev._type='';ev._target=null;ev._currentTarget=null;ev._phase=0;
 ev._bubbles=false;ev._cancelable=false;ev._defaultPrevented=false;ev.__vsRaw=true;
 return ev;};D.dispatchEvent=function(e){return NV.__vitaDispatch(D,e);};
/* a frame has it once the user has used it, or its element is the page's active one */
D.hasFocus=function(){
 var f;
 if(!W.parent||W.parent===W)return true;
 if(NV.__vitaUserActs&&NV.__vitaUserActs()>0)return true;
 try{f=W.frameElement;return !!f&&f.ownerDocument.activeElement===f&&f.ownerDocument.hasFocus();}catch(e){return false;}};
/* The qualified name has to satisfy the same namespace rules as an
   attribute's before an element is made from it. */
/* createElement takes a Name, in which a colon is an ordinary name
   character: "f:o:o" and "foo:" are element names, not qualified ones.
   createElementNS takes a QName and splits on the colon first. */
function badName(){
 return new DOMException('The string contains invalid characters.',
                         'InvalidCharacterError');}
/* names already found good (VitaSurf): pages make thousands of elements
   of a few names, and each was read a character at a time, 7% of
   github.com's profile */
var NAME_OK=Object.create(null),NAME_OK_N=0;
function checkLocalName(q){
 q=String(q);
 if(NAME_OK[q]===true)return;
 if(!elementNameOk(q))throw badName();
 if(NAME_OK_N>=512){NAME_OK=Object.create(null);NAME_OK_N=0;}
 NAME_OK[q]=true;NAME_OK_N++;}
/* The DOM standard's valid element local name, as browsers have had it since
   2025: one that starts with a letter may have anything in it a parser would
   take, and any other is a name of the older kind (VitaSurf) */
function elementNameOk(n){
 return /^(?:[A-Za-z][^\0\t\n\f\r \/>]*|[:_\x80-\uffff][A-Za-z0-9.:_\x80-\uffff-]*)$/.test(n);}
function checkElementName(q){
 q=String(q);
 var i=q.indexOf(':');
 if(i>=0&&(i===0||/[\0\t\n\f\r \/>]/.test(q.slice(0,i))))throw badName();
 if(!elementNameOk(i<0?q:q.slice(i+1)))throw badName();}
(function(){
 var real=D.createElementNS,plain=D.createElement;
 D.createElementNS=function(ns,t){
  needArgs(arguments.length,2,'createElementNS');
  checkElementName(t);
  nsExtract(ns,t,'createElementNS');
  var el=typeof real==='function'?real.call(D,ns,t):null;
  return el||plain.call(D,t);};
 D.createElement=function(t,o){
  needArgs(arguments.length,1,'createElement');
  checkLocalName(t);
  return plain.apply(D,arguments);};})();
D.open=function(){return D;};D.close=function(){};D.writeln=D.writeln||function(){};
/* No hit testing is exposed here. Null is what a browser returns for a
 * point with nothing at it, so callers already handle it. */
/* The hit test a tap uses, so a sheet marked pointer-events: none is
   seen through here as a finger would see through it. The point is
   given in client coordinates, so the scroll offset goes back on. */
/* The element hit, as the tree asked sees it: in a shadow tree, its
   host in the document's own tree (VitaSurf). */
function hitAt(x,y){
 if(!NV.__vitaElementFromPoint)return null;
 var s=viewport(),e=NV.__vitaElementFromPoint(Math.round(x)+s[0],Math.round(y)+s[1])||null;
 while(e&&e.nodeType!==1)e=e.parentNode||shadowHost(e);
 return e;}
function fromPoint(scope,x,y){
 var v=viewport(),e;
 /* nothing is found out of view */
 if(!(x>=0&&y>=0&&x<=v[2]&&y<=v[3]))return null;
 e=hitAt(x,y);
 if(!e)return null;
 e=retarget(e,scope);
 return treeRoot(e)===scope?e:null;}
D.elementFromPoint=function(x,y){return fromPoint(D,x,y);};
/* all of them, the uppermost first, as the tree asked sees them */
function allFromPoint(scope,x,y){
 var out=[],s,l,i,e,v;
 x=Number(x);y=Number(y);
 v=viewport();
 if(!(x>=0&&y>=0&&x<=v[2]&&y<=v[3])||!NV.__vitaElementsFromPoint)return out;
 l=NV.__vitaElementsFromPoint(Math.round(x)+v[0],Math.round(y)+v[1]);
 for(i=0;i<l.length;i++){
  e=retarget(l[i],scope);
  if(e&&e.nodeType===1&&treeRoot(e)===scope&&out.indexOf(e)<0)out.push(e);}
 /* the root is at every point of the window */
 s=scope===D&&D.documentElement;
 if(s&&out.indexOf(s)<0)out.push(s);
 return out;}
D.elementsFromPoint=function(x,y){return allFromPoint(D,x,y);};
P.elementFromPoint=function(x,y){
 return this.nodeType===11&&shadowHost(this)?fromPoint(this,x,y):null;};
P.elementsFromPoint=function(x,y){
 return this.nodeType===11&&shadowHost(this)?allFromPoint(this,x,y):[];};
D.importNode=function(n,deep){return n&&n.cloneNode?n.cloneNode(!!deep):n;};
D.adoptNode=function(n){return n;};
/* as an exception nothing caught: the page's error handlers hear it before
   the call is done */
window.reportError=function reportError(e){
 if(!arguments.length)throw new TypeError("Failed to execute 'reportError' on 'Window': 1 argument required, but only 0 present.");
 NV.__vitaReportError(e);};
/* A page posting to itself is how some code defers work; deliver it as a
 * message event, asynchronously and in order, like a real one. */
window.postMessage=function(data){
 setTimeout(function(){
  var e=uaEvent(new Event('message'));e.data=data;e.origin=location.origin||'';e.source=window;e.ports=[];
  NV.__vitaDispatch(null,e);
 },0);
};
D.createAttribute=function(n){n=String(n);checkAttrName(n);return new Attr(null,String(n).toLowerCase(),'');};
function scratchDocument(title){var html=OWN_MAKE.call(D,'html'),head=OWN_MAKE.call(D,'head'),body=OWN_MAKE.call(D,'body');OWN_APPEND.call(html,head);OWN_APPEND.call(html,body);var doc={nodeType:9,nodeName:'#document',documentElement:html,head:head,body:body,title:title||'',defaultView:null,implementation:D.implementation,createElement:function(t){return OWN_MAKE.call(D,t);},createElementNS:function(ns,t){return OWN_MAKE.call(D,t);},createTextNode:function(t){return OWN_TEXT.call(D,t);},createDocumentFragment:function(){return D.createDocumentFragment();},createComment:function(){return OWN_TEXT.call(D,'');},getElementsByTagName:function(t){return html.getElementsByTagName(t);},getElementById:function(id){return html.querySelector('#'+id);},querySelector:function(s){return html.querySelector(s);},querySelectorAll:function(s){return html.querySelectorAll(s);},addEventListener:function(){},removeEventListener:function(){},write:function(){},open:function(){},close:function(){}};return doc;}
D.implementation={
 createHTMLDocument:function(t){
  OTHER_DOCS=true;
  var d=NV.__vitaParseDocument?NV.__vitaParseDocument(
   '<!DOCTYPE html><html><head><title>'+
   String(t===undefined?'':t).replace(/&/g,'&amp;').replace(/</g,'&lt;')+
   '</title></head><body></body></html>'):null,l;
  /* a title that was given has a text, an empty one too */
  if(d&&t!==undefined&&(l=d.head.firstChild)&&!l.firstChild)
   OWN_APPEND.call(l,d.createTextNode(''));
  return d||scratchDocument(t);},
 createDocument:function(ns,qname,doctype){
  OTHER_DOCS=true;
  if(qname!==undefined&&qname!==null&&String(qname)!==''){
   checkElementName(qname);
   nsExtract(ns,qname,'createDocument');}
  var d=NV.__vitaCreateDocument?
   NV.__vitaCreateDocument.call(D,ns,qname,doctype||null):null;
  return d||scratchDocument('');},
 hasFeature:function(){return true;}};
D.characterSet=D.charset='UTF-8';D.referrer='';D.domain='';
/* a legacy callback interface object: a function that is no constructor and
   has no prototype, with its constants fixed on it */
window.NodeFilter={NodeFilter(){throw new TypeError('Illegal constructor');}}.NodeFilter;
('FILTER_ACCEPT:1,FILTER_REJECT:2,FILTER_SKIP:3,SHOW_ALL:4294967295,SHOW_ELEMENT:1,SHOW_ATTRIBUTE:2,'+
 'SHOW_TEXT:4,SHOW_CDATA_SECTION:8,SHOW_ENTITY_REFERENCE:16,SHOW_ENTITY:32,'+
 'SHOW_PROCESSING_INSTRUCTION:64,SHOW_COMMENT:128,SHOW_DOCUMENT:256,SHOW_DOCUMENT_TYPE:512,'+
 'SHOW_DOCUMENT_FRAGMENT:1024,SHOW_NOTATION:2048').split(',').forEach(function(c){
 c=c.split(':');
 Object.defineProperty(window.NodeFilter,c[0],{value:+c[1],enumerable:true});});
Object.defineProperty(window,'NodeFilter',{enumerable:false});
/* TreeWalker and NodeIterator, as the DOM standard has them (VitaSurf):
 * interfaces whose attributes and methods are on their prototypes, their
 * state out of sight, and the standard's algorithms for filtering and
 * traversal, an exception from the filter left to propagate and a
 * filter that calls back into its own walker refused. Each had been a
 * plain object of its own functions, and previousNode stepped to the
 * previous sibling or the parent whatever the filter said. Not done: a
 * NodeIterator's reference node is not moved when it is removed. */
var TRAV=new WeakMap();
function travFilter(st,node){
 var n=node.nodeType-1,f,r;
 if(st.active)throw new DOMException('The filter is already running.','InvalidStateError');
 if(!((1<<n)&st.what))return 3;
 f=st.filter;
 if(f===null)return 1;
 st.active=true;
 try{
  if(typeof f==='function')r=f(node);
  else{var m=f.acceptNode;
   if(typeof m!=='function')throw new TypeError("The provided callback is no longer runnable.");
   r=m.call(f,node);}}
 finally{st.active=false;}
 return (Number(r)>>>0)&0xFFFF;}
function travNode(x,who,what){
 /* a node wrapper, or a node the prelude makes (the window's document,
    an Attr): YouTube walks the document itself */
 if(!x||typeof x!=='object'||typeof x.nodeType!=='number'||
  (NV.__vitaIsNode&&!NV.__vitaIsNode(x)&&
   !(REAL.Node&&REAL.Node.prototype.isPrototypeOf(x))))
  throw new TypeError("Failed to execute '"+who+"' on '"+what+"': parameter 1 is not of type 'Node'.");
 return x;}
function travState(o,what){
 var st=o!==null&&typeof o==='object'?TRAV.get(o):undefined;
 if(!st||st.kind!==what)throw new TypeError('Illegal invocation');
 return st;}
function TreeWalker(){}
function NodeIterator(){}
function travMake(C,kind,root,what,filter){
 var o=Object.create(C.prototype);
 TRAV.set(o,{kind:kind,root:root,what:what===undefined?0xFFFFFFFF:(Number(what)>>>0),
  filter:filter===undefined?null:filter,active:false,current:root,
  reference:root,before:true});
 return o;}
D.createTreeWalker=function(root,what,filter){
 travNode(root,'createTreeWalker','Document');
 return travMake(TreeWalker,'tw',root,what,filter);};
D.createNodeIterator=function(root,what,filter){
 travNode(root,'createNodeIterator','Document');
 return travMake(NodeIterator,'ni',root,what,filter);};
(function(){
 function prop(C,k,get,set){
  var d={configurable:true,enumerable:true,get:get};
  if(set)d.set=set;
  Object.defineProperty(C.prototype,k,d);}
 function meth(C,k,fn){
  Object.defineProperty(C.prototype,k,{configurable:true,enumerable:true,writable:true,value:fn});}
 [[TreeWalker,'tw'],[NodeIterator,'ni']].forEach(function(c){
  var C=c[0],kind=c[1];
  prop(C,'root',function(){return travState(this,kind).root;});
  prop(C,'whatToShow',function(){return travState(this,kind).what;});
  prop(C,'filter',function(){return travState(this,kind).filter;});});
 prop(TreeWalker,'currentNode',function(){return travState(this,'tw').current;},
  function(v){travState(this,'tw').current=travNode(v,'currentNode','TreeWalker');});
 function children(st,first){
  var node=first?st.current.firstChild:st.current.lastChild,r,child,sib,par;
  while(node){
   r=travFilter(st,node);
   if(r===1){st.current=node;return node;}
   if(r===3){child=first?node.firstChild:node.lastChild;
    if(child){node=child;continue;}}
   while(node){
    sib=first?node.nextSibling:node.previousSibling;
    if(sib){node=sib;break;}
    par=node.parentNode;
    if(!par||par===st.root||par===st.current)return null;
    node=par;}}
  return null;}
 function siblings(st,next){
  var node=st.current,sib,r;
  if(node===st.root)return null;
  for(;;){
   sib=next?node.nextSibling:node.previousSibling;
   while(sib){
    node=sib;
    r=travFilter(st,node);
    if(r===1){st.current=node;return node;}
    sib=next?node.firstChild:node.lastChild;
    if(r===2||!sib)sib=next?node.nextSibling:node.previousSibling;}
   node=node.parentNode;
   if(!node||node===st.root)return null;
   if(travFilter(st,node)===1)return null;}}
 meth(TreeWalker,'parentNode',function(){
  var st=travState(this,'tw'),node=st.current;
  while(node&&node!==st.root){
   node=node.parentNode;
   if(node&&travFilter(st,node)===1){st.current=node;return node;}}
  return null;});
 meth(TreeWalker,'firstChild',function(){return children(travState(this,'tw'),true);});
 meth(TreeWalker,'lastChild',function(){return children(travState(this,'tw'),false);});
 meth(TreeWalker,'previousSibling',function(){return siblings(travState(this,'tw'),false);});
 meth(TreeWalker,'nextSibling',function(){return siblings(travState(this,'tw'),true);});
 meth(TreeWalker,'previousNode',function(){
  var st=travState(this,'tw'),node=st.current,sib,r;
  while(node!==st.root){
   sib=node.previousSibling;
   while(sib){
    node=sib;
    r=travFilter(st,node);
    while(r!==2&&node.lastChild){node=node.lastChild;r=travFilter(st,node);}
    if(r===1){st.current=node;return node;}
    sib=node.previousSibling;}
   if(node===st.root||!node.parentNode)return null;
   node=node.parentNode;
   if(travFilter(st,node)===1){st.current=node;return node;}}
  return null;});
 meth(TreeWalker,'nextNode',function(){
  var st=travState(this,'tw'),node=st.current,r=1,sib,tmp;
  for(;;){
   while(r!==2&&node.firstChild){
    node=node.firstChild;
    r=travFilter(st,node);
    if(r===1){st.current=node;return node;}}
   sib=null;tmp=node;
   while(tmp){
    if(tmp===st.root)return null;
    sib=tmp.nextSibling;
    if(sib){node=sib;break;}
    tmp=tmp.parentNode;}
   if(!tmp)return null;
   r=travFilter(st,node);
   if(r===1){st.current=node;return node;}}});
 prop(NodeIterator,'referenceNode',function(){return travState(this,'ni').reference;});
 prop(NodeIterator,'pointerBeforeReferenceNode',function(){return travState(this,'ni').before;});
 /* the nodes in tree order within the root */
 function following(root,n){
  if(n.firstChild)return n.firstChild;
  while(n&&n!==root){
   if(n.nextSibling)return n.nextSibling;
   n=n.parentNode;}
  return null;}
 function preceding(root,n){
  if(n===root)return null;
  var p=n.previousSibling;
  if(!p)return n.parentNode;
  while(p.lastChild)p=p.lastChild;
  return p;}
 function iterate(st,next){
  var node=st.reference,before=st.before;
  for(;;){
   if(next){
    if(!before){node=following(st.root,node);if(!node)return null;}
    else before=false;}
   else{
    if(before){node=preceding(st.root,node);if(!node)return null;}
    else before=true;}
   if(travFilter(st,node)===1)break;}
  st.reference=node;st.before=before;
  return node;}
 meth(NodeIterator,'nextNode',function(){return iterate(travState(this,'ni'),true);});
 meth(NodeIterator,'previousNode',function(){return iterate(travState(this,'ni'),false);});
 meth(NodeIterator,'detach',function(){travState(this,'ni');});
})();
/* The base every relative URL in the document resolves against: the
 * first <base href>, or the document's own address. Read with
 * getAttribute, never through the href property, which resolves against
 * this and would call straight back into it.
 *
 * Kept until the document or its address changes (VitaSurf): every
 * a.href, link.href and img.src read resolves against it, and finding
 * the <base> is a walk of the whole document. A module preloader that
 * compares each module with every <link>'s href walked a document of
 * 6,400 elements 39,459 times on nytimes.com, four minutes of script. */
(function(){
 var gen=-1,here=null,val='',bgen=-1,bases=null;
 /* the <base> elements are kept while the tree keeps its shape, and
    their href read again: a page writing attributes between reads had
    the document walked for them every time (VitaSurf). A document that
    has had none has none, and one that has had one alone has it for as
    long as it is in the tree: Apple Music's scripts put elements in
    between reads, and 176 of them walked its 7,000 elements */
 function baseEls(){
  var t=treeGen(),n=NV.__vitaBases();
  if(n===0)return [];
  if(n===1&&bases&&bases.length===1&&NV.__vitaIsAncestor(D,bases[0])===true)return bases;
  if(t<0||t!==bgen||!bases){bases=[].slice.call(D.getElementsByTagName('base'));bgen=t;}
  return bases;}
 function find(){
  /* the document's own base: a srcdoc or blank frame's is its parent's */
  var b=baseEls(),own=(NV.__vitaDocBase?NV.__vitaDocBase():'')||location.href;
  for(var i=0;i<b.length;i++){var h=OWN_GET.call(b[i],'href');
   /* the first with an href has it, or none has */
   if(h!==null){try{h=new URL(h,own).href;if(NV.__vitaPolicy('base',h,b[i]))return h;}catch(e){}
    break;}}
  return own;}
 Object.defineProperty(D,'baseURI',{configurable:true,get:function(){
  var g=domGen(),h=location.href;
  if(g<0||g!==gen||h!==here){val=find();gen=g;here=h;}
  return val;
 }});
})();
Object.defineProperty(D,'URL',{configurable:true,get:function(){return location.href;}});Object.defineProperty(D,'documentURI',{configurable:true,get:function(){return location.href;}});
Object.defineProperty(D,'activeElement',{configurable:true,get:function(){return D.body;}});
/* createComment is a real comment node from qjs.c now. */D.write=D.writeln=function(){};
/* document.open, write and close on a document that is not being parsed
   (VitaSurf): what a page does to fill a blank iframe. What is written
   is kept until close, or the next task, then parsed into the document,
   and its scripts run as a browser runs written ones. A write from a
   script the parser is waiting for goes in the parser's input, in front
   of what it has not read, and is parsed there and then
   (__vitaDocWrite); one from a script that came by itself, async,
   deferred or a module, does nothing, as the HTML standard's
   ignore-destructive-writes counter has it. */
(function(){
 var buf=null,pending=false;
 function parsing(){
  if(NV.__vitaDocWrite&&NV.__vitaDocWrite())return true;
  var s=D.currentScript;
  return !!s&&s.ownerDocument===D&&(D.readyState==='loading'||
   OWN_HAS.call(s,'src')||s.type==='module');}
 /* the parser's, or nothing to be done: whether a write is dealt with */
 function parserTakes(t){
  if(buf!==null)return false;
  if(NV.__vitaDocWrite&&NV.__vitaDocWrite(t)){
   /* the frames and templates in it, for the rest of the script */
   if(NV.__vitaBeforeScript)NV.__vitaBeforeScript();
   return true;}
  return parsing();}
 function clear(el){while(el&&el.firstChild)OWN_REMOVE.call(el,el.firstChild);}
 function attrs(from,to){
  if(!from||!to)return;
  Array.prototype.slice.call(to.attributes).forEach(function(a){
   OWN_DROP.call(to,a.name);});
  Array.prototype.slice.call(from.attributes).forEach(function(a){
   OWN_SET.call(to,a.name,a.value);});}
 /* What a written script writes goes after it (VitaSurf): it had opened the
    document anew, so what was written after the script was lost, as an ad's
    frame loses the rest of itself. Kept until the script has run, since a
    script may write an element in pieces, then parsed in its place. */
 var written=new WeakMap(),front=null;
 function after(n){
  var t=written.get(n),p=n.parentNode,f,g,k,c;
  if(!t)return;
  written.set(n,'');
  if(!p)return;
  f=parseInContext(p===D.head?D.body:p,t);
  /* its scripts run as they go in, and what they write follows them */
  k=listOf(f.querySelectorAll('script')).map(fresh);
  if(p===D.head&&D.body){
   /* the first that has no place in a head starts the body, with all after it */
   for(c=f.firstChild;c&&(c.nodeType!==1?c.nodeType!==3||!/\S/.test(c.data):
     /^(?:SCRIPT|STYLE|LINK|META|TITLE|BASE|TEMPLATE|NOSCRIPT)$/.test(c.tagName));)c=c.nextSibling;
   if(c){
    g=D.createDocumentFragment();
    while(c){t=c.nextSibling;OWN_APPEND.call(g,c);c=t;}
    OWN_INSERT.call(D.body,g,front&&front.parentNode===D.body?front:D.body.firstChild);}}
  OWN_INSERT.call(p,f,n.nextSibling);
  k.forEach(after);}
 /* a script in the place of one that was parsed, which never runs */
 function fresh(old){
  var n=OWN_MAKE.call(D,'script');
  Array.prototype.slice.call(old.attributes).forEach(function(a){
   OWN_SET.call(n,a.name,a.value);});
  n.textContent=old.textContent;
  written.set(n,'');
  if(OWN_HAS.call(n,'src')){
   if(!OWN_HAS.call(n,'async'))n.async=false;
   n.addEventListener('load',function(){after(n);});}
  OWN_REPLACE.call(old.parentNode,n,old);
  return n;}
 /* not one that has run already, put in the body by one in the head */
 function relive(old){if(old.parentNode&&!written.has(old))after(fresh(old));}
 function live(el){listOf(el.getElementsByTagName('script')).forEach(relive);}
 function flush(){
  var src=buf,p;
  buf=null;
  if(src===null)return;
  p=NV.__vitaParseDocument?NV.__vitaParseDocument(src):null;
  if(!p||!D.documentElement)return;
  attrs(p.documentElement,D.documentElement);
  if(D.head){D.head.innerHTML=p.head?p.head.innerHTML:'';}
  if(D.body){attrs(p.body,D.body);D.body.innerHTML=p.body?p.body.innerHTML:'';}
  front=D.body?D.body.firstChild:null;
  if(D.head)live(D.head);
  if(D.body)live(D.body);}
 /* these are on Document.prototype, and a script may take one from there and
    use it on a document it made, as Transcend's consent script does to parse
    what the page is given: it had emptied and written the page itself */
 function elsewhere(d,k,args){
  if(d===undefined||d===null||d===D)return false;
  if(!isDoc(d))throw new TypeError('Illegal invocation');
  if(!NV.__vitaOtherDoc||args.length>2&&k==='open')return false;
  return [NV.__vitaOtherDoc[k].apply(d,args)];}
 D.open=function(){
  var o=elsewhere(this,'open',arguments);
  if(o)return o[0];
  /* the three-argument form is window.open */
  if(arguments.length>2)return W.open.apply(W,arguments);
  NV.__vitaFrameOpened();
  if(parsing())return D;
  buf='';
  clear(D.head);clear(D.body);
  return D;};
 function write(t){
  var s=D.currentScript;
  if(buf===null&&s&&written.has(s)){written.set(s,written.get(s)+t);return;}
  if(parserTakes(t.isWellFormed()?t:t.toWellFormed()))return;
  if(buf===null)D.open.call(D);
  buf+=t;
  if(!pending){pending=true;
   setTimeout(function(){pending=false;flush();},0);}}
 D.write=function(){
  var i,t='',o=elsewhere(this,'write',arguments);
  if(o)return o[0];
  for(i=0;i<arguments.length;i++)t+=domString(arguments[i],'write');
  write(t);};
 D.writeln=function(){
  var i,t='',o=elsewhere(this,'writeln',arguments);
  if(o)return o[0];
  for(i=0;i<arguments.length;i++)t+=domString(arguments[i],'write');
  write(t+'\n');};
 D.close=function(){if(!elsewhere(this,'close',arguments))flush();};
})();
/* any name: a form's a[] had been no selector, and thrown (VitaSurf) */
function byName(d,n){
 n=String(n);
 if(n==='')return [];
 return listOf(d.querySelectorAll('[name="'+n.replace(/["\\]/g,'\\$&').replace(/[\n\r\f]/g,function(c){return '\\'+c.charCodeAt(0).toString(16)+' ';})+'"]'))
  .filter(function(e){return OWN_GET.call(e,'name')===n;});}
D.getElementsByName=function(n){return byName(D,n);};
D.contains=function(n){
 if(n===D)return true;
 var r=D.documentElement;return !!(r&&n&&(r.contains(n)||n.parentNode===D));};
['onload','onreadystatechange','onclick','onkeydown','onkeyup','onmousemove','ontouchstart'].forEach(function(h){Object.defineProperty(D,h,{configurable:true,get:function(){return D['__'+h]||null;},set:function(f){D['__'+h]=f;if(typeof f==='function')D.addEventListener(h.slice(2),f);}});});
var W=window;
/* storage.js fires the storage and IndexedDB events, and takes this away
   before any page script runs */
Object.defineProperty(NV,'__vitaUaEvent',{configurable:true,value:uaEvent});
/* The tree generation, read straight out of the C counter through a
   typed array over it (VitaSurf): NV.__vitaDomGen() was a call into C on
   every read, and the attribute cache reads it once per attribute. */
var GEN=null;
try{if(NV.__vitaGenBuf)GEN=new Uint32Array(NV.__vitaGenBuf);delete NV.__vitaGenBuf;}catch(e){}
/* -1 when there is no counter to read: nothing is then kept */
function domGen(){return GEN?GEN[0]:-1;}
/* the tree's shape alone, which attribute writes leave (VitaSurf) */
function treeGen(){return GEN&&GEN.length>1?GEN[1]:-1;}
['onload','onerror','onresize','onscroll','onhashchange','onpopstate','onunload','onbeforeunload','onmessage','onpageshow','onclick','onkeydown','onkeyup','ontouchstart'].forEach(function(h){Object.defineProperty(W,h,{configurable:true,get:function(){return W['__'+h]||null;},set:function(f){W['__'+h]=f;if(typeof f==='function'&&h!=='onerror')W.addEventListener(h.slice(2),f);}});});
W.dispatchEvent=function(e){return NV.__vitaDispatch(null,e);};
/* Viewport and scroll position come from the window itself, so a script
   that measures the page sees what is really on screen. */
/* Replaceable, as a browser's are: enumerable, configurable, and a
   page's assignment puts its own value in their place. They could not
   be taken off a worker's global, which has none of them. */
[['innerWidth',2],['outerWidth',2],['innerHeight',3],['outerHeight',3],['scrollX',0],['pageXOffset',0],['scrollY',1],['pageYOffset',1]].forEach(function(e){Object.defineProperty(W,e[0],{configurable:true,enumerable:true,get:e[0].indexOf('outer')?function(){return viewport()[e[1]];}:function(){
 /* a frame's is the window's that it is in */
 var t;
 try{t=W.top;if(t&&t!==W)return t[e[0]];}catch(x){return W.screen[e[1]===2?'availWidth':'availHeight'];}
 return viewport()[e[1]];},set:function(v){Object.defineProperty(W,e[0],{configurable:true,enumerable:true,writable:true,value:v});}});});
/* devicePixelRatio is what the page is laid out at: 1 at the window's
   width, the device's ratio when its <meta name="viewport"> asked for
   the device's width, as a phone browser has it; the screen is the
   Vita's 960 by 544 in those CSS pixels (VitaSurf). Replaceable. */
function deviceRatio(){var r=typeof NV.__vitaDeviceRatio==='function'?NV.__vitaDeviceRatio():1;return r>0?r:1;}
Object.defineProperty(W,'devicePixelRatio',{configurable:true,enumerable:true,get:function(){return deviceRatio();},set:function(v){Object.defineProperty(W,'devicePixelRatio',{configurable:true,enumerable:true,writable:true,value:v});}});
/* Frame relationships. Scripts test self !== top to find out whether they
   are framed, and a missing top is a ReferenceError that takes the script
   out: Google's page header does exactly that. */
W.frames=W;
try{Object.defineProperty(W,'length',{enumerable:true,configurable:true,get:function(){return D.getElementsByTagName('iframe').length;},configurable:true});}catch(e){}
W.screen={colorDepth:24,pixelDepth:24,orientation:{type:'landscape-primary'}};
[['width',960],['availWidth',960],['height',544],['availHeight',544]].forEach(function(e){Object.defineProperty(W.screen,e[0],{configurable:true,enumerable:true,get:function(){return Math.round(e[1]/deviceRatio());}});});
W.focus=function(){};W.blur=function(){};W.stop=function(){};W.print=function(){};
/* one of the two left out stays as it is */
function scrollArg(v){return v===undefined?null:Number(v)||0;}
W.scrollTo=function(a,b){var p=elScrollArgs(a,b);scrollGo(W,scrollArg(p[0]),scrollArg(p[1]),p[2]);};
W.scroll=function(a,b){var p=elScrollArgs(a,b);scrollGo(W,scrollArg(p[0]),scrollArg(p[1]),p[2]);};
W.scrollBy=function(a,b){var p=elScrollArgs(a,b),s=viewport();scrollGo(W,s[0]+scrollArg(p[0]),s[1]+scrollArg(p[1]),p[2]);};
/* a page's dialogs, which script waits on (vita/input/vita_dialog.c). Who
   asks is said first, as in any browser: the words are the page's and could
   claim to be anyone's. A frame of another site may open none */
function dialog(kind,text,initial){
 var h='',top_;
 /* nor one whose sandbox does not say allow-modals */
 if(!(NV.__vitaSandbox&8)){
  console.warn("Ignored call to '"+['alert','confirm','prompt'][kind]+"()'. The document is "+
   "sandboxed, and the 'allow-modals' keyword is not set.");
  return kind===2?null:false;}
 try{top_=W.top===W||!!W.top.document;}catch(e){top_=false;}
 if(!top_)return kind===2?null:false;
 try{h=location.host;}catch(e){}
 return NV.__vitaDialog(kind,(h?h+':\n':'')+
  String(text).replace(/\r\n?/g,'\n'),initial);}
W.alert=function alert(){dialog(0,arguments.length?arguments[0]:'');};
W.confirm=function confirm(){
 return dialog(1,arguments.length?arguments[0]:'');};
W.prompt=function prompt(){
 return dialog(2,arguments.length?arguments[0]:'',
  arguments.length>1&&arguments[1]!==undefined?String(arguments[1]):'');};
/*
 * requestAnimationFrame as the HTML standard runs it (VitaSurf): the
 * callbacks asked for before a frame run together, in the order asked,
 * each given the frame's time on performance.now()'s clock, and one
 * asked for during a frame waits for the next. Each had been a timer of
 * its own given Date.now(), so code measuring from performance.now()
 * found a frame forty years on, and two callbacks of a frame disagreed
 * on its time. A callback that throws is reported and the rest run.
 * tests/js/timers.html.
 */
var frameSoon=false; /* a frame has been asked for */
(function(){
 var queue=[],live={},next=1;
 function frame(){
  var list=queue,i,c,t=typeof NV.__vitaNow==='function'?
   Math.max(0,Math.round((NV.__vitaNow()-(NV.__vitaHr0||0))*10)/10):Date.now();
  queue=[];frameSoon=false;
  for(i=0;i<list.length;i++){
   c=list[i];
   if(!live[c.id])continue;
   delete live[c.id];
   try{c.f.call(undefined,t);}
   catch(e){if(NV.__vitaReportError)NV.__vitaReportError(e);}
   /* each is a script of its own, with its promises' jobs after it */
   NV.__vitaMicrotasks();}}
 W.requestAnimationFrame=function requestAnimationFrame(f){
  var o=otherCall(this,'requestAnimationFrame');if(o)return o.call(this,f);
  if(typeof f!=='function')throw new TypeError("Failed to execute 'requestAnimationFrame' on 'Window': parameter 1 is not of type 'Function'.");
  var id=next++;
  queue.push({id:id,f:f});live[id]=true;
  if(!frameSoon){frameSoon=true;setTimeout(frame,16);}
  return id;};
 W.cancelAnimationFrame=function cancelAnimationFrame(id){
  var o=otherCall(this,'cancelAnimationFrame');if(o)return o.call(this,id);
  delete live[id];};
 NV.__vitaOwnCalls.requestAnimationFrame=W.requestAnimationFrame;
 NV.__vitaOwnCalls.cancelAnimationFrame=W.cancelAnimationFrame;
})();
/*
 * Scrolling by script (VitaSurf): the page, for W, or a box, to x and y,
 * null for one that stays. Smoothly when how says so, or when it leaves it
 * to the box's scroll-behavior and that does, as Chrome does it: over the
 * time its curve takes, stopped by another scroll of the same box, a
 * finger's or a script's. scrollend is sent when it is over. Gives where a
 * smooth one is going.
 */
var SCROLLS=new Map(),SCROLL_CSS=new WeakMap(),scrollRaf=W.requestAnimationFrame,scrollStill;
function scrollAt(el){var s;if(el===W){s=viewport();return [s[0],s[1]];}s=boxOf(el);return [s[10],s[11]];}
function scrollPut(el,x,y){
 if(el===W){var s=viewport();NV.__vitaScrollTo(x===null?s[0]:x,y===null?s[1]:y);}
 else NV.__vitaScrollElement(el,x,y);
 SCROLL_PUT.set(el,scrollAt(el));}
function scrollEnded(el){
 setTimeout(function(){
  (el===W?D:el).dispatchEvent(uaEvent(new Event('scrollend',{bubbles:el===W})));},0);}
/* what its scroll-behavior is, asked again once the document has changed */
function scrollCss(el){
 var e=el===W?D.documentElement:el,g=domGen(),c;
 if(!e||g<0)return false;
 c=SCROLL_CSS.get(e);
 if(!c||c[0]!==g){if(sheetsDirty.length)sheetsWrite();
  c=[g,NV.__vitaStyleMore(e,'','scrollBehavior')==='smooth'];SCROLL_CSS.set(e,c);}
 return c[1];}
/*
 * Scroll snapping (VitaSurf), as CSS Scroll Snap has it and Chrome does it:
 * where a box with a scroll-snap-type comes to rest when it is sent to x and
 * y, null for an axis that is not. The areas are the boxes in it with a
 * scroll-snap-align, looked for once for each state of the document; one
 * wider than the box may rest anywhere it fills it. A proximity box snaps to
 * what is within a third of its size.
 */
var SNAP_TYPE=new WeakMap(),SNAP_MAX=1000;
function snapOf(el){
 var e=el===W?D.documentElement:el,g=domGen(),c,t;
 if(!e||g<0)return null;
 c=SNAP_TYPE.get(e);
 if(!c||c[0]!==g){
  if(sheetsDirty.length)sheetsWrite();
  t=String(NV.__vitaStyleMore(e,'','scrollSnapType')||'none').split(' ');
  c=[g,/^(x|y|both|block|inline)$/.test(t[0])?{x:/^(x|both|inline)$/.test(t[0]),
   y:/^(y|both|block)$/.test(t[0]),strict:t[1]==='mandatory',areas:null}:null];
  SNAP_TYPE.set(e,c);}
 return c[1];}
function snapAreas(el,s){
 var list,i,a,n,box=el===W?D.documentElement:el;
 if(s.areas)return s.areas;
 s.areas=[];
 list=box.querySelectorAll('*');
 for(i=0,n=Math.min(list.length,SNAP_MAX);i<n;i++){
  a=String(NV.__vitaStyleMore(list[i],'','scrollSnapAlign')||'none');
  if(a==='none'||a==='none none')continue;
  a=a.split(' ');
  /* the box that scrolls it is the nearest one */
  for(var p=list[i].parentNode;p&&p!==box&&p.nodeType===1;p=p.parentNode){
   var cs=computedStyle(p);
   if(!/^(visible|clip)$/.test(cs.overflowX)||!/^(visible|clip)$/.test(cs.overflowY))break;}
  if(p===box)s.areas.push([list[i],a[0],a.length>1?a[1]:a[0]]);}
 return s.areas;}
/* one axis: v is where it goes, a0 to a1 each area and p0 to p1 the port in
   the content's own coordinates with nothing scrolled */
function snapAxis(v,max,min,spans,size,strict){
 var best=null,i,t;
 function near(t){
  t=Math.max(min,Math.min(max,t));
  if(best===null||Math.abs(t-v)<Math.abs(best-v))best=t;}
 for(i=0;i<spans.length;i++){
  t=spans[i];
  if(t[1]-t[0]>size){near(Math.max(t[0],Math.min(t[1]-size,v)));continue;}
  near(t[2]==='start'?t[0]:t[2]==='end'?t[1]-size:(t[0]+t[1]-size)/2);}
 return best===null||!strict&&Math.abs(best-v)>size/3?v:best;}
function snapTo(el,x,y){
 var s=snapOf(el),box,at,pad,port,q,b,xs=[],ys=[],rtl;
 if(!s||!(s.x&&x!==null||s.y&&y!==null))return [x,y];
 box=el===W?D.documentElement:el;at=scrollAt(el);
 q=computedStyle(box);pad=ivSides(q,'scrollPadding');rtl=q.direction==='rtl';
 if(el===W){b=viewport();port=[0,0,b[2],b[3],box.scrollWidth,box.scrollHeight];}
 else{b=boxOf(el);q=el.getBoundingClientRect();
  port=[q.left+b[6],q.top+b[7],b[4],b[5],b[8],b[9]];}
 snapAreas(el,s).forEach(function(a){
  var r=a[0].getBoundingClientRect(),m,h=a[2],v=a[1];
  if(!r.width&&!r.height)return;
  m=ivSides(computedStyle(a[0]),'scrollMargin');
  if(rtl)h=h==='start'?'end':h==='end'?'start':h;
  if(h!=='none')xs.push([r.left-m[3]-port[0]-pad[3]+at[0],r.right+m[1]-port[0]-pad[3]+at[0],h]);
  if(v!=='none')ys.push([r.top-m[0]-port[1]-pad[0]+at[1],r.bottom+m[2]-port[1]-pad[0]+at[1],v]);});
 q=port[4]-port[2];
 if(s.x&&x!==null)x=snapAxis(x,rtl?0:q,rtl?-q:0,xs,port[2]-pad[1]-pad[3],s.strict);
 if(s.y&&y!==null)y=snapAxis(y,port[5]-port[3],0,ys,port[3]-pad[0]-pad[2],s.strict);
 return [x,y];}
/*
 * What the user scrolled (__vitaScrolled, called after the scroll event):
 * once no finger, fling or stick moves it, it comes to rest at its snap
 * position, and scrollend is sent. What script scrolled has done both.
 */
var SCROLL_PUT=new Map(),SCROLL_USER=new Map();
NV.__vitaScrolled=function(el){
 var put,at;
 if(!el||el===D)el=W;
 at=scrollAt(el);put=SCROLL_PUT.get(el);
 SCROLL_PUT.delete(el);
 if(SCROLLS.has(el)||put&&Math.abs(put[0]-at[0])<=1&&Math.abs(put[1]-at[1])<=1)return;
 if(SCROLL_USER.has(el)){SCROLL_USER.set(el,at);return;}
 SCROLL_USER.set(el,at);
 setTimeout(function rest(){
  var was=SCROLL_USER.get(el),now=scrollAt(el),to;
  if(was[0]!==now[0]||was[1]!==now[1]||NV.__vitaScrolling()){
   SCROLL_USER.set(el,now);setTimeout(rest,100);return;}
  SCROLL_USER.delete(el);
  if(el!==W&&!el.isConnected||SCROLLS.has(el))return;
  to=snapTo(el,now[0],now[1]);
  if(Math.abs(to[0]-now[0])>=1||Math.abs(to[1]-now[1])>=1)scrollGo(el,to[0],to[1],'smooth');
  else scrollEnded(el);},100);};
function scrollGo(el,x,y,how){
 var from=scrollAt(el),run=SCROLLS.get(el),now,to,b,d;
 to=snapTo(el,x,y);x=to[0];y=to[1];
 if(run)SCROLLS.delete(el);
 if(how==='instant'||how!=='smooth'&&!scrollCss(el)){
  scrollPut(el,x,y);
  now=scrollAt(el);
  if(now[0]!==from[0]||now[1]!==from[1])scrollEnded(el);
  return null;}
 b=el===W?[D.documentElement.scrollWidth-viewport()[2],D.documentElement.scrollHeight-viewport()[3]]:boxOf(el);
 if(el!==W)b=[b[8]-b[4],b[9]-b[5]];
 to=[x,y].map(function(v,i){return v===null?from[i]:Math.max(v<0&&from[0]<=0&&i===0&&b[0]>0&&
  computedStyle(el===W?D.documentElement:el).direction==='rtl'?-b[0]:0,Math.min(Math.round(v),b[i]));});
 d=Math.max(Math.abs(to[0]-from[0]),Math.abs(to[1]-from[1]));
 if(!d)return to;
 if(scrollStill===undefined)
  scrollStill=!!(W.matchMedia&&W.matchMedia('(prefers-reduced-motion: reduce)').matches);
 if(scrollStill){scrollPut(el,to[0],to[1]);scrollEnded(el);return null;}
 run={from:from,to:to,last:from,t:NV.__vitaNow(),ms:Math.sqrt(Math.min(d,5000))/60*1000};
 SCROLLS.set(el,run);
 scrollRaf.call(W,function step(){
  if(SCROLLS.get(el)!==run)return;
  var at=scrollAt(el),p=Math.min(1,(NV.__vitaNow()-run.t)/run.ms),e,q;
  /* moved by something else meanwhile: it has gone there instead */
  if(Math.abs(at[0]-run.last[0])>1||Math.abs(at[1]-run.last[1])>1||
    el!==W&&!el.isConnected){SCROLLS.delete(el);scrollEnded(el);return;}
  e=p<0.5?2*p*p:1-2*(1-p)*(1-p);
  q=[0,1].map(function(i){return Math.round(run.from[i]+(run.to[i]-run.from[i])*e);});
  scrollPut(el,q[0]===at[0]?null:q[0],q[1]===at[1]?null:q[1]);
  run.last=scrollAt(el);
  if(p<1)scrollRaf.call(W,step);
  else{SCROLLS.delete(el);scrollEnded(el);}});
 return to;}
/* requestIdleCallback as its specification has it (VitaSurf): callbacks
   run in idle periods, one task each, in order. A period begins when the
   event loop has nothing due and lasts to the scheduler's next callback
   (NV.__vitaIdleMs), at most 50 ms: what timeRemaining() counts down to.
   One asked for by an idle callback, or by a promise job of its, waits for
   the next period; one asked for by anything else may have this one, unless
   the page is drawing frames, when there is one period to a frame. One
   whose timeout has passed runs with didTimeout true though nothing is
   idle. A period lasts no longer than to the first timeout of those
   waiting, which is something due as well, so one that works on past its
   timeout and asks again is followed by the next at once, as in Chrome:
   work cut into pieces with a timeout of 4 ms, as bot checks cut theirs,
   had idled a third of the time.
   There is one wake-up pending at a time, the soonest any of them wants.
   Each pump used to set a timer and a task without looking whether another
   had: a page that asks again from its callback had one more every few
   turns, each finding the others due and so nothing idle. After a second
   no callback ran at all, and after a minute of YouTube on a Vita they
   were 5,000 a second and two thirds of the main thread. */
(function(){
 var IDLE=[],LIVE=new Map(),next=1,DL=new WeakMap(),LOOK=[4,5,7,6,9],look=0,
  end=0,script=-1,notYet=0,tried=false,running=false,gone=0,
  wait=0,wakeAt=0,timer=0; /* wait: 1 a task, 2 the timer, for wakeAt */
 function now(){return typeof NV.__vitaNow==='function'?NV.__vitaNow():Date.now();}
 function IdleDeadline(){throw new TypeError('Illegal constructor');}
 function dl(o){var d=DL.get(o);if(!d)throw new TypeError('Illegal invocation');return d;}
 Object.defineProperty(IdleDeadline.prototype,'didTimeout',{configurable:true,
  enumerable:true,get:function(){return dl(this).t;}});
 Object.defineProperty(IdleDeadline.prototype,'timeRemaining',{configurable:true,
  enumerable:true,writable:true,value:function timeRemaining(){
   var d=dl(this);if(d.t)return 0;
   return Math.max(0,Math.floor((d.end-now())*10)/10);}});
 Object.defineProperty(IdleDeadline.prototype,Symbol.toStringTag,
  {configurable:true,value:'IdleDeadline'});
 W.IdleDeadline=IdleDeadline;
 function deadline(end,t){var o=Object.create(IdleDeadline.prototype);DL.set(o,{end:end,t:t});return o;}
 function call(c,d){
  LIVE.delete(c.id);running=true;
  try{c.f.call(undefined,d);}
  catch(e){if(NV.__vitaReportError)NV.__vitaReportError(e);}
  running=false;}
 /* when c is to be looked at next */
 function when(c){var t=c.after>notYet?c.after:notYet;return c.due<t?c.due:t;}
 function wake(at){
  var t=now();
  if(wait===1||wait===2&&at>t&&at>=wakeAt)return;
  if(wait===2)clearTimeout(timer);
  if(at<=t){wait=1;NV.__vitaQueueTask(pump,0);return;}
  wait=2;wakeAt=at;timer=NV.__vitaQueueTask(pump,Math.ceil(at-t));}
 function pump(){
  var i,c,t=now(),free,at=Infinity,w;
  wait=0;
  if(gone){IDLE=IDLE.filter(function(c){return LIVE.has(c.id);});gone=0;}
  for(i=0;i<IDLE.length&&IDLE[i].after>t;)i++;
  if(i<IDLE.length&&t>=end){
   free=typeof NV.__vitaIdleMs==='function'?NV.__vitaIdleMs():50;
   if(free>=1){
    end=t+Math.min(50,free);notYet=0;tried=false;
    for(w=0;w<IDLE.length;w++)if(IDLE[w].due<end)end=IDLE[w].due;}
   /* Looked for again as a task, which comes after what is due now: a look
      in step with a page's own timers, or with frames, comes always as one
      is due, however idle it is between them, and on the Vita all that
      comes due in one refresh of the screen runs in one round. Then a
      little later, and not at even steps, so a busy page is not asked over
      and over. */
   else if(!tried){tried=true;notYet=t;}
   else{tried=false;notYet=t+LOOK[look=(look+1)%LOOK.length];}}
  if(i<IDLE.length&&t<end){
   c=IDLE.splice(i,1)[0];
   script=NV.__vitaScriptNo();
   call(c,deadline(end,false));}
  else for(i=0;i<IDLE.length;i++)if(IDLE[i].due<=t){
   c=IDLE.splice(i,1)[0];
   call(c,deadline(0,true));
   break;}
  t=now();
  for(i=0;i<IDLE.length&&at>t;i++)if(LIVE.has(IDLE[i].id)&&(w=when(IDLE[i]))<at)at=w;
  if(at<Infinity)wake(at);}
 W.requestIdleCallback=function requestIdleCallback(f,opts){
  var o=otherCall(this,'requestIdleCallback');if(o)return o.call(this,f,opts);
  if(typeof f!=='function')throw new TypeError("Failed to execute 'requestIdleCallback' on 'Window': The callback provided as parameter 1 is not a function.");
  var to=opts&&opts.timeout!==undefined?Number(opts.timeout):0,
   c={id:next++,f:f,due:to>0?now()+to:Infinity,
    after:frameSoon||NV.__vitaScriptNo()===script?end:0};
  IDLE.push(c);LIVE.set(c.id,c);
  if(!running)wake(when(c));
  return c.id;};
 W.cancelIdleCallback=function cancelIdleCallback(id){
  var o=otherCall(this,'cancelIdleCallback');if(o)return o.call(this,id);
  if(LIVE.delete(Number(id)))gone++;};
 NV.__vitaOwnCalls.requestIdleCallback=W.requestIdleCallback;
 NV.__vitaOwnCalls.cancelIdleCallback=W.cancelIdleCallback;
})();
/* getComputedStyle. The values are mostly defaults -- there is no style
 * resolution exposed here beyond what NV.__vitaStyle reports and what the
 * box geometry says -- but the shape is the point: a real declaration
 * answers every CSS property with a string, and ours used to answer
 * undefined for all but a handful. Reading one and calling a string
 * method on it, which is what a page doing its own rem arithmetic does,
 * threw instead of getting a wrong-but-harmless number. */
/* Indexed by the libcss enum, which starts its values at 1. */
var CS_DISPLAY=['','inline','block','list-item','run-in','inline-block','table','inline-table',
 'table-row-group','table-header-group','table-footer-group','table-row','table-column-group',
 'table-column','table-cell','table-caption','none','flex','inline-flex','grid','inline-grid','contents',
 'flow-root','-webkit-box','-webkit-inline-box'];
var CS_VIS=['','visible','hidden','collapse'];
var CS_DEFAULTS={
 display:'block',visibility:'visible',opacity:'1',position:'static',float:'none',clear:'none',
 direction:'ltr',fontSize:'16px',fontFamily:'sans-serif',fontStyle:'normal',fontWeight:'400',
 fontVariant:'normal',lineHeight:'normal',color:'rgb(0, 0, 0)',backgroundColor:'rgba(0, 0, 0, 0)',
 backgroundImage:'none',textAlign:'start',textDecoration:'none',textTransform:'none',
 whiteSpace:'normal',overflow:'visible',overflowX:'visible',overflowY:'visible',
 boxSizing:'content-box',zIndex:'auto',transform:'none',
 animationName:'none',cursor:'auto',pointerEvents:'auto',borderStyle:'none',borderCollapse:'separate',
 listStyleType:'disc',verticalAlign:'baseline',tableLayout:'auto',resize:'none',
 top:'auto',right:'auto',bottom:'auto',left:'auto'};
['margin','padding','border'].forEach(function(b){
 ['Top','Right','Bottom','Left'].forEach(function(e){
  CS_DEFAULTS[b+e+(b==='border'?'Width':'')]='0px';});
 if(b!=='border')CS_DEFAULTS[b]='0px';});
/* a property's name as the declaration has it, -webkit-x as webkitX */
function csCamel(n){
 n=String(n);
 if(!/^[-a-z]+$/.test(n))n=asciiLower(n);
 return dashToCamel(n.charAt(0)==='-'?n.slice(1):n);}
function dashToCamel(n){return String(n).replace(/-([a-z])/g,function(m,c){return c.toUpperCase();});}
/* What the user agent stylesheet says an element is, for when libcss has
   no computed style to give -- a detached element, or one with no box.
   Reporting block for everything told code that an inline element was a
   block, which is the kind of thing a layout script branches on. */
var UA_DISPLAY={SPAN:'inline',A:'inline',B:'inline',I:'inline',EM:'inline',
 STRONG:'inline',SMALL:'inline',BIG:'inline',CODE:'inline',KBD:'inline',
 SAMP:'inline',VAR:'inline',CITE:'inline',ABBR:'inline',DFN:'inline',
 Q:'inline',S:'inline',U:'inline',SUB:'inline',SUP:'inline',MARK:'inline',
 TIME:'inline',LABEL:'inline',IMG:'inline',BR:'inline',WBR:'inline',
 OBJECT:'inline',IFRAME:'inline',EMBED:'inline',CANVAS:'inline',
 VIDEO:'inline',AUDIO:'inline',FONT:'inline',TT:'inline',
 INPUT:'inline-block',BUTTON:'inline-block',SELECT:'inline-block',
 TEXTAREA:'inline-block',METER:'inline-block',PROGRESS:'inline-block',
 LI:'list-item',TABLE:'table',THEAD:'table-header-group',
 TBODY:'table-row-group',TFOOT:'table-footer-group',TR:'table-row',
 TD:'table-cell',TH:'table-cell',CAPTION:'table-caption',
 COL:'table-column',COLGROUP:'table-column-group',
 HEAD:'none',SCRIPT:'none',STYLE:'none',TITLE:'none',META:'none',
 LINK:'none',TEMPLATE:'none',BASE:'none',PARAM:'none',SOURCE:'none',
 TRACK:'none',AREA:'none',DATALIST:'none',DIALOG:'none'};
/* A colour from NV.__vitaStyle: the RGB and its alpha arrive apart, because
   0xff000000 does not fit the int the binding hands back on a 32-bit
   target. A browser answers rgb() when the colour is opaque and rgba()
   when it is not, and code compares the string it gets. */
/* Properties NV.__vitaStyle resolves, so the style attribute must not
   overwrite them with the author's own spelling. */
var RESOLVED={fontSize:1,display:1,visibility:1,color:1,backgroundColor:1};
var BOX_RESOLVED=/^(margin|padding)(Top|Right|Bottom|Left)?$|^border(Top|Right|Bottom|Left)?Width$/;
function cssColour(rgb,a){
 if(typeof rgb!=='number'||rgb<0||typeof a!=='number'||a<0)return '';
 var r=(rgb>>16)&255,g=(rgb>>8)&255,b=rgb&255;
 if(a>=255)return 'rgb('+r+', '+g+', '+b+')';
 /* Alpha reads as the shortest fraction that comes back to the same
    byte: rgba(255,0,0,0.5) stores 128, and 128/255 printed plainly is
    0.498, which is not the string the page wrote or the one a browser
    reports. Two places first, three only if two do not round-trip. */
 var f=Math.round(a/255*100)/100;
 if(Math.round(f*255)!==a)f=Math.round(a/255*1000)/1000;
 return 'rgba('+r+', '+g+', '+b+', '+f+')';
}
/* the pseudo-element a computed style is asked for, by its two-colon name:
   null for the element's own, which a name with no colon and one that is
   only another browser's ask for as well, and '' for one there is not,
   whose every value is empty */
function csPseudo(p){
 var m;
 if(p===undefined||p===null||(p=String(p).toLowerCase())==='')return null;
 if((m=/^:{0,2}(before|after|first-line|first-letter)$/.exec(p)))return '::'+m[1];
 if(p.charAt(0)!==':')return null;
 if(/^::(marker|placeholder|selection|backdrop|file-selector-button|details-content|view-transition(-(group|image-pair|old|new)\(.*\))?|(grammar|spelling)-error|target-text|search-text|highlight\([^)]+\)|picker-icon|checkmark|-webkit-scrollbar(-[a-z]+)*|-webkit-resizer)$/.test(p))return p;
 return /^::(cue|-webkit-[-a-z]+)$/.test(p)?null:'';}
function computedStyle(el,pseudo){
 /* rules put in with insertRule are written back to their sheet in a
    microtask, so many come to one rewrite; a read wants them now */
 if(sheetsDirty.length)sheetsWrite();
 if(!csReady)csInstall();
 /* a CSSStyleDeclaration, as an element's own style is one, that reads
    this state and takes no writes. The methods are the prototype's and
    the names are listed when asked for (VitaSurf): made for every call,
    with every property's name turned to its dashed form by a regular
    expression, they were nine tenths of a call, and lazysizes asks for an
    element's visibility for each image near the view on every scroll
    check */
 var cs=new CSSStyleDeclaration(),ps=csPseudo(pseudo),c,i,k;
 cs._cs={el:el,ps:ps,gen:NaN,pb:!!ps&&/^::(before|after)$/.test(ps)};
 /* a name the element says inline that no getter answers yet gets one */
 if(el&&el.nodeType===1&&typeof el.getAttribute==='function'&&OWN_GET.call(el,'style')){
  c=styleOf(el).l;
  for(i=0;i<c.length;i++){k=dashToCamel(c[i][0]);
   if(!CS_GOT[k]&&!(k in CSSStyleDeclaration.prototype))csDefine(k);}}
 return cs;
}
/* The declaration answers each property when it is read (VitaSurf):
   the cascade's answer for that one name from NV.__vitaStyleMore, then
   what the element says inline, then the box layout used, then the
   default. Every call had built all of them, some 150 strings, and
   Amazon's script, which asks for one or two at a time, spent a fifth
   of itself there. What was found is kept while the document is as it
   was (domGen), so the declaration is live, as a browser's is. */
/* every name NV.__vitaStyleMore can give */
var CS_MORE={};
('alignContent alignItems alignSelf anchorName animationDelay animationDuration '+
 'animationIterationCount animationName animationPlayState appearance backfaceVisibility '+
 'transitionDelay transitionDuration transitionProperty transitionTimingFunction '+
 'backgroundBlendMode backgroundClip backgroundColor backgroundImage backgroundOrigin '+
 'backgroundPosition backgroundPositionX backgroundPositionY backgroundRepeat '+
 'borderBottomColor borderBottomLeftRadius borderBottomRightRadius borderBottomStyle '+
 'borderCollapse borderColor borderLeftColor borderLeftStyle borderRadius '+
 'borderRightColor borderRightStyle borderSpacing borderStyle borderTopColor '+
 'borderTopLeftRadius borderTopRightRadius borderTopStyle bottom boxSizing captionSide '+
 'caretColor clear color columnGap contain content contentVisibility cssFloat cursor '+
 'direction display emptyCells flexBasis flexDirection flexGrow flexShrink flexWrap '+
 'float fontFamily fontFeatureSettings fontSize fontSizeAdjust fontStyle fontVariant '+
 'fontVariantNumeric fontWeight gridAutoFlow height imageRendering initialLetter '+
 'justifyContent justifySelf left letterSpacing lineHeight listStyleType maxHeight '+
 'maxWidth minHeight minWidth objectFit objectPosition opacity order outlineColor '+
 'outlineOffset outlineStyle outlineWidth overflow overflowWrap overflowX overflowY '+
 'pointerEvents position positionAnchor positionArea right rowGap scrollbarWidth '+
 'shapeMargin shapeOutside strokeDashoffset strokeWidth fill stroke fillOpacity '+
 'strokeOpacity textAnchor dominantBaseline fillRule strokeLinecap strokeLinejoin strokeMiterlimit tabSize tableLayout textAlign '+
 'textDecoration textDecorationColor textDecorationLine textDecorationThickness '+
 'textEmphasisColor textEmphasisPosition textEmphasisStyle textIndent textOverflow '+
 'textTransform textUnderlineOffset top unicodeBidi verticalAlign visibility '+
 'transform aspectRatio gap justifyItems placeItems placeContent placeSelf '+
 'backgroundSize boxShadow filter backdropFilter clipPath listStylePosition '+
 'textDecorationStyle border outline columnCount textShadow '+
 'flex inset font transition animation '+
 'animationDirection animationFillMode animationTimingFunction '+
 'blockSize inlineSize minBlockSize maxBlockSize minInlineSize maxInlineSize '+
 'insetBlockStart insetBlockEnd insetInlineStart insetInlineEnd '+
 'marginBlockStart marginBlockEnd marginInlineStart marginInlineEnd '+
 'paddingBlockStart paddingBlockEnd paddingInlineStart paddingInlineEnd '+
 'webkitAppearance whiteSpace width wordBreak wordSpacing wordWrap writingMode zIndex '+
 'accentColor webkitTextFillColor backgroundAttachment touchAction mixBlendMode '+
 'breakAfter breakBefore breakInside zoom columnFill columnSpan columnWidth '+
 'columnRuleStyle columnRuleWidth columnRuleColor orphans widows webkitLineClamp clip '+
 'containerName containerType counterIncrement counterReset counterSet listStyleImage '+
 'maskImage maskSize maskPosition borderImageSource borderImageSlice borderImageWidth '+
 'borderImageOutset borderImageRepeat strokeDasharray positionTryFallbacks '+
 'transformOrigin gridTemplateColumns gridTemplateRows gridTemplateAreas '+
 'gridAutoColumns gridAutoRows gridColumnStart gridColumnEnd gridRowStart gridRowEnd '+
 'marginTop marginRight marginBottom marginLeft paddingTop paddingRight paddingBottom paddingLeft'
).split(' ').forEach(function(k){CS_MORE[k]=1;});
/* a border's widths are the box's, and the style's for what has none */
var CS_EDGE={};
['Top','Right','Bottom','Left'].forEach(function(e){CS_EDGE['border'+e+'Width']=CS_MORE['border'+e+'Width']=1;});
var CS_GOT={},CS_GOT_N=0;
function csState(cs){
 var s=cs._cs,g,m;
 if(sheetsDirty.length)sheetsWrite();
 g=domGen();m=GEN&&GEN.length>2?GEN[2]:0;
 if(s.gen!==g||s.moved!==m){s.gen=g;s.moved=m;s.v=Object.create(null);s.st=undefined;s.inl=undefined;
  s.full=undefined;s.more=true;s.names=undefined;
  /* nothing is said of an element that is not in the document, and code
     tests the value it gets back */
  s.off=s.ps===''||!!s.el&&NV.__vitaConnected(s.el,2)===false;}
 return s;}
function csMore(s,k){
 var el=s.el,m;
 if(!s.more||!CS_MORE[k])return undefined;
 if(s.full!==undefined)return s.full?s.full[k]:undefined;
 if(!el||el.nodeType!==1||typeof NV.__vitaStyleMore!=='function'){s.more=false;return undefined;}
 m=NV.__vitaStyleMore(el,s.ps,k);
 /* null: the element, or the pseudo element, has no style at all */
 if(m===null){s.more=false;return undefined;}
 return m;}
function csSt(s){
 var el=s.el;
 if(s.st===undefined)s.st=(el&&!s.ps&&el.nodeType===1&&typeof NV.__vitaStyle==='function')?NV.__vitaStyle(el)||null:null;
 return s.st;}
function csInline(s){
 var el=s.el,l,i,o;
 if(s.inl===undefined){
  o=null;
  if(el&&!s.ps&&el.nodeType===1&&typeof el.getAttribute==='function'&&OWN_GET.call(el,'style')){
   l=styleOf(el).l;o=Object.create(null);
   for(i=0;i<l.length;i++)o[dashToCamel(l[i][0])]=l[i][1];}
  s.inl=o;}
 return s.inl;}
var CS_BOX={margin:[7,''],padding:[11,''],border:[15,'Width']};
var CS_SIDES=['Top','Right','Bottom','Left'];
/* what NV.__vitaStyle says of k: the font size, display, visibility,
   colours, and the margins, padding and border widths layout used */
function csFromSt(st,k){
 var m,g,i,v;
 switch(k){
 case 'fontSize':return st[0]+'px';
 case 'display':return CS_DISPLAY[st[1]]||undefined;
 case 'visibility':return CS_VIS[st[2]]||undefined;
 case 'color':return cssColour(st[3],st[5])||undefined;
 case 'backgroundColor':return cssColour(st[4],st[6])||undefined;}
 if(st.length<=18)return undefined;
 m=/^(margin|padding|border)(Top|Right|Bottom|Left)?(Width)?$/.exec(k);
 if(!m||(m[1]==='border')!==(m[3]==='Width'))return undefined;
 g=CS_BOX[m[1]];
 if(m[2])return st[g[0]+CS_SIDES.indexOf(m[2])]+'px';
 v=[];for(i=0;i<4;i++)v.push(st[g[0]+i]+'px');
 return v[0]===v[1]&&v[0]===v[2]&&v[0]===v[3]?v[0]:
  v[1]===v[3]?(v[0]===v[2]?v[0]+' '+v[1]:v[0]+' '+v[1]+' '+v[2]):v.join(' ');}
/* A positioned element's offsets are the used ones (VitaSurf), as CSSOM
   resolves them: absolute and fixed from the laid-out box against its
   containing block's padding box, relative and sticky the other side
   negated when one is auto, 0px when both are. The cascade's auto, and
   a calc() it could not write, had been given back as they were. */
var CS_OFFSET={top:'bottom',bottom:'top',left:'right',right:'left'};
var CS_SUM=/^(?:calc\()?(-?[\d.]+)%(?: ([-+]) ([\d.]+)px\))?$/;
/* a percentage, and a length with it, of a size */
function csShare(v,of){
 var m=CS_SUM.exec(v);
 return m?Math.round((of*m[1]/100+(m[3]?(m[2]==='-'?-m[3]:+m[3]):0))*1000)/1000+'px':v;}
/* one of the block a box in the flow is in */
function csOfBlock(el,k,v){
 var p=el,c,z;
 if(!CS_SUM.test(v))return v;
 do p=p.parentElement;while(p&&/^(inline|contents)$/.test(csGet(computedStyle(p),'display')));
 if(!p)return v;
 c=computedStyle(p);
 z=k==='left'||k==='right'?p.clientWidth-parseFloat(csGet(c,'paddingLeft'))-parseFloat(csGet(c,'paddingRight')):
  p.clientHeight-parseFloat(csGet(c,'paddingTop'))-parseFloat(csGet(c,'paddingBottom'));
 return csShare(v,z);}
function csOffset(cs,s,k){
 var el=s.el,pos,a,o,r,cb,cr,x0,y0,w,h,m,v,over;
 if(s.pb||!el||el.nodeType!==1)return undefined;
 pos=csGet(cs,'position');
 if(pos==='relative'||pos==='sticky'){
  a=csMore(s,k);o=csMore(s,CS_OFFSET[k]);
  if(a!=='auto')return csOfBlock(el,k,a);
  if(pos==='sticky')return 'auto';
  if(o==='auto')return '0px';
  o=csOfBlock(el,k,o);
  return /^-?[\d.]+px$/.test(o)?(-parseFloat(o)||0)+'px':undefined;}
 if((pos!=='absolute'&&pos!=='fixed')||csGet(cs,'display')==='none'||!el.isConnected)return undefined;
 /* one that is set is what it was set to, of its containing block, as in
    Chrome, whatever an over-constrained box made of it (VitaSurf) */
 o=csMore(s,k);
 if(o&&o!=='auto'){if(o.indexOf('%')<0)return o;over=o;}
 r=el.getBoundingClientRect();
 m=function(n){return parseFloat(csGet(cs,'margin'+n))||0;};
 cb=pos==='fixed'?null:el.offsetParent;
 if(cb&&cb===D.body&&computedStyle(cb).position==='static')cb=null;
 if(cb){cr=cb.getBoundingClientRect();x0=cr.left+cb.clientLeft;y0=cr.top+cb.clientTop;w=cb.clientWidth;h=cb.clientHeight;}
 else{x0=pos==='fixed'?0:-(W.scrollX||0);y0=pos==='fixed'?0:-(W.scrollY||0);
  w=viewport();h=w[3];w=w[2];}
 if(over)return csShare(over,k==='left'||k==='right'?w:h);
 switch(k){
 case 'left':v=r.left-m('Left')-x0;break;
 case 'top':v=r.top-m('Top')-y0;break;
 case 'right':v=w-(r.left-m('Left')-x0)-(m('Left')+r.width+m('Right'));break;
 default:v=h-(r.top-m('Top')-y0)-(m('Top')+r.height+m('Bottom'));}
 return (Math.round(v*1000)/1000)+'px';}
/* Properties nothing computes (VitaSurf): what won the cascade, kept as text
   by libcss (select/kept.h) and given by __vitaStyleMore, or the initial
   value here; a trailing * is one that is inherited. */
var CS_KEPT={};
('scrollSnapType:none scrollSnapAlign:none scrollSnapStop:normal scrollBehavior:auto '+
 'scrollMarginTop:0px scrollMarginRight:0px scrollMarginBottom:0px scrollMarginLeft:0px '+
 'scrollPaddingTop:auto scrollPaddingRight:auto scrollPaddingBottom:auto scrollPaddingLeft:auto '+
 'overscrollBehaviorX:auto overscrollBehaviorY:auto willChange:auto isolation:auto '+
 'userSelect:auto webkitUserDrag:auto resize:none colorScheme:normal* hyphens:manual* '+
 'textWrapStyle:auto* textAlignLast:auto* textRendering:auto* textUnderlinePosition:auto* '+
 'textSizeAdjust:auto* textDecorationSkipInk:auto* textOrientation:mixed* lineBreak:auto* '+
 'fontKerning:auto* fontStretch:100%* fontOpticalSizing:auto* fontVariationSettings:normal* '+
 'fontVariantLigatures:normal* forcedColorAdjust:auto* printColorAdjust:economy* '+
 'scrollbarColor:auto* scrollbarGutter:auto perspective:none transformStyle:flat '+
 'animationTimeline:auto transitionBehavior:normal '+
 'boxDecorationBreak:slice maskRepeat:repeat maskMode:match-source maskComposite:add maskOrigin:border-box maskClip:border-box '+
 'shapeImageThreshold:0 shapeRendering:auto* containIntrinsicWidth:none '+
 'containIntrinsicHeight:none overflowClipMargin:0px fieldSizing:content-fixed '+
 'viewTransitionName:none viewTransitionClass:none webkitFontSmoothing:auto* '+
 'webkitTextStrokeWidth:0px* webkitTextStrokeColor:currentcolor* translate:none rotate:none scale:none quotes:auto* '+
 'webkitBoxOrient:horizontal webkitBoxAlign:stretch webkitBoxPack:start '+
 'webkitBoxDirection:normal webkitBoxFlex:0 webkitBoxOrdinalGroup:1'
).split(' ').forEach(function(e){
 var i=e.indexOf(':'),v=e.slice(i+1),h=v.charAt(v.length-1)==='*';
 CS_KEPT[e.slice(0,i)]=[h?v.slice(0,-1):v,h];});
CS_KEPT.fieldSizing[0]='fixed';
CS_KEPT.fontSynthesis=['weight style small-caps',true];
CS_KEPT.positionVisibility=['anchors-visible',false];
CS_KEPT.webkitTapHighlightColor=['rgba(0, 0, 0, 0.18)',true];
var CS_STRETCH={'ultra-condensed':'50%','extra-condensed':'62.5%',condensed:'75%',
 'semi-condensed':'87.5%',normal:'100%','semi-expanded':'112.5%',expanded:'125%',
 'extra-expanded':'150%','ultra-expanded':'200%'};
/* lengths in a value to pixels, by the element's font and the viewport */
var CS_IN_PX={px:1,cm:96/2.54,mm:9.6/2.54,q:2.4/2.54,'in':96,pt:4/3,pc:16};
function csPx(cs,v){
 if(!/\d(?!px)[a-z]/i.test(v)||v.indexOf('(')>=0&&!/^[a-z-]+\(/i.test(v))return v;
 return v.replace(/(^|[\s,(])([-+]?(?:\d*\.)?\d+)(cm|mm|q|in|pt|pc|em|rem|vw|vh|vmin|vmax|svh|lvh|dvh|svw|lvw|dvw)\b/gi,
  function(m,b,n,u){
   var f,w;u=u.toLowerCase();
   if(CS_IN_PX[u]!==undefined)f=CS_IN_PX[u];
   else if(u==='em')f=parseFloat(csGet(cs,'fontSize'))||16;
   else if(u==='rem')f=parseFloat(csGet(computedStyle(D.documentElement),'fontSize'))||16;
   else{w=viewport();
    f=(u==='vmin'?Math.min(w[2],w[3]):u==='vmax'?Math.max(w[2],w[3]):u.slice(-1)==='w'?w[2]:w[3])/100;}
   return b+Math.round(n*f*1e4)/1e4+'px';});}
function csKept(cs,s,k){
 var v=csKeptOne(cs,s,k),l,n;
 /* a mask's lists have one for each of its images */
 if(k==='webkitTextStrokeColor'&&v.toLowerCase()==='currentcolor')return csGet(cs,'color');
 if(k.slice(0,4)!=='mask')return v;
 n=csList(csGet(cs,'maskImage')).length;l=csList(v);
 if(l.length===n)return v;
 for(v=[];v.length<n;)v.push(l[v.length%l.length]);
 return v.join(', ');}
function csKeptOne(cs,s,k){
 var e=CS_KEPT[k],v=s.more&&s.full===undefined?NV.__vitaStyleMore(s.el,s.ps,k):s.full?s.full[k]:undefined,
  p,w,c;
 if(v===null)v=undefined;
 w=typeof v==='string'?v.toLowerCase():'';
 if(v===undefined?e[1]:w==='inherit'||((w==='unset'||w==='revert'||w==='revert-layer')&&e[1])){
  p=s.pb||s.ps?s.el:s.el.parentNode;
  if(p&&p.nodeType===11)p=shadowHost(p);
  return p&&p.nodeType===1?csGet(computedStyle(p),k):e[0];}
 if(v===undefined||w==='initial'||w==='unset'||w==='revert'||w==='revert-layer')return e[0];
 if(k==='fontStretch')return CS_STRETCH[w]||v;
 if(k==='webkitTapHighlightColor'||k==='scrollbarColor'||k==='webkitTextStrokeColor'&&w!=='currentcolor')
  return v.split(/ (?![^(]*\))/).map(function(x){
   c=NV.__vitaCssColour(x,true);
   return x.toLowerCase()==='transparent'?'rgba(0, 0, 0, 0)':c<0?x:cssColour(c%16777216,Math.floor(c/16777216));}).join(' ');
 if(k==='rotate')return v.replace(/(-?[\d.]+)(turn|rad|grad)\b/g,function(m,n,u){
  return Math.round(n*(u==='turn'?360:u==='grad'?0.9:180/Math.PI)*1e4)/1e4+'deg';});
 if(k==='scale')return v.split(' ').map(function(x){
  return x.slice(-1)==='%'?String(parseFloat(x)/100):String(parseFloat(x));}).filter(function(x,i,a){
   return i!==1||a.length>2||x!==a[0];}).join(' ');
 if(k==='quotes')return v;
 if(k==='textRendering'||k==='shapeRendering')return w;
 if(v==='0'&&/^scroll|^translate|^webkitTextStroke|^overflowClip/.test(k))return '0px';
 if(!/^(scroll(Margin|Padding)|translate$|perspective$|contain|overflowClip|webkitTextStroke)/.test(k))return v;
 if(!/(?:calc|min|max|clamp)\(/i.test(v))return csPx(cs,v);
 return csTyped(cs,v,'<length-percentage>+');}
/* names for a property that has another (VitaSurf): the old -webkit- ones,
   by the property they mean, and a page break by the break it is */
var CS_ALIAS={gridGap:'gap',gridRowGap:'rowGap',gridColumnGap:'columnGap',
 webkitMarginStart:'marginInlineStart',webkitMarginEnd:'marginInlineEnd',
 webkitMarginBefore:'marginBlockStart',webkitMarginAfter:'marginBlockEnd',
 webkitPaddingStart:'paddingInlineStart',webkitPaddingEnd:'paddingInlineEnd',
 webkitPaddingBefore:'paddingBlockStart',webkitPaddingAfter:'paddingBlockEnd',
 webkitLogicalWidth:'inlineSize',webkitLogicalHeight:'blockSize',
 webkitMinLogicalWidth:'minInlineSize',webkitMinLogicalHeight:'minBlockSize',
 webkitMaxLogicalWidth:'maxInlineSize',webkitMaxLogicalHeight:'maxBlockSize'};
('alignContent alignItems alignSelf animation animationDelay animationDirection '+
 'animationDuration animationFillMode animationIterationCount animationName '+
 'animationPlayState animationTimingFunction appearance backfaceVisibility backgroundClip '+
 'backgroundOrigin backgroundSize borderBottomLeftRadius borderBottomRightRadius '+
 'borderImage borderRadius borderTopLeftRadius borderTopRightRadius boxDecorationBreak '+
 'boxShadow boxSizing clipPath columnCount columnGap columnRule columnRuleColor '+
 'columnRuleStyle columnRuleWidth columnSpan columnWidth columns filter flex flexBasis '+
 'flexDirection flexFlow flexGrow flexShrink flexWrap fontFeatureSettings justifyContent '+
 'lineBreak mask maskClip maskComposite maskImage maskOrigin maskPosition maskRepeat maskSize opacity order '+
 'perspective perspectiveOrigin printColorAdjust shapeImageThreshold shapeMargin '+
 'shapeOutside textEmphasis textEmphasisColor textEmphasisPosition textEmphasisStyle '+
 'textOrientation textSizeAdjust transform transformOrigin transformStyle transition '+
 'transitionDelay transitionDuration transitionProperty transitionTimingFunction '+
 'userSelect writingMode').split(' ').forEach(function(k){
  CS_ALIAS['webkit'+k.charAt(0).toUpperCase()+k.slice(1)]=k;});
/* shorthands getComputedStyle reports, assembled from the longhands the
   cascade gives (VitaSurf) */
var CS_SHORTHAND={margin:1,padding:1,borderWidth:1,flex:1,inset:1,font:1,transition:1,animation:1,transitionShort:1,
 borderTop:1,borderRight:1,borderBottom:1,borderLeft:1,columnRule:1,columns:1,flexFlow:1,
 listStyle:1,background:1,gridArea:1,gridRow:1,gridColumn:1,gridTemplate:1,grid:1,
 insetBlock:1,insetInline:1,marginBlock:1,marginInline:1,paddingBlock:1,paddingInline:1,
 mask:1,borderImage:1,textEmphasis:1,scrollMargin:1,scrollPadding:1,overscrollBehavior:1,
 container:1,textWrap:1,textWrapMode:1,whiteSpaceCollapse:1,fontVariantCaps:1,
 containIntrinsicSize:1,webkitTextStroke:1,perspectiveOrigin:1,
 scrollMarginBlock:1,scrollMarginInline:1,scrollPaddingBlock:1,scrollPaddingInline:1,
 positionTry:1,pageBreakAfter:1,pageBreakBefore:1,pageBreakInside:1};
delete CS_SHORTHAND.transitionShort;
/* two values, or one when they are the same */
function csTwo(a,b){return a===b?a:a+' '+b;}
/* a border's or a rule's width, style and colour as they are written */
function csLine(cs,p){
 var w=csGet(cs,p+'Width'),t=csGet(cs,p+'Style'),c=csGet(cs,p+'Color');
 return t==='none'||t===undefined?(p==='columnRule'?w+' '+c:w+' none '+c):w+' '+t+' '+c;}
/* grid-row and the rest: an end that is auto goes unsaid */
function csLines(a){
 while(a.length>1&&(a[a.length-1]==='auto'||(a[a.length-1]===a[a.length>2?a.length-3:0]&&
   !/^(\d|-|span)/.test(a[a.length-1]))))a.pop();
 return a.join(' / ');}
/* the parts of a list, by the commas in no bracket or quote */
function csList(t){
 var out=[],d=0,q='',from=0,i,c;
 for(i=0;i<t.length;i++){c=t.charAt(i);
  if(q){if(c===q)q='';}
  else if(c==='"'||c==="'")q=c;
  else if(c==='(')d++;
  else if(c===')')d--;
  else if(c===','&&!d){out.push(t.slice(from,i).trim());from=i+1;}}
 out.push(t.slice(from).trim());return out;}
function csShort2(cs,k,g){
 var a,b,m=/^(border)(Top|Right|Bottom|Left)$/.exec(k);
 if(m)return csLine(cs,k);
 switch(k){
 case 'columnRule':return csLine(cs,k);
 case 'columns':a=g('columnWidth');b=g('columnCount');
  return a==='auto'?b:b==='auto'?a:a+' '+b;
 case 'flexFlow':return g('flexDirection')+' '+g('flexWrap');
 case 'listStyle':return g('listStylePosition')+' '+g('listStyleImage')+' '+g('listStyleType');
 case 'background':
  /* a layer at a time, the colour with the last (VitaSurf) */
  a=['Image','Repeat','Attachment','Position','Size','Origin','Clip'].map(function(n){
   return csList(g('background'+n));});
  return a[0].map(function(v,i){
   var q=a.map(function(l){return l[i%l.length];});
   return (i===a[0].length-1?g('backgroundColor')+' ':'')+q[0]+' '+q[1]+' '+q[2]+' '+q[3]+' / '+
    q.slice(4).join(' ');}).join(', ');
 case 'gridRow':return csLines([g('gridRowStart'),g('gridRowEnd')]);
 case 'gridColumn':return csLines([g('gridColumnStart'),g('gridColumnEnd')]);
 case 'gridArea':return csLines([g('gridRowStart'),g('gridColumnStart'),g('gridRowEnd'),g('gridColumnEnd')]);
 case 'gridTemplate':case 'grid':
  a=g('gridTemplateRows')+' / '+g('gridTemplateColumns');
  if(k==='gridTemplate')return a==='none / none'&&g('gridTemplateAreas')==='none'?'none':a+
   (g('gridTemplateAreas')==='none'?'':' / '+g('gridTemplateAreas'));
  return a+' / '+g('gridTemplateAreas')+' / '+g('gridAutoFlow')+' / '+g('gridAutoRows')+' / '+g('gridAutoColumns');
 case 'mask':
  /* a layer at a time, each part only where it says something */
  a=['Image','Position','Size','Repeat','Origin','Clip','Composite','Mode'].map(function(n){
   return csList(g('mask'+n));});
  return a[0].map(function(v,i){
   var q=a.map(function(l){return l[i%l.length];}),o=[];
   if(v!=='none')o.push(v);
   if(q[1]!=='0% 0%'||q[2]!=='auto')o.push(q[1]+(q[2]==='auto'?'':' / '+q[2]));
   if(q[3]!=='repeat')o.push(q[3]);
   if(q[4]!==q[5]&&!(q[4]==='border-box'&&q[5]==='no-clip'))o.push(q[4]+' '+q[5]);
   else if(q[5]!=='border-box')o.push(q[5]);
   if(q[6]!=='add')o.push(q[6]);
   if(q[7]!=='match-source')o.push(q[7]);
   return o.join(' ')||'none';}).join(', ');
 case 'borderImage':
  if(g('borderImageSource')==='none')return 'none';
  return g('borderImageSource')+' '+g('borderImageSlice')+' / '+g('borderImageWidth')+' / '+
   g('borderImageOutset')+' '+g('borderImageRepeat');
 case 'textEmphasis':return g('textEmphasisStyle')+' '+g('textEmphasisColor');
 case 'scrollMargin':case 'scrollPadding':
  return csCollapse4(g(k+'Top'),g(k+'Right'),g(k+'Bottom'),g(k+'Left'));
 case 'overscrollBehavior':return csTwo(g('overscrollBehaviorX'),g('overscrollBehaviorY'));
 case 'container':a=g('containerName');b=g('containerType');return b==='normal'?a:a+' / '+b;
 case 'textWrapMode':return /^(nowrap|pre)$/.test(g('whiteSpace'))?'nowrap':'wrap';
 case 'textWrap':a=g('textWrapStyle');b=csShort2(cs,'textWrapMode',g);
  return a==='auto'?b:b==='wrap'?a:b+' '+a;
 case 'whiteSpaceCollapse':a=g('whiteSpace');
  return a==='pre'||a==='pre-wrap'?'preserve':a==='pre-line'?'preserve-breaks':
   a==='break-spaces'?a:'collapse';
 case 'fontVariantCaps':a=g('fontVariant');return a==='small-caps'?a:'normal';
 case 'containIntrinsicSize':return csTwo(g('containIntrinsicWidth'),g('containIntrinsicHeight'));
 case 'webkitTextStroke':return g('webkitTextStrokeWidth')+' '+g('webkitTextStrokeColor');
 case 'perspectiveOrigin':
  a=cs._cs.el&&typeof NV.__vitaBox==='function'?NV.__vitaBox(cs._cs.el):null;
  return a?a[2]/2+'px '+a[3]/2+'px':'50% 50%';
 case 'positionTry':return g('positionTryFallbacks');
 case 'pageBreakAfter':case 'pageBreakBefore':case 'pageBreakInside':
  a=g('break'+k.slice(9));
  return a==='avoid-page'||a==='avoid'?'avoid':a==='page'?'always':/^(left|right)$/.test(a)?a:'auto';
 case 'insetBlock':case 'insetInline':case 'marginBlock':case 'marginInline':
 case 'paddingBlock':case 'paddingInline':
 case 'scrollMarginBlock':case 'scrollMarginInline':case 'scrollPaddingBlock':case 'scrollPaddingInline':
  return csTwo(g(k+'Start'),g(k+'End'));}
 return undefined;}
function csCollapse4(t,r,b,l){
 if(t===r&&t===b&&t===l)return t;
 if(t===b&&r===l)return t+' '+r;
 if(r===l)return t+' '+r+' '+b;
 return t+' '+r+' '+b+' '+l;}
function csShorthand(cs,k){
 var g=function(n){return csGet(cs,n);},s,st,v,w,sz,lh,fam;
 if(k==='margin'||k==='padding')return (s=g(k+'Top'))===undefined?s:
  csCollapse4(s,g(k+'Right'),g(k+'Bottom'),g(k+'Left'));
 if(k==='borderWidth')return (s=g('borderTopWidth'))===undefined?s:
  csCollapse4(s,g('borderRightWidth'),g('borderBottomWidth'),g('borderLeftWidth'));
 if(k==='flex')return g('flexGrow')+' '+g('flexShrink')+' '+g('flexBasis');
 if(k==='inset')return csCollapse4(g('top'),g('right'),g('bottom'),g('left'));
 if(k==='font'){
  st=g('fontStyle');v=g('fontVariant');w=g('fontWeight');sz=g('fontSize');
  lh=g('lineHeight');fam=g('fontFamily');
  if(!sz||!fam)return undefined;
  s='';
  if(st&&st!=='normal')s+=st+' ';
  if(v&&v!=='normal')s+=v+' ';
  if(w&&w!=='400'&&w!=='normal')s+=w+' ';
  s+=sz;
  if(lh&&lh!=='normal')s+=' / '+lh;
  return s+' '+fam;}
 if(k==='transition'){
  var props=(g('transitionProperty')||'all').split(', '),
   durs=(g('transitionDuration')||'0s').split(', '),
   tims=(g('transitionTimingFunction')||'ease').split(/, (?![^(]*\))/),
   dels=(g('transitionDelay')||'0s').split(', '),out=[],i;
  for(i=0;i<props.length;i++){
   var e=props[i],d=durs[i%durs.length],tf=tims[i%tims.length],dl=dels[i%dels.length];
   if(d!=='0s'||(dl&&dl!=='0s'))e+=' '+d;
   if(tf&&tf!=='ease')e+=' '+tf;
   if(dl&&dl!=='0s')e+=' '+dl;
   /* the name all goes unsaid before a time */
   if(e.slice(0,4)==='all ')e=e.slice(4);
   out.push(e);}
  return out.join(', ');}
 if(k==='animation'){
  /* duration timing delay iteration-count direction fill-mode play-state
     name, each omitted at its default */
  var nms=(g('animationName')||'none').split(', '),
   lists=[['Duration','0s'],['TimingFunction','ease'],['Delay','0s'],['IterationCount','1'],
    ['Direction','normal'],['FillMode','none'],['PlayState','running']].map(function(x){
    /* a curve's own commas are not the list's */
    return [(g('animation'+x[0])||x[1]).split(/, (?![^(]*\))/),x[1]];});
  return nms.map(function(nm,i){
   var a=[];
   lists.forEach(function(l,j){
    var v=l[0][i%l[0].length];
    if(v!==l[1]||(j===0&&lists[2][0][i%lists[2][0].length]!=='0s'))a.push(v);});
   if(nm!=='none'||!a.length)a.push(nm);
   return a.join(' ');}).join(', ');}
 return csShort2(cs,k,g);}
/* CSS logical properties, resolved to their physical counterpart by the
   element's writing-mode and direction (VitaSurf): block-size and
   inline-size, their min/max, and the inset, margin and padding block/inline
   starts and ends. */
var CS_LOGICAL={blockSize:1,inlineSize:1,minBlockSize:1,maxBlockSize:1,
 minInlineSize:1,maxInlineSize:1,insetBlockStart:1,insetBlockEnd:1,
 insetInlineStart:1,insetInlineEnd:1,marginBlockStart:1,marginBlockEnd:1,
 marginInlineStart:1,marginInlineEnd:1,paddingBlockStart:1,paddingBlockEnd:1,
 paddingInlineStart:1,paddingInlineEnd:1,borderStartStartRadius:1,
 borderStartEndRadius:1,borderEndStartRadius:1,borderEndEndRadius:1,
 overflowBlock:1,overflowInline:1,overscrollBehaviorBlock:1,overscrollBehaviorInline:1};
['Block','Inline'].forEach(function(x){
 CS_LOGICAL['border'+x]=1;
 ['','Start','End'].forEach(function(y){
  if(y){CS_LOGICAL['scrollMargin'+x+y]=1;CS_LOGICAL['scrollPadding'+x+y]=1;
   CS_LOGICAL['border'+x+y]=1;}
  ['Width','Style','Color'].forEach(function(z){CS_LOGICAL['border'+x+y+z]=1;});});});
function csLogical(cs,k){
 var wm=csGet(cs,'writingMode')||'horizontal-tb',
  dir=csGet(cs,'direction')||'ltr',horiz=wm==='horizontal-tb',
  bs,be,is,ie,bsz,isz;
 if(horiz){bs='Top';be='Bottom';bsz='Height';isz='Width';
  is=dir==='rtl'?'Right':'Left';ie=dir==='rtl'?'Left':'Right';}
 else{bsz='Width';isz='Height';
  if(wm==='vertical-rl'){bs='Right';be='Left';}else{bs='Left';be='Right';}
  is=dir==='rtl'?'Bottom':'Top';ie=dir==='rtl'?'Top':'Bottom';}
 switch(k){
 case 'blockSize':return csGet(cs,bsz.toLowerCase());
 case 'inlineSize':return csGet(cs,isz.toLowerCase());
 case 'minBlockSize':return csGet(cs,'min'+bsz);
 case 'maxBlockSize':return csGet(cs,'max'+bsz);
 case 'minInlineSize':return csGet(cs,'min'+isz);
 case 'maxInlineSize':return csGet(cs,'max'+isz);
 case 'insetBlockStart':return csGet(cs,bs.toLowerCase());
 case 'insetBlockEnd':return csGet(cs,be.toLowerCase());
 case 'insetInlineStart':return csGet(cs,is.toLowerCase());
 case 'insetInlineEnd':return csGet(cs,ie.toLowerCase());
 case 'marginBlockStart':return csGet(cs,'margin'+bs);
 case 'marginBlockEnd':return csGet(cs,'margin'+be);
 case 'marginInlineStart':return csGet(cs,'margin'+is);
 case 'marginInlineEnd':return csGet(cs,'margin'+ie);
 case 'paddingBlockStart':return csGet(cs,'padding'+bs);
 case 'paddingBlockEnd':return csGet(cs,'padding'+be);
 case 'paddingInlineStart':return csGet(cs,'padding'+is);
 case 'paddingInlineEnd':return csGet(cs,'padding'+ie);
 case 'overflowBlock':return csGet(cs,horiz?'overflowY':'overflowX');
 case 'overflowInline':return csGet(cs,horiz?'overflowX':'overflowY');
 case 'overscrollBehaviorBlock':return csGet(cs,horiz?'overscrollBehaviorY':'overscrollBehaviorX');
 case 'overscrollBehaviorInline':return csGet(cs,horiz?'overscrollBehaviorX':'overscrollBehaviorY');
 case 'borderStartStartRadius':return csGet(cs,csCorner(bs,is));
 case 'borderStartEndRadius':return csGet(cs,csCorner(bs,ie));
 case 'borderEndStartRadius':return csGet(cs,csCorner(be,is));
 case 'borderEndEndRadius':return csGet(cs,csCorner(be,ie));}
 var m=/^(border|scrollMargin|scrollPadding)(Block|Inline)(Start|End)?(Width|Style|Color)?$/.exec(k),a,b;
 if(!m)return undefined;
 a=m[2]==='Block'?bs:is;b=m[2]==='Block'?be:ie;
 if(m[3])return csGet(cs,m[1]+(m[3]==='Start'?a:b)+(m[4]||''));
 if(m[4])return csTwo(csGet(cs,'border'+a+m[4]),csGet(cs,'border'+b+m[4]));
 return csGet(cs,'border'+a);}
function csCorner(a,b){
 return 'border'+(a==='Top'||a==='Bottom'?a+b:b+a)+'Radius';}
/* a used value waits for the layout to be as the document is */
var CS_USED={transformOrigin:1,gridTemplateColumns:1,gridTemplateRows:1};
function csCompute(cs,s,k){
 var v,st,inl,el=s.el;
 if((k==='transform'||k==='transformOrigin')&&el&&!s.ps&&NV.__vitaSvgStyle&&
    el.namespaceURI==='http://www.w3.org/2000/svg'&&(v=NV.__vitaSvgStyle(el,k))!==undefined)return v;
 if(CS_USED[k]&&el&&el.nodeType===1&&!s.ps)NV.__vitaBox(el);
 if(CS_ALIAS[k])return csGet(cs,CS_ALIAS[k]);
 if(k.charAt(0)==='W')return csGet(cs,'w'+k.slice(1));
 if(CS_KEPT[k]&&el&&el.nodeType===1)return csKept(cs,s,k);
 if(CS_OFFSET[k]&&(v=csOffset(cs,s,k))!==undefined)return v;
 if(CS_EDGE[k]&&(st=csSt(s))&&(v=csFromSt(st,k))!==undefined)return v;
 v=csMore(s,k);
 /* normal is none for a ::before or ::after, which it makes no box of */
 if(v==='normal'&&k==='content'&&/^::?(before|after)$/.test(s.ps||''))return 'none';
 if(typeof v==='string')return v;
 if(CS_SHORTHAND[k]&&(v=csShorthand(cs,k))!==undefined)return v;
 if(CS_LOGICAL[k]&&(v=csLogical(cs,k))!==undefined)return v;
 /* a ::before or ::after that is not there still answers, with no content */
 if(k==='content'&&s.pb)return 'none';
 st=csSt(s);
 /* Whatever the element says inline wins over the defaults, for the
    properties nothing else here can answer: a declaration the page
    wrote on the element itself is the one value that is certain, and
    code that sets a style and reads it back through getComputedStyle
    used to get the default instead of what it had just written.
    Properties libcss did answer are left alone -- the cascade has
    already taken the inline declaration into account, and it reports a
    resolved value where the attribute is whatever the author typed.
    The used size is layout's, which csSize asks for. */
 if(k!=='width'&&k!=='height'&&!(st&&(RESOLVED[k]||(st.length>18&&BOX_RESOLVED.test(k))))){
  inl=csInline(s);
  if(inl&&inl[k]!==undefined)return inl[k];}
 if(st&&(v=csFromSt(st,k))!==undefined)return v;
 if(k==='display'&&el&&!s.ps&&el.nodeType===1&&UA_DISPLAY[el.tagName])return UA_DISPLAY[el.tagName];
 if(Object.prototype.hasOwnProperty.call(CS_DEFAULTS,k))return CS_DEFAULTS[k];
 /* width and height are the used sizes layout gives, asked for only
    when read: a read lays the page out first when it has changed, as
    a browser's does. A length the element has with no box to measure
    is the cascade's, and answered above. */
 if(k==='width')return csSize(cs,4);
 if(k==='height')return csSize(cs,5);
 return undefined;}
function csGet(cs,k){
 var s=csState(cs),v;
 if(s.off)return '';
 v=s.v[k];
 if(v===undefined){v=csCompute(cs,s,k);s.v[k]=v===undefined?null:v;}
 return v===null?undefined:v;}
/* what a member of a computed declaration reads, by the property's name */
var CS_KEY=Object.create(null);
function csRead(st,n){
 var k=CS_KEY[n];
 if(k===undefined)k=CS_KEY[n]=n==='float'?'cssFloat':csCamel(n);
 return csGet(st,k);}
function csRefuse(n){
 throw new DOMException("Failed to set a named property '"+n+"' on 'CSSStyleDeclaration': "+
  "These styles are computed, and therefore the '"+n+"' property is read-only.",
  'NoModificationAllowedError');}
/* the members of every declaration, an element's own and a computed one */
function declRead(n){
 if(this._e||!this._cs)return styleGet(this,n);
 return csRead(this,n);}
function declWrite(n,v){
 if(!this._e&&this._cs)csRefuse(n);
 styleSet(this,n,v,'');}
/* a member for a name met that has none */
function csDefine(k){
 var n=k.replace(/[A-Z]/g,function(m){return '-'+m.toLowerCase();}),keys=[k],args,flags=[5],p=CSSStyleDeclaration.prototype;
 if(/^(webkit|moz|ms)-/.test(n))n='-'+n;
 CS_GOT[k]=1;CS_GOT_N++;
 if(n!==k&&!Object.prototype.hasOwnProperty.call(p,n)){keys.push(n);flags.push(1);}
 args=keys.map(function(){return n;});
 CS_KEY[n]=k;
 NV.__vitaAccessors(p,keys,args,declRead,declWrite,flags);}
/* every name the declaration answers, for its length and item(): one
   call for all the cascade has, kept for the names read after */
function csNames(cs){
 var s=csState(cs),names,seen,k,inl,add;
 if(s.names)return s.names;
 names=[];
 if(!s.off){
  seen=Object.create(null);
  add=function(k){if(seen[k])return;seen[k]=1;if(typeof csGet(cs,k)==='string')
   names.push(k==='cssFloat'?'float':k.replace(/[A-Z]/g,function(m){return '-'+m.toLowerCase();}));};
  if(s.full===undefined){
   s.full=s.more&&s.el&&s.el.nodeType===1&&typeof NV.__vitaStyleMore==='function'?
    NV.__vitaStyleMore(s.el,s.ps)||null:null;
   if(s.full===null)s.more=false;}
  if(s.full)for(k in s.full)if(HAS.call(s.full,k)){
   /* a name the list above does not have: answer it from now on */
   if(!CS_GOT[k]&&!(k in CSSStyleDeclaration.prototype)){csDefine(k);NV.__vitaGap&&NV.__vitaGap('computed style '+k);}
   if(!CS_MORE[k])CS_MORE[k]=1;}
  for(k in CS_DEFAULTS)if(HAS.call(CS_DEFAULTS,k))add(k);
  if(s.full)for(k in s.full)if(HAS.call(s.full,k))add(k);
  inl=csInline(s);if(inl)for(k in inl)if(HAS.call(inl,k))add(k);
  if(s.pb)add('content');
  add('width');add('height');
  names.sort();}
 return s.names=names;}
var CS_REPLACED=/^(IMG|CANVAS|VIDEO|AUDIO|IFRAME|EMBED|OBJECT|SVG|INPUT|SELECT|TEXTAREA|BUTTON|METER|PROGRESS)$/i;
function csSize(cs,i){
 var el=cs._cs.el,b;
 if(!el||cs._cs.ps||el.nodeType!==1||typeof NV.__vitaBox!=='function')return 'auto';
 /* an inline has none, where a script asks for its offsetWidth instead */
 if(csGet(cs,'display')==='inline'&&!CS_REPLACED.test(el.tagName))return 'auto';
 b=NV.__vitaBox(el);
 if(!b)return 'auto';
 /* the content box, or the border box where that is what is sized: it had
    been the padding box, and jQuery's width() an element's and its padding */
 if(csGet(cs,'boxSizing')==='border-box')return b[i-2]+'px';
 return Math.max(0,b[i]-(parseFloat(csGet(cs,i===4?'paddingLeft':'paddingTop'))|0)-
  (parseFloat(csGet(cs,i===4?'paddingRight':'paddingBottom'))|0))+'px';}
function cssProps(){
 if(!NV.__vitaCssProps)NV.__vitaRunUnit('cssprops','a registered custom property');
 return NV.__vitaCssProps;}
/* a value of a syntax as it computes (cssprops.js) */
function csTyped(cs,v,syntax){
 return cssProps().value(v,syntax,{
  px:function(t){return csPx(cs,t);},
  colour:function(t){var c=NV.__vitaCssColour(t,true);
   return c<0?'':cssColour(c%16777216,Math.floor(c/16777216));}});}
/* a computed declaration's getPropertyValue */
function csValue(cs,n){
 var s,el,v;
 n=String(n);
 /* a custom property is the cascade's, read as the page wrote it */
 if(n.charCodeAt(0)===45&&n.charCodeAt(1)===45){
  s=csState(cs);el=s.el;
  if(!el||s.off||el.nodeType!==1||typeof NV.__vitaCustomProp!=='function')return '';
  v=NV.__vitaCustomProp(el,n,s.ps);
  /* one registered with a type reads as it computes */
  return typeof v==='string'?v:csTyped(cs,v[0],v[1]);}
 v=csGet(cs,csCamel(n));return v===undefined?'':String(v);}
/* the members the names above have that a style attribute's do not: made
   by the first getComputedStyle, as most of a page's frames are an ad's,
   and never ask (VitaSurf). */
var csReady=false;
function csInstall(){var keys=[],args=[],flags=[],p,seen=Object.create(null),has=Object.prototype.hasOwnProperty,k;
 csReady=true;
 if(!styleReady)styleInstall();
 p=CSSStyleDeclaration.prototype;
 /* the dashed name a character at a time: a regular expression each was
    most of this loop's time */
 function add(k){
  var d='',i,c,last=0;
  if(seen[k])return;
  seen[k]=1;CS_GOT[k]=1;CS_GOT_N++;
  if(has.call(p,k))return;
  for(i=0;i<k.length;i++){c=k.charCodeAt(i);
   if(c>=65&&c<=90){d+=k.slice(last,i)+'-'+String.fromCharCode(c+32);last=i+1;}}
  d+=k.slice(last);
  if(d.slice(0,7)==='webkit-'||d.slice(0,4)==='moz-'||d.slice(0,3)==='ms-')d='-'+d;
  keys.push(k);args.push(d);flags.push(5);
  if(d!==k&&!seen[d]&&!has.call(p,d)){seen[d]=1;keys.push(d);args.push(d);flags.push(1);}
  k='W'+k.slice(1);
  if(d.charAt(1)==='w'&&!has.call(p,k)){keys.push(k);args.push(d);flags.push(1);}}
 for(k in CS_MORE)if(HAS.call(CS_MORE,k))add(k);
 for(k in CS_DEFAULTS)if(HAS.call(CS_DEFAULTS,k))add(k);
 for(k in CS_KEPT)if(HAS.call(CS_KEPT,k))add(k);
 for(k in CS_SHORTHAND)if(HAS.call(CS_SHORTHAND,k))add(k);
 for(k in CS_LOGICAL)if(HAS.call(CS_LOGICAL,k))add(k);
 for(k in CS_ALIAS)if(HAS.call(CS_ALIAS,k))add(k);
 ['margin','padding','border'].forEach(function(b){
  var w=b==='border'?'Width':'';
  add(b+w);CS_SIDES.forEach(function(e){add(b+e+w);});});
 NV.__vitaAccessors(p,keys,args,declRead,declWrite,flags);}
W.getComputedStyle={getComputedStyle(el){
 if(!arguments.length)throw new TypeError("Failed to execute 'getComputedStyle' on 'Window': 1 argument required, but only 0 present.");
 if(!el||typeof el!=='object'||el.nodeType!==1)
  throw new TypeError("Failed to execute 'getComputedStyle' on 'Window': parameter 1 is not of type 'Element'.");
 return computedStyle(el,arguments[1]);}}.getComputedStyle;
/* a media query list is asked of the page as its sheets' @media rules are,
   so the two cannot disagree (VitaSurf): what was here read no "or", range
   or calc() */
function mediaMatches(q){return NV.__vitaMedia(String(q||''));}
/* matchMedia's MediaQueryList is an EventTarget, as CSSOM View has it
 * (VitaSurf): media and matches on its prototype, onchange a handler,
 * addListener and removeListener the older names for a change listener,
 * and a change event when a resize gives another answer to one that has
 * listeners. It had been a plain object of its own functions that never
 * told anyone anything, so a layout chosen by matchMedia at start stayed
 * chosen. */
function MediaQueryList(){}
var MQL=new WeakMap(),MQL_LIVE=[];
function mqlState(o){var st=o!==null&&typeof o==='object'?MQL.get(o):undefined;
 if(!st)throw new TypeError('Illegal invocation');return st;}
MediaQueryList.prototype=Object.create(EventTarget.prototype);
handlersOn(MediaQueryList.prototype,'change');
(function(MP){
 function prop(k,get,set){var d={configurable:true,enumerable:true,get:get};if(set)d.set=set;
  Object.defineProperty(MP,k,d);}
 function meth(k,fn){Object.defineProperty(MP,k,{configurable:true,enumerable:true,writable:true,value:fn});}
 function live(o,st){if(!st.live){st.live=true;st.last=mediaMatches(st.q);MQL_LIVE.push(o);}}
 prop('media',function(){return mqlState(this).media;});
 prop('matches',function(){return mediaMatches(mqlState(this).q);});
 meth('addListener',function(f){
  var st=mqlState(this);if(f===null||f===undefined)return;live(this,st);
  this.addEventListener('change',f);});
 meth('removeListener',function(f){mqlState(this);if(f===null||f===undefined)return;
  this.removeEventListener('change',f);});
})(MediaQueryList.prototype);
/* a change listener added through EventTarget's addEventListener marks
   the list as one to ask again */
function mqlListened(o){var st=MQL.get(o);
 if(st&&!st.live){st.live=true;st.last=mediaMatches(st.q);MQL_LIVE.push(o);}}
/* a resize, a zoom or the page's scale coming in: each list with
   listeners is asked again, and those whose answer moved hear change */
NV.__vitaMediaChanged=function(){
 MQL_LIVE.forEach(function(o){
  var st=MQL.get(o),m;
  if(!st)return;
  m=mediaMatches(st.q);
  if(m===st.last)return;
  st.last=m;
  var C=REAL.MediaQueryListEvent,e;
  try{e=C?new C('change',{media:st.media,matches:m}):new Event('change');}catch(x){e=new Event('change');}
  try{o.dispatchEvent(uaEvent(e));}catch(x){NV.__vitaReportError&&NV.__vitaReportError(x);}});};
/* a media query list written as CSSOM's serialisation has it: lower
   case, single spaces, a colon followed by a space, nothing inside the
   brackets' edges and a comma and a space between queries */
function mqText(q){
 return q.split(',').map(function(p){
  return p.toLowerCase().replace(/[\t\n\f\r ]+/g,' ').trim()
   .replace(/\( /g,'(').replace(/ \)/g,')').replace(/ ?: ?/g,': ')
   .replace(/^all and (?=\()/,'');
 }).join(', ');}
W.matchMedia=function(q){
 if(arguments.length<1)throw new TypeError("Failed to execute 'matchMedia' on 'Window': 1 argument required, but only 0 present.");
 var o=Object.create(MediaQueryList.prototype);
 q=String(q);
 MQL.set(o,{q:q,media:mqText(q),handler:null,hooked:false,live:false,last:false});
 return o;};
/* the viewport changed size (js_viewport_resized): the window hears a
   trusted resize, and the media lists are asked again after it, as the
   event loop's rendering update runs the resize steps and then evaluates
   media queries */
NV.__vitaWindowResized=function(){
 try{W.dispatchEvent(uaEvent(new Event('resize')));}catch(x){NV.__vitaReportError&&NV.__vitaReportError(x);}
 NV.__vitaMediaChanged();};
function Storage(){var d={};this.getItem=function(k){return Object.prototype.hasOwnProperty.call(d,k)?d[k]:null;};this.setItem=function(k,v){d[k]=String(v);};this.removeItem=function(k){delete d[k];};this.clear=function(){d={};};this.key=function(i){return Object.keys(d)[i]||null;};Object.defineProperty(this,'length',{configurable:true,get:function(){return Object.keys(d).length;}});}
W.localStorage=new Storage();W.sessionStorage=new Storage();
/* --- history ------------------------------------------------------------
 * Every page that routes on its own calls pushState and then reads the
 * location back to decide what to render. This was a set of empty
 * functions, so the url never moved, history.state stayed null and back()
 * did nothing: a single page app would log you in and then show you the
 * login page again, because that is still what the address said.
 *
 * Nothing here navigates, but for a step past either end of what the page
 * has made, which is the window's own history's. It moves NV.__vitaHref,
 * which is what location.href and every part of it read, and fires popstate
 * when the page walks the stack, and hashchange where the fragment is
 * another. The browser's back and forward walk it first too
 * (NV.__vitaHistoryStep). */
(function(){
 function here(){ try{ return location.href; }catch(e){ return ''; } }
 var stack=[{state:null,url:here()}], at=0, state=null;
 /* an address the document may take, which is one of its own origin: any
    other was taken, and shown as the page's, so a page could be read as
    another site's (the HTML standard's "can have its URL rewritten") */
 function resolve(url,what){
  var from,to,ok=false;
  if(url===undefined||url===null||url==='')return here();
  url=String(url);
  try{
   from=new URL(here());to=new URL(url,D.baseURI||here());
   ok=['protocol','username','password','host'].every(function(k){return from[k]===to[k];})&&
    (/^https?:$/.test(to.protocol)||from.pathname===to.pathname&&
     (to.protocol==='file:'||from.search===to.search));}catch(e){}
  if(!ok)throw new REAL.DOMException("Failed to execute '"+what+"' on 'History': A history state object with URL '"+
   (to?to.href:url)+"' cannot be created in a document with origin '"+W.origin+"' and URL '"+here()+"'.",'SecurityError');
  return to.href;
 }
 function clone(v){return v===undefined||v===null?null:typeof v!=='object'&&typeof v!=='function'&&typeof v!=='symbol'?v:
  NV.__vitaClone(v);}
 /* the browser's own idea of the address: what it shows, records and
    reloads (VitaSurf). Home Assistant replaces its login callback
    address, code and all, once the code is spent; kept, a reload or
    the History page went back to a code that no longer worked. */
 var SU=typeof NV.__vitaScriptURL==='function'?NV.__vitaScriptURL:null;
 function tell(replace){
  if(!SU)return;
  try{SU(stack[at].url,replace);}catch(e){}}
 /* what the user has done, to tell an entry they used from one the page
    went on from by itself, which the browser's back passes over as
    Chrome's does: a page could keep them on it */
 function acts(){return NV.__vitaUserActs?NV.__vitaUserActs():0;}
 var came=acts();
 function leave(){
  var s=viewport();
  stack[at].x=s[0];stack[at].y=s[1];}
 function apply(i){at=i;NV.__vitaHref=stack[i].url;state=stack[i].state;}
 function push(e){
  leave();
  stack[at].idle=acts()===came;came=acts();
  stack.length=at+1;
  /* as many as Chrome keeps */
  if(stack.length>=50)stack.shift();
  stack.push(e);
  apply(stack.length-1);}
 /* taken: the page has made the move its own, and hears of no hashchange;
    a fragment's popstate comes at once, a step's in a task of its own, and
    hashchange in one after either */
 function tellPage(e,from,back,taken){
  var i=e.url.indexOf('#');
  function popped(){
   var ev,t;
   try{ ev=new REAL.PopStateEvent('popstate',{bubbles:false,cancelable:false}); }
   catch(err){ ev=new Event('popstate'); }
   uaEvent(ev);
   try{ ev.state=e.state; }catch(err){}
   try{ W.dispatchEvent?W.dispatchEvent(ev):NV.__vitaDispatch(null,ev); }catch(err){}
   /* where the page was scrolled to when it left */
   if(back&&stack[at]===e&&H.scrollRestoration!=='manual'){
    if(e.y!==undefined)try{W.scrollTo(e.x,e.y);}catch(err){}
    else if(i>=0&&(t=D.getElementById(e.url.slice(i+1))))try{t.scrollIntoView();}catch(err){}}
  }
  function hashed(){
   if(!taken&&from!==e.url&&(i>=0||from.indexOf('#')>=0)&&
      from.split('#')[0]===e.url.split('#')[0])hashChanged(from,e.url);}
  if(back)setTimeout(function(){popped();hashed();},0);
  else{popped();setTimeout(hashed,0);}
 }
 function moved(type,was){if(NV.__vitaNavMoved)NV.__vitaNavMoved(type,was);}
 function walk(i,quiet){
  var was=stack[at];
  if(!quiet&&navAsk('traverse',stack[i].url,{same:true,hash:sameDocFragment(was.url,stack[i].url)||
    sameDocFragment(stack[i].url,was.url),index:i,user:quiet===false}))return;
  leave();apply(i);came=acts();
  if(sameDocFragment(was.url,stack[i].url)||sameDocFragment(stack[i].url,was.url))aimAt(stack[i].url);
  tellPage(stack[i],was.url,true,quiet===true);
  tell(false);
  moved('traverse',was);}
 /* the document moved to another fragment of itself */
 NV.__vitaFragment=function(from,url,replace){
  var was=stack[at],e={state:null,url:url,navState:was.navState};
  aimAt(url);
  if(replace){e.key=was.key;stack[at]=e;apply(at);}else push(e);
  tell(replace);
  moved(replace?'replace':'push',was);
  tellPage(e,from,false);};
 /* what the Navigation API goes by */
 NV.__vitaHist={stack:function(){return stack;},at:function(){return at;},ua:uaEvent,
  abort:function(s,r){signalAbort(s,r);},
  move:function(e,replace){if(replace){stack[at]=e;apply(at);}else push(e);tell(replace);},
  walk:function(i){walk(i,true);},go:function(i){if(i<0||i>=stack.length)return false;walk(i);return true;}};
 NV.__vitaHistoryHref=function(){return stack[at].url;};
 /* the browser's back (-1) or forward (1), or with 2 asked only whether
    there is a way for it here: false when the window's history is to go */
 NV.__vitaHistoryStep=function(n){
  var d=n<0?-1:1,i=at+d;
  while(i>=0&&i<stack.length&&stack[i].idle&&(d<0||i<stack.length-1))i+=d;
  if(i<0||i>=stack.length)return false;
  if(n===d)walk(i,false);
  return true;};
 var H={
  get length(){
   var n=NV.__vitaHistoryAround?NV.__vitaHistoryAround():[0,0];
   return Math.min(50,n[0]+stack.length+(at===stack.length-1?n[1]:0)); },
  get state(){ return state; },
  scrollRestoration:'auto',
  pushState:function(state,title,url){
   var was=stack[at],c=clone(state),u=resolve(url,'pushState');
   if(navAsk('push',u,{same:true,hash:false,state:c}))return;
   push({state:c,url:u});
   tell(false);
   moved('push',was);
  },
  replaceState:function(state,title,url){
   var was=stack[at],c=clone(state),u=url===undefined?was.url:resolve(url,'replaceState');
   if(navAsk('replace',u,{same:true,hash:false,state:c}))return;
   stack[at]={state:c,url:u,key:was.key};
   apply(at);
   tell(true);
   moved('replace',was);
  },
  go:function(n){
   n=(n===undefined||n===null)?0:(parseInt(n,10)||0);
   if(n===0){ try{ location.reload(); }catch(e){} return; }
   setTimeout(function(){
    var i=at+n;
    if(i>=0&&i<stack.length)walk(i);
    /* past the ends of it: the window's own history */
    else if(NV.__vitaHistoryGo)NV.__vitaHistoryGo(i<0?i:i-stack.length+1);
   },0);
  },
  back:function(){ H.go(-1); },
  forward:function(){ H.go(1); }
 };
 W.history=H;
 if(!REAL.PopStateEvent){
  W.PopStateEvent=function(type,init){
   var e=new Event(type,init); e.state=(init&&init.state)||null; return e; };
 }
})();
/* performance is made in performance.js; it measures from when the document
   was asked for, as a browser's does, which is before there was a realm */
var docTiming=typeof NV.__vitaDocTiming==='function'?NV.__vitaDocTiming():undefined,
 t0=Date.now()-(docTiming?docTiming[0]:0);NV.__vitaT0=t0;
NV.__vitaHr0=typeof NV.__vitaNow==='function'?NV.__vitaNow()-(docTiming?docTiming[0]:0):0;
(function(){var l=String(typeof NV.__vitaLanguages==='function'?NV.__vitaLanguages():'en-US,en').split(',').map(function(t){return t.trim();}).filter(Boolean);if(!l.length)l=['en-US','en'];navigator.language=l[0];navigator.languages=Object.freeze(l);})();navigator.cookieEnabled=true;navigator.webdriver=false;navigator.onLine=true;navigator.doNotTrack=null;navigator.maxTouchPoints=1;/* Chrome's vendor where the user agent is Chrome's (VitaSurf) */navigator.vendor=(function(){try{return / Chrome\/[0-9]/.test(String(navigator.userAgent))?'Google Inc.':'';}catch(e){return '';}})();navigator.hardwareConcurrency=1;navigator.sendBeacon=function(url){if(!arguments.length)throw new TypeError("Failed to execute 'sendBeacon' on 'Navigator': 1 argument required, but only 0 present.");return beacon(String(url),arguments[1]);};navigator.javaEnabled=function(){return false;};
location.reload=function(){if(navAsk('reload',location.href,{}))return;if(location.href.indexOf('#')>=0&&NV.__vitaReload)NV.__vitaReload();else location.href=location.href;};
['protocol','host','hostname','port','pathname','search','hash','origin'].forEach(function(k){Object.defineProperty(location,k,{configurable:true,get:function(){var h=location.href,m=h.match(/^([a-z][a-z0-9+.-]*:)\/\/((\[[^\]]*\]|[^\/:?#]*)(?::(\d+))?)([^?#]*)(\?[^#]*)?(#.*)?/i);if(!m){
 /* about:blank, or a blob's, whose origin is that of the page that made it */
 m=/^([a-z][a-z0-9+.-]*:)([^?#]*)(\?[^#]*)?(#.*)?/i.exec(h)||[];
 return {protocol:m[1]||'',host:'',hostname:'',port:'',pathname:m[2]||'',search:m[3]||'',hash:m[4]==='#'?'':m[4]||'',
  origin:/^blob:$/i.test(m[1])?new URL(h).origin:'null'}[k];}
return {protocol:m[1]||'',host:m[2]||'',hostname:m[3]||'',port:m[4]||'',pathname:m[5]||'/',search:m[6]||'',hash:m[7]==='#'?'':m[7]||'',origin:m[1]?m[1]+'//'+(m[2]||''):'null'}[k];}});});
location.toString=function(){return location.href;};
/* an event's timeStamp is a DOMHighResTimeStamp, on performance.now()'s
   clock as Chrome has it (VitaSurf): it had been Date.now() for an Event
   and nothing at all for the other kinds, a click included, and Vue 2,
   which calls a listener only for an event stamped after the listener
   was attached on the clock it found events on, called none of a tapped
   element's ancestors' click handlers */
var HR_NOW=NV.__vitaNow,HR_0=NV.__vitaHr0||0;
function evNow(){return typeof HR_NOW==='function'?
 Math.max(0,Math.round((HR_NOW()-HR_0)*10)/10):Date.now();}
var COMPOSED=NV.__vitaSlot('composed');
/* What the browser keeps of an event it reads and writes by names of its own,
   never by the attributes' (VitaSurf): the web components polyfill puts a
   currentTarget and an eventPhase of its own on an event while a listener
   runs, with no setter, and a cancelled event was sent as if it were not. */
function Event(type,init){ownTrust(this);this._type=String(type);this._bubbles=!!(init&&init.bubbles);this._cancelable=!!(init&&init.cancelable);this._defaultPrevented=false;this._target=null;this._currentTarget=null;this.timeStamp=evNow();
 /* whether it leaves a shadow tree for the host (VitaSurf) */
 this[COMPOSED]=!!(init&&init.composed);}
/* A passive listener cannot cancel: preventDefault from inside one does
   nothing at all, so defaultPrevented stays false even while it runs.
   The dispatch marks the event while a passive listener is on it. */
Event.prototype.preventDefault=function(){
 if(this.__vsPassive)return;
 if(this._cancelable===false)return;
 this._defaultPrevented=true;};/* The C side reads cancelBubble back after a listener returns and stops
 * libdom's propagation with it, so this is what makes stopPropagation
 * stop anything. */
Event.prototype.stopPropagation=function(){this.__cancelBubble=true;};
Event.prototype.stopImmediatePropagation=function(){this.__cancelBubble=true;this.__stopNow=true;};
/* what every init...Event does first: nothing while the event is being
   dispatched, and otherwise it is as one just made (VitaSurf) */
function evInit(e,n,name,on,t,b,c){
 needArgs(n,1,name,on);
 e.__vsRaw=false;
 if(e._phase)return false;
 e._type=String(t);e._bubbles=!!b;e._cancelable=!!c;
 e._defaultPrevented=false;e.__cancelBubble=false;e.__stopNow=false;e._target=null;
 TRUSTED.delete(e);
 return true;}
Event.prototype.initEvent=function(t,b,c){evInit(this,arguments.length,'initEvent','Event',t,b,c);};
function CustomEvent(type,init){Event.call(this,type,init);this.detail=init&&init.detail!==undefined?init.detail:null;}CustomEvent.prototype=Object.create(Event.prototype);
CustomEvent.prototype.initCustomEvent=function(t,b,c,d){
 if(evInit(this,arguments.length,'initCustomEvent','CustomEvent',t,b,c))this.detail=d===undefined?null:d;};
W.Event=Event;W.CustomEvent=CustomEvent;
/*
 * A constructible EventTarget. The C side had aliased the name to the
 * Node constructor, which refuses "new", so a page that builds a plain
 * event emitter -- github.com's performance timeline keeps one as a
 * class field -- rejected with "Illegal constructor". Nodes keep their
 * own listener methods on Node.prototype; this is the base under it,
 * so a node is still an instanceof EventTarget.
 */
function EventTarget(){}
/* The listeners of every target that is not a node or a page's window, as
   the DOM standard has them (VitaSurf): each such interface shares these
   methods, as a browser's do, where Worker, MessagePort, XMLHttpRequest
   and IndexedDB's had each kept a list of its own. ETL has a target's
   listeners by type, ETUP the target an event of its goes on up to. */
var ETL=new WeakMap(),ETUP=new WeakMap(),CUR_EVENT=NV.__vitaCurEvent;
function etCapture(o){return !!(o!==null&&typeof o==='object'?o.capture:o);}
function etDrop(t,type,x){
 var m=ETL.get(t),l=m&&m[type],i=l?l.indexOf(x):-1;
 x.gone=true;
 if(i>=0)l.splice(i,1);}
function etAdd(t,type,fn,opts,sig){
 var m=ETL.get(t),l,i,x,cap=etCapture(opts),obj=opts!==null&&typeof opts==='object';
 if(sig&&sig.aborted)return;
 if(type==='change'&&t instanceof MediaQueryList)mqlListened(t);
 if(!m)ETL.set(t,m=Object.create(null));
 l=m[type]||(m[type]=[]);
 for(i=0;i<l.length;i++)if(l[i].fn===fn&&l[i].cap===cap)return;
 l.push(x={fn:fn,cap:cap,once:obj&&!!opts.once,passive:obj&&!!opts.passive,gone:false});
 if(sig)etAdd(sig,'abort',function(){etDrop(t,type,x);},{once:true});}
/* what is said in full to EventTarget.prototype's, which nodes.js makes over
   these and the bindings' own, has been checked there */
EventTarget.prototype.addEventListener=function(type,fn,opts){
 if(fn)etAdd(this,String(type),fn,opts,null);
 /* the cookie store is watched while it has been listened to (devices.js) */
 if(NV.__vitaCookies&&this===NV.__vitaCookies[0])NV.__vitaCookies[1]();};
EventTarget.prototype.removeEventListener=function(type,fn,opts){
 var m=ETL.get(this),l=m&&m[String(type)],cap=etCapture(opts),i;
 if(l)for(i=0;i<l.length;i++)if(l[i].fn===fn&&l[i].cap===cap){
  etDrop(this,String(type),l[i]);return;}};
/* one target's capturing listeners, or its others, or at the event's own
   target, for null, both as they were added, as Chrome has them for what
   is no node; what the first one to throw threw is out[0] */
function etRun(t,e,cap,out){
 var m=ETL.get(t),l=m&&m[e._type],i,x,h,was;
 if(!l||!l.length)return;
 l=l.slice();
 e._currentTarget=t;
 for(i=0;i<l.length&&!e.__stopNow;i++){
  x=l[i];
  if(x.gone||cap!==null&&x.cap!==cap)continue;
  if(x.once)etDrop(t,e._type,x);
  if(x.passive)e.__vsPassive=true;
  was=CUR_EVENT(e);
  try{
   if(typeof x.fn==='function')x.fn.call(t,e);
   else{
    h=x.fn.handleEvent;
    if(typeof h!=='function')throw new TypeError("Failed to execute 'dispatchEvent' on 'EventTarget': The provided callback is not callable.");
    h.call(x.fn,e);}
  }catch(err){
   if(!out.length)out.push(err);
   if(typeof NV.__vitaReportError==='function')NV.__vitaReportError(err);
   else try{console.log('uncaught in listener: '+err);}catch(x3){}}
  CUR_EVENT(was);
  if(x.passive)e.__vsPassive=false;
  NV.__vitaMicrotasks();}}
/* the browser's own way to send one: true when it was not cancelled */
function etFire(t,e,out){
 var up=[],p=t,i;
 out=out||[];
 while((p=ETUP.get(p)))up.push(p);
 e._target=t;
 e._phase=1;
 for(i=up.length-1;i>=0&&!e.__cancelBubble;i--)etRun(up[i],e,true,out);
 e._phase=2;
 if(!e.__cancelBubble)etRun(t,e,null,out);
 e._phase=3;
 if(e._bubbles)for(i=0;i<up.length&&!e.__cancelBubble;i++)etRun(up[i],e,false,out);
 e._phase=0;e._currentTarget=null;
 return !(e._cancelable&&e._defaultPrevented);}
/* what dispatchEvent takes, whatever it is called on */
function sendable(n,e){
 needArgs(n,1,'dispatchEvent','EventTarget');
 if(e===null||typeof e!=='object'||typeof e.type!=='string')
  throw new TypeError("Failed to execute 'dispatchEvent' on 'EventTarget': parameter 1 is not of type 'Event'.");
 if(e._phase)throw new DOMException("Failed to execute 'dispatchEvent' on 'EventTarget': The event is already being dispatched.",'InvalidStateError');
 if(e.__vsRaw)throw new DOMException("Failed to execute 'dispatchEvent' on 'EventTarget': The event provided is uninitialized.",'InvalidStateError');}
NV.__vitaSendable=sendable;
EventTarget.prototype.dispatchEvent=function(e){return etFire(this,e);};
/* what the options say apart from what the bindings read: whether to go
   on, with a signal that takes the listener away again */
NV.__vitaListenOpts=function(t,remove,type,fn,opts){
 var sig=opts.signal,cap;
 if(fn===null||fn===undefined)cap=opts.capture;	/* read all the same */
 if(sig===undefined)return true;
 if(sig===null||typeof sig!=='object'||typeof sig.aborted!=='boolean')
  throw new TypeError("Failed to execute 'addEventListener' on 'EventTarget': Failed to read the 'signal' property from 'AddEventListenerOptions': Failed to convert value to 'AbortSignal'.");
 if(sig.aborted)return false;
 if(fn)etAdd(sig,'abort',function(){remove.call(t,type,fn,!!opts.capture);},{once:true});
 return true;};
var ET_OWN=EventTarget.prototype,ET_ADD=EventTarget.prototype.addEventListener,ET_REMOVE=EventTarget.prototype.removeEventListener;
/* for the units */
NV.__vitaFire=etFire;NV.__vitaListen=ET_ADD;NV.__vitaEventUp=function(t,up){ETUP.set(t,up);};
try{Object.setPrototypeOf(P,EventTarget.prototype);}catch(e){}
W.EventTarget=EventTarget;
/* what an EventTarget that is not a node does; nodes.js joins it to the
   node methods EventTarget.prototype ends up with */
NV.__vitaEventTargetJS=EventTarget.prototype;
/* The event interfaces. A page names one to say what kind of event a
 * handler takes -- YouTube annotates a wheel handler with WheelEvent --
 * so the name has to exist even where nothing here will ever construct
 * one. They all behave as Event; what differs between them is fields we
 * do not produce. */
['FocusEvent','WheelEvent','PointerEvent','TouchEvent',
 'InputEvent','CompositionEvent','DragEvent','ClipboardEvent','ProgressEvent','ErrorEvent',
 'PopStateEvent','HashChangeEvent','PageTransitionEvent','StorageEvent','SubmitEvent',
 'BeforeUnloadEvent','MediaQueryListEvent','CloseEvent','MessageEvent','SecurityPolicyViolationEvent',
 'PromiseRejectionEvent','DeviceMotionEvent','DeviceOrientationEvent','GamepadEvent',
 'FormDataEvent','ToggleEvent','ContentVisibilityAutoStateChangeEvent'].forEach(function(n){W[n]=Event;});
/* Touch and gesture types a page constructs or tests for. */
W.Touch=function(init){init=init||{};this.identifier=init.identifier||0;this.target=init.target||null;
 this.clientX=init.clientX||0;this.clientY=init.clientY||0;this.pageX=init.pageX||0;this.pageY=init.pageY||0;
 this.screenX=init.screenX||0;this.screenY=init.screenY||0;this.radiusX=0;this.radiusY=0;this.force=1;};
/* a DataTransfer's drag data store, as the HTML standard has it: a format
   per item, lower-cased, with text meaning text/plain and url
   text/uri-list (VitaSurf); its methods had been own properties that
   kept nothing */
var DT=new WeakMap();
function dtFormat(f){f=String(f).toLowerCase();
 return f==='text'?'text/plain':f==='url'?'text/uri-list':f;}
W.DataTransfer=function(){DT.set(this,{d:[],files:[],list:null});};
(function(p){
 function st(o){var x=DT.get(o);if(!x)throw new TypeError('Illegal invocation');return x;}
 function acc(k,g,set){Object.defineProperty(p,k,{configurable:true,enumerable:true,get:g,set:set});}
 function meth(k,f){Object.defineProperty(p,k,{configurable:true,enumerable:true,writable:true,value:f});}
 /* no drag ever begins here, and a DataTransfer outside one keeps none
    for both, as Chrome's made by its constructor does */
 acc('dropEffect',function(){st(this);return 'none';},function(v){st(this);});
 acc('effectAllowed',function(){st(this);return 'none';},function(v){st(this);});
 acc('items',function(){var x=st(this);return x.items||(x.items=dtItems(x));});
 acc('types',function(){return Object.freeze(st(this).d.map(function(e){return e[0];}));});
 acc('files',function(){var x=st(this);return x.list||(x.list=fileList(x.files));});
 meth('getData',function(f){var d=st(this).d,i,url=String(f).toLowerCase()==='url',v='';f=dtFormat(f);
  for(i=0;i<d.length;i++)if(d[i][0]===f){v=d[i][1];break;}
  /* url is the list's first URL, a line that is not a comment */
  if(url&&v){v=v.split(/\r?\n/).filter(function(l){return l&&l.charAt(0)!=='#';})[0]||'';
   try{new URL(v);}catch(e){v='';}}
  return v;});
 meth('setData',function(f,v){var d=st(this).d,i;f=dtFormat(f);v=String(v);
  for(i=0;i<d.length;i++)if(d[i][0]===f){d[i][1]=v;return;}d.push([f,v]);});
 meth('clearData',function(f){var x=st(this);
  if(f===undefined){x.d=[];return;}f=dtFormat(f);
  x.d=x.d.filter(function(e){return e[0]!==f;});});
 meth('setDragImage',function(){});
})(REAL.DataTransfer.prototype);
/* its items: the strings, then the files, as a list that follows them; a
   page makes a DataTransfer to put files of its own in an input */
function dtItems(x){
 var l=Object.create(REAL.DataTransferItemList.prototype);
 function all(){
  return x.d.map(function(e){return dtItem('string',e[0],e[1]);})
   .concat(x.files.map(function(f){return dtItem('file',f.type,f);}));}
 function fresh(){
  var a=all(),i;
  for(i=0;i in l;i++)delete l[i];
  a.forEach(function(e,i){Object.defineProperty(l,i,{value:e,configurable:true,enumerable:true});});
  x.list=null;}
 Object.defineProperties(l,{
  length:{get:function(){return x.d.length+x.files.length;}},
  add:{value:function(data,type){
   if(data instanceof REAL.File){x.files.push(data);fresh();return l[l.length-1];}
   type=String(type);
   if(x.d.some(function(e){return e[0]===type;}))throw new DOMException("Failed to execute 'add' on 'DataTransferItemList': An item already exists for type '"+type+"'.",'NotSupportedError');
   x.d.push([type,String(data)]);fresh();return l[x.d.length-1];}},
  remove:{value:function(i){i=Number(i)>>>0;
   if(i<x.d.length)x.d.splice(i,1);else x.files.splice(i-x.d.length,1);fresh();}},
  clear:{value:function(){x.d=[];x.files.length=0;fresh();}}});
 fresh();
 return l;}
function dtItem(kind,type,v){
 var o=Object.create(REAL.DataTransferItem.prototype);
 Object.defineProperties(o,{kind:{value:kind},type:{value:type},
  getAsFile:{value:function(){return kind==='file'?v:null;}},
  getAsString:{value:function(cb){if(kind==='string'&&typeof cb==='function')
   setTimeout(function(){cb(v);},0);}}});
 return o;}
/* document and window need prototypes of their own. Both used to report
 * Object.prototype, because each is a plain object here and that is what
 * it inherits from. A polyfill that patches Document.prototype and
 * Window.prototype then writes its enumerable accessors straight onto
 * Object.prototype, after which every for..in on the page -- including
 * the polyfill's own walk over its descriptor tables -- yields those
 * names, reads undefined through an inherited getter, and dies on it.
 * Give each one an empty prototype in the chain instead. */
var DocumentProto={};Object.setPrototypeOf(D,DocumentProto);
/* new Document() makes an empty document; a document the parser or the
   implementation made is a node wrapper, which instanceof still knows */
function Document(){
 if(new.target===undefined)throw new TypeError("Failed to construct 'Document': Please use the 'new' operator");
 var d=D.implementation.createDocument(null,null,null);
 Object.setPrototypeOf(d,new.target.prototype);
 return d;}
function HTMLDocument(){throw new TypeError('Illegal constructor');}
W.Document=Document;W.HTMLDocument=HTMLDocument;
Document.prototype=DocumentProto;HTMLDocument.prototype=DocumentProto;
Object.defineProperty(DocumentProto,'constructor',
 {configurable:true,writable:true,value:HTMLDocument});
/* Set once the real ones are defined, further down. Anything that runs
   before that sees the array, which is what it used to be. */
W.NodeList=W.HTMLCollection=Array;
['CharacterData','Text','Comment','CDATASection','ProcessingInstruction','Attr','DocumentFragment','DocumentType','ShadowRoot','SVGElement','SVGSVGElement','HTMLUnknownElement','HTMLDirectoryElement','HTMLAnchorElement','HTMLAreaElement','HTMLAudioElement','HTMLBaseElement','HTMLBodyElement','HTMLBRElement','HTMLButtonElement','HTMLCanvasElement','HTMLDataElement','HTMLDataListElement','HTMLDetailsElement','HTMLDialogElement','HTMLDivElement','HTMLDListElement','HTMLEmbedElement','HTMLFieldSetElement','HTMLFontElement','HTMLFormElement','HTMLFrameElement','HTMLFrameSetElement','HTMLHeadElement','HTMLHeadingElement','HTMLHRElement','HTMLHtmlElement','HTMLIFrameElement','HTMLImageElement','HTMLInputElement','HTMLLabelElement','HTMLLegendElement','HTMLLIElement','HTMLLinkElement','HTMLMapElement','HTMLMarqueeElement','HTMLMediaElement','HTMLMenuElement','HTMLMetaElement','HTMLMeterElement','HTMLModElement','HTMLObjectElement','HTMLOListElement','HTMLOptGroupElement','HTMLOptionElement','HTMLOutputElement','HTMLParagraphElement','HTMLParamElement','HTMLPictureElement','HTMLPreElement','HTMLProgressElement','HTMLQuoteElement','HTMLScriptElement','HTMLSelectElement','HTMLSlotElement','HTMLSourceElement','HTMLSpanElement','HTMLStyleElement','HTMLTableCaptionElement','HTMLTableCellElement','HTMLTableColElement','HTMLTableElement','HTMLTableRowElement','HTMLTableSectionElement','HTMLTemplateElement','HTMLTextAreaElement','HTMLTimeElement','HTMLTitleElement','HTMLTrackElement','HTMLUListElement','HTMLVideoElement'].forEach(function(n){W[n]=REAL.Element;});
/* Interfaces that polyfills enumerate and read .prototype from. They
 * carry no behaviour here; what matters is that window[name] exists so a
 * feature-patching loop does not stop the page at its first entry. */
['DOMTokenList','NamedNodeMap','NodeIterator','TreeWalker','Range','StaticRange','AbstractRange',
 'StyleSheet','CSSStyleSheet','CSSStyleDeclaration','CSSRule','CSSRuleList','MediaList',
 'XMLDocument','DOMImplementation','DOMStringMap','MutationRecord',
 'Selection','XPathResult','AnimationEvent','TransitionEvent',
 'HTMLAllCollection','RadioNodeList','ValidityState'].forEach(function(n){if(W[n]===undefined)W[n]=function(){};});
var WindowProto={};Object.setPrototypeOf(W,WindowProto);
/* window.constructor.name is Window, which code reads to tell a window
   from a worker or an iframe's global. */
function Window(){throw new TypeError('Illegal constructor');}
Window.prototype=WindowProto;
Object.defineProperty(WindowProto,'constructor',
 {configurable:true,writable:true,value:Window});
W.Window=Window;
/* The event target calls belong on the prototype, not on window itself.
 * A polyfill reads an own descriptor off Window.prototype to wrap them,
 * finds nothing when they sit on the global, and then calls the wrapper
 * it never made. Moving them keeps window.addEventListener resolving
 * exactly as before, through the chain. */
['addEventListener','removeEventListener','dispatchEvent'].forEach(function(k){
 if(Object.prototype.hasOwnProperty.call(W,k)){WindowProto[k]=W[k];delete W[k];}
});
if(!WindowProto.dispatchEvent)WindowProto.dispatchEvent=function(e){return NV.__vitaDispatch(null,e);};
W.Window=function(){};REAL.Window.prototype=WindowProto;W.Navigator=W.Location=W.History=W.Screen=W.Storage=Storage;
/* --- event handler properties -------------------------------------------
 * el.onclick = fn is how a great deal of code registers a handler, and
 * none of these existed. The names come from the WebIDL the specs are
 * written in, by way of the conformance page, rather than from whichever
 * one a site happened to use.
 *
 * Assignment cannot be implemented by adding and removing listeners,
 * because removeEventListener does not remove anything here. Register one
 * listener per name the first time and let it call whatever the property
 * currently holds, so reassigning swaps the target and assigning null
 * stops it. */
var EVENT_HANDLERS=('abort auxclick beforeinput beforematch beforetoggle blur cancel canplay '+
'canplaythrough change click close command contextlost contextmenu contextrestored copy cuechange '+
'cut dblclick drag dragend dragenter dragleave dragover dragstart drop durationchange emptied '+
'ended error focus formdata gotpointercapture input invalid keydown keypress keyup load '+
'loadeddata loadedmetadata loadstart lostpointercapture mousedown mouseenter mouseleave mousemove '+
'mouseout mouseover mouseup paste pause play playing pointercancel pointerdown pointerenter '+
'pointerleave pointermove pointerout pointerover pointerrawupdate pointerup progress ratechange '+
'reset resize scroll scrollend securitypolicyviolation seeked seeking select selectionchange '+
'selectstart slotchange stalled submit suspend timeupdate toggle touchcancel touchend touchmove '+
'touchstart volumechange waiting wheel animationcancel animationend animationiteration '+
'animationstart transitioncancel transitionend transitionrun transitionstart '+
'contentvisibilityautostatechange').split(' ');
var WINDOW_HANDLERS=('afterprint beforeprint beforeunload hashchange languagechange message '+
'messageerror offline online pagehide pagereveal pageshow pageswap popstate rejectionhandled '+
'storage unhandledrejection unload').split(' ');
var DOCUMENT_HANDLERS=['readystatechange','visibilitychange'];
var HANDLER_NAMES={};
/* each property's getter and setter are made in C and pass its type to
   these (__vitaAccessors, vita/js/ifaces.c): a closure pair for each of
   three hundred properties was a tenth of the prelude */
/* What each target has for each type: the handler, or an attribute's text
   not compiled yet, and the listener that calls it, which is added when
   the target first has one and taken away when it has none, so that one
   set again runs in its new place (VitaSurf). */
var HANDLERS=new WeakMap();
function handlerGet(type){
 var m=HANDLERS.get(this),h=m&&m[type];
 if(!h)return null;
 if(h.raw!==null)handlerCompile(this,type,h);
 return h.v;}
function handlerSet(type,f){
 handlerPut(this,type,f!==null&&(typeof f==='function'||typeof f==='object')?
  f:null,null,null);}
function handlerPut(self,type,v,raw,el){
 var m=HANDLERS.get(self),h,w,own;
 if(!m){
  if(v===null&&raw===null)return;
  HANDLERS.set(self,m=Object.create(null));}
 h=m[type]||(m[type]={v:null,raw:null,el:null,w:null});
 h.v=v;h.raw=raw;h.el=el;
 /* one that is no node or window has the prelude's listeners, whatever
    a page has put in the methods' place */
 own=self!==W&&self.nodeType===undefined;
 if(v===null&&raw===null){
  if(h.w!==null){if(own)ET_REMOVE.call(self,type,h.w);
   else if(typeof self.removeEventListener==='function')self.removeEventListener(type,h.w);}
  h.w=null;return;}
 if(h.w!==null)return;
 w=function(e){
  if(h.raw!==null)handlerCompile(self,type,h);
  var f=h.v,r;
  if(typeof f!=='function')return;
  /* the window's onerror is an OnErrorEventHandler: an ErrorEvent
     reaches it as its five pieces, and true, not false, cancels it */
  if(type==='error'&&self===W&&e&&(e instanceof ERROR_EVENT||e.__vsFive)){
   r=f.call(self,e.message,e.filename,e.lineno,e.colno,e.error);
   if(r===true&&e.preventDefault)e.preventDefault();
   return r;}
  r=f.call(self,e);
  /* what a beforeunload handler returns is what it has to say */
  if(type==='beforeunload'&&e instanceof REAL.BeforeUnloadEvent){
   if(r!==undefined&&r!==null){e.preventDefault();if(e.returnValue==='')e.returnValue=r;}
   return r;}
  /* a handler property that returns false cancels the event, the
     same as an inline handler that does: form.onsubmit = () => false
     submitted anyway without this */
  if(r===false&&e&&e.preventDefault)e.preventDefault();
  return r;};
 h.w=w;
 if(own)ET_ADD.call(self,type,w);
 else if(typeof self.addEventListener==='function')self.addEventListener(type,w);}
/* An attribute's text made the handler, when it is first wanted, as the
   HTML standard has it: a function named for the attribute whose names are
   looked for in the element, its form and the document before the window,
   so onchange="form.submit()" and onclick="value=''" find what they name.
   The body's window handlers have the window alone. One that will not
   compile is reported and is null. */
function handlerCompile(self,type,h){
 var src=h.raw,el=h.el,name='on'+type,form,
  args=type==='error'&&el===null?['event','source','lineno','colno','error']:['event'],
  text='function '+name+'('+args.join(', ')+') {\n'+src+'\n}';
 h.raw=null;h.v=null;h.el=null;
 try{
  /* its text was the policy's to refuse as it was put there (handlerAttr) */
  if(NV.__vitaOwnCode)NV.__vitaOwnCode(true);
  /* on its own first: the text may not close the function itself */
  new Function(args.join(),src);
  if(el===null){h.v=new Function('return '+text)();return;}
  form=el.tagName==='FORM'?null:formOwnerOf(el);
  h.v=form?
   new Function('__0','__1','__2','with(__0)with(__1)with(__2)return '+text)
    (el.ownerDocument||D,form,el):
   new Function('__0','__1','with(__0)with(__1)return '+text)
    (el.ownerDocument||D,el);
 }catch(e){
  if(typeof NV.__vitaReportError==='function')
   NV.__vitaReportError(e,'the '+name+' attribute');}
 finally{if(NV.__vitaOwnCode)NV.__vitaOwnCode(false);}}
/* the form a control belongs to, or null for what belongs to none */
function formOwnerOf(el){
 if((' INPUT SELECT TEXTAREA BUTTON FIELDSET OBJECT OUTPUT IMG ').indexOf(
   ' '+el.tagName+' ')<0)return null;
 var f=OWN_HAS.call(el,'form')&&el.tagName!=='IMG'?formNamed(el):undefined,n;
 if(f!==undefined)return f;
 for(n=el.parentNode;n&&n.nodeType===1;n=n.parentNode)
  if(n.tagName==='FORM')return n;
 return null;}
/* an on-something attribute's text, null when it is taken away; the
   bindings give those the parser saw (js_handle_new_element) */
function handlerAttr(el,name,src){
 var type=HANDLER_NAMES[name],win=FORWARDED.indexOf(type)>=0&&
  (el.tagName==='BODY'||el.tagName==='FRAMESET');
 if(src!==null&&src!==undefined&&NV.__vitaPolicy&&!NV.__vitaPolicy('attr',String(src),el))src=null;
 handlerPut(win?W:el,type,null,src,win?null:el);}
NV.__vitaHandlerAttr=function(el,name,src){
 if(HANDLER_NAMES[name=String(name).toLowerCase()])handlerAttr(el,name,src);};
/* enumerable, as an IDL attribute is: code walks an element with for..in
   to find the event surface, and these were invisible to it */
function defineHandlers(obj,types){
 var keys=types.map(function(t){var k='on'+t.toLowerCase();HANDLER_NAMES[k]=t;return k;});
 NV.__vitaAccessors(obj,keys,types,handlerGet,handlerSet,5);}
/* the same for an interface no element has, so that an attribute of the
   name is no handler */
function handlersOn(proto,types){
 types=types.split(' ');
 NV.__vitaAccessors(proto,types.map(function(t){return 'on'+t;}),types,handlerGet,handlerSet,5);}
function defineHandler(obj,type){defineHandlers(obj,[type]);}
/* for the units: trusted events and event handler attributes */
NV.__vitaUaEvent=uaEvent;NV.__vitaDefineHandlers=defineHandlers;NV.__vitaHandlersOn=handlersOn;
defineHandlers(P,EVENT_HANDLERS);defineHandlers(D,EVENT_HANDLERS);
defineHandlers(W,EVENT_HANDLERS);
defineHandlers(W,WINDOW_HANDLERS);defineHandlers(P,WINDOW_HANDLERS);
defineHandlers(D,DOCUMENT_HANDLERS);
/* An on-something content attribute set after parsing compiles into a
   handler too. Only the ones present at parse time were wired up, so
   el.setAttribute('onclick', '...') set a string and nothing else, and
   removing the attribute left the handler behind. */
/* A clone carries its on-something attributes but not the handlers they
   stand for: those are wired when the page is parsed, and a copy is not
   parsed. A form cloned out of a template kept its onsubmit attribute
   and had no handler, so it submitted and the page navigated away. */
function wireHandlers(node){
 if(!node||node.nodeType!==1&&node.nodeType!==11)return node;
 var all=node.nodeType===1?[node]:[],kids,i,j,names;
 kids=node.getElementsByTagName?node.getElementsByTagName('*'):[];
 for(i=0;i<kids.length;i++)all.push(kids[i]);
 for(i=0;i<all.length;i++){
  if(!all[i].getAttributeNames)continue;
  names=all[i].getAttributeNames();
  for(j=0;j<names.length;j++){
   if(!HANDLER_NAMES[names[j]])continue;
   handlerAttr(all[i],names[j],String(OWN_GET.call(all[i],names[j])));}}
 return node;}
(function(){
 var setA=P.setAttribute,rmA=P.removeAttribute;
 /* only a name beginning "on" can be a handler's: lower-casing every
    name a page set was most of this layer's time */
 function maybeOn(n){
  return typeof n!=='string'||(n.length>2&&(n.charCodeAt(0)|32)===111&&
   (n.charCodeAt(1)|32)===110);}
 /* the layers under the outermost call on with the arguments named, not
    with apply(this,arguments), which made an arguments object and an
    argument list at each (VitaSurf); the outermost has checked them */
 P.setAttribute=function(n,v){
  var r=setA.call(this,n,v),name;
  if(maybeOn(n)&&HANDLER_NAMES[name=String(n).toLowerCase()])
   handlerAttr(this,name,String(v));
  return r;};
 P.removeAttribute=function(n){
  var name;
  if(maybeOn(n)&&HANDLER_NAMES[name=String(n).toLowerCase()])
   handlerAttr(this,name,null);
  return rmA.call(this,n);};})();
/* The body's window-reflecting handlers are the window's: body.onload =
   f installs on the window, which is how a lot of pages register one,
   and reading it back gives what the window has. Only body and frameset
   forward; on any other element the property is its own. */
var FORWARDED=('blur error focus load resize scroll afterprint beforeprint '+
 'beforeunload hashchange languagechange message messageerror offline '+
 'online pagehide pageshow popstate rejectionhandled storage '+
 'unhandledrejection unload').split(' ');
FORWARDED.forEach(function(type){
 var prop='on'+type,d=Object.getOwnPropertyDescriptor(P,prop);
 if(!d||!d.get)return;
 function forwards(el){
  var t=el&&el.tagName;
  return t==='BODY'||t==='FRAMESET';}
 Object.defineProperty(P,prop,{configurable:true,enumerable:true,
  get:function(){return forwards(this)?W[prop]:d.get.call(this);},
  set:function(f){if(forwards(this))W[prop]=f;else d.set.call(this,f);}});});

/* --- the event interfaces, with the fields handlers read ---------------- */
function UIEventC(type,init){Event.call(this,type,init);init=init||{};
 if(init.view!==undefined&&init.view!==null&&!(typeof init.view==='object'&&init.view.window===init.view))
  throw new TypeError("Failed to construct 'UIEvent': Failed to read the 'view' property from 'UIEventInit': Failed to convert value to 'Window'.");
 this.detail=init.detail||0;
 /* the default view is null, not the window: a UIEvent nobody gave a
    view to has none */
 this.view=init.view!==undefined&&init.view!==null?init.view:null;
 this.which=0;}
UIEventC.prototype=Object.create(Event.prototype);
/* The fields these declare, so an interface built on one inherits them
   -- a FocusEvent has view and detail, and had neither. */
/* the fields an event class has, for the classes made from it */
var FIELDS_OF=new WeakMap();
FIELDS_OF.set(UIEventC,{view:null,detail:0,which:0});
UIEventC.prototype.initUIEvent=function(t,b,c,v,d){
 if(evInit(this,arguments.length,'initUIEvent','UIEvent',t,b,c)){this.view=v||null;this.detail=d|0;}};
/* where a mouse event is, in whole pixels; a pointer event has parts of one */
var MOUSE_AT=['screenX','screenY','clientX','clientY','movementX','movementY'];
function MouseEventC(type,init){UIEventC.call(this,type,init);init=init||{};
 MOUSE_AT.forEach(function(k){this[k]=Math.floor(init[k]||0);},this);
 this.button=init.button||0;this.buttons=init.buttons||0;
 /* the button counted from 1, or 0 for the browser's own of a pointer that
    moves with none held */
 this.which=init.which===0?0:this.button+1;
 this.ctrlKey=!!init.ctrlKey;this.shiftKey=!!init.shiftKey;
 this.altKey=!!init.altKey;this.metaKey=!!init.metaKey;
 this.relatedTarget=init.relatedTarget||null;}
MouseEventC.prototype=Object.create(UIEventC.prototype);
FIELDS_OF.set(MouseEventC,{view:null,detail:0,which:0,
 screenX:0,screenY:0,clientX:0,clientY:0,movementX:0,movementY:0,
 button:0,buttons:0,relatedTarget:null,
 ctrlKey:false,shiftKey:false,altKey:false,metaKey:false});
MouseEventC.prototype.getModifierState=function(k){
 return k==='Control'?this.ctrlKey:k==='Shift'?this.shiftKey:
        k==='Alt'?this.altKey:k==='Meta'?this.metaKey:false;};
MouseEventC.prototype.initMouseEvent=function(t,b,c,v,d,sx,sy,x,y,ctrl,alt,shift,meta,button,rel){
 if(!evInit(this,arguments.length,'initMouseEvent','MouseEvent',t,b,c))return;
 this.view=v||null;this.detail=d|0;this.screenX=sx|0;this.screenY=sy|0;this.clientX=x|0;this.clientY=y|0;
 this.ctrlKey=!!ctrl;this.altKey=!!alt;this.shiftKey=!!shift;this.metaKey=!!meta;
 this.button=button|0;this.relatedTarget=rel||null;};
function KeyboardEventC(type,init){UIEventC.call(this,type,init);init=init||{};
 this.key=init.key||'';this.code=init.code||'';this.which=init.which||0;
 this.keyCode=init.keyCode||0;this.charCode=init.charCode||0;
 this.location=init.location||0;this.repeat=!!init.repeat;this.isComposing=!!init.isComposing;
 this.ctrlKey=!!init.ctrlKey;this.shiftKey=!!init.shiftKey;
 this.altKey=!!init.altKey;this.metaKey=!!init.metaKey;}
KeyboardEventC.prototype=Object.create(UIEventC.prototype);
FIELDS_OF.set(KeyboardEventC,{view:null,detail:0,which:0,
 key:'',code:'',keyCode:0,charCode:0,location:0,repeat:false,
 isComposing:false,
 ctrlKey:false,shiftKey:false,altKey:false,metaKey:false});
KeyboardEventC.prototype.getModifierState=MouseEventC.prototype.getModifierState;
KeyboardEventC.prototype.initKeyboardEvent=function(t,b,c,v,key,loc,ctrl,alt,shift,meta){
 if(!evInit(this,arguments.length,'initKeyboardEvent','KeyboardEvent',t,b,c))return;
 /* the fifth is what a key was once called, which key does not have */
 this.view=v||null;this.key='';this.location=loc|0;
 this.ctrlKey=!!ctrl;this.altKey=!!alt;this.shiftKey=!!shift;this.metaKey=!!meta;};
/* Event itself: the members a handler reads that were not there. */
/* NONE until a dispatch puts the event in a phase. It used to read
   AT_TARGET always, so an untouched event claimed to be mid-dispatch. */
Object.defineProperty(Event.prototype,'eventPhase',{configurable:true,enumerable:true,
 get:function(){return this._phase===undefined?0:this._phase;},
 set:NV.__vitaOwnSetter(function(v){this._phase=v|0;})});
/* one a script made says what it was made with; the browser's own
   events leave shadow trees */
Object.defineProperty(Event.prototype,'composed',{configurable:true,get:function(){
 var c=this[COMPOSED];return c!==undefined?c:true;}});
Object.defineProperty(Event.prototype,'srcElement',{configurable:true,get:function(){return this.target;}});
Object.defineProperty(Event.prototype,'returnValue',{configurable:true,
 get:function(){return !this._defaultPrevented;},set:function(v){if(!v)this.preventDefault();}});
/* A real flag, not a constant false: the C side reads it back after each
 * listener and stops libdom's propagation with it, so a stub here is
 * what made stopPropagation do nothing. Setting it false does not
 * restart propagation, which is what the specification says. */
Object.defineProperty(Event.prototype,'cancelBubble',{configurable:true,
 get:function(){return !!this.__cancelBubble;},
 set:function(v){if(v)this.__cancelBubble=true;}});
/* From the node the event was sent to, which a listener outside its
   shadow tree sees as the host, out through the shadow roots it leaves.
   A closed tree's nodes are left out for a listener outside it. */
Event.prototype.composedPath=function(){
 var out=[],n=this.__vsOrigin||this._target,ct=this._currentTarget,h,x;
 if(ct===null)return out;	/* no dispatch is on */
 function inside(c,r){for(;c;c=c.parentNode||shadowHost(c))if(c===r)return true;return false;}
 while(n){
  out.push(n);
  if(n.nodeType===11&&(h=shadowHost(n))){
   if(!this.composed)break;
   if(SH_HOST(n,true)&&!inside(ct,n))out=[];
   n=h;}
  else n=n.parentNode;}
 if(out[out.length-1]!==D&&out[out.length-1]===D.documentElement)out.push(D);
 if(out[out.length-1]===D)out.push(W);
 return out;};

/* the same, whatever a page has put in its place */
var pathOf=Function.prototype.call.bind(Event.prototype.composedPath);

/* MessageChannel, which schedulers use to get a macrotask: React and
 * YouTube's player both post to a port instead of calling setTimeout(0),
 * because a real browser clamps nested timeouts and does not clamp this.
 * Each message is a task of its own (NV.__vitaQueueTask), with no
 * timer's wait: delivery stays asynchronous and ordered, which is what
 * the schedulers depend on, and each had waited a timer's 10 ms. */
/* As the HTML standard has them (VitaSurf): what a port is sent waits in
 * its queue until the port is started, which setting onmessage does and
 * addEventListener does not, so a message sent before the other side
 * listens is not lost; ports can be handed on in a transfer list, and
 * arrive in the event's ports. */
function portList(t){
 var out=[],i;
 if(t&&typeof t.length==='number')
  for(i=0;i<t.length;i++)if(t[i]&&t[i].__vsPort)out.push(t[i]);
 return out;}
/* a transferred port arrives as a new port of the receiving realm, which
   takes over the old one's entanglement and queue; the old one is left
   neutered, as a transfer leaves it */
function portMove(list,make){
 return list.map(function(o){
  var n=(make||portMake)();
  n._peer=o._peer;if(o._peer)o._peer._peer=n;
  n._q=o._q;o._peer=null;o._q=[];o._started=false;
  return n;});}
NV.__vitaPortMove=portMove;
function MessagePort(){throw new TypeError("Failed to construct 'MessagePort': Illegal constructor");}
MessagePort.prototype=Object.create(EventTarget.prototype,
 {constructor:{value:MessagePort,writable:true,configurable:true}});
function portMake(){
 var p=Object.create(MessagePort.prototype);
 p._peer=null;p._q=[];p._started=false;p.__vsPort=true;p._flush=portFlush;p._make=portMake;
 return p;}
/* in the port's own realm, whichever posts to it */
function portFlush(){
 var p=this;
 if(!p._started||!p._q.length)return;
 NV.__vitaQueueTask(function(){
  var m=p._q.shift();
  if(!m)return;
  /* a MessageEvent, as the browser's is: it had been an object made
     up for it, every field its own (VitaSurf) */
  etFire(p,uaEvent(new REAL.MessageEvent('message',{data:m.data,ports:m.ports})));
  p._flush();});}
MessagePort.prototype.postMessage=function(data,transfer){
 needArgs(arguments.length,1,'postMessage','MessagePort');
 var p=this._peer,m=NV.__vitaCloneFor(data,transfer,p?p._make:undefined);
 if(!p)return;
 p._q.push(m);
 p._flush();};
handlersOn(MessagePort.prototype,'message messageerror close');
(function(){
 /* setting onmessage starts the port, which a listener added does not */
 var d=Object.getOwnPropertyDescriptor(MessagePort.prototype,'onmessage');
 Object.defineProperty(MessagePort.prototype,'onmessage',{configurable:true,enumerable:true,
  get:d.get,set:function(f){d.set.call(this,f);this._started=true;this._flush();}});})();
MessagePort.prototype.start=function(){this._started=true;this._flush();};
MessagePort.prototype.close=function(){
 if(this._peer)this._peer._peer=null;
 this._peer=null;this._q=[];};
function MessageChannel(){this.port1=portMake();this.port2=portMake();this.port1._peer=this.port2;this.port2._peer=this.port1;}
W.MessageChannel=MessageChannel;W.MessagePort=MessagePort;
W.MessageEvent=REAL.MessageEvent||Event;
/* The three with real fields; the aliases above stay plain Events. */
W.UIEvent=UIEventC;W.MouseEvent=MouseEventC;W.KeyboardEvent=KeyboardEventC;
/* their names, for Object.prototype.toString, as a browser's give */
[['Event',Event],['CustomEvent',CustomEvent],['UIEvent',UIEventC],
 ['MouseEvent',MouseEventC],['KeyboardEvent',KeyboardEventC]].forEach(function(p){
 if(!Object.prototype.hasOwnProperty.call(p[1].prototype,Symbol.toStringTag))
  Object.defineProperty(p[1].prototype,Symbol.toStringTag,{configurable:true,value:p[0]});});
/* These carry a mouse's or a key's fields, so give them those. */
W.WheelEvent=W.PointerEvent=W.DragEvent=MouseEventC;
W.FocusEvent=UIEventC;W.InputEvent=UIEventC;
if(!W.queueMicrotask)W.queueMicrotask=function(f){Promise.resolve().then(f);};
if(!W.structuredClone)W.structuredClone=function(v){try{return JSON.parse(JSON.stringify(v));}catch(e){return v;}};
/* MutationObserver is implemented further down, against the mutations
   qjs.c reports. */
/* ResizeObserver is implemented further down, beside IntersectionObserver */
W.PerformanceObserver=function(){};
REAL.PerformanceObserver.prototype.observe=REAL.PerformanceObserver.prototype.unobserve=
 REAL.PerformanceObserver.prototype.disconnect=function(){};
/* IntersectionObserver is implemented further down, against the page's
   own geometry; it decides whether a lazily built list ever appears. */
/* atob by the forgiving-base64 rules (VitaSurf): padding may be left
   off, and anything else wrong throws. Home Assistant reads its login
   state from a query string whose parser drops the "=" padding, and the
   old decoder turned the missing padding into NUL bytes, so JSON.parse
   of the state threw and the app never asked for its token. */
/* the decoding and encoding are done in C where the natives are there
   (VitaSurf): this loop was a quarter of Cloudflare's challenge script
   on the Vita */
var ATOB=NV.__vitaAtob,BTOA=NV.__vitaBtoa,FROM_BASE64=Uint8Array.fromBase64;
try{delete NV.__vitaAtob;delete NV.__vitaBtoa;}catch(e){}
W.atob=function(s){
 if(arguments.length<1)
  throw new TypeError("Failed to execute 'atob' on 'Window': 1 argument required, but only 0 present.");
 if(typeof ATOB==='function'){
  var r=ATOB(String(s));
  if(r===null)
   throw new DOMException("Failed to execute 'atob' on 'Window': The string to be decoded is not correctly encoded.",'InvalidCharacterError');
  return r;}
 var A='ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/',
     o='',i,n=0,bits=0,c;
 s=String(s).replace(/[\t\n\f\r ]/g,'');
 if(s.length%4===0)s=s.replace(/==?$/,'');
 if(s.length%4===1||/[^A-Za-z0-9+\/]/.test(s))
  throw new DOMException("Failed to execute 'atob' on 'Window': The string to be decoded is not correctly encoded.",'InvalidCharacterError');
 for(i=0;i<s.length;i++){
  c=A.indexOf(s.charAt(i));
  n=(n<<6)|c;bits+=6;
  if(bits>=8){bits-=8;o+=String.fromCharCode((n>>bits)&255);}}
 return o;};
W.btoa=function(s){
 if(arguments.length<1)
  throw new TypeError("Failed to execute 'btoa' on 'Window': 1 argument required, but only 0 present.");
 s=String(s);
 if(typeof BTOA==='function'){
  var r=BTOA(s);
  if(r!==null)return r;}
 if(/[^\u0000-\u00ff]/.test(s))throw new DOMException("Failed to execute 'btoa' on 'Window': The string to be encoded contains characters outside of the Latin1 range.",'InvalidCharacterError');var A='ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/',o='',i=0;while(i<s.length){var a=s.charCodeAt(i++),b=s.charCodeAt(i++),c=s.charCodeAt(i++);var n=(a<<16)|((b||0)<<8)|(c||0);o+=A.charAt((n>>18)&63)+A.charAt((n>>12)&63)+(isNaN(b)?'=':A.charAt((n>>6)&63))+(isNaN(c)?'=':A.charAt(n&63));}return o;};
/* a page makes one with new alone (interfaces.js says it of the others) */
function needsNew(made,name){
 if(made===undefined&&!(NV.__vitaFromPrelude&&NV.__vitaFromPrelude(1)))throw new TypeError("Failed to construct '"+name+
  "': Please use the 'new' operator, this DOM object constructor cannot be called as a function.");}
function Image(w,h){
 needsNew(new.target,'Image');
 var i=OWN_MAKE.call(document,'img');
 if(w!==undefined)OWN_SET.call(i,'width',String(w>>>0));
 if(h!==undefined)OWN_SET.call(i,'height',String(h>>>0));
 return i;}
W.Image=Image;
/* The other two legacy element constructors. new Audio() is how a page
   makes a sound without markup, and a page that calls it and gets a
   ReferenceError stops there: YouTube's player set-up did, so nothing
   after it ran. The argument is a source URL, as for <audio src>. */
function Audio(src){needsNew(new.target,'Audio');var a=OWN_MAKE.call(document,'audio');
 a.preload='auto';
 if(src!==undefined&&src!==null)OWN_SET.call(a,'src',String(src));
 return a;}
W.Audio=Audio;
URL.createObjectURL=GAP('URL.createObjectURL',function(){return 'blob:';});URL.revokeObjectURL=function(){};
/* A dynamic import() in page code arrives here (qjs.c's import hook
 * passes the importing script's name as base). QuickJS loads modules
 * synchronously and can only compile source that has arrived, so wait
 * for the module first, then import it for real. */
NV.__vitaImport=function(base,spec){
 return new Promise(function(res,rej){
  var t0=Date.now();
  function waitFor(b,sp,then){
   (function poll(){
    var st;
    try{st=NV.__vitaModuleState(String(b),String(sp));}catch(e){rej(e);return;}
    if(st.state!=='arriving'){then(st.url);return;}
    if(Date.now()-t0>120000){rej(new TypeError('import of '+st.url+' timed out'));return;}
    setTimeout(poll,60);
   })();
  }
  waitFor(base,spec,function attempt(url){
   import(url).then(res,function(e){
    /* the module is here but one it imports is not: wait for that one
     * and try again, until the loader names nothing more */
    var m=/could not load module '([^']+)'/.exec(String(e&&e.message));
    if(m&&m[1]!==url&&Date.now()-t0<120000)waitFor(m[1],m[1],function(){attempt(url);});
    else rej(e);
   });
  });
 });
};
W.crypto={getRandomValues:function(a){for(var i=0;i<a.length;i++)a[i]=Math.floor(Math.random()*4294967296);return a;},randomUUID:function(){return 'xxxxxxxx-xxxx-4xxx-yxxx-xxxxxxxxxxxx'.replace(/[xy]/g,function(c){var r=Math.random()*16|0;return (c==='x'?r:(r&3|8)).toString(16);});},subtle:{}};
function pad2(n){return (n<10?'0':'')+n;}
W.Intl={DateTimeFormat:function(loc,opt){opt=opt||{};this.format=function(d){d=d instanceof Date?d:new Date(d===undefined?Date.now():d);var s=d.getFullYear()+'-'+pad2(d.getMonth()+1)+'-'+pad2(d.getDate());if(opt.hour||opt.minute||opt.timeStyle||opt.second)s=(opt.year||opt.month||opt.day||opt.dateStyle?s+' ':'')+pad2(d.getHours())+':'+pad2(d.getMinutes())+(opt.second||opt.timeStyle?':'+pad2(d.getSeconds()):'');return s;};this.formatToParts=function(d){return [{type:'literal',value:this.format(d)}];};this.resolvedOptions=function(){return {locale:'en-US',timeZone:opt.timeZone||'UTC',calendar:'gregory',numberingSystem:'latn'};};},NumberFormat:function(loc,opt){opt=opt||{};this.format=function(n){n=Number(n);var f=opt.maximumFractionDigits!==undefined?opt.maximumFractionDigits:(opt.style==='currency'?2:3);var s=n.toFixed(Math.min(f,20));if(s.indexOf('.')>=0&&opt.minimumFractionDigits===undefined)s=s.replace(/\.?0+$/,'');var parts=s.split('.');parts[0]=parts[0].replace(/\B(?=(\d{3})+(?!\d))/g,',');s=parts.join('.');if(opt.style==='percent')s=(n*100).toFixed(0)+'%';if(opt.style==='currency')s=(opt.currency||'')+' '+s;return s;};this.formatToParts=function(n){return [{type:'integer',value:this.format(n)}];};this.resolvedOptions=function(){return {locale:'en-US'};};},Collator:function(){this.compare=function(a,b){a=String(a);b=String(b);return a<b?-1:a>b?1:0;};this.resolvedOptions=function(){return {locale:'en-US'};};},PluralRules:function(){this.select=function(n){return Number(n)===1?'one':'other';};},RelativeTimeFormat:function(){this.format=function(v,u){v=Number(v);var a=Math.abs(v);u=String(u).replace(/s$/,'');return v<0?a+' '+u+(a===1?'':'s')+' ago':'in '+a+' '+u+(a===1?'':'s');};},ListFormat:function(){this.format=function(l){return Array.prototype.join.call(l,', ');};},getCanonicalLocales:function(l){return [].concat(l||[]);},supportedValuesOf:function(){return [];}};
/* Immich's language picker names every locale through DisplayNames at
 * module load, and its layout builds a Locale; without them the whole
 * page was a rejected promise. English names for the common codes, the
 * code itself for the rest. */
var LANG_NAMES={af:'Afrikaans',ar:'Arabic',bg:'Bulgarian',bn:'Bengali',bs:'Bosnian',ca:'Catalan',cs:'Czech',cy:'Welsh',da:'Danish',de:'German',el:'Greek',en:'English',eo:'Esperanto',es:'Spanish',et:'Estonian',eu:'Basque',fa:'Persian',fi:'Finnish',fr:'French',fy:'Western Frisian',ga:'Irish',gl:'Galician',he:'Hebrew',hi:'Hindi',hr:'Croatian',hu:'Hungarian',hy:'Armenian',id:'Indonesian',is:'Icelandic',it:'Italian',ja:'Japanese',ka:'Georgian',kk:'Kazakh',km:'Khmer',ko:'Korean',lb:'Luxembourgish',lt:'Lithuanian',lv:'Latvian',mk:'Macedonian',ml:'Malayalam',mn:'Mongolian',mr:'Marathi',ms:'Malay',nb:'Norwegian Bokmål',ne:'Nepali',nl:'Dutch',nn:'Norwegian Nynorsk',no:'Norwegian',pl:'Polish',pt:'Portuguese',ro:'Romanian',ru:'Russian',si:'Sinhala',sk:'Slovak',sl:'Slovenian',sq:'Albanian',sr:'Serbian',sv:'Swedish',ta:'Tamil',te:'Telugu',th:'Thai',tr:'Turkish',uk:'Ukrainian',ur:'Urdu',vi:'Vietnamese',zh:'Chinese'};
var REGION_NAMES={US:'United States',GB:'United Kingdom',DE:'Germany',FR:'France',ES:'Spain',IT:'Italy',BR:'Brazil',PT:'Portugal',CN:'China',TW:'Taiwan',HK:'Hong Kong',JP:'Japan',KR:'South Korea',RU:'Russia',IN:'India',CA:'Canada',AU:'Australia',NL:'Netherlands',SE:'Sweden',NO:'Norway',DK:'Denmark',FI:'Finland',PL:'Poland',CZ:'Czechia',AT:'Austria',CH:'Switzerland',BE:'Belgium',MX:'Mexico',AR:'Argentina',TR:'Türkiye',UA:'Ukraine',GR:'Greece',IL:'Israel',IR:'Iran',SA:'Saudi Arabia',EG:'Egypt',ZA:'South Africa',NZ:'New Zealand',IE:'Ireland',HU:'Hungary',RO:'Romania',BG:'Bulgaria',HR:'Croatia',RS:'Serbia',SK:'Slovakia',SI:'Slovenia',LT:'Lithuania',LV:'Latvia',EE:'Estonia',ID:'Indonesia',MY:'Malaysia',TH:'Thailand',VN:'Vietnam',PH:'Philippines',SG:'Singapore',PK:'Pakistan',BD:'Bangladesh',NP:'Nepal',LK:'Sri Lanka',KH:'Cambodia',MN:'Mongolia',KZ:'Kazakhstan',GE:'Georgia',AM:'Armenia',IS:'Iceland',LU:'Luxembourg'};
W.Intl.DisplayNames=function(loc,opt){opt=opt||{};var type=opt.type||'language',fb=opt.fallback||'code';
 this.of=function(code){code=String(code);var out;
  if(type==='language'){var m=/^([A-Za-z]+)(?:[-_]([A-Za-z]{4}))?(?:[-_]([A-Za-z0-9]{2,3}))?/.exec(code);var l=m?m[1].toLowerCase():code.toLowerCase();out=LANG_NAMES[l];if(out&&m&&m[3]){var r=REGION_NAMES[m[3].toUpperCase()];out=out+' ('+(r||m[3].toUpperCase())+')';}else if(out&&m&&m[2]){out=out+' ('+(m[2]==='Hans'?'Simplified':m[2]==='Hant'?'Traditional':m[2])+')';}}
  else if(type==='region')out=REGION_NAMES[code.toUpperCase()];
  else if(type==='script')out={Latn:'Latin',Cyrl:'Cyrillic',Hans:'Simplified Han',Hant:'Traditional Han',Arab:'Arabic'}[code];
  else if(type==='currency')out={USD:'US Dollar',EUR:'Euro',GBP:'British Pound',JPY:'Japanese Yen'}[code.toUpperCase()];
  if(out===undefined)return fb==='none'?undefined:code;return out;};
 this.resolvedOptions=function(){return {locale:'en-US',style:opt.style||'long',type:type,fallback:fb};};};
W.Intl.Locale=function(tag,opt){tag=String(tag).replace(/_/g,'-');opt=opt||{};var p=tag.split('-');this.language=(opt.language||p[0]||'en').toLowerCase();var i=1;this.script=opt.script;this.region=opt.region;if(p[i]&&p[i].length===4){this.script=this.script||p[i];i++;}if(p[i]&&(p[i].length===2||p[i].length===3)){this.region=this.region||p[i].toUpperCase();i++;}this.baseName=this.language+(this.script?'-'+this.script:'')+(this.region?'-'+this.region:'');this.calendar=opt.calendar;this.numberingSystem=opt.numberingSystem;this.hourCycle=opt.hourCycle;this.toString=function(){return this.baseName;};this.maximize=function(){return this;};this.minimize=function(){return this;};this.getTextInfo=function(){return {direction:/^(ar|he|fa|ur|yi)$/.test(this.language)?'rtl':'ltr'};};this.getWeekInfo=function(){return {firstDay:1,weekend:[6,7],minimalDays:1};};};
W.Intl.Segmenter=function(loc,opt){var gran=(opt&&opt.granularity)||'grapheme';this.segment=function(str){str=String(str);var segs=[],i=0,re=gran==='word'?/(\s+|[^\s]+)/g:gran==='sentence'?/[^.!?]+[.!?]*\s*/g:/[\s\S]/gu;var m;while((m=re.exec(str))!==null){segs.push({segment:m[0],index:m.index,input:str,isWordLike:gran==='word'?!/^\s+$/.test(m[0]):undefined});if(m[0]==='')re.lastIndex++;}segs.containing=function(ix){for(var k=0;k<segs.length;k++)if(ix>=segs[k].index&&ix<segs[k].index+segs[k].segment.length)return segs[k];return undefined;};return segs;};this.resolvedOptions=function(){return {locale:'en-US',granularity:gran};};};
['DateTimeFormat','NumberFormat','Collator','PluralRules','RelativeTimeFormat','ListFormat','DisplayNames','Segmenter'].forEach(function(k){W.Intl[k].supportedLocalesOf=function(){return ['en-US'];};});
Date.prototype.toLocaleDateString=function(){return new Intl.DateTimeFormat(undefined,{year:1,month:1,day:1}).format(this);};Date.prototype.toLocaleTimeString=function(){return new Intl.DateTimeFormat(undefined,{hour:1,minute:1,second:1}).format(this);};Date.prototype.toLocaleString=function(){return new Intl.DateTimeFormat(undefined,{year:1,month:1,day:1,hour:1,minute:1,second:1}).format(this);};
function Option(t,v,dflt,on){needsNew(new.target,'Option');var o=OWN_MAKE.call(document,'option');if(t!==undefined&&t!=='')o.textContent=t;if(v!==undefined)OWN_SET.call(o,'value',v);if(dflt)OWN_SET.call(o,'selected','');if(on)NV.__vitaSelected(o,true);else if(dflt)NV.__vitaSelected(o,null);return o;}W.Option=Option;

/* A data: URL's media type and bytes, or null when it is not one. */
function dataURL(u){
 var at,meta,b64,body,out,i,n,k,c,s,HEX=/^[0-9a-fA-F]{2}$/;
 u=String(u);
 if(!/^data:/i.test(u))return null;
 at=u.indexOf(',');
 if(at<0)return null;
 meta=u.slice(5,at);b64=/;\s*base64\s*$/i.test(meta);
 if(b64)meta=meta.replace(/;\s*base64\s*$/i,'');
 meta=meta.replace(/^\s+|\s+$/g,'')||'text/plain;charset=US-ASCII';
 body=u.slice(at+1);
 if(b64){
  /* straight to bytes, atob() deciding what is not base64 */
  try{s=body.indexOf('%')<0?body:decodeURIComponent(body);
   try{out=FROM_BASE64.call(Uint8Array,s);}
   catch(e){s=W.atob(s);out=new Uint8Array(s.length);
    for(i=0;i<s.length;i++)out[i]=s.charCodeAt(i)&255;}
  }catch(e){return null;}}
 else{
  /* encoded whole, so a character outside the basic plane is not split
     in two, and the escapes made bytes where they stand */
  out=new REAL.TextEncoder().encode(body);
  at=out.indexOf(37);
  if(at>=0){
   for(i=k=at,n=out.length;i<n;k++){
    c=out[i];
    if(c===37&&i+2<n&&HEX.test(s=String.fromCharCode(out[i+1],out[i+2]))){
     c=parseInt(s,16);i+=3;}
    else i++;
    out[k]=c;}
   out=out.slice(0,k);}}
 return {type:meta,bytes:out.buffer};}
/* --- XMLHttpRequest and fetch over NV.__vitaFetch (qjs.c) --- */
function headerMap(raw){
 var m=new Map();
 raw.split('\n').forEach(function(l){
  var i=l.indexOf(':'),k=l.slice(0,i).trim().toLowerCase(),v=l.slice(i+1).trim();
  if(i>0)m.set(k,m.has(k)?m.get(k)+', '+v:v);});
 return m;}
function XMLHttpRequest(){this.readyState=0;this.status=0;this.statusText='';this._bytes=null;this._tx=undefined;this._rv=undefined;this.responseType='';this.responseURL='';this.timeout=0;this.withCredentials=false;this._h={};this._sent=false;this._id=0;this._rh='';this.upload=XHR_UPLOAD?Object.create(XHR_UPLOAD):new EventTarget();}
var XHR_UPLOAD=null;
/* a request's method: one of the usual six in any case is that one, and
   three are the browser's own */
var HTTP_TOKEN=/^[!#$%&'*+.^_`|~0-9A-Za-z-]+$/;
function httpMethod(m,why){
 m=String(m);
 if(!HTTP_TOKEN.test(m)){
  why+="'"+m+"' is not a valid HTTP method.";
  throw why.indexOf("'open'")>0?new DOMException(why,'SyntaxError'):new TypeError(why);}
 if(/^(connect|trace|track)$/i.test(m)){
  why+="'"+m+"' HTTP method is unsupported.";
  throw why.indexOf("'open'")>0?new DOMException(why,'SecurityError'):new TypeError(why);}
 return /^(delete|get|head|options|post|put)$/i.test(m)?m.toUpperCase():m;}
XMLHttpRequest.prototype={
UNSENT:0,OPENED:1,HEADERS_RECEIVED:2,LOADING:3,DONE:4,
open:function(m,u,async){
 var sync=arguments.length>2&&!async,why="Failed to execute 'open' on 'XMLHttpRequest': ";
 if(arguments.length<2)throw new TypeError(why+'2 arguments required, but only '+arguments.length+' present.');
 m=httpMethod(m,why);u=String(u);
 try{new URL(u,D.baseURI);}catch(e){throw new DOMException(why+'Invalid URL','SyntaxError');}
 if(sync&&!NV.__vitaWorkerClose){
  if(this.timeout)throw new DOMException(why+'Synchronous requests from a document must not set a timeout.','InvalidAccessError');
  if(this.responseType)throw new DOMException(why+'Synchronous requests from a document must not set a response type.','InvalidAccessError');}
 if(this._id){NV.__vitaFetchAbort(this._id);this._id=0;}
 this._sent=false;this._sync=sync;this._m=m;this._u=u;this._h={};this._bytes=null;this._tx=undefined;this._rv=undefined;
 if(this.readyState!==1)this._set(1);},
setRequestHeader:function(k,v){
 if(this.readyState!==1||this._sent)throw new DOMException("Failed to execute 'setRequestHeader' on 'XMLHttpRequest': The object's state must be OPENED.",'InvalidStateError');
 k=String(k);v=String(v).trim();var l=k.toLowerCase();
 if(!HTTP_TOKEN.test(k))throw new DOMException("Failed to execute 'setRequestHeader' on 'XMLHttpRequest': '"+k+"' is not a valid HTTP header field name.",'SyntaxError');
 if(/[\0\r\n]/.test(v))throw new DOMException("Failed to execute 'setRequestHeader' on 'XMLHttpRequest': '"+v+"' is not a valid HTTP header field value.",'SyntaxError');
 /* the browser's own: a page may not set them, and is not told */
 if(headerForbidden(l))return;
 for(var o in this._h)if(HAS.call(this._h,o))if(o.toLowerCase()===l){this._h[o]+=', '+v;return;}this._h[k]=v;},
_has:function(k){k=k.toLowerCase();for(var o in this._h)if(HAS.call(this._h,o))if(o.toLowerCase()===k)return true;return false;},
/* a trusted event, a ProgressEvent for all but readystatechange, with
   what has come of what is to: it had been an object made up for it */
_emit:function(t,on,n,len){
 etFire(on||this,uaEvent(t==='readystatechange'?new Event(t):
  new REAL.ProgressEvent(t,{lengthComputable:!!len,loaded:n||0,total:len||0})));},
_set:function(s){this.readyState=s;this._emit('readystatechange');},
/* the body and the Content-Type it implies, as the Fetch standard
   extracts a body: text is text/plain, a blob its own type, bytes none;
   the page's own Content-Type wins */
_body:function(b){var x=bodyOf(b),type=x.type,data=x.data;
 if(this._m!=='GET'&&this._m!=='HEAD'&&!this._has('Content-Type')){
  /* an empty value takes the network layer's own default away */
  this._h['Content-Type']=type||'';}
 return data;},
send:function(body){
 if(this.readyState!==1||this._sent)throw new DOMException("Failed to execute 'send' on 'XMLHttpRequest': The object's state must be OPENED.",'InvalidStateError');
 var self=this,data=this._body(body),hs=[],k,turn=this._turn=(this._turn||0)+1,
  up=this._m!=='GET'&&this._m!=='HEAD'&&data!==null&&ETL.has(this.upload)?this.upload:null,
  size=up===null?0:typeof data==='string'?new REAL.TextEncoder().encode(data).length:data.byteLength;
 for(k in this._h)if(HAS.call(this._h,k))hs.push(this._h[k]===''?k+':':k+': '+this._h[k]);
 this._sent=true;
 /* what a synchronous one's end is told by is the return from here */
 var sync=this._sync,failed=false;
 if(!sync){
  this._emit('loadstart');
  if(up)this._emit('loadstart',up,0,size);}
 /* a listener may have opened it again, or let it go */
 if(this.readyState!==1||this._turn!==turn||!this._sent)return;
 /* its pieces, for one that is listened to while they come (VitaSurf): what
    a page that shows an answer as it is written reads. Kept until the end,
    when they are one */
 var parts=null,got=0,total=0;
 function partial(status,headers,bytes,reason,url,how){
  if(self._turn!==turn)return;
  if(!parts){
   parts=[];self.status=status;self.statusText=reason;self._rh=headers;self.responseURL=url;self._redir=how;
   self._tx='';self._dec=xhrDecoder(self);
   total=self.getResponseHeader('content-encoding')?0:+self.getResponseHeader('content-length')||0;
   if(up){self._emit('progress',up,size,size);self._emit('load',up,size,size);self._emit('loadend',up,size,size);}
   self._set(2);if(self._turn!==turn)return;}
  if(!bytes.byteLength)return;
  parts.push(bytes);got+=bytes.byteLength;
  if(got>8388608&&got>NV.__vitaMaxBody()){NV.__vitaFetchAbort(self._id);done(0,'',new ArrayBuffer(0),'response too large','');return;}
  self._bytes=bytes;self._tx+=self._dec.decode(bytes,{stream:true});
  self._set(3);if(self._turn!==turn)return;
  self._emit('progress',null,got,total);}
 /* the body arrives as bytes; text is a decode of them, and a
    response that is not text keeps every byte it was sent */
 var done=function(status,headers,bytes,err,url,how,reason){
  if(self._turn!==turn)return;
  self._redir=how|0;
  self._id=0;self._sent=false;self._rh=headers||'';self.responseURL=url||self._u;
  var n,len,why;
  if(err){
   why=err==='timeout'?'timeout':'error';
   self.status=0;self.statusText='';self._bytes=null;self._tx=undefined;self._rv=undefined;self.responseURL='';self._rh='';
   if(sync){self.readyState=4;failed=true;return;}
   self._set(4);
   if(up){self._emit(why,up);self._emit('loadend',up);}
   self._emit(why);self._emit('loadend');return;}
  if(parts){if(bytes.byteLength)parts.push(bytes);bytes=joinParts(parts.length?parts:[bytes]);}
  if(up&&!sync&&!parts){self._emit('progress',up,size,size);self._emit('load',up,size,size);self._emit('loadend',up,size,size);}
  self.status=status;self.statusText=reason||'';
  self._bytes=bytes instanceof ArrayBuffer?bytes:new ArrayBuffer(0);
  self._tx=undefined;self._rv=undefined;
  n=self._bytes.byteLength;
  /* how much is to come is known when it is said and not compressed */
  len=/^\d+$/.test(self.getResponseHeader('content-length')||'')&&!self.getResponseHeader('content-encoding')?n:0;
  if(sync)up=null;
  else if(!parts){self._set(2);if(self._turn!==turn)return;}
  if(n&&!sync&&n>got){self._set(3);if(self._turn!==turn)return;self._emit('progress',null,n,len);if(self._turn!==turn)return;}
  self._set(4);if(self._turn!==turn)return;
  self._emit('load',null,n,len);if(self._turn!==turn)return;
  self._emit('loadend',null,n,len);};
 /* a data: URL is its own response (VitaSurf): Web Awesome's icons
    fetch their SVG from one, and the network layer refused them */
 if(/^data:/i.test(this._u)){
  var du=dataURL(this._u),u0=this._u;
  later(function(){
   if(!du)done(0,'',new ArrayBuffer(0),'bad data URL',u0);
   else done(200,'content-type: '+du.type,du.bytes,null,u0,0,'OK');});
  return;}
 /* and an object URL's is the blob it names */
 if(/^blob:/i.test(this._u)){
  var bo=blobTable()[this._u.split('#')[0]],bu=this._u;
  later(function(){
   if(!bo||!bo._u)done(0,'',new ArrayBuffer(0),'no such object URL',bu);
   else done(200,(bo.type?'content-type: '+bo.type+'\n':'')+'content-length: '+bo.size,bodyOf(bo).data,null,bu,0,'OK');});
  return;}
 /* how its cookies go: a fetch()'s own way (_how), else as
    withCredentials says */
 this._id=NV.__vitaFetch(this._how===undefined?docQuery(this._u):this._u,this._m,hs,data,this.timeout|0,done,!sync&&xhrWatched(this)?partial:undefined,
  (this._how!==undefined?this._how:this.withCredentials?2:0)|(sync?32:0)|256);
 if(!this._id)later(function(){done(0,'',new ArrayBuffer(0),'request refused','');});
 else if(sync){NV.__vitaFetchWait(this._id);threw();}
 function threw(){
  if(failed)throw new DOMException("Failed to execute 'send' on 'XMLHttpRequest': Failed to load '"+self._u+"'.",'NetworkError');}
 function later(f){if(sync){f();threw();}else setTimeout(f,0);}},
abort:function(){
 var was=this._sent,up=this.upload;
 if(this._id){NV.__vitaFetchAbort(this._id);this._id=0;}
 this._turn=(this._turn||0)+1;
 if(was||this.readyState===2||this.readyState===3){
  this._sent=false;this.readyState=4;this.status=0;this.statusText='';this._bytes=null;this._tx=undefined;this._rv=undefined;this.responseURL='';this._rh='';
  this._emit('readystatechange');
  if(was&&ETL.has(up)){this._emit('abort',up);this._emit('loadend',up);}
  this._emit('abort');this._emit('loadend');}
 if(this.readyState===4){this.readyState=0;this._bytes=null;this.status=0;}},
getResponseHeader:function(n){var m=headerMap(this._rh),k=String(n).toLowerCase();return m.has(k)?m.get(k):null;},
/* in the order of their names, which are in lower case, and one sent more
   than once is one (the XHR standard) */
getAllResponseHeaders:function(){
 var m=headerMap(this._rh);
 return Array.from(m.keys()).sort().map(function(k){return k+': '+m.get(k)+'\r\n';}).join('');},
overrideMimeType:function(t){
 if(this.readyState>=3)throw new DOMException("Failed to execute 'overrideMimeType' on 'XMLHttpRequest': MimeType cannot be overridden when the state is LOADING or DONE.",'InvalidStateError');
 this._mt=String(t);}};
/* a body as bytes in an ArrayBuffer, or as text, or null, and the type it
   implies: a request's and a Response's both (VitaSurf) */
function bodyOf(b){
 var mp,u;
 if(b===undefined||b===null)return {data:null,type:null};
 if(b instanceof URLSearchParams)return {data:b.toString(),type:'application/x-www-form-urlencoded;charset=UTF-8'};
 if(b instanceof FormData){mp=formMultipart(b._p);return {data:mp.body,type:mp.type};}
 /* bytes go to the network layer as an ArrayBuffer, every byte as it
    is; a string goes as its UTF-8 */
 if(REAL.Blob&&b instanceof REAL.Blob){u=b._u;
  return {data:u.buffer.slice(u.byteOffset,u.byteOffset+u.length),type:b.type||null};}
 if(b instanceof ArrayBuffer)return {data:b.slice(0),type:null};
 if(ArrayBuffer.isView(b))return {data:b.buffer.slice(b.byteOffset,b.byteOffset+b.byteLength),type:null};
 return {data:String(b),type:'text/plain;charset=UTF-8'};}
/* what a response's type is, and the encoding it says its text is in */
function xhrType(x){return String(x._mt||x.getResponseHeader('content-type')||'');}
function xhrDecoder(x){
 var m=/;\s*charset\s*=\s*"?([^\s;"]+)/i.exec(xhrType(x));
 try{return new REAL.TextDecoder(m?m[1]:'utf-8');}catch(e){return new REAL.TextDecoder();}}
function xhrText(x){return xhrDecoder(x).decode(x._bytes);}
/* whether a page would see its answer come: it reads text, and listens */
function xhrWatched(x){
 var l=ETL.get(x);
 return (x.responseType===''||x.responseType==='text')&&!!(x.onprogress||x.onreadystatechange||
  l&&(l.progress||l.readystatechange));}
/* its document: HTML only where one is asked for, and nothing where XML is
   not well formed */
function xhrDocument(x){
 var t=xhrType(x).split(';')[0].trim().toLowerCase(),d=null,k;
 if(x._bytes==null||!x._bytes.byteLength)return null;
 if(t==='text/html'){
  if(x.responseType!=='document')return null;
  d=NV.__vitaParseDocument(xhrText(x));k=1;}
 else if(t===''||t==='text/xml'||t==='application/xml'||/\+xml$/.test(t)){
  k=t==='application/xhtml+xml'?4:t==='image/svg+xml'?5:t==='text/xml'?2:3;
  d=NV.__vitaParseXML(xhrText(x),k,true);}
 if(d){NV.__vitaDocKind(d,k,true);
  Object.defineProperty(d,'__vitaURL',{value:x.responseURL||x._u});}
 return d;}
/* responseText and response are read from the bytes when first asked
   for, and kept (VitaSurf): every response had been decoded as text on
   arrival, an arraybuffer's and every fetch()'s too, and Twitch's
   WebAssembly binary, which is not UTF-8, went through the decoder's
   script loop a byte at a time, a seventh of its page's script */
Object.defineProperty(XMLHttpRequest.prototype,'responseText',{configurable:true,enumerable:true,
 get:function(){var rt=this.responseType;
  if(rt!==''&&rt!=='text')throw new REAL.DOMException("Failed to read the 'responseText' property from 'XMLHttpRequest': The value is only accessible if the object's 'responseType' is '' or 'text' (was '"+rt+"').",'InvalidStateError');
  if(this._bytes==null)return '';
  if(this._tx===undefined)this._tx=xhrText(this);
  return this._tx;}});
Object.defineProperty(XMLHttpRequest.prototype,'response',{configurable:true,enumerable:true,
 get:function(){var rt=this.responseType;
  if(rt===''||rt==='text')return this.responseText;
  if(this.readyState!==4||this._bytes==null)return null;
  if(rt==='arraybuffer')return this._bytes;
  if(this._rv===undefined){
   if(rt==='json'){try{this._rv=JSON.parse(new REAL.TextDecoder().decode(this._bytes));}catch(e){this._rv=null;}}
   else if(rt==='blob')this._rv=new Blob([this._bytes],{type:this.getResponseHeader('content-type')||''});
   else this._rv=rt==='document'?xhrDocument(this):null;}
  return this._rv;}});
W.XMLHttpRequest=XMLHttpRequest;W.XMLHttpRequestUpload=function(){};W.XMLHttpRequestEventTarget=function(){};
/* WebSocket (VitaSurf), over curl's ws API in vita/js/websocket.c.
 * Home Assistant's whole interface talks to its server over one, and
 * the app stopped at "WebSocket is not defined" as soon as the login
 * went through. The connection runs in C; events come back through
 * NV.__vitaWsEvent from the scheduler, never from inside a call here. */
(function(){
 if(typeof NV.__vitaWsOpen!=='function')return;
 var OPEN_=NV.__vitaWsOpen,SEND_=NV.__vitaWsSend,CLOSE_=NV.__vitaWsClose,
     BUF_=NV.__vitaWsBuffered,socks=Object.create(null),
     ETP=EventTarget.prototype,fire=etFire;
 function dx(msg,name){return new DOMException(msg,name);}
 function utf8len(s){
  var n=0,i,c;
  for(i=0;i<s.length;i++){c=s.charCodeAt(i);
   n+=c<0x80?1:c<0x800?2:(c>=0xd800&&c<0xdc00)?(i++,4):3;}
  return n;}
 function WebSocket(url,protocols){
  if(!(this instanceof WebSocket))
   throw new TypeError("Failed to construct 'WebSocket': Please use the 'new' operator");
  var u,list,i,st;
  try{u=new URL(String(url),location.href);}
  catch(e){throw dx("Failed to construct 'WebSocket': The URL '"+url+"' is invalid.",'SyntaxError');}
  if(u.protocol==='http:')u.protocol='ws:';
  else if(u.protocol==='https:')u.protocol='wss:';
  if(u.protocol!=='ws:'&&u.protocol!=='wss:')
   throw dx("Failed to construct 'WebSocket': The URL's scheme must be either "+
    "'http', 'https', 'ws', or 'wss'. '"+u.protocol.slice(0,-1)+"' is not allowed.",'SyntaxError');
  if(u.hash)u.hash='';
  list=protocols===undefined?[]:(typeof protocols==='string'?[protocols]:
   Array.prototype.slice.call(protocols).map(String));
  for(i=0;i<list.length;i++){
   if(!/^[!#$%&'*+\-.^_`|~0-9A-Za-z]+$/.test(list[i])||list.indexOf(list[i])!==i)
    throw dx("Failed to construct 'WebSocket': The subprotocol '"+list[i]+
     "' is invalid.",'SyntaxError');}
  st={id:-1,state:0,protocol:'',binaryType:'blob',url:u.href,extra:0};
  this.__ws=st;
  st.id=OPEN_(u.href,list.join(', '),location.origin);
  if(st.id<0){
   var me=this;
   st.state=3;
   setTimeout(function(){
    fire(me,uaEvent(new Event('error')));
    fire(me,uaEvent(new REAL.CloseEvent('close',{wasClean:false,code:1006,reason:''})));},0);
   return;}
  socks[st.id]=this;}
 WebSocket.prototype=Object.create(ETP);
 WebSocket.prototype.constructor=WebSocket;
 handlersOn(WebSocket.prototype,'open error close message');
 ['CONNECTING','OPEN','CLOSING','CLOSED'].forEach(function(k,i){
  Object.defineProperty(WebSocket,k,{value:i,enumerable:true});
  Object.defineProperty(WebSocket.prototype,k,{value:i,enumerable:true});});
 function st(ws){
  if(!ws||!ws.__ws)throw new TypeError('Illegal invocation');
  return ws.__ws;}
 Object.defineProperties(WebSocket.prototype,{
  url:{configurable:true,get:function(){return st(this).url;}},
  readyState:{configurable:true,get:function(){return st(this).state;}},
  protocol:{configurable:true,get:function(){return st(this).protocol;}},
  extensions:{configurable:true,get:function(){st(this);return '';}},
  bufferedAmount:{configurable:true,get:function(){
   var s=st(this);return (s.id>0&&s.state<3?BUF_(s.id):0)+s.extra;}},
  binaryType:{configurable:true,get:function(){return st(this).binaryType;},
   set:function(v){if(v==='blob'||v==='arraybuffer')st(this).binaryType=v;}}});
 WebSocket.prototype.send=function(data){
  var s=st(this),me=this,n;
  if(arguments.length<1)
   throw new TypeError("Failed to execute 'send' on 'WebSocket': 1 argument required, but only 0 present.");
  if(s.state===0)
   throw dx("Failed to execute 'send' on 'WebSocket': Still in CONNECTING state.",'InvalidStateError');
  if(REAL.Blob&&data instanceof REAL.Blob){
   if(s.state!==1){s.extra+=data.size||0;return;}
   data.arrayBuffer().then(function(b){if(s.state===1)SEND_(s.id,b);});
   return;}
  if(data instanceof ArrayBuffer||ArrayBuffer.isView(data)){
   n=data.byteLength;
   if(s.state!==1){s.extra+=n;return;}
   SEND_(s.id,data);return;}
  data=String(data);
  if(s.state!==1){s.extra+=utf8len(data);return;}
  SEND_(s.id,data);};
 WebSocket.prototype.close=function(code,reason){
  var s=st(this);
  if(code!==undefined){
   code=Number(code)|0;
   if(code!==1000&&(code<3000||code>4999))
    throw dx("Failed to execute 'close' on 'WebSocket': The close code must be either 1000, or between 3000 and 4999. "+code+' is neither.','InvalidAccessError');}
  reason=reason===undefined?'':String(reason);
  if(utf8len(reason)>123)
   throw dx("Failed to execute 'close' on 'WebSocket': The message must not be greater than 123 bytes.",'SyntaxError');
  if(s.state>=2)return;
  s.state=2;
  CLOSE_(s.id,code===undefined?(reason?1000:0):code,reason);};
 Object.defineProperty(NV,'__vitaWsEvent',{configurable:true,writable:true,enumerable:false,
  value:function(id,kind,data,code){
   var ws=socks[id],s,d;
   if(!ws)return;
   s=ws.__ws;
   if(kind===1){
    if(s.state!==0)return;
    s.state=1;s.protocol=data||'';
    fire(ws,uaEvent(new Event('open')));}
   else if(kind===2||kind===3){
    if(s.state!==1)return;
    d=data;
    if(kind===3&&s.binaryType==='blob'&&REAL.Blob)d=new REAL.Blob([data]);
    fire(ws,uaEvent(new REAL.MessageEvent('message',{data:d,origin:new URL(s.url).origin})));}
   else if(kind===4){
    fire(ws,uaEvent(new Event('error')));}
   else if(kind===5){
    delete socks[id];
    s.state=3;
    fire(ws,uaEvent(new REAL.CloseEvent('close',{wasClean:code!==1006,code:code,reason:data||''})));}}});
 W.WebSocket=WebSocket;
})();
/* BroadcastChannel (VitaSurf), as the HTML standard has it: a message
 * posted on one goes, cloned, to every other open channel of the same
 * name and origin, each in a task of its own. Pages that keep their tabs
 * in step use it, and stackoverflow.com stopped at "BroadcastChannel is
 * not defined". The other windows, frames and workers of the origin in
 * this runtime are told of a message too (NV.__vitaPeers), each of which
 * copies it as its own; it had reached the poster's realm alone. */
(function(){
 var ETP=EventTarget.prototype,ST=new WeakMap(),open=new Map(),fire=etFire;
 function st(c){
  var s=ST.get(c);
  if(!s)throw new TypeError('Illegal invocation');
  return s;}
 function BroadcastChannel(name){
  if(!(this instanceof BroadcastChannel))throw new TypeError(
   "Failed to construct 'BroadcastChannel': Please use the 'new' operator, "+
   'this DOM object constructor cannot be called as a function.');
  var n=String(name),key=n;
  ST.set(this,{name:n,key:key,closed:false});
  if(!open.has(key))open.set(key,[]);
  open.get(key).push(this);}
 BroadcastChannel.prototype=Object.create(ETP);
 BroadcastChannel.prototype.constructor=BroadcastChannel;
 Object.defineProperty(BroadcastChannel.prototype,'name',{configurable:true,
  enumerable:true,get:function(){return st(this).name;}});
 handlersOn(BroadcastChannel.prototype,'message messageerror');
 BroadcastChannel.prototype.postMessage=function(message){
  var s=st(this),me=this,data;
  if(arguments.length<1)throw new TypeError("Failed to execute 'postMessage' on "+
   "'BroadcastChannel': 1 argument required, but only 0 present.");
  if(s.closed)throw new DOMException("Failed to execute 'postMessage' on "+
   "'BroadcastChannel': Channel is closed",'InvalidStateError');
  /* cloned now, so what cannot be cloned throws here */
  data=W.structuredClone(message);
  tell(s.key,data,me);
  if(NV.__vitaPeers)NV.__vitaPeers().forEach(function(p){
   if(p.__vitaChannelTold)p.__vitaChannelTold(s.key,data);});};
 /* to the channels of a name here but the one it was posted on */
 function tell(key,data,me){
  (open.get(key)||[]).forEach(function(c){
   if(c===me)return;
   setTimeout(function(){
    var t=ST.get(c),d;
    if(!t||t.closed)return;
    try{d=NV.__vitaCloneFor(data).data;}
    catch(e){fire(c,uaEvent(new REAL.MessageEvent('messageerror',{origin:location.origin})));return;}
    fire(c,uaEvent(new REAL.MessageEvent('message',{data:d,origin:location.origin})));},0);});}
 NV.__vitaChannelTold=function(key,data){if(open.has(key))tell(key,data,null);};
 BroadcastChannel.prototype.close=function(){
  var s=st(this),me=this,l=open.get(s.key);
  s.closed=true;
  if(l){l=l.filter(function(c){return c!==me;});
   if(l.length)open.set(s.key,l);else open.delete(s.key);}};
 W.BroadcastChannel=BroadcastChannel;
})();
/* EventSource (VitaSurf), server-sent events as the HTML standard has
 * them: a GET with Accept: text/event-stream whose answer is read as it
 * comes (__vitaFetch's progress), parsed into events line by line, and
 * opened again after the server's retry time when the connection ends,
 * with the last event's id in Last-Event-ID. An answer that is not a
 * 200 of type text/event-stream fails the connection for good. */
(function(){
 var FETCH=NV.__vitaFetch,ABORT=NV.__vitaFetchAbort;
 if(typeof FETCH!=='function')return;
 var ETP=EventTarget.prototype,ST=new WeakMap(),fire=etFire;
 function st(es){
  var s=ST.get(es);
  if(!s)throw new TypeError('Illegal invocation');
  return s;}
 /* where an incomplete UTF-8 sequence starts at the end of u, which the
    next bytes will finish, or u.length */
 function utf8Cut(u){
  var n=u.length,i,c,need;
  for(i=n-1;i>=0&&i>=n-3;i--){
   c=u[i];
   if(c<0x80)return n;
   if(c>=0xc0){
    need=c>=0xf0?4:c>=0xe0?3:2;
    return n-i<need?i:n;}}
  return n;}
 function header(text,name){
  var lines=String(text||'').split('\n'),p=name+':',i;
  for(i=0;i<lines.length;i++)
   if(lines[i].toLowerCase().indexOf(p)===0)return lines[i].slice(p.length).trim();
  return null;}
 function EventSource(url,init){
  if(!(this instanceof EventSource))throw new TypeError(
   "Failed to construct 'EventSource': Please use the 'new' operator, this "+
   'DOM object constructor cannot be called as a function.');
  if(arguments.length<1)throw new TypeError("Failed to construct "+
   "'EventSource': 1 argument required, but only 0 present.");
  var abs;
  try{abs=new URL(String(url),D.baseURI).href;}
  catch(e){throw new DOMException("Failed to construct 'EventSource': Cannot "+
   "open an EventSource to '"+url+"'. The URL is invalid.",'SyntaxError');}
  ST.set(this,{url:abs,cred:!!(init&&typeof init==='object'&&init.withCredentials),
   state:0,id:0,timer:0,retry:3000,lastId:'',origin:new URL(abs).origin});
  connect(this);}
 EventSource.prototype=Object.create(ETP);
 EventSource.prototype.constructor=EventSource;
 ['CONNECTING','OPEN','CLOSED'].forEach(function(k,i){
  Object.defineProperty(EventSource,k,{value:i,enumerable:true});
  Object.defineProperty(EventSource.prototype,k,{value:i,enumerable:true});});
 Object.defineProperties(EventSource.prototype,{
  url:{configurable:true,enumerable:true,get:function(){return st(this).url;}},
  withCredentials:{configurable:true,enumerable:true,get:function(){return st(this).cred;}},
  readyState:{configurable:true,enumerable:true,get:function(){return st(this).state;}}});
 handlersOn(EventSource.prototype,'open message error');
 EventSource.prototype.close=function(){
  var s=st(this);
  s.state=2;
  if(s.timer){clearTimeout(s.timer);s.timer=0;}
  if(s.id){ABORT(s.id);s.id=0;}};

 function connect(es){
  var s=st(es),hs=['Accept: text/event-stream','Cache-Control: no-cache'],
   p={es:es,opened:false,failed:false,rest:null,text:'',bom:true,cr:false,
      data:'',type:'',idBuf:s.lastId};
  if(s.lastId!=='')hs.push('Last-Event-ID: '+s.lastId);
  if(!NV.__vitaPolicy('connect',s.url,null)){setTimeout(fail,0);return;}
  function open(status,headers){
   if(p.opened||p.failed||s.state===2)return p.opened;
   var type=header(headers,'content-type');
   type=type?type.split(';')[0].trim().toLowerCase():'';
   if(status!==200||type!=='text/event-stream'){fail();return false;}
   p.opened=true;s.state=1;
   fire(es,uaEvent(new Event('open')));
   return true;}
  function fail(){
   p.failed=true;
   if(s.id){ABORT(s.id);s.id=0;}
   if(s.state===2)return;
   s.state=2;
   fire(es,uaEvent(new Event('error')));}
  function dispatch(){
   s.lastId=p.idBuf;
   if(p.data===''){p.type='';return;}
   var d=p.data.charAt(p.data.length-1)==='\n'?p.data.slice(0,-1):p.data,
    ev=uaEvent(new REAL.MessageEvent(p.type||'message',
     {data:d,origin:s.origin,lastEventId:s.lastId}));
   p.data='';p.type='';
   if(s.state!==2)fire(es,ev);}
  function line(l){
   if(l===''){dispatch();return;}
   if(l.charAt(0)===':')return;
   var i=l.indexOf(':'),f,v;
   if(i<0){f=l;v='';}
   else{f=l.slice(0,i);v=l.slice(i+1);if(v.charAt(0)===' ')v=v.slice(1);}
   if(f==='event')p.type=v;
   else if(f==='data')p.data+=v+'\n';
   else if(f==='id'){if(v.indexOf('\0')<0)p.idBuf=v;}
   else if(f==='retry'){if(/^[0-9]+$/.test(v))s.retry=parseInt(v,10);}}
  function feed(bytes){
   var u=new Uint8Array(bytes),cut,t,i,c,start;
   if(p.rest){var m=new Uint8Array(p.rest.length+u.length);
    m.set(p.rest);m.set(u,p.rest.length);u=m;p.rest=null;}
   cut=utf8Cut(u);
   if(cut<u.length){p.rest=u.slice(cut);u=u.subarray(0,cut);}
   if(!u.length)return;
   t=new REAL.TextDecoder().decode(u);
   /* a leading byte order mark is the stream's, not its text's */
   if(p.bom){p.bom=false;if(t.charCodeAt(0)===0xfeff)t=t.slice(1);}
   /* lines end at CRLF, LF or CR; a CR at the end of one piece may
      have its LF at the start of the next */
   if(p.cr&&t.charAt(0)==='\n')t=t.slice(1);
   p.cr=false;
   t=p.text+t;start=0;
   for(i=0;i<t.length&&s.state!==2;i++){
    c=t.charCodeAt(i);
    if(c===10||c===13){
     line(t.slice(start,i));
     if(c===13){
      if(i+1<t.length){if(t.charCodeAt(i+1)===10)i++;}
      else p.cr=true;}
     start=i+1;}}
   p.text=s.state===2?'':t.slice(start);}
  function progress(status,headers,bytes){
   if(s.state===2||p.failed)return;
   if(!open(status,headers))return;
   if(bytes&&bytes.byteLength)feed(bytes);}
  function done(status,headers,bytes,err){
   s.id=0;
   if(s.state===2||p.failed)return;
   if(!err){
    if(!open(status,headers))return;
    if(bytes&&bytes.byteLength)feed(bytes);}
   else if(!p.opened&&/cross-origin/.test(String(err))){fail();return;}
   if(s.state===2)return;
   /* the connection ended: announce it and open it again, after the
      retry time, unless the page closes it first */
   s.state=0;
   fire(es,uaEvent(new Event('error')));
   if(s.state!==0)return;
   s.timer=setTimeout(function(){
    s.timer=0;
    if(s.state===0)connect(es);},s.retry);}
  s.id=FETCH(s.url,'GET',hs,null,0,done,progress,s.cred?2:0);
  if(!s.id)setTimeout(function(){done(0,'',null,'request refused');},0);}
 W.EventSource=EventSource;
})();
/* Trusted Types (VitaSurf), as the W3C specification and Chrome have
 * them: window.trustedTypes makes policies, and a policy turns a string
 * through its own callbacks into a TrustedHTML, TrustedScript or
 * TrustedScriptURL, which stands for that string anywhere one goes.
 * Nothing here enforces them -- that is for a Content-Security-Policy's
 * require-trusted-types-for, which this browser does not apply -- so a
 * sink takes a plain string as well. Pages ask for a policy before
 * using one, and youtube.com's embed script threw reading createPolicy
 * of undefined. */
(function(){
 var VAL=new WeakMap(),KIND=new WeakMap(),POL=new WeakMap(),
  FACTORY=null,defaultPolicy=null,empty={};
 function illegal(){throw new TypeError('Illegal constructor');}
 function TrustedHTML(){illegal();}
 function TrustedScript(){illegal();}
 function TrustedScriptURL(){illegal();}
 function TrustedTypePolicy(){illegal();}
 function TrustedTypePolicyFactory(){illegal();}
 var TYPES={TrustedHTML:TrustedHTML,TrustedScript:TrustedScript,
  TrustedScriptURL:TrustedScriptURL};
 function make(kind,v){
  var o=Object.create(TYPES[kind].prototype);
  VAL.set(o,v);KIND.set(o,kind);
  return o;}
 /* the text eval runs, which it does for a TrustedScript as for a string
    (trusted_script_text in qjs.c) */
 var valOf=Function.prototype.call.bind(WeakMap.prototype.get);
 NV.__vitaTrustedScriptText=function(o){
  return valOf(KIND,o)==='TrustedScript'?valOf(VAL,o):undefined;};
 Object.keys(TYPES).forEach(function(kind){
  var C=TYPES[kind];
  ['toString','toJSON'].forEach(function(m){
   Object.defineProperty(C.prototype,m,{configurable:true,writable:true,
    value:[function(){
     if(KIND.get(this)!==kind)throw new TypeError('Illegal invocation');
     return VAL.get(this);}][0]});});});
 var MEMBER={TrustedHTML:'createHTML',TrustedScript:'createScript',
  TrustedScriptURL:'createScriptURL'};
 Object.keys(MEMBER).forEach(function(kind){
  var m=MEMBER[kind];
  Object.defineProperty(TrustedTypePolicy.prototype,m,{configurable:true,
   writable:true,enumerable:true,value:[function(input){
    var p=POL.get(this);
    if(!p)throw new TypeError('Illegal invocation');
    var f=p.options[m];
    if(typeof f!=='function')throw new TypeError("Failed to execute '"+m+
     "' on 'TrustedTypePolicy': Policy "+p.name+"'s TrustedTypePolicyOptions "+
     "did not specify a '"+m+"' member.");
    var args=[String(input)].concat(Array.prototype.slice.call(arguments,1)),
     v=f.apply(undefined,args);
    return make(kind,v===null||v===undefined?'':String(v));}][0]});});
 Object.defineProperty(TrustedTypePolicy.prototype,'name',{configurable:true,
  enumerable:true,get:function(){
   var p=POL.get(this);
   if(!p)throw new TypeError('Illegal invocation');
   return p.name;}});
 function factory(o){if(o!==FACTORY)throw new TypeError('Illegal invocation');}
 var FP=TrustedTypePolicyFactory.prototype;
 FP.createPolicy=function(name,options){
  factory(this);
  if(arguments.length<1)throw new TypeError("Failed to execute 'createPolicy' "+
   "on 'TrustedTypePolicyFactory': 1 argument required, but only 0 present.");
  name=String(name);
  if(name==='default'&&defaultPolicy)throw new TypeError("Failed to execute "+
   "'createPolicy' on 'TrustedTypePolicyFactory': Policy with name \"default\" "+
   "already exists.");
  var o={};
  if(options!==undefined&&options!==null){
   if(typeof options!=='object'&&typeof options!=='function')throw new TypeError(
    "Failed to execute 'createPolicy' on 'TrustedTypePolicyFactory': The "+
    "provided value is not of type 'TrustedTypePolicyOptions'.");
   ['createHTML','createScript','createScriptURL'].forEach(function(m){
    var f=options[m];
    if(f!==undefined&&f!==null){
     if(typeof f!=='function')throw new TypeError("Failed to execute "+
      "'createPolicy' on 'TrustedTypePolicyFactory': Failed to read the '"+m+
      "' property from 'TrustedTypePolicyOptions': The provided value is not "+
      "a function.");
     o[m]=f;}});}
  var pol=Object.create(TrustedTypePolicy.prototype);
  POL.set(pol,{name:name,options:o});
  if(name==='default')defaultPolicy=pol;
  return pol;};
 FP.isHTML=function(v){factory(this);return KIND.get(v)==='TrustedHTML';};
 FP.isScript=function(v){factory(this);return KIND.get(v)==='TrustedScript';};
 FP.isScriptURL=function(v){factory(this);return KIND.get(v)==='TrustedScriptURL';};
 Object.defineProperties(FP,{
  emptyHTML:{configurable:true,enumerable:true,get:function(){factory(this);
   return empty.h||(empty.h=make('TrustedHTML',''));}},
  emptyScript:{configurable:true,enumerable:true,get:function(){factory(this);
   return empty.s||(empty.s=make('TrustedScript',''));}},
  defaultPolicy:{configurable:true,enumerable:true,get:function(){factory(this);
   return defaultPolicy;}}});
 var HTML_NS='http://www.w3.org/1999/xhtml',SVG_NS='http://www.w3.org/2000/svg';
 function handlerName(a){
  if(a.slice(0,2)!=='on')return false;
  var t=a.slice(2),lists=[EVENT_HANDLERS,WINDOW_HANDLERS,DOCUMENT_HANDLERS],i;
  for(i=0;i<lists.length;i++)if(lists[i]&&lists[i].indexOf(t)>=0)return true;
  return false;}
 /* the sinks Chrome names, by element and attribute or property */
 FP.getAttributeType=function(tag,attr,elNs,attrNs){
  factory(this);
  tag=String(tag).toLowerCase();attr=String(attr).toLowerCase();
  elNs=elNs===undefined||elNs===null||elNs===''?HTML_NS:String(elNs);
  attrNs=attrNs===undefined||attrNs===null||attrNs===''?null:String(attrNs);
  if(attrNs===null&&handlerName(attr))return 'TrustedScript';
  if(attrNs!==null)return null;
  if(elNs===HTML_NS){
   if(tag==='iframe'&&attr==='srcdoc')return 'TrustedHTML';
   if(tag==='script'&&attr==='src')return 'TrustedScriptURL';}
  if(elNs===SVG_NS&&tag==='script'&&attr==='href')return 'TrustedScriptURL';
  return null;};
 FP.getPropertyType=function(tag,prop,elNs){
  factory(this);
  tag=String(tag).toLowerCase();prop=String(prop);
  elNs=elNs===undefined||elNs===null||elNs===''?HTML_NS:String(elNs);
  if(prop==='innerHTML'||prop==='outerHTML')return 'TrustedHTML';
  if(elNs!==HTML_NS)return null;
  if(tag==='iframe'&&prop==='srcdoc')return 'TrustedHTML';
  if(tag==='script'){
   if(prop==='innerText'||prop==='textContent'||prop==='text')return 'TrustedScript';
   if(prop==='src')return 'TrustedScriptURL';}
  return null;};
 FACTORY=Object.create(FP);
 Object.keys(TYPES).forEach(function(k){W[k]=TYPES[k];});
 W.TrustedTypePolicy=TrustedTypePolicy;
 W.TrustedTypePolicyFactory=TrustedTypePolicyFactory;
 Object.defineProperty(W,'trustedTypes',{configurable:true,enumerable:true,
  get:function(){return FACTORY;}});
})();

/* the entries form-associated custom elements give their form: a string,
   a File, or a FormData of their own (VitaSurf) */
function faceEntries(form){
 var out=[];
 listOf(form.getElementsByTagName('*')).forEach(function(e){
  if(e.localName.indexOf('-')<0)return;
  var v=NV.__vitaFaceValue(e),n=OWN_GET.call(e,'name');
  if(v===undefined||v===null||OWN_HAS.call(e,'disabled'))return;
  if(v&&typeof v==='object'&&typeof v.forEach==='function'&&v._p){
   v.forEach(function(val,k){out.push([k,val]);});return;}
  if(n)out.push([n,typeof v==='object'?v:String(v)]);});
 return out;}
/* --- forms: the entry list and its encodings, as the HTML standard has
   them (VitaSurf). FormData holds strings and Files; a form's entries are
   its controls in tree order, the submitter alone of its buttons, and
   what the formdata event's listeners add. */
function FormData(form,submitter){
 this._p=[];
 if(form===undefined||form===null)return;
 if(!form||form.tagName!=='FORM')throw new TypeError("Failed to construct 'FormData': parameter 1 is not of type 'HTMLFormElement'.");
 if(submitter!==undefined&&submitter!==null){
  if(!isSubmitButton(submitter))throw new TypeError("Failed to construct 'FormData': The specified element is not a submit button.");
  if(submitter.form!==form)throw new DOMException("The specified element is not owned by this form element.",'NotFoundError');}
 var list=formEntryList(form,submitter||null);
 if(list===null)throw new DOMException('The form is already building its entry list.','InvalidStateError');
 this._p=list;}
function isSubmitButton(e){
 if(!e||!e.tagName)return false;
 var t=String(OWN_GET.call(e,'type')||'').toLowerCase();
 if(e.tagName==='BUTTON')return t===''||t==='submit'||(t!=='reset'&&t!=='button');
 return e.tagName==='INPUT'&&(t==='submit'||t==='image');}
/* a Blob is held as a File: its own name, the one given, or "blob" */
function formValue(v,filename){
 if(REAL.Blob&&v instanceof REAL.Blob){
  if(v instanceof REAL.File&&filename===undefined)return v;
  return new REAL.File([v],filename!==undefined?String(filename):
   (v instanceof REAL.File?v.name:'blob'),{type:v.type,lastModified:v.lastModified});}
 return String(v);}
/* an iterator of WebIDL's over an interface's pairs, which has a prototype
   that names the interface, and sees what changes as it runs: list gives the
   pairs as they are, kind 0 a pair, 1 its name and 2 its value */
var PAIRS=new WeakMap(),PAIR_PROTOS=Object.create(null);
function pairIterator(name,list,kind){
 var p=PAIR_PROTOS[name],o;
 if(!p){
  p=PAIR_PROTOS[name]=Object.create(Object.getPrototypeOf(Object.getPrototypeOf([][Symbol.iterator]())));
  Object.defineProperty(p,'next',{writable:true,configurable:true,enumerable:true,value:{next(){
   var it=PAIRS.get(this),e;
   if(!it||it.name!==name)throw new TypeError("Failed to execute 'next' on '"+name+" Iterator': Illegal invocation");
   e=it.list()[it.i];
   if(e===undefined)return {value:undefined,done:true};
   it.i++;
   return {value:it.kind===0?[e[0],e[1]]:e[it.kind-1],done:false};}}.next});
  Object.defineProperty(p,Symbol.toStringTag,{configurable:true,value:name+' Iterator'});}
 o=Object.create(p);PAIRS.set(o,{name:name,list:list,kind:kind,i:0});
 return o;}
FormData.prototype={
 append:function(k,v,filename){this._p.push([String(k),formValue(v,filename)]);},
 set:function(k,v,filename){k=String(k);var e=[k,formValue(v,filename)],at=-1;
  this._p=this._p.filter(function(p,i){if(p[0]!==k)return true;if(at<0){at=i;return true;}return false;});
  if(at<0)this._p.push(e);else this._p[at]=e;},
 get:function(k){k=String(k);for(var i=0;i<this._p.length;i++)if(this._p[i][0]===k)return this._p[i][1];return null;},
 getAll:function(k){k=String(k);return this._p.filter(function(p){return p[0]===k;}).map(function(p){return p[1];});},
 has:function(k){k=String(k);return this._p.some(function(p){return p[0]===k;});},
 'delete':function(k){k=String(k);this._p=this._p.filter(function(p){return p[0]!==k;});},
 forEach:function(f,t){this._p.slice().forEach(function(p){f.call(t,p[1],p[0],this);},this);},
 entries:function(){return formPairs(this,0);},
 keys:function(){return formPairs(this,1);},
 values:function(){return formPairs(this,2);},
 _urlencoded:function(){return formUrlencoded(this._p,false);}};
function formPairs(f,kind){
 if(!f||!f._p)throw new TypeError('Illegal invocation');
 return pairIterator('FormData',function(){return f._p;},kind);}
FormData.prototype[Symbol.iterator]=FormData.prototype.entries;
Object.defineProperty(FormData.prototype,Symbol.toStringTag,{configurable:true,value:'FormData'});
W.FormData=FormData;
function closestTag(e,tag){for(e=e.parentNode;e&&e.tagName;e=e.parentNode)if(e.tagName===tag)return e;return null;}
/* disabled itself, or in a disabled fieldset other than in its first
   legend */
function controlDisabled(e){
 if(OWN_HAS.call(e,'disabled'))return true;
 for(var c=e,f=e.parentNode;f&&f.tagName;c=f,f=f.parentNode){
  if(f.tagName==='FIELDSET'&&OWN_HAS.call(f,'disabled')){
   var lg=null,k;for(k=f.firstElementChild;k;k=k.nextElementSibling)if(k.tagName==='LEGEND'){lg=k;break;}
   if(!(lg&&(c===lg||lg.contains(c))))return true;}}
 return false;}
/* constructing the entry list: null while the form is already building
   one (a formdata listener that asks again) */
var BUILDING=new WeakSet();
function formEntryList(form,submitter,enc){
 if(BUILDING.has(form))return null;
 var out=[];
 formControls(form,true).forEach(function(e){
  var tag=e.tagName,t=String(OWN_GET.call(e,'type')||'').toLowerCase(),n;
  if(!tag||tag==='FIELDSET'||tag==='OUTPUT'||tag==='OBJECT')return;
  if(e.localName.indexOf('-')>0)return;   /* form-associated custom elements: below */
  if(closestTag(e,'DATALIST')||controlDisabled(e))return;
  if(tag==='BUTTON'||(tag==='INPUT'&&(t==='submit'||t==='image'||t==='reset'||t==='button'))){
   if(e!==submitter||!isSubmitButton(e))return;}
  if(tag==='INPUT'&&(t==='checkbox'||t==='radio')&&!e.checked)return;
  if(tag==='INPUT'&&t==='image'){
   n=OWN_GET.call(e,'name')||'';var pre=n?n+'.':'',xy=e.__vsImageXY||[0,0];
   out.push([pre+'x',String(xy[0])],[pre+'y',String(xy[1])]);return;}
  n=OWN_GET.call(e,'name');
  if(n===null||n==='')return;
  if(tag==='SELECT'){listOf(e.options).forEach(function(o){
    if(o.selected&&!o.disabled)out.push([n,o.value]);});return;}
  if(tag==='INPUT'&&(t==='checkbox'||t==='radio')){
   out.push([n,OWN_HAS.call(e,'value')?OWN_GET.call(e,'value'):'on']);return;}
  if(tag==='INPUT'&&t==='file'){
   var fl=listOf(e.files);
   if(!fl.length)out.push([n,new REAL.File([],'',{type:'application/octet-stream'})]);
   else fl.forEach(function(f){out.push([n,f]);});
   return;}
  if(tag==='INPUT'&&t==='hidden'&&n.toLowerCase()==='_charset_'){out.push([n,enc||'UTF-8']);return;}
  out.push([n,String(e.value)]);
  var dn=OWN_GET.call(e,'dirname');
  if(dn&&(tag==='TEXTAREA'||(tag==='INPUT'&&/^(|text|search|tel|url|email|password)$/.test(t))))
   out.push([dn,'ltr']);});
 if(NV.__vitaFaceSeen)faceEntries(form).forEach(function(p){
  out.push([p[0],formValue(p[1])]);});
 /* the formdata event: its listeners may add to what is sent */
 var fd=new FormData();fd._p=out;
 BUILDING.add(form);
 try{form.dispatchEvent(uaEvent(new REAL.FormDataEvent('formdata',{bubbles:true,formData:fd})));}
 finally{BUILDING.delete(form);}
 return fd._p;}
/* newlines as CRLF, as each encoding has a form's names and values */
function formCRLF(s){return String(s).replace(/\r\n|\r|\n/g,'\r\n');}
/* what a form is sent in: the first encoding its accept-charset names, else
   its document's, and UTF-8 for a UTF-16 one */
function formCharset(form){
 var a=OWN_GET.call(form,'accept-charset'),n=null;
 if(a!==null)a.split(/[\t\n\f\r ]+/).some(function(l){return l!==''&&(n=NV.__vitaCharset(l))!==null;});
 else n=NV.__vitaEncoding();
 return !n||/^UTF-/i.test(n)?'UTF-8':n;}
/* text in an encoding, UTF-8 where none is given */
function encodeText(s,enc){
 return enc&&enc!=='UTF-8'?NV.__vitaCharsetEncode(enc,s):NV.__vitaUtf8Encode(String(s));}
/* application/x-www-form-urlencoded: spaces as +, and every byte
   but letters, digits and *-._ escaped; a File is its name */
function formUrlencoded(list,crlf,enc){
 var hex='0123456789ABCDEF';
 function one(s){var b=encodeText(crlf?formCRLF(s):s,enc),o='',i,c;
  for(i=0;i<b.length;i++){c=b[i];
   if(c===0x20)o+='+';
   else if((c>=0x30&&c<=0x39)||(c>=0x41&&c<=0x5a)||(c>=0x61&&c<=0x7a)||c===0x2a||c===0x2d||c===0x2e||c===0x5f)o+=String.fromCharCode(c);
   else o+='%'+hex[c>>4]+hex[c&15];}
  return o;}
 return list.map(function(p){var v=p[1];
  return one(p[0])+'='+one(REAL.File&&v instanceof REAL.File?v.name:v);}).join('&');}
/* multipart/form-data, with a boundary as Chrome makes one */
function formMultipart(list,cs){
 var chars='ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789AB',
  r=new Uint8Array(16),bd='----WebKitFormBoundary',i,enc={encode:function(s){return encodeText(s,cs);}},parts=[],total=0;
 try{W.crypto.getRandomValues(r);}catch(e){for(i=0;i<16;i++)r[i]=Math.random()*256|0;}
 for(i=0;i<16;i++)bd+=chars[r[i]&63];
 function esc(s){return s.replace(/\n/g,'%0A').replace(/\r/g,'%0D').replace(/"/g,'%22');}
 function add(u){parts.push(u);total+=u.length;}
 list.forEach(function(p){
  var v=p[1],h='--'+bd+'\r\nContent-Disposition: form-data; name="'+esc(formCRLF(p[0]))+'"';
  if(REAL.File&&v instanceof REAL.File){
   add(enc.encode(h+'; filename="'+esc(v.name)+'"\r\nContent-Type: '+
    (v.type||'application/octet-stream')+'\r\n\r\n'));
   add(v._u);add(enc.encode('\r\n'));}
  else add(enc.encode(h+'\r\n\r\n'+formCRLF(v)+'\r\n'));});
 add(enc.encode('--'+bd+'--\r\n'));
 var all=new Uint8Array(total),at=0;
 parts.forEach(function(u){all.set(u,at);at+=u.length;});
 return {body:all.buffer,type:'multipart/form-data; boundary='+bd};}
/* text/plain: name=value lines; a File is its name */
function formTextPlain(list){
 return list.map(function(p){var v=p[1];
  return formCRLF(p[0])+'='+formCRLF(REAL.File&&v instanceof REAL.File?v.name:v)+'\r\n';}).join('');}

/* --- Headers, Request, Response and fetch (VitaSurf) ----------------------
 * As the Fetch standard has them. What each holds is in a record of its own,
 * apart from the object, which shows only its prototype's accessors; they had
 * been fields a page could see and change, a body could be read twice, and
 * nothing was refused. */
function recordGet(map,o){
 var r=map.get(o);if(!r)throw new TypeError('Illegal invocation');return r;}
function recordShows(C,map,names){
 names.forEach(function(k){
  Object.defineProperty(C.prototype,k,{configurable:true,enumerable:true,
   get:function(){return recordGet(map,this)[k];}});});
 Object.defineProperty(C.prototype,Symbol.toStringTag,{configurable:true,value:C.name});}
/* a header's name and value, checked and as they are kept */
function headerName(k,why){
 k=String(k);
 if(!HTTP_TOKEN.test(k))throw new TypeError("Failed to "+why+" 'Headers': Invalid name");
 return k.toLowerCase();}
function headerValue(v,why){
 v=String(v).replace(/^[\t\n\r ]+|[\t\n\r ]+$/g,'');
 if(/[^\x00-\xff]/.test(v))throw new TypeError("Failed to "+why+" 'Headers': String contains non ISO-8859-1 code point.");
 if(/[\0\r\n]/.test(v))throw new TypeError("Failed to "+why+" 'Headers': Invalid value");
 return v;}
/* the headers a page may not set, being the browser's own */
function headerForbidden(l){
 return /^(accept-charset|accept-encoding|access-control-request-headers|access-control-request-method|connection|content-length|cookie|cookie2|date|dnt|expect|host|keep-alive|origin|referer|set-cookie|te|trailer|transfer-encoding|upgrade|via)$/.test(l)||/^(proxy-|sec-)/.test(l);}
/* l: names, in small letters, and values, as they came. g: whose they are,
   'request', 'immutable' for what a server sent, or '' */
var HEADERS=new WeakMap();
/* HeadersInit as the Fetch standard reads it: anything iterable (an array,
   our Headers, another library's) is a list of name and value pairs, and
   any other object a record of its own keys, so a polyfill's methods and
   fields are not sent as headers */
function headersFill(h,init){
 if(init===undefined)return;
 if(init===null||typeof init!=='object'&&typeof init!=='function')throw new TypeError("Failed to construct 'Headers': The provided value is not of type '(record<ByteString, ByteString> or sequence<sequence<ByteString>>)'.");
 if(typeof init[Symbol.iterator]==='function'){
  for(var it=init[Symbol.iterator](),r=it.next();!r.done;r=it.next()){
   var p=r.value;if(p===null||typeof p!=='object'||typeof p[Symbol.iterator]!=='function')throw new TypeError("Failed to construct 'Headers': The provided value cannot be converted to a sequence.");
   p=arrayFrom(p);
   if(p.length!==2)throw new TypeError("Failed to construct 'Headers': Invalid value");
   headersAdd(h,p[0],p[1],"construct");}}
 else Object.keys(init).forEach(function(k){headersAdd(h,k,init[k],"construct");});}
function headersAdd(h,k,v,why){
 k=headerName(k,why);v=headerValue(v,why);
 if(headersClosed(h,k,why))return;
 h.l.push([k,v]);}
/* whether one is not to be changed: silently in a request */
function headersClosed(h,k,why){
 if(h.g==='immutable')throw new TypeError("Failed to "+why+" 'Headers': Headers are immutable");
 return h.g==='request'&&headerForbidden(k);}
function headersGet(h,k){
 var v=null,i;
 for(i=0;i<h.l.length;i++)if(h.l[i][0]===k)v=v===null?h.l[i][1]:v+', '+h.l[i][1];
 return v;}
/* one of each, sorted, but a server's cookies one by one */
function headersList(h){
 var out=[],at=new Map();
 h.l.forEach(function(p){
  var e=p[0]==='set-cookie'?undefined:at.get(p[0]);
  if(e)e[1]+=', '+p[1];
  else{e=[p[0],p[1]];at.set(p[0],e);out.push(e);}});
 return out.sort(function(a,b){return a[0]<b[0]?-1:a[0]>b[0]?1:0;});}
function Headers(init){
 if(!new.target)throw new TypeError("Failed to construct 'Headers': Please use the 'new' operator, this DOM object constructor cannot be called as a function.");
 var h={l:[],g:''};
 HEADERS.set(this,h);headersFill(h,init);}
/* made here, with a guard, and filled before it closes */
function headersMake(g,init,list){
 var o=Object.create(Headers.prototype),h={l:list||[],g:g};
 HEADERS.set(o,h);headersFill(h,init);
 return o;}
Headers.prototype={
 append:function append(k,v){headersAdd(recordGet(HEADERS,this),k,v,"execute 'append' on");},
 'delete':function(k){
  var h=recordGet(HEADERS,this),w="execute 'delete' on";k=headerName(k,w);
  if(!headersClosed(h,k,w))h.l=h.l.filter(function(p){return p[0]!==k;});},
 get:function get(k){return headersGet(recordGet(HEADERS,this),headerName(k,"execute 'get' on"));},
 getSetCookie:function getSetCookie(){
  return recordGet(HEADERS,this).l.filter(function(p){return p[0]==='set-cookie';}).map(function(p){return p[1];});},
 has:function has(k){return headersGet(recordGet(HEADERS,this),headerName(k,"execute 'has' on"))!==null;},
 set:function set(k,v){
  var h=recordGet(HEADERS,this),w="execute 'set' on",first=true;k=headerName(k,w);v=headerValue(v,w);
  if(headersClosed(h,k,w))return;
  h.l=h.l.filter(function(p){
   if(p[0]!==k)return true;
   if(!first)return false;
   first=false;p[1]=v;return true;});
  if(first)h.l.push([k,v]);},
 entries:function entries(){return headersPairs(recordGet(HEADERS,this),0);},
 forEach:function forEach(f,t){
  headersList(recordGet(HEADERS,this)).forEach(function(p){f.call(t,p[1],p[0],this);},this);},
 keys:function keys(){return headersPairs(recordGet(HEADERS,this),1);},
 values:function values(){return headersPairs(recordGet(HEADERS,this),2);}};
function headersPairs(h,kind){return pairIterator('Headers',function(){return headersList(h);},kind);}
Object.defineProperty(Headers.prototype,'constructor',{configurable:true,writable:true,value:Headers});
Object.defineProperty(Headers.prototype,Symbol.iterator,{configurable:true,writable:true,value:Headers.prototype.entries});
recordShows(Headers,HEADERS,[]);

function isStream(v){return typeof v==='object'&&v!==null&&typeof v.getReader==='function'&&
 Object.prototype.toString.call(v)==='[object ReadableStream]';}
/* A body: d, its bytes in an ArrayBuffer or its text; s, the stream a page
   gave or was given of it; live, what is still coming of one (LiveBody); used,
   whether it was read. Null for no body. */
function bodyMake(v,typed){
 var x;
 if(v===undefined||v===null)return null;
 if(isStream(v)){
  if(v.locked||v._disturbed)throw new TypeError('ReadableStream is locked or disturbed');
  return {d:null,s:v,live:null,used:false};}
 x=bodyOf(v);
 if(x.type!==null)typed(x.type);
 return {d:x.data,s:null,live:null,used:false};}
function bodyUsed(b){return b!==null&&(b.used||b.s!==null&&!!b.s._disturbed);}
function bodyBytes(d){
 if(typeof d!=='string')return d;
 var e=NV.__vitaUtf8Encode(d);
 return e.buffer;}
function joinParts(parts){
 var n=0,at=0,u;
 if(parts.length===1)return parts[0];
 parts.forEach(function(p){n+=p.byteLength;});
 u=new Uint8Array(n);
 parts.forEach(function(p){u.set(new Uint8Array(p),at);at+=p.byteLength;});
 return u.buffer;}
/* What comes of a fetch whose Response a page has already (VitaSurf): the
   pieces, for every body that reads it, a clone's too, and how it ended */
function LiveBody(stop){this.parts=[];this.size=0;this.done=false;this.err=undefined;this.wait=[];this.readers=1;this.stop=stop;}
LiveBody.prototype={
 add:function(ab){
  if(this.done||!ab.byteLength)return;
  this.parts.push(ab);this.size+=ab.byteLength;
  /* what is kept for a page that has not read it has a limit */
  if(this.size>8388608&&this.size>NV.__vitaMaxBody()){this.stop();this.end(new TypeError('network error'));return;}
  this.tell();},
 end:function(err){
  if(this.done)return;
  this.done=true;this.err=err;this.tell();},
 tell:function(){var w=this.wait;this.wait=[];w.forEach(function(f){f();});},
 all:function(){
  var t=this;
  return new Promise(function(res,rej){
   (function look(){
    if(!t.done){t.wait.push(look);return;}
    if(t.err!==undefined){rej(t.err);return;}
    var ab=joinParts(t.parts.length?t.parts:[new ArrayBuffer(0)]);
    if(t.readers===1)t.parts=[];
    res(ab);})();});},
 /* a stream of it from its start. One that nobody else reads does not keep
    what it has handed on */
 stream:function(){
  var t=this,at=0;
  return NV.__vitaNewStream({type:'bytes',
   pull:function(c){
    return new Promise(function(res,rej){
     (function look(){
      if(at<t.parts.length){
       /* a copy: a reader may take the bytes away with it */
       var p=t.parts[at];
       if(t.readers===1){t.parts.shift();t.size-=p.byteLength;}
       else{at++;p=p.slice(0);}
       c.enqueue(new Uint8Array(p));res();return;}
      if(!t.done){t.wait.push(look);return;}
      if(t.err!==undefined){c.error(t.err);res();return;}
      c.close();if(c.byobRequest)c.byobRequest.respond(0);res();})();});},
   cancel:function(){if(--t.readers<1&&!t.done){t.stop();t.end();}}});}};
/* the stream a page asks a Request or Response for, made once */
function bodyStream(b){
 if(b===null)return null;
 if(b.s)return b.s;
 if(b.live&&!b.used)b.s=b.live.stream();
 else{
  var left=b.used?null:bodyBytes(b.d);
  b.s=NV.__vitaNewStream({type:'bytes',pull:function(c){
   if(left&&left.byteLength)c.enqueue(new Uint8Array(left.slice(0)));
   left=null;c.close();if(c.byobRequest)c.byobRequest.respond(0);}});}
 /* one that was read is locked for good */
 if(b.used)b.s.getReader();
 return b.s;}
/* a body read to its end: a promise of its text, or its bytes */
function bodyRead(b,what,asText){
 if(b===null)return Promise.resolve(asText?'':new ArrayBuffer(0));
 if(bodyUsed(b)||b.s&&b.s.locked)
  return Promise.reject(new TypeError("Failed to execute '"+what+"': body stream already read"));
 b.used=true;
 function text(ab){return asText?new REAL.TextDecoder().decode(ab):ab;}
 if(b.s){
  var parts=[],r=b.s.getReader();
  return (function next(){return r.read().then(function(p){
   if(p.done)return text(joinParts(parts.length?parts:[new ArrayBuffer(0)]));
   var v=p.value;
   if(!(v instanceof Uint8Array))throw new TypeError('Received non-Uint8Array chunk');
   parts.push(v.buffer.slice(v.byteOffset,v.byteOffset+v.byteLength));return next();});})();}
 if(b.live)return b.live.all().then(function(ab){return asText?text(ab):b.live.readers>1?ab.slice(0):ab;});
 return Promise.resolve(asText?typeof b.d==='string'?b.d:text(b.d):bodyBytes(b.d));}
/* the same body again, for a clone; what was read is not to be had twice */
function bodyClone(r){
 var b=r.body,t;
 if(b===null)return null;
 if(b.s){
  t=b.s.tee();b.s=t[0];b.live=null;b.d=null;
  return {d:null,s:t[1],live:null,used:false};}
 if(b.live)b.live.readers++;
 return {d:b.d,s:null,live:b.live,used:false};}
/* what Request and Response both have to read theirs by */
function bodyMethods(C,map){
 var P=C.prototype,on="' on '"+C.name;
 function type(o){return headersGet(recordGet(HEADERS,recordGet(map,o).headers),'content-type')||'';}
 function method(k,asText,f){
  P[k]={[k](){var o=this,r=map.get(o);
   if(!r)return Promise.reject(new TypeError('Illegal invocation'));
   var p=bodyRead(r.body,k+on,asText);
   return f?p.then(function(v){return f(v,o);}):p;}}[k];}
 method('arrayBuffer',false);
 method('blob',false,function(ab,o){return new Blob([ab],{type:type(o)});});
 method('bytes',false,function(ab){return new Uint8Array(ab);});
 method('formData',false,function(ab,o){return bodyForm(ab,type(o));});
 method('json',true,function(t){return JSON.parse(t);});
 method('text',true);
 Object.defineProperty(P,'bodyUsed',{configurable:true,enumerable:true,get:function(){return bodyUsed(recordGet(map,this).body);}});
 Object.defineProperty(P,'body',{configurable:true,enumerable:true,get:function(){return bodyStream(recordGet(map,this).body);}});}

var RESPONSES=new WeakMap();
/* one made here, with what a page's own cannot have */
function responseMake(r){
 var o=Object.create(Response.prototype);
 RESPONSES.set(o,{status:r.status||0,ok:r.status>=200&&r.status<300,statusText:r.statusText||'',
  headers:r.headers||headersMake('immutable'),url:r.url||'',type:r.type||'default',
  redirected:!!r.redirected,body:r.body||null});
 return o;}
NV.__vitaResponse=function(r){
 r.headers=headersMake('immutable',undefined,r.headers);
 r.body=bodyMake(r.body,function(){});
 return responseMake(r);};
function Response(body,init){
 var why="Failed to construct 'Response': ",s,t,h,b;
 if(!new.target)throw new TypeError(why+"Please use the 'new' operator, this DOM object constructor cannot be called as a function.");
 if(init===undefined||init===null)init={};
 s=init.status===undefined?200:init.status&0xffff;t=init.statusText===undefined?'':String(init.statusText);
 if(s<200||s>599)throw new RangeError(why+'The status provided ('+s+') is outside the range [200, 599].');
 if(/[^\t\x20-\x7e\x80-\xff]/.test(t))throw new TypeError(why+'Invalid statusText');
 h=headersMake('',init.headers);
 b=bodyMake(body,function(type){if(!h.has('content-type'))h.set('content-type',type);});
 if(b!==null&&(s===204||s===205||s===304))throw new TypeError(why+'Response with null body status cannot have body');
 RESPONSES.set(this,{status:s,ok:s<300,statusText:t,headers:h,url:'',type:'default',redirected:false,body:b});}
Response.prototype={clone:function clone(){
 var r=recordGet(RESPONSES,this),c={};
 if(bodyUsed(r.body)||r.body&&r.body.s&&r.body.s.locked)throw new TypeError("Failed to execute 'clone' on 'Response': Response body is already used");
 Object.assign(c,r);
 c.headers=headersMake('',r.headers);HEADERS.get(c.headers).g=HEADERS.get(r.headers).g;
 c.body=bodyClone(r);
 var o=Object.create(Response.prototype);RESPONSES.set(o,c);return o;}};
Object.defineProperty(Response.prototype,'constructor',{configurable:true,writable:true,value:Response});
recordShows(Response,RESPONSES,['type','url','redirected','status','ok','statusText','headers']);
bodyMethods(Response,RESPONSES);
Response.error=function error(){return responseMake({type:'error'});};
Response.redirect=function redirect(url,status){
 var why="Failed to execute 'redirect' on 'Response': ",u;
 try{u=new URL(String(url),D.baseURI).href;}catch(e){throw new TypeError(why+'Invalid URL');}
 status=status===undefined?302:status&0xffff;
 if([301,302,303,307,308].indexOf(status)<0)throw new RangeError(why+'Invalid status code');
 return responseMake({status:status,headers:headersMake('immutable',undefined,[['location',u]])});};
Response.json=function json(o,init){
 var t=JSON.stringify(o),i=init||{},h=headersMake('',i.headers);
 if(t===undefined)throw new TypeError("Failed to execute 'json' on 'Response': The data is not JSON serializable");
 if(!h.has('content-type'))h.set('content-type','application/json');
 return new Response(t,{status:i.status,statusText:i.statusText,headers:h});};

/* the FormData a body holds, by its type: multipart, or as a form's
   address-like one */
function bodyForm(buf,type){
 var f=new FormData(),m=/^multipart\/form-data\b.*?;\s*boundary=(?:"([^"]+)"|([^;\s]+))/i.exec(type),
  u,s,b,at,end,head,name,file,ct;
 if(!m){
  if(!/^application\/x-www-form-urlencoded\b/i.test(type))throw new TypeError('Failed to fetch');
  new URLSearchParams(new REAL.TextDecoder().decode(buf)).forEach(function(v,k){f.append(k,v);});
  return f;}
 function utf8(t){var o=new Uint8Array(t.length),i;for(i=0;i<t.length;i++)o[i]=t.charCodeAt(i);
  return new REAL.TextDecoder().decode(o);}
 u=new Uint8Array(buf);s=latinOf(u);b='--'+(m[1]||m[2]);
 at=s.indexOf(b);
 while(at>=0&&s.substr(at+b.length,2)!=='--'){
  at+=b.length+2;
  end=s.indexOf('\r\n'+b,at);head=s.indexOf('\r\n\r\n',at);
  if(end<0||head<0||head>end)throw new TypeError('Failed to fetch');
  m=s.slice(at,head);
  name=/;\s*name="([^"]*)"/i.exec(m);file=/;\s*filename="([^"]*)"/i.exec(m);
  ct=/^content-type:\s*(.*)$/im.exec(m);
  if(!name)throw new TypeError('Failed to fetch');
  if(file)f.append(utf8(name[1]),new File([u.subarray(head+4,end)],utf8(file[1]),{type:ct?ct[1].trim():'text/plain'}));
  else f.append(utf8(name[1]),new REAL.TextDecoder().decode(u.subarray(head+4,end)));
  at=end+2;}
 return f;}
/* an address as a request has it: whole, and with no password in it */
function requestURL(u,why){
 var p;
 try{p=new URL(String(u),D.baseURI);}
 catch(e){throw new TypeError(why+"Failed to parse URL from "+u);}
 if(p.username||p.password)throw new TypeError(why+'Request cannot be constructed from a URL that includes credentials: '+u);
 return p.href;}
var REQUESTS=new WeakMap(),REQUEST_ENUMS={
 mode:['cors','no-cors','same-origin','navigate'],credentials:['same-origin','include','omit'],
 cache:['default','no-store','reload','no-cache','force-cache','only-if-cached'],
 redirect:['follow','error','manual'],
 referrerPolicy:['','no-referrer','no-referrer-when-downgrade','origin','origin-when-cross-origin',
  'same-origin','strict-origin','strict-origin-when-cross-origin','unsafe-url']};
function Request(input,init){
 var why="Failed to construct 'Request': ",from,r,k,v,b,h;
 if(!new.target)throw new TypeError(why+"Please use the 'new' operator, this DOM object constructor cannot be called as a function.");
 if(!arguments.length)throw new TypeError(why+'1 argument required, but only 0 present.');
 if(init===undefined||init===null)init={};
 from=typeof input==='object'&&input!==null&&REQUESTS.get(input)||null;
 r=from?Object.assign({},from):{url:requestURL(input,why),method:'GET',headers:null,destination:'',referrer:'about:client',
  referrerPolicy:'',mode:'cors',credentials:'same-origin',cache:'default',redirect:'follow',
  integrity:'',keepalive:false,isReloadNavigation:false,isHistoryNavigation:false,duplex:'half',given:null,follows:null,body:null};
 r.follows=null;if(from)r.given=from.follows||from.given;
 for(k in REQUEST_ENUMS)if(HAS.call(REQUEST_ENUMS,k))if(init[k]!==undefined){
  v=String(init[k]);
  if(REQUEST_ENUMS[k].indexOf(v)<0)throw new TypeError(why+"Failed to read the '"+k+"' property from 'RequestInit': The provided value '"+v+"' is not a valid enum value of type Request"+k.charAt(0).toUpperCase()+k.slice(1)+'.');
  r[k]=v;}
 if(r.mode==='navigate'&&init.mode!==undefined)throw new TypeError(why+'Cannot construct a Request with a RequestInit whose mode member is set as \'navigate\'.');
 if(init.referrer!==undefined){v=String(init.referrer);r.referrer=v===''?'':requestURL(v,why);}
 if(init.integrity!==undefined)r.integrity=String(init.integrity);
 if(init.keepalive!==undefined)r.keepalive=!!init.keepalive;
 if(init.method!==undefined)r.method=httpMethod(init.method,why);
 if(init.signal!==undefined){
  if(init.signal!==null&&!(init.signal instanceof AbortSignal))throw new TypeError(why+"member signal is not of type AbortSignal.");
  r.given=init.signal;}
 if(r.mode==='no-cors'&&!/^(GET|HEAD|POST)$/.test(r.method))throw new TypeError(why+"'"+r.method+"' is unsupported in no-cors mode.");
 h=r.headers=headersMake('request',init.headers!==undefined?init.headers:from?from.headers:undefined);
 b=init.body===undefined?null:init.body;
 if((b!==null||from&&from.body)&&(r.method==='GET'||r.method==='HEAD'))throw new TypeError(why+'Request with GET/HEAD method cannot have body.');
 if(b!==null)r.body=bodyMake(b,function(type){if(!h.has('content-type'))h.set('content-type',type);});
 else if(from&&from.body){
  if(bodyUsed(from.body)||from.body.s&&from.body.s.locked)throw new TypeError(why+'Cannot construct a Request with a Request object that has already been used.');
  /* the other gives it up */
  r.body={d:from.body.d,s:from.body.s,live:null,used:false};
  from.body.used=true;from.body.s=null;}
 REQUESTS.set(this,r);}
Request.prototype={clone:function clone(){
 var r=recordGet(REQUESTS,this),c,o;
 if(bodyUsed(r.body)||r.body&&r.body.s&&r.body.s.locked)throw new TypeError("Failed to execute 'clone' on 'Request': Request body is already used");
 c=Object.assign({},r);c.headers=headersMake('request',r.headers);c.given=r.follows||r.given;c.follows=null;c.body=bodyClone(r);
 o=Object.create(Request.prototype);REQUESTS.set(o,c);return o;}};
Object.defineProperty(Request.prototype,'constructor',{configurable:true,writable:true,value:Request});
recordShows(Request,REQUESTS,['method','url','headers','destination','referrer','referrerPolicy','mode','credentials',
 'cache','redirect','integrity','keepalive','isReloadNavigation','isHistoryNavigation','duplex']);
/* a signal of its own, which does what the one it was given does; made when
   it is first asked for, as few are */
Object.defineProperty(Request.prototype,'signal',{configurable:true,enumerable:true,get:function(){
 var r=recordGet(REQUESTS,this);
 return r.follows||(r.follows=r.given?AbortSignal.any([r.given]):new AbortController().signal);}});
bodyMethods(Request,REQUESTS);

function originOther(u){
 if(NV.__vitaOpaque)return true;
 try{return new URL(u,location.href).origin!==W.origin;}catch(e){return true;}}
/* an answer's headers as a list, from the network layer's lines */
function headerLines(t){
 var l=[];
 t.split('\n').forEach(function(line){var i=line.indexOf(':');if(i>0)l.push([line.slice(0,i).trim().toLowerCase(),line.slice(i+1).trim()]);});
 return l;}
/* fetch hands its Response over as soon as the headers are here, and the body
   as it comes (VitaSurf), as a page that shows an answer while it is written
   reads it; it had been an XMLHttpRequest, and told of at its end. */
function fetchRun(input,init,resolve,reject){
 var req=new Request(input,init),r=REQUESTS.get(req),sig=r.given,id=0,live=null,over=false,sri=r.integrity,
  h=HEADERS.get(r.headers).l.map(function(p){return p[0]+': '+p[1];});
 function ended(){if(sig)sig.removeEventListener('abort',stopped);}
 function fail(e){ended();if(over)return;over=true;if(live)live.end(e);else reject(e);}
 function lost(){fail(new TypeError('Failed to fetch'));}
 function answer(status,lines,url,how,reason,body){
  var other=originOther(url);
  if(how===2)return responseMake({type:'opaqueredirect',url:r.url});
  /* another origin's answer to a no-cors request is there, and says
     nothing of itself */
  if(r.mode==='no-cors'&&other)return responseMake({type:'opaque'});
  if(status===204||status===205||status===304)body=null;
  return responseMake({status:status,statusText:reason,headers:headersMake('immutable',undefined,headerLines(lines)),
   url:url.split('#')[0],type:other&&!/^(data|blob):/i.test(url)?'cors':'basic',redirected:how===1,body:body});}
 function whole(status,lines,ab,url,how,reason){
  if(over)return;over=true;ended();
  if(sri!==''&&!NV.__vitaIntegrity(sri,ab)){reject(new TypeError('Failed to fetch'));return;}
  resolve(answer(status,lines,url,how,reason,{d:ab,s:null,live:null,used:false}));}
 if(sig){
  if(sig.aborted){reject(sig.reason);return;}
  sig.addEventListener('abort',stopped);}
 function stopped(){
  ended();
  if(over&&!(live&&!live.done))return;
  if(id)NV.__vitaFetchAbort(id);
  over=false;fail(sig.reason);}
 if(r.mode==='same-origin'&&originOther(r.url)){lost();return;}
 if(/^data:/i.test(r.url)){
  var du=r.method==='GET'?dataURL(r.url):null;
  if(!du){lost();return;}
  /* what is at hand answers no sooner than a task, before which it may be
     aborted */
  NV.__vitaQueueTask(function(){whole(200,'content-type: '+du.type,du.bytes,r.url,0,'OK');});
  return;}
 if(/^blob:/i.test(r.url)){
  var bo=blobTable()[r.url.split('#')[0]];
  if(r.method!=='GET'||!bo||!bo._u||!NV.__vitaPolicy('connect',r.url,null)){lost();return;}
  var bd=bodyOf(bo).data;
  NV.__vitaQueueTask(function(){
   whole(200,(bo.type?'content-type: '+bo.type+'\n':'')+'content-length: '+bo.size,bd,r.url,0,'OK');});
  return;}
 function send(data){
  if(over)return;
  /* an empty value takes the network layer's own default away */
  if(!/^(GET|HEAD)$/.test(r.method)&&headersGet(HEADERS.get(r.headers),'content-type')===null)h.push('Content-Type:');
  id=NV.__vitaFetch(r.url,r.method,h,data,0,function(status,lines,bytes,err,url,how,reason){
   id=0;
   if(err){lost();return;}
   if(!live){whole(status,lines,bytes,url||r.url,how,reason);return;}
   live.add(bytes);live.end();ended();
  /* nothing of one with an integrity is told before all of it is held to it */
  },sri!==''?undefined:function(status,lines,bytes,reason,url,how){
   if(!live){
    live=new LiveBody(function(){if(id){NV.__vitaFetchAbort(id);id=0;}});
    over=true;
    resolve(answer(status,lines,url,how,reason,{d:null,s:null,live:live,used:false}));}
   live.add(bytes);
  },(r.credentials==='omit'?1:r.credentials==='include'?2:0)|(r.mode==='no-cors'?4:0)|(r.mode==='same-origin'?512:0)|
   (r.redirect==='error'?8:r.redirect==='manual'?16:0)|
   (r.cache==='no-store'||r.cache==='reload'?64:r.cache==='no-cache'?128:0));
  if(!id)lost();}
 if(r.body===null)send(null);
 else if(r.body.s)bodyRead(r.body,'fetch',false).then(send,fail);
 else{r.body.used=true;send(r.body.d);}}
W.fetch=function fetch(input){
 var a=arguments,o=otherCall(this,'fetch');
 if(o)return o.apply(this,a);
 return new Promise(function(resolve,reject){
  if(!a.length)throw new TypeError("Failed to execute 'fetch' on 'Window': 1 argument required, but only 0 present.");
  fetchRun(a[0],a[1],resolve,reject);});};
NV.__vitaOwnCalls.fetch=W.fetch;
W.Headers=Headers;W.Response=Response;W.Request=Request;
/* An AbortSignal is an EventTarget (VitaSurf): its listeners are the
   prelude's, so each is called with the signal as this, an object with
   handleEvent and once work, and the abort event is a trusted Event.
   It had kept its own list and called each listener as a bare
   function with a plain object, and a reason left out was an Error:
   CNN's video player reads this.reason in its listener, and threw. */
function AbortSignal(){this.aborted=false;this.reason=undefined;}
AbortSignal.prototype=Object.create(EventTarget.prototype);
Object.defineProperty(AbortSignal.prototype,'constructor',{value:AbortSignal,writable:true,configurable:true});
handlersOn(AbortSignal.prototype,'abort');
AbortSignal.prototype.throwIfAborted=function(){if(this.aborted)throw this.reason;};
function signalAbort(s,reason){
 if(s.aborted)return;
 s.aborted=true;
 s.reason=reason===undefined?new DOMException('signal is aborted without reason','AbortError'):reason;
 etFire(s,uaEvent(new Event('abort')));}
AbortSignal.timeout=function(ms){var c=new AbortController();setTimeout(function(){signalAbort(c.signal,new DOMException('signal timed out','TimeoutError'));},ms);return c.signal;};
function AbortController(){this.signal=new AbortSignal();}
AbortController.prototype.abort=function(reason){signalAbort(this.signal,reason);};
W.AbortController=AbortController;W.AbortSignal=AbortSignal;
/* encode is native (VitaSurf): it had been encodeURIComponent and a
   copy a byte at a time in script, which also threw on a lone
   surrogate where the standard writes the replacement character */
W.TextEncoder=function(){};
Object.defineProperty(REAL.TextEncoder.prototype,'encoding',{configurable:true,
 enumerable:true,get:function(){return 'utf-8';}});
REAL.TextEncoder.prototype.encode=function(s){
 return NV.__vitaUtf8Encode(s===undefined?'':String(s));};
/* A real UTF-8 decoder. The old one built the string a character at a
 * time, wrapped the whole buffer whenever it was handed anything but a
 * Uint8Array -- a DataView or an Int8Array lost its byteOffset and
 * length, so the caller got the rest of the file as well -- and on
 * invalid input returned the bytes as Latin-1 instead of substituting
 * U+FFFD. three.js reads the JSON chunk of a .glb through this. */
/* TextDecoder as the Encoding standard has it (VitaSurf): decode(input,
   {stream: true}) holds back what ends a chunk part way through a
   character (an incomplete UTF-8 sequence, an odd UTF-16 byte, a lead
   surrogate) and puts it before the next chunk, a byte order mark is
   dropped only where the stream starts and never with ignoreBOM, and
   fatal throws where the replacement character would go. The options
   had been ignored: a character cut between two chunks became two
   U+FFFD, and React's server component reader, which decodes its text
   rows so, read text that was not the server's. */
var TD_STATE=new WeakMap();
W.TextDecoder=function(label,options){
 var l=label===undefined?'utf-8':String(label).replace(/^[\t\n\f\r ]+|[\t\n\f\r ]+$/g,'').toLowerCase(),
  name=l==='utf-8'?'UTF-8':NV.__vitaCharset(l);
 if(name===null)
  throw new RangeError("Failed to construct 'TextDecoder': The encoding label provided ('"+label+"') is invalid.");
 this.encoding=name.toLowerCase();
 this.fatal=!!(options&&options.fatal);
 this.ignoreBOM=!!(options&&options.ignoreBOM);
 TD_STATE.set(this,{pend:null,started:false,name:name});};
/* where a stream's UTF-8 may be cut: the start of an incomplete but so
   far valid sequence at the end, or n */
function utf8Cut(v){
 var n=v.length,k=n-1,stop=n>3?n-3:0,c,len,lo,hi,j;
 for(;k>=stop;k--)if((v[k]&0xc0)!==0x80)break;
 if(k<stop)return n;
 c=v[k];lo=0x80;hi=0xbf;
 if(c>=0xc2&&c<=0xdf)len=2;
 else if(c>=0xe0&&c<=0xef){len=3;if(c===0xe0)lo=0xa0;if(c===0xed)hi=0x9f;}
 else if(c>=0xf0&&c<=0xf4){len=4;if(c===0xf0)lo=0x90;if(c===0xf4)hi=0x8f;}
 else return n;
 if(n-k>=len)return n;
 for(j=k+1;j<n;j++)
  if(v[j]<(j===k+1?lo:0x80)||v[j]>(j===k+1?hi:0xbf))return n;
 return k;}
REAL.TextDecoder.prototype.decode=function(b,options){
 var st=TD_STATE.get(this);
 if(!st)throw new TypeError('Illegal invocation');
 var stream=!!(options&&options.stream);
 var v,out=[],i=0,n,c,cp,need,m;
 if(b===undefined||b===null)v=new Uint8Array(0);
 else if(b instanceof Uint8Array)v=b;
 else if(b&&b.buffer instanceof ArrayBuffer)
  /* any other view: keep the window it describes */
  v=new Uint8Array(b.buffer,b.byteOffset,b.byteLength);
 else if(b instanceof ArrayBuffer)v=new Uint8Array(b);
 else return String(b);
 if(st.pend){
  m=new Uint8Array(st.pend.length+v.length);
  m.set(st.pend);m.set(v,st.pend.length);v=m;st.pend=null;}
 n=v.length;
 var bom=!this.ignoreBOM&&!st.started;
 if(!stream){st.started=false;}
 if(this.encoding!=='utf-8'){
  /* the Encoding Standard's other encodings, in C. ISO-2022-JP's bytes mean
     what the last escape before them says, so its stream is read whole */
  if(stream&&st.name==='ISO-2022-JP'){st.pend=v.slice();return '';}
  if(n>1&&/^UTF-16/.test(st.name)){
   /* a byte order mark, where the stream starts */
   if(bom&&(v[st.name==='UTF-16LE'?0:1]===0xff)&&v[st.name==='UTF-16LE'?1:0]===0xfe){v=v.subarray(2);n-=2;}
   if(stream)st.started=true;}
  m=NV.__vitaCharsetDecode(st.name,v,this.fatal,stream);
  if(m===undefined)throw new TypeError("Failed to execute 'decode' on 'TextDecoder': The encoded data was not valid.");
  if(!stream)return m;
  if(m[1])st.pend=v.slice(n-m[1]);
  return m[0];}
 if(stream){
  var cut=utf8Cut(v);
  if(cut<n){st.pend=v.slice(cut);v=v.subarray(0,cut);n=cut;}
  if(n>0)st.started=true;
  else if(st.pend)return '';}
 /* valid utf-8 is decoded in C in one go (VitaSurf); anything else
    comes back undefined and is decoded here */
 if(typeof NV.__vitaUtf8Decode==='function'){
  var fast=NV.__vitaUtf8Decode(v,bom);if(fast!==undefined)return fast;}
 /* utf-8, with a leading byte order mark dropped */
 if(bom&&n>=3&&v[0]===0xef&&v[1]===0xbb&&v[2]===0xbf)i=3;
 /* One U+FFFD per maximal subpart, as the encoding standard puts it:
    a sequence that goes wrong at its second byte gives one for the
    lead and then reconsiders the rest, rather than swallowing them.
    The bounds on the first continuation byte are what rule out an
    overlong form and a surrogate. */
 var lo,hi,j,fatal=this.fatal;
 function bad(){
  if(fatal)throw new TypeError("Failed to execute 'decode' on 'TextDecoder': The encoded data was not valid.");
  out.push(0xfffd);}
 for(;i<n;i++){
  c=v[i];
  if(c<0x80){out.push(c);continue;}
  if(c>=0xc2&&c<=0xdf){cp=c&0x1f;need=1;lo=0x80;hi=0xbf;}
  else if(c>=0xe0&&c<=0xef){cp=c&0x0f;need=2;
   lo=c===0xe0?0xa0:0x80;hi=c===0xed?0x9f:0xbf;}
  else if(c>=0xf0&&c<=0xf4){cp=c&0x07;need=3;
   lo=c===0xf0?0x90:0x80;hi=c===0xf4?0x8f:0xbf;}
  else{bad();continue;}
  for(j=1;j<=need;j++){
   if(i+j>=n||v[i+j]<(j===1?lo:0x80)||v[i+j]>(j===1?hi:0xbf))break;
   cp=(cp<<6)|(v[i+j]&0x3f);}
  if(j<=need){bad();i+=j-1;continue;}
  i+=need;
  if(cp>0xffff){cp-=0x10000;out.push(0xd800|(cp>>10),0xdc00|(cp&0x3ff));}
  else out.push(cp);}
 return joinCodes(out);};
/* fromCharCode takes the whole array, but not a million arguments at
   once: hand it blocks. */
function joinCodes(codes){
 var s='',i,n=codes.length,F=String.fromCharCode;
 for(i=0;i<n;i+=8192)s+=F.apply(null,codes.slice(i,i+8192));
 return s;}
/* --- custom elements ---------------------------------------------------
 * The registry, upgrades and the reactions, as the HTML standard has them
 * (VitaSurf). The bindings see every move and every attribute change and say
 * which elements that may be custom ones it concerns (NV.__vitaCE,
 * NV.__vitaCEAttr; ce_tell in qjs.c); what that calls for is queued on the
 * element and run before the method that caused it returns. Nothing is
 * looked for before a page defines its first one.
 *
 * An element keeps its state: __ceState, nothing while it may yet be
 * upgraded, 1 while its constructor runs, 2 once it is a custom element and
 * 3 if that failed; __ceDef, its definition; __ceConn, whether it was last
 * told it is connected; __ceQ, its reactions.
 */
var CE=Object.create(null),CEn=0,CEwait=Object.create(null),CEctors=new Map(),
 CEQ=[],CEhold=0,CEclone=0,CEdefining=false,CE_DONE={},CE_NONE=[],
 ceApply=Reflect.apply,ceNew=Reflect.construct,
 CE_LIST=NV.__vitaCECandidates,CE_KEY=NV.__vitaCEKey,CE_INERT=NV.__vitaCEInert,
 CE_ATTRS=NV.__vitaCEAttrs,CE_MADE=NV.__vitaCEMade,CE_ON=NV.__vitaCEOn,
 CE_OBSERVE=NV.__vitaCEObserve,CE_STATE=NV.__vitaCEState,CEforms=false,CE_PARSED=NV.__vitaParsedCustom,ceParsed=0,
 IS_CTOR=NV.__vitaIsConstructor;
CEctors.get=Map.prototype.get;CEctors.set=Map.prototype.set;
/* createElement without any of this, and what a form-associated element
   hears of its form (ElementInternals, below) */
var ceRawCreate=null,ceForm=null;
/* the constructor every element interface has: only a class defined as a
   custom element can be made or, while an element is upgraded, handed the
   element. The one being upgraded is on its own definition's stack: it had
   been given to whatever class was constructed meanwhile, so an element that
   made another in its constructor got itself. */
function ceConstruct(nt,active,name){
 var d,el,st,p;
 if(nt===undefined)throw new TypeError("Failed to construct '"+name+
  "': Please use the 'new' operator, this DOM object constructor cannot be "+
  'called as a function.');
 d=nt===active?undefined:CEctors.get(nt);
 if(!d||d.base!==active)
  throw new TypeError("Failed to construct '"+name+"': Illegal constructor");
 p=nt.prototype;
 if(p===null||(typeof p!=='object'&&typeof p!=='function'))p=active.prototype;
 st=d.stack;
 if(!st.length){
  el=ceRawCreate.call(D,d.ext||d.name);
  if(d.ext)OWN_SET.call(el,'is',d.name);
  Object.setPrototypeOf(el,p);
  el.__ceState=2;el.__ceDef=d;CE_STATE(el,'\x01');
  return el;}
 el=st[st.length-1];
 if(el===CE_DONE)throw new TypeError("Failed to construct '"+name+
  "': This instance is already constructed");
 Object.setPrototypeOf(el,p);
 st[st.length-1]=CE_DONE;
 return el;}
function CEBase(){return ceConstruct(new.target,CEBase,'HTMLElement');}
CEBase.prototype=P;
/* It is HTMLElement to the page, whatever it is called here. */
try{Object.defineProperty(CEBase,'name',
 {configurable:true,value:'HTMLElement'});}catch(e){}
W.HTMLElement=CEBase;
/* Every HTML*Element alias shares it, so `extends HTMLDivElement` works. */
Object.keys(W).forEach(function(k){if(k.indexOf('HTML')===0&&k!=='HTMLDocument'&&W[k]===REAL.Element)W[k]=CEBase;});

/* An error in a constructor or a callback is the window's to hear, as an
   event handler's is. They were only written to the console, as something
   else, so no page's own error reporting knew a component had failed. */
function ceErr(e){try{NV.__vitaReportError(e);}catch(x){}}
/* In C, one call for the whole climb (VitaSurf): the parentNode walk
   here was a crossing into C per ancestor, and isConnected, which
   GitHub's components read from every attributeChangedCallback, was 8 %
   of its profile. The document object itself stays false, as it was. */
var ceConn=null;
function ceInDoc(n){
 if(!n||n===D)return false;
 if(ceConn===null)ceConn=typeof NV.__vitaConnected==='function'?NV.__vitaConnected:false;
 if(ceConn&&n.nodeType!==undefined)return ceConn(n);
 var r=D.documentElement;while(n){if(n===r)return true;n=n.parentNode;}return false;}

/* The definition for a key of __vitaCEKey's, or undefined: an autonomous
   one for its own name, or for a built-in element with an is, one that
   extends that element (VitaSurf). An autonomous definition had been
   taken for <template is="dom-if">, which Polymer then turns into a
   <dom-if> around the template, so the template became a dom-if, with no
   content, and youtube.com's app stopped there. */
function ceFind(key){
 var i=key.lastIndexOf(' '),d=CE[i<0?key:key.slice(0,i)];
 return d&&d.ext===(i<0?null:key.slice(i+1))?d:undefined;}
/* whether an element may yet be a custom one */
function ceMayBe(el){
 var k=CE_KEY(el);
 return k!==null&&CE_RESERVED.indexOf(' '+k+' ')<0;}
function ceDefOf(el){var k=CE_KEY(el);return k===null?undefined:ceFind(k);}

/* a reaction: [callback, arguments], or [definition] to upgrade to it */
function ceQueue(el,r){
 var q=el.__ceQ;
 if(!q){el.__ceQ=q=[];if(el.__ceQ!==q)return;}
 q.push(r);CEQ.push(el);}
function ceRunEl(el){
 var q=el.__ceQ,r;
 while(q.length){
  r=q.shift();
  try{
   if(r.length===1)ceUpgrade(el,r[0]);
   else ceApply(r[0],el,r[1]);}
  catch(e){ceErr(e);}}}
/* Run what is queued, unless one of the methods here that take several
   steps is still at it (CEhold); they do it as they end. A callback that
   moves elements about has what that calls for run within it. */
function ceRun(){
 var q,i;
 if(CEhold)return;
 while(CEQ.length){
  q=CEQ;CEQ=[];
  for(i=0;i<q.length;i++)ceRunEl(q[i]);}}
function ceClose(){if(CEhold>0)CEhold--;if(CEQ.length)ceRun();}

/* Elements waiting for their definition, by name (VitaSurf): what define()
   upgrades. Looking them up by tag in the document missed every one in a
   shadow tree, and Home Assistant's are nearly all in one. A browser
   keeps such a list too; this one forgets an element once it is
   upgraded, and stops growing at CE_PENDING_MAX. */
var CEpending=Object.create(null),CEpendingN=0,CE_PENDING_MAX=20000;
/* try to upgrade an element: queue it, or note that it waits */
function ceTry(el){
 var k,d,i;
 if(el.__ceState||el.__ceUp)return;
 k=CE_KEY(el);
 if(k===null)return;
 d=ceFind(k);
 if(d){el.__ceUp=true;ceQueue(el,[d]);return;}
 if(el.__cePending||CEpendingN>=CE_PENDING_MAX)return;
 i=k.lastIndexOf(' ');if(i>=0)k=k.slice(0,i);
 (CEpending[k]||(CEpending[k]=[])).push(el);CEpendingN++;
 el.__cePending=true;}
function ceUpgrade(el,d){
 var a,i,r;
 el.__ceUp=false;
 if(el.__ceState)return;
 el.__ceState=1;el.__ceDef=d;
 if(d.at){
  a=CE_ATTRS(el);
  for(i=0;i<a.length;i+=3)
   if(d.obs[a[i]])el.__ceQ.push([d.at,[a[i],null,a[i+1],a[i+2]]]);}
 if(ceInDoc(el)){el.__ceConn=true;if(d.cc)el.__ceQ.push([d.cc,CE_NONE]);}
 d.stack.push(el);
 try{
  if(d.noShadow&&SH_ROOT(el))throw new DOMException(
   'The element already has a ShadowRoot though it is disabled by '+
   "disabledFeatures static field.",'NotSupportedError');
  r=ceNew(d.ctor,CE_NONE);
  if(r!==el)throw new TypeError('The custom element constructor did not '+
   'produce the element being upgraded.');}
 catch(e){
  el.__ceState=3;el.__ceDef=undefined;el.__ceConn=false;el.__ceQ.length=0;
  throw e;}
 finally{d.stack.pop();}
 el.__ceState=2;CE_STATE(el,'\x01');
 if(d.form&&ceForm)ceForm(el,true);}

/* Whether a node is in a template's content, whose node document the
   HTML standard makes an inert one with no custom element registry, so
   that nothing there is upgraded until it is imported or connected
   (VitaSurf). Polymer reads its bindings from the attributes of its
   template's elements and then takes them away; upgraded in the content,
   each element had heard [[data.items]] as its attribute's value. */
function ceInert(n){
 var r=CE_INERT(n);
 return r===true||!!(r&&r.__tplContent);}
/* the elements a copy or a parse made */
function ceMade(root,self){
 var l=CE_LIST(root,self),i;
 for(i=0;i<l.length;i++)ceTry(l[i]);}
/* what the parser has put in the page since the last look */
function ceSweep(){
 var l=CE_LIST(D.documentElement,true),i,e,d;
 for(i=0;i<l.length;i++){
  e=l[i];
  if(!e.__ceState)ceTry(e);
  else if(e.__ceState===2&&!e.__ceConn){
   e.__ceConn=true;d=e.__ceDef;
   if(d.cc)ceQueue(e,[d.cc,CE_NONE]);}}
 ceRun();}
/* The bindings' word on elements that moved: flags 1 they were connected
   and left, 2 they are in the page, 4 in another document, 8 parsed, 16
   more is coming; and the documents if they changed theirs. */
NV.__vitaCE=function(list,flags,from,to){
 var i,e,s,d,n=list.length;
 if((flags&10)===8&&ceInert(list[0]))flags&=16;
 for(i=0;i<n;i++){
  e=list[i];s=e.__ceState;
  if(s===2){
   d=e.__ceDef;
   if(flags&1&&e.__ceConn){e.__ceConn=false;if(d.dc)ceQueue(e,[d.dc,CE_NONE]);}
   if(from&&d.ac)ceQueue(e,[d.ac,[from,to]]);
   if(flags&6&&!e.__ceConn){e.__ceConn=true;if(d.cc)ceQueue(e,[d.cc,CE_NONE]);}
   if(d.form&&ceForm)ceForm(e);}
  else if(!s&&flags&10)ceTry(e);}
 if(!(flags&16)&&CEQ.length)ceRun();};
NV.__vitaCEAttr=function(el,name,was,now,ns){
 var d=el.__ceState===2?el.__ceDef:null,l,i;
 if(!d){
  /* a fieldset, whose disabled is that of what is in it */
  if(CEforms&&name==='disabled'&&el.tagName==='FIELDSET'){
   l=CE_LIST(el,false);
   for(i=0;i<l.length;i++)if(l[i].__ceState===2&&l[i].__ceDef.form)ceForm(l[i]);
   if(CEQ.length)ceRun();}
  return;}
 if(d.at&&d.obs[name])ceQueue(el,[d.at,[name,was,now,ns]]);
 if(d.form&&ceForm&&(name==='form'||name==='disabled'))ceForm(el);
 if(CEQ.length)ceRun();};

function ceNoGo(m,name){
 return new DOMException("Failed to execute 'define' on "+
  "'CustomElementRegistry': "+m,name);}
/* a callback as it was when the element was defined */
function ceCallback(p,k){
 var f=p[k];
 if(f===undefined)return null;
 if(typeof f!=='function')throw new TypeError("Failed to execute 'define' on "+
  "'CustomElementRegistry': \""+k+'" is not a callable object');
 return f;}
/* a sequence of strings, by its iterator; undefined is an empty one */
function ceStrings(v,what){
 var out=[],it,r;
 if(v===undefined)return out;
 it=v!==null&&(typeof v==='object'||typeof v==='function')?v[Symbol.iterator]:null;
 if(typeof it!=='function')throw new TypeError("Failed to execute 'define' on "+
  "'CustomElementRegistry': The provided value cannot be converted to a sequence.");
 it=ceApply(it,v,CE_NONE);
 while(!(r=it.next()).done)out.push(String(r.value));
 return out;}
/* the interface of a built-in element, which a class that extends the
   element has to extend */
function ceInterface(ext){
 var el=ceRawCreate.call(D,ext),C=REAL[Object.prototype.toString.call(el).slice(8,-1)];
 return typeof C==='function'?C:CEBase;}
W.customElements={
 define:function(name,ctor){
  var opts=arguments[2],d,p,ext,j,list,wait,w,obs,dis;
  needArgs(arguments.length,2,'define');
  if(!IS_CTOR(ctor))throw new TypeError("Failed to execute 'define' on "+
   "'CustomElementRegistry': parameter 2 is not of type 'Function'.");
  name=String(name);
  ext=opts!==undefined&&opts!==null?opts['extends']:undefined;
  ext=ext===undefined?null:String(ext);
  if(!ceValidName(name))throw ceNoGo('"'+name+
   '" is not a valid custom element name','SyntaxError');
  if(CE[name])throw ceNoGo('the name "'+name+
   '" has already been used with this registry','NotSupportedError');
  if(CEctors.get(ctor))throw ceNoGo(
   'this constructor has already been used with this registry','NotSupportedError');
  if(ext!==null&&(ceValidName(ext)||(ext=ext.toLowerCase(),
    ceInterface(ext)===REAL.HTMLUnknownElement)))
   throw ceNoGo('"'+ext+'" is a valid custom element name or no HTML element',
    'NotSupportedError');
  if(CEdefining)throw ceNoGo('a definition is already under way','NotSupportedError');
  CEdefining=true;
  try{
   p=ctor.prototype;
   if(p===null||(typeof p!=='object'&&typeof p!=='function'))
    throw new TypeError("Failed to execute 'define' on 'CustomElementRegistry'"+
     ": constructor prototype is not an object");
   d={name:name,ext:ext,ctor:ctor,obs:Object.create(null),stack:[],
    cc:ceCallback(p,'connectedCallback'),dc:ceCallback(p,'disconnectedCallback'),
    mc:ceCallback(p,'connectedMoveCallback'),ac:ceCallback(p,'adoptedCallback'),
    at:ceCallback(p,'attributeChangedCallback')};
   obs=d.at?ceStrings(ctor.observedAttributes):CE_NONE;
   dis=ceStrings(ctor.disabledFeatures);
   d.noShadow=dis.indexOf('shadow')>=0;d.noInternals=dis.indexOf('internals')>=0;
   d.form=!!ctor.formAssociated;
   if(d.form){
    d.fa=ceCallback(p,'formAssociatedCallback');
    d.fr=ceCallback(p,'formResetCallback');
    d.fd=ceCallback(p,'formDisabledCallback');
    d.fs=ceCallback(p,'formStateRestoreCallback');}}
  finally{CEdefining=false;}
  d.base=ext===null?CEBase:ceInterface(ext);
  CE[name]=d;CEctors.set(ctor,d);
  for(j=0;j<obs.length;j++){d.obs[obs[j]]=true;CE_OBSERVE(obs[j]);}
  if(d.form){CEforms=true;CE_OBSERVE('form');CE_OBSERVE('disabled');}
  if(!CEn++){CE_ON();if(D.documentElement)ceMade(D.documentElement,true);}
  /* what the parser has built, and what waits in a shadow tree */
  list=D.getElementsByTagName(ext||name);wait=CEpending[name];
  for(j=0;j<list.length;j++)ceTry(list[j]);
  if(wait){
   delete CEpending[name];CEpendingN-=wait.length;
   for(j=0;j<wait.length;j++){
    wait[j].__cePending=false;
    /* one made outside the page stays as it is until it goes in */
    if(ceInDoc(wait[j]))ceTry(wait[j]);}}
  if(CEQ.length)ceRun();
  w=CEwait[name];
  if(w){delete CEwait[name];w[1](ctor);}
 },
 /* by the name as given: a custom element's name is lower case, and a
    browser answers undefined for any other spelling. Lower-casing it on
    every call was 8 % of GitHub's profile, whose lazy loader asks for
    each tag it may load for every element it scans (VitaSurf). */
 get:function(name){
  needArgs(arguments.length,1,'get');
  var d=CE[name];return d?d.ctor:undefined;},
 getName:function(c){
  needArgs(arguments.length,1,'getName');
  if(typeof c!=='function')throw new TypeError("Failed to execute 'getName' on "+
   "'CustomElementRegistry': parameter 1 is not of type 'Function'.");
  var d=CEctors.get(c);return d?d.name:null;},
 whenDefined:function(name){
  var w;
  name=String(name);
  if(!ceValidName(name))return Promise.reject(new DOMException(
   "Failed to execute 'whenDefined' on 'CustomElementRegistry': \""+name+
   '" is not a valid custom element name','SyntaxError'));
  if(CE[name])return Promise.resolve(CE[name].ctor);
  w=CEwait[name];
  if(!w){
   w=CEwait[name]=[null,null];
   w[0]=new Promise(function(res){w[1]=res;});}
  return w[0];
 },
 upgrade:function(root){
  needArgs(arguments.length,1,'upgrade');
  if(!root||typeof root!=='object'||typeof root.nodeType!=='number')
   throw new TypeError("Failed to execute 'upgrade' on 'CustomElementRegistry'"+
    ": parameter 1 is not of type 'Node'.");
  if(!CEn)return;
  if(root===D)root=D.documentElement;
  if(!root||ceInert(root))return;
  ceMade(root,true);ceRun();}
};
/* The sibling notes a mutation record needs (noteEdges) */
(function(){
 var rm=P.removeChild,rp=P.replaceChild;
 P.removeChild=function(n){
  noteEdges(n);
  return rm.apply(this,arguments);};
 P.replaceChild=function(nw,old){
  noteEdges(old);
  return rp.apply(this,arguments);};})();
/* What a constructor made for createElement, checked as the standard has
   it; where it failed, an element of no class at all. */
var CE_WRONG=['','must not have attributes','must not have children',
 'must not have a parent','must be in the same document'];
function ceCreate(d,op){
 var el,m;
 try{
  el=ceNew(d.ctor,CE_NONE);
  if(!el||typeof el!=='object'||el.nodeType!==1||
     el.namespaceURI!=='http://www.w3.org/1999/xhtml')
   throw new TypeError("Failed to execute '"+op+"' on 'Document': The result "+
    'must implement HTMLElement interface');
  m=CE_WRONG[CE_MADE(el)];
  if(!m&&el.localName!==d.name)m='must have the same localName';
  if(m)throw new DOMException("Failed to execute '"+op+"' on 'Document': The "+
   'result '+m,'NotSupportedError');
  return el;}
 catch(e){
  ceErr(e);
  el=ceRawCreate.call(D,d.name);el.__ceState=3;
  Object.setPrototypeOf(el,REAL.HTMLUnknownElement.prototype);
  return el;}}
(function(){
 var orig=D.createElement,origNS=D.createElementNS;
 /* what makes an element with none of this */
 ceRawCreate=orig;
 function is(el,o){
  if(o!==undefined&&o!==null&&typeof o==='object'&&o.is!==undefined)
   OWN_SET.call(el,'is',String(o.is));
  var d=ceDefOf(el);
  if(d&&d.ext){el.__ceUp=true;ceQueue(el,[d]);ceRun();}}
 D.createElement=function(t){
  var d,el,o=arguments[1];
  if(CEn){
   d=CE[typeof t==='string'?t:t=String(t)]||CE[t.toLowerCase()];
   if(d&&d.ext===null)return ceCreate(d,'createElement');}
  el=arguments.length?orig.call(D,t):orig.call(D);
  if(o!==undefined&&CEn&&el)is(el,o);
  return el;};
 D.createElementNS=function(ns,t){
  var d,el,o=arguments[2];
  if(CEn&&ns==='http://www.w3.org/1999/xhtml'){
   d=CE[typeof t==='string'?t:t=String(t)];
   if(d&&d.ext===null)return ceCreate(d,'createElementNS');}
  el=origNS.apply(D,arguments);
  if(o!==undefined&&CEn&&el)is(el,o);
  return el;};
})();
/* The parser keeps adding elements after a define, so sweep once the
 * document is built. Both events reach document listeners (qjs.c). */
/*
 * A template's children are never in the document: they belong to its
 * content fragment from the moment the parser reads them. Here libdom
 * parses them into the template element and they move out the first time
 * content is read, so until some script asked, everything inside every
 * template was still in the page -- querySelectorAll('form') on GitHub's
 * saved front page found 43 forms where a browser finds 31, and the same
 * for the inputs and buttons inside them. Empty them once the parser is
 * done, and again at load for the ones added since.
 */
function sweepTemplates(){
 var t=D.getElementsByTagName('template'),i;
 for(i=0;i<t.length;i++)void t[i].content;}
/* qjs.c calls this before each script, because a script's first act is
   usually to query the document and the parser may have read a template
   since the last one. Touching content a second time costs nothing: the
   fragment is already there. */
/* Declarative shadow DOM (VitaSurf): a <template shadowrootmode> the
   parser read becomes its parent's shadow root, its content the root's,
   and the template leaves the tree, as the HTML standard's parser has
   it. libdom's parser counts the ones it makes, so the page is looked
   at only when there are new ones. One that cannot be attached (a host
   with a root already, or an element that takes none) stays a template. */
var SH_TPL=NV.__vitaShadowTemplates,shTplSeen=0;
/* every template the parsers have made, so that the sweep before each
   script walks the document only when there is a new one (VitaSurf) */
var ALL_TPL=NV.__vitaParsedTemplates,allTplSeen=-1;
try{delete NV.__vitaShadowTemplates;}catch(e){}
function declarativeShadows(root){
 var t=root.querySelectorAll('template[shadowrootmode]'),i;
 for(i=0;i<t.length;i++)declarativeShadow(t[i]);}
function declarativeShadow(t){
 var host=t.parentNode,mode=String(OWN_GET.call(t,'shadowrootmode')||'').toLowerCase(),r,f;
 if(mode!=='open'&&mode!=='closed')return;
 if(!host||host.nodeType!==1||SH_ROOT(host))return;
 try{r=host.attachShadow({mode:mode,
  delegatesFocus:OWN_HAS.call(t,'shadowrootdelegatesfocus'),
  clonable:OWN_HAS.call(t,'shadowrootclonable'),
  serializable:OWN_HAS.call(t,'shadowrootserializable'),
  slotAssignment:String(OWN_GET.call(t,'shadowrootslotassignment')||'').toLowerCase()==='manual'?'manual':'named'});}
 catch(e){return;}
 f=t.content;
 OWN_REMOVE.call(host,t);
 OWN_APPEND.call(r,f);
 declarativeShadows(r);}
function beforeScript(nested){
 var n;
 /* a frame the parser has made is window[n] to the script after it; a
    script another script inserted runs inside that insertion, while the
    tree is part way through it, which is no time to look through it */
 if(!nested&&NV.__vitaSyncFrames)NV.__vitaSyncFrames();
 if(typeof SH_TPL==='function'&&(n=SH_TPL())!==shTplSeen){
  shTplSeen=n;declarativeShadows(D);}
 if(typeof ALL_TPL!=='function'||(n=ALL_TPL())!==allTplSeen){
  allTplSeen=n;sweepTemplates();}
 /* custom elements the parser has read since the last script are made
    before the next one runs, which a browser does as it reads each */
 if(nested)return;
 CEhold=0;
 if(CEn&&(n=CE_PARSED())!==ceParsed){ceParsed=n;ceSweep();}}
NV.__vitaBeforeScript=beforeScript;
/* setHTMLUnsafe and parseHTMLUnsafe take declarative shadow roots too;
   innerHTML leaves them as templates */
if(REAL.DOMParser&&REAL.Document&&!REAL.Document.parseHTMLUnsafe)
 REAL.Document.parseHTMLUnsafe=function(h){
  var d=new REAL.DOMParser().parseFromString(String(h),'text/html');
  try{declarativeShadows(d);}catch(e){}
  return d;};
W.addEventListener('DOMContentLoaded',function(){
 beforeScript();
 if(CEn)ceSweep();});
W.addEventListener('load',function(){
 sweepTemplates();
 if(CEn)ceSweep();});

/* Shadow DOM (VitaSurf). A shadow root is a document fragment its host
 * holds: a tree of its own, which the document's lookups do not enter,
 * drawn in the host's place, whose events go on to the host. It used to
 * be the host itself, so shadow content was the host's own children and
 * a root was no ShadowRoot: claude.ai's Turnstile checks that the root
 * it was given is one before every heartbeat, and dropped its widget. */
var SH_ATTACH=NV.__vitaAttachShadow,SH_ROOT=NV.__vitaShadowRoot,
 SH_HOST=NV.__vitaShadowHost;
try{delete NV.__vitaAttachShadow;delete NV.__vitaShadowRoot;
 delete NV.__vitaShadowHost;}catch(e){}
/* the host of a shadow root, or null for anything else */
function shadowHost(n){return n&&n.nodeType===11&&SH_HOST?SH_HOST(n):null;}
/* a node's parent, or for a shadow root its host */
function treeUp(n){return n.parentNode||shadowHost(n);}
/* the elements the specification lets have one, besides custom ones */
var SHADOW_TAGS=' article aside blockquote body div footer h1 h2 h3 h4 h5 h6 '+
 'header main nav p section span ';
var CE_RESERVED=' annotation-xml color-profile font-face font-face-src '+
 'font-face-uri font-face-format font-face-name missing-glyph ';
/* an element name that starts with a lower case letter and has a hyphen
   and no capital: since 2025 the DOM standard forbids little else in one */
function ceValidName(n){
 return /^[a-z][^A-Z\0\t\n\f\r \/>]*$/.test(n)&&n.indexOf('-')>0&&
  CE_RESERVED.indexOf(' '+n+' ')<0;}
var SH_NOTE=NV.__vitaShadowNote;
try{delete NV.__vitaShadowNote;}catch(e){}
function shNote(t){if(typeof SH_NOTE==='function')try{SH_NOTE(t);}catch(e){}}
P.attachShadow=function(init){
 if(this.nodeType!==1)throw new TypeError("Illegal invocation");
 var ok=false;
 try{var r0=attachShadowChecked.call(this,init);ok=true;return r0;}
 finally{if(!ok)shNote('<'+this.localName+'> was refused a shadow root'+
  (SH_ROOT(this)?', having one already':''));}};
function attachShadowChecked(init){
 var mode=init&&typeof init==='object'?init.mode:undefined,r,ln=this.localName;
 if(mode!=='open'&&mode!=='closed')
  throw new TypeError("Failed to execute 'attachShadow' on 'Element': "+
   (init&&typeof init==='object'?"Failed to read the 'mode' property from 'ShadowRootInit': The provided value '"+mode+
    "' is not a valid enum value of type ShadowRootMode.":
    "The provided value is not of type 'ShadowRootInit'."));
 if(this.namespaceURI!==HTML_NS||
    !(SHADOW_TAGS.indexOf(' '+ln+' ')>=0||ceValidName(ln)))
  throw new DOMException("Failed to execute 'attachShadow' on 'Element': "+
   "This element does not support attachShadow",'NotSupportedError');
 if(SH_ROOT(this))
  throw new DOMException("Failed to execute 'attachShadow' on 'Element': "+
   "Shadow root cannot be created on a host which already hosts a shadow tree.",
   'NotSupportedError');
 r=SH_ATTACH(this,mode==='closed');
 if(!r)throw new DOMException("Failed to execute 'attachShadow' on 'Element': "+
  "This element does not support attachShadow",'NotSupportedError');
 Object.defineProperty(r,'__vsInit',{configurable:true,value:{
  delegatesFocus:!!init.delegatesFocus,clonable:!!init.clonable,
  serializable:!!init.serializable,
  slotAssignment:init.slotAssignment==='manual'?'manual':'named'}});
 return r;};
P.getRootNode=function(o){
 var n=this,p;
 for(;;){
  while((p=n.parentNode))n=p;
  if(n===D.documentElement)return D;
  if(o&&o.composed&&(p=shadowHost(n))){n=p;continue;}
  return n;}};
/* the open one; a closed root is its host's own business */
Object.defineProperty(P,'shadowRoot',{configurable:true,get:function(){
 if(this.nodeType!==1)return undefined;
 var r=SH_ROOT(this);return r&&!SH_HOST(r,true)?r:null;}});
/* a shadow root's host; nothing else has one but a link (below) */
Object.defineProperty(P,'host',{configurable:true,get:function(){
 return this.nodeType===11?shadowHost(this)||undefined:undefined;}});
/* in any document, a frame's or one no window shows among them */
Object.defineProperty(P,'isConnected',{configurable:true,get:function(){
 if(this===D||ceInDoc(this))return true;
 return !!ceConn&&this.nodeType!==undefined&&(this.nodeType===9||ceConn(this,1));}});
/* A shadow root's <style>, once per text (VitaSurf). With shadow DOM as
 * light DOM, every component that puts a style in its shadow root put a
 * <style> into the page, and NetSurf parsed each as its own sheet and
 * restyled the document for it: GitHub's contribution calendar has a
 * <tool-tip> for every day, and its 370 copies of the same sheet held
 * the page for seconds at a time. The first copy stays where the page
 * put it; later copies are left empty while it is still in the document,
 * and one comes back to life if it is not. A <style> with attributes,
 * a media query say, is left alone. */
(function(){
 var canon=Object.create(null);
 /* the copy kept for a text is live while it is in the document and
    still holds that text: a page may give it other text later */
 /* The text each kept copy was last given here (VitaSurf). Reading a
    style's text back makes a string of it; the check every half second
    below read every kept sheet's whole text that way, 6% of the script
    time of a Home Assistant load. A copy whose text is set any other
    way is no longer in it and is read as before. */
 var given=new WeakMap();
 function live(css){var c=canon[css];
  if(!c||!ceInDoc(c))return false;
  return given.get(c)===css||c.textContent===css;}
 function keep(n,css){canon[css]=n;given.set(n,css);}
 /* The emptied copies, by text (VitaSurf). If the kept copy leaves the
    document, the components still in it would lose their styles, so
    while any are parked a check every half second, doing nothing unless
    the tree has changed shape, gives the text back to the first parked
    copy still in the document and keeps that one instead. */
 var parked=Object.create(null),nparked=0,timer=null,lastShape=-1,
     rawText=null,si=W.setInterval,ci=W.clearInterval;
 var PARK_MAX=4000;
 function park(n,css){
  var l=parked[css]||(parked[css]=[]);
  if(l.length>=PARK_MAX){l.shift();nparked--;}
  l.push(n);nparked++;
  if(timer===null&&typeof si==='function')
   timer=si.call(W,revive,500);}
 function revive(){
  var g=treeGen(),css,l,i,n;
  if(g>=0&&g===lastShape)return;
  lastShape=g;
  for(css in parked)if(HAS.call(parked,css)){
   l=parked[css];
   if(!live(css)){
    for(i=0;i<l.length;i++){
     n=l[i];
     if(n.textContent===''&&ceInDoc(n)){
      l.splice(i,1);nparked--;
      if(rawText)rawText.call(n,css);else n.textContent=css;
      keep(n,css);
      break;}}}
   if(!l.length)delete parked[css];}
  if(nparked<=0&&timer!==null){ci.call(W,timer);timer=null;nparked=0;}}
 /* A plain <style>, or the one adoptedStyleSheets writes a shadow root's
    sheets into: its data-adopted is ours and means nothing to CSS. It
    was taken for a <style> with a media query and left alone, so every
    Lit component on a Home Assistant dashboard parsed its own copy of
    the same sheet, unscoped: 444 parses in one log (VitaSurf). */
 function styleNode(n){
  if(!(n&&n.nodeType===1&&isStyle(n)))return false;
  var a=n.attributes;
  return !a||!a.length||(a.length===1&&OWN_HAS.call(n,'data-adopted'));}
 /* A shadow root's rules, kept to its host (VitaSurf). Without
  * scoping, the checkbox component on Home Assistant's login page
  * brought input{opacity:0;pointer-events:none;position:absolute}
  * into the page, and the username and password fields went
  * invisible to taps. Each selector is put under the host's tag:
  * :host is the tag, :host(X) the tag with X, :host-context(X) the
  * tag inside X, ::slotted(X) an X inside the tag, anything else a
  * descendant of the tag. Rules in @media and @supports are scoped
  * the same way; @keyframes, @font-face and the like are left as
  * they are. The tag, not the host, so every copy of a component
  * gets the same text and the folding below still works. */
 var scoped=Object.create(null),nscoped=0,scopedChars=0,
  /* a character no style sheet holds, where the host goes */
  MARK='\u0000',SCOPED_CHARS=4194304;
 /* The scanners jump from one character that matters to the next with
    a global regular expression, which runs in C, where they had looked
    at every character in script: a component library's shared sheet
    of a few hundred kilobytes took seconds to rewrite on the Vita, and
    old.reddit's login page rewrote two dozen (VitaSurf). */
 var RE_DQ=/["\\]/g,RE_SQ=/['\\]/g,RE_CB=/["'{}]/g,RE_PA=/["'()]/g,
  RE_LIST=/["'\\()[\],]/g,RE_HEAD=/["'{;]/g,RE_NOWS=/\S/g;
 function skipStr(t,i){
  /* the index of the quote closing the one at i, or the end */
  var re=t.charAt(i)==='"'?RE_DQ:RE_SQ,m;
  re.lastIndex=i+1;
  while((m=re.exec(t))!==null){
   if(m[0]==='\\'){re.lastIndex=m.index+2;continue;}
   return m.index;}
  return t.length;}
 function closeAt(t,i,open,close){
  /* index of the bracket closing the one at i, strings skipped */
  var re=open==='{'?RE_CB:RE_PA,d=0,m,c,at;
  re.lastIndex=i;
  while((m=re.exec(t))!==null){
   c=m[0];at=m.index;
   if(c==='"'||c==="'"){re.lastIndex=skipStr(t,at)+1;continue;}
   if(c===open)d++;
   else if(--d===0)return at;}
  return -1;}
 function splitList(t){
  var out=[],d=0,st=0,m,c,at;
  RE_LIST.lastIndex=0;
  while((m=RE_LIST.exec(t))!==null){
   c=m[0];at=m.index;
   if(c==='"'||c==="'"){RE_LIST.lastIndex=skipStr(t,at)+1;continue;}
   if(c==='\\'){RE_LIST.lastIndex=at+2;continue;}
   if(c==='('||c==='[')d++;
   else if(c===')'||c===']')d--;
   else if(d===0){out.push(t.slice(st,at));st=at+1;}}
  out.push(t.slice(st));
  return out;}
 function scopeSel(s,tag){
  var m,e,x;
  s=s.trim();
  if(!s)return s;
  /* slot[name=a]::slotted(X): an X the page put in slot a, which is a
     child of the host with slot="a". Read as any X inside the tag, Home
     Assistant's slot[name=start]::slotted(*){margin-inline-end:4px}
     put a margin on every element in its buttons, the buttons too
     (VitaSurf). */
  if((x=s.indexOf('::slotted('))>=0&&
     (m=/slot\[name=["']?([^"'\]]+)["']?\]$/.exec(s.slice(0,x)))&&
     /^(:host(\([^()]*\))?)?\s*(>\s*)?$/.test(s.slice(0,m.index))){
   e=closeAt(s,x+9,'(',')');
   if(e>0){
    var hp=/^:host(\([^)]*\))?/.exec(s),arg=s.slice(x+10,e).replace(/^\s+|\s+$/g,'')||'*';
    /* a child of the host in the page's tree: :-vita-light says so */
    s=(hp?hp[0]:'')+':-vita-light > '+arg+'[slot="'+m[1]+'"]'+s.slice(e+1);
    if(!hp)return tag+s;}}
  /* ::slotted(X), slot::slotted(X) and :host(Y) ::slotted(X): the same,
     in any slot */
  else if(x>=0&&(m=/^(:host(?:\([^()]*\))?)?\s*(?:>\s*)?(?:slot|\*)?$/.exec(s.slice(0,x)))&&
     (e=closeAt(s,x+9,'(',')'))>0){
   s=(m[1]||'')+':-vita-light > '+(s.slice(x+10,e).trim()||'*')+s.slice(e+1);
   if(!m[1])return tag+s;}
  /* .a > .b::slotted(X): an X in a slot of this tree that is .a > .b, which
     :-vita-slot says the step to it goes to. The slot's part had been left
     out, and what was asked of the page's elements asked of every one of
     this tree's: each button of reddit's posts had a margin under it */
  else if(x>=0){
   if((e=closeAt(s,x+9,'(',')'))<0)return tag+':not(*)';
   m=s.slice(0,x);
   return scopeSel(/[\s>+~]$/.test(m)?m+'*':m,tag)+':-vita-slot > '+(s.slice(x+10,e).trim()||'*')+s.slice(e+1);}
  if(s.charAt(0)!==':')return tag+' '+s;
  if((m=/^:host-context\(/.exec(s))){
   e=closeAt(s,m[0].length-1,'(',')');
   if(e>0)return s.slice(m[0].length,e)+' '+tag+s.slice(e+1);}
  if((m=/^:host\(/.exec(s))){
   e=closeAt(s,m[0].length-1,'(',')');
   if(e>0){x=s.slice(m[0].length,e);
    if(/^[a-zA-Z*]/.test(x))x=':is('+x+')';
    return tag+x+s.slice(e+1);}}
  if(/^:host(?![\w-])/.test(s))return tag+s.slice(5);
  return tag+' '+s;}
 function scopeRules(t,tag){
  var out=[],i=0,b,e,pre,at,m,n=t.length;
  while(i<n){
   b=-1;
   RE_NOWS.lastIndex=i;
   m=RE_NOWS.exec(t);
   e=m!==null?m.index:n;
   if(e>i){out.push(t.slice(i,e));i=e;}
   if(i>=n)break;
   RE_HEAD.lastIndex=i;
   e=n;
   while((m=RE_HEAD.exec(t))!==null){
    if(m[0]==='"'||m[0]==="'"){RE_HEAD.lastIndex=skipStr(t,m.index)+1;continue;}
    if(m[0]==='{'){b=e=m.index;break;}
    if(t.charAt(i)==='@'){e=m.index;break;}}
   if(b<0){out.push(t.slice(i,e+1));i=e+1;continue;}
   e=closeAt(t,b,'{','}');
   if(e<0){out.push(t.slice(i));break;}
   pre=t.slice(i,b);at=/^\s*@([\w-]+)/.exec(pre);
   if(at){
    if(/^(media|supports|container|layer|document|-moz-document)$/i.test(at[1]))
     out.push(pre+'{'+scopeRules(t.slice(b+1,e),tag)+'}');
    else out.push(t.slice(i,e+1));}
   else out.push(splitList(pre).map(function(x){return scopeSel(x,tag);}).join(',')+
    t.slice(b,e+1));
   i=e+1;}
  return out.join('');}
 /* The key a shadow root's <style> holds its host to, counted on the
    host (VitaSurf): a style given other text, or replaced, gives its
    old key up, so its host is not held to rules it no longer has. */
 function holdKey(host,n,kk){
  var old=n?n.__vsHeld:undefined;
  if(old===kk)return;
  if(old&&n.__vsHost)hostTokens(n.__vsHost,old,-1);
  if(n){
   Object.defineProperty(n,'__vsHeld',{configurable:true,value:kk,
    writable:true,enumerable:false});
   Object.defineProperty(n,'__vsHost',{configurable:true,value:kk?host:undefined,
    writable:true,enumerable:false});}
  if(kk)hostTokens(host,kk,1);}
 function scope(css,host,n){
  var tag=host&&host.localName,k,r,kk;
  if(!css||!tag||tag==='html'||tag==='body')return css;
  /* the host as its shadow tree names it: only a rule naming one may
     reach from inside the tree to it, where a page's rules stop at
     the shadow root as in a browser. It is named by a key for the
     text, which the hosts holding that text carry, so every host with
     the same sheet shares one parse of it (VitaSurf). A custom
     element's tag had named it, which shared the sheet among copies
     of one component only: old.reddit.com's login page gave the same
     250 KB sheet to fourteen kinds of component, and parsed it for
     each, 41347 rules in the index from 24 sheets. */
  kk=keyOf[css];
  if(!kk){
   if(nkeys>=2000){keyOf=Object.create(null);nkeys=0;}
   kk=keyOf[css]='k'+(++nkey);nkeys++;}
  if(n)holdKey(host,n,kk);
  else if(n!==false&&!(host.__vsKeys&&host.__vsKeys[kk]))hostTokens(host,kk,1);
  tag='[data-vs-s~="'+kk+'"]:-vita-host';
  /* The rules are rewritten once for a text, with a mark where the
     host goes, and each host's tag is put in its place (VitaSurf): the
     rewriting runs a character at a time, and a component library
     that gives the same large sheet to a hundred components rewrote
     it once for each of their tags, a fifth of reddit.com's two
     minutes of script. */
  r=scoped[css];
  if(r===undefined){
   if(css.indexOf(MARK)>=0)r=null;
   else{
    try{r={parts:scopeRules(css.replace(/\/\*[\s\S]*?\*\//g,''),MARK).split(MARK),
     tag:null,text:null};}
    catch(x){r=null;}}
   if(nscoped>=400||scopedChars+2*css.length>SCOPED_CHARS){
    scoped=Object.create(null);nscoped=0;scopedChars=0;}
   scoped[css]=r;nscoped++;scopedChars+=2*css.length;}
  if(r===null){
   try{return scopeRules(css.replace(/\/\*[\s\S]*?\*\//g,''),tag);}
   catch(x){return css;}}
  /* The text with the host put in is kept too, and handed out the same
     string each time (VitaSurf): it is looked up by its text, and a new
     string of a few hundred kilobytes is hashed whole at each lookup,
     where the same string keeps what it was found as. */
  if(r.tag!==tag){r.tag=tag;r.text=r.parts.length===1?r.parts[0]:r.parts.join(tag);}
  return r.text;}
 /* The large text the page last gave a style out of a shadow tree, and
    the tree's generation then (VitaSurf). Lit writes a component's
    sheet into a new <style> and then puts it in the shadow root, and
    taking it there read the whole text back, a string made again of a
    few hundred kilobytes for each component: reddit.com read 1108
    texts, 3.8 s on the Vita. While nothing in the document has changed
    since, the text is still what was given. */
 var setText=new WeakMap();
 function take(host,n){
  var r=setText.get(n),g=domGen(),css,sc;
  css=(r&&g>=0&&r.g===g)?r.v:n.textContent;
  if(!css)return;
  sc=scope(css,host,n);
  /* a copy already in the document: this one is emptied, without its
     scoped text written first */
  if(live(sc)){n.textContent='';park(n,sc);return;}
  if(sc!==css){if(rawText)rawText.call(n,sc);else n.textContent=sc;}
  keep(n,sc);}
 /* A <style> deeper in a shadow tree than the host's own children, or
  * one with attributes, an id say (VitaSurf). Neither was scoped, so its
  * rules reached the whole page: Bubble Card writes each card's own
  * styles: template into a <style id="bubble-styles"> inside the card,
  * and one card's "background-color: skyBlue !important" painted every
  * button on the dashboard. Such a style is usually one instance's own,
  * so its rules are kept to the nearest shadow host that holds it, by a
  * key for its text in that host's data-vs-s: hosts holding the same
  * text share the key, and the one sheet, as the tag scoping above
  * lets every copy of a component share its sheet. A selector may also
  * match the host itself, as the rules of an @scope match its root. */
 var keyOf=Object.create(null),nkey=0,nkeys=0;
 function owner(a){
  /* the host of the shadow tree a is in */
  for(;a;a=a.parentNode)if(a.nodeType===11)return shadowHost(a);
  return null;}
 function nested(p,n){
  return !!(p&&n&&n.nodeType===1&&isStyle(n)&&
   !(shadowHost(p)&&styleNode(n))&&!OWN_HAS.call(n,'media')&&owner(p));}
 function hostTokens(h,k,d){
  var m=h.__vsKeys||(Object.defineProperty(h,'__vsKeys',{configurable:true,
   value:Object.create(null),writable:true,enumerable:false}),h.__vsKeys),
   out=[],x;
  m[k]=(m[k]||0)+d;
  if(m[k]<=0)delete m[k];
  for(x in m)if(HAS.call(m,x))out.push(x);
  if(typeof NV.__vitaQuietAttr==='function')
   NV.__vitaQuietAttr(h,'data-vs-s',out.length?out.join(' '):null);}
 function hostFirst(sel,at){
  /* the selector with at put on its first compound, so it can match
     the host itself */
  var i,c,d=0,q;
  if(/^:host/.test(sel)||!sel)return null;
  for(i=0;i<sel.length;i++){
   c=sel.charAt(i);
   if(c==='"'||c==="'"){q=c;for(i++;i<sel.length&&sel.charAt(i)!==q;i++);continue;}
   if(c==='('||c==='[')d++;
   else if(c===')'||c===']')d--;
   else if(d===0&&/[\s>+~]/.test(c))break;}
  return sel.slice(0,i)+at+sel.slice(i);}
 function scopeKeyed(css,k){
  var at='[data-vs-s~="'+k+'"]:-vita-host',r;
  try{
   r=scopeRules(css.replace(/\/\*[\s\S]*?\*\//g,''),at);
   /* and each rule again, matching the host itself */
   r=r.replace(/(^|\})([^{}@]+)\{/g,function(m,b,list){
    var parts=splitList(list),extra=[],i,x,y;
    for(i=0;i<parts.length;i++){
     x=parts[i].replace(/^\s+|\s+$/g,'');
     if(x.indexOf(at+' ')!==0)continue;
     y=hostFirst(x.slice(at.length+1),at);
     if(y)extra.push(y);}
    return b+list+(extra.length?','+extra.join(','):'')+'{';});}
  catch(x){r=css;}
  return r;}
 function takeNested(h,n,css){
  var k,sc,old=n.__vsKey;
  if(!css){
   if(old){hostTokens(h,old,-1);n.__vsKey=undefined;}
   return css;}
  k=keyOf[css];
  if(!k){
   if(nkeys>=2000){keyOf=Object.create(null);nkeys=0;}
   k=keyOf[css]='k'+(++nkey);nkeys++;}
  if(old!==k){
   if(old)hostTokens(h,old,-1);
   hostTokens(h,k,1);
   Object.defineProperty(n,'__vsKey',{configurable:true,value:k,
    writable:true,enumerable:false});}
  sc=scopeKeyed(css,k);
  return sc;}
 function fix(p,n){
  /* p is where n goes: a shadow root's own <style> is scoped to its
     host's tag */
  var c,host,t=n?n.nodeType:0;
  /* a style, or a fragment that may bring one: nothing else is looked at */
  if(t!==11&&(t!==1||!isStyle(n)))return;
  host=shadowHost(p);
  if(host&&styleNode(n)){take(host,n);return;}
  if(nested(p,n)&&n.textContent){
   c=takeNested(owner(p),n,n.textContent);
   if(rawText)rawText.call(n,c);else n.textContent=c;
   return;}
  if(n.nodeType===11&&host)
   for(c=n.firstChild;c;c=c.nextSibling)
    if(styleNode(c))take(host,c);}
 var app=P.appendChild,ins=P.insertBefore,rep=P.replaceChild;
 P.appendChild=function(n){fix(this,n);return app.call(this,n);};
 P.insertBefore=function(n,r){fix(this,n);return ins.call(this,n,r);};
 P.replaceChild=function(n,r){fix(this,n);return rep.call(this,n,r);};
 var d=Object.getOwnPropertyDescriptor(P,'innerHTML');
 if(!d||!d.set)return;
 Object.defineProperty(P,'innerHTML',{configurable:true,get:d.get,set:function(v){
  var fresh=[],emptied=[],keys=null,host=shadowHost(this),old,o;
  /* the styles it replaces give their keys up */
  if(host){
   old=this.querySelectorAll('style');
   for(o=0;o<old.length;o++)if(old[o].__vsHeld)holdKey(host,old[o],undefined);}
  if(host&&typeof v==='string'&&v.indexOf('<style')>=0)
   {keys=[];
   v=v.replace(/<style>([\s\S]*?)<\/style>/gi,function(m,css){
    var sc=scope(css,host,false);
    keys.push(css&&keyOf[css]);
    if(sc!==css){css=sc;m='<style>'+sc+'</style>';}
    if(css&&live(css)){emptied.push(css);return '<style></style>';}
    if(css)fresh.push(css);
    return m;});}
  var r=d.set.call(this,v);
  /* and the ones it made take theirs, each style its own, or the host
     all of them when the styles cannot be told apart */
  if(keys&&keys.length){
   var ns=this.querySelectorAll('style'),q;
   for(q=0;q<keys.length;q++)if(keys[q]){
    if(ns.length===keys.length)holdKey(host,ns[q],keys[q]);
    else if(!(host.__vsKeys&&host.__vsKeys[keys[q]]))hostTokens(host,keys[q],1);}}
  /* the empty ones it made, in order, when they can be told from any
     the page wrote empty itself */
  if(emptied.length){
   var es=this.querySelectorAll('style'),k,e=[];
   for(k=0;k<es.length;k++)
    if(styleNode(es[k])&&es[k].textContent==='')e.push(es[k]);
   if(e.length===emptied.length)
    for(k=0;k<e.length;k++)park(e[k],emptied[k]);}
  if(fresh.length){
   var st=this.querySelectorAll('style'),i,j;
   for(i=0;i<st.length;i++)for(j=0;j<fresh.length;j++)
    if(!canon[fresh[j]]||!live(fresh[j]))
     if(st[i].textContent===fresh[j])keep(st[i],fresh[j]);}
  return r;}});
 /* and the text given after the style is in: GitHub's <tool-tip>
  * appends an empty <style> to its shadow root and then sets its
  * textContent, so the checks above saw nothing to fold, and build 444
  * still parsed 399 sheets on a profile page, 5641 :host rules that
  * every element's style was matched against */
 var t=Object.getOwnPropertyDescriptor(P,'textContent');
 if(!t||!t.set)return;
 rawText=t.set;
 Object.defineProperty(P,'textContent',{configurable:true,get:t.get,set:function(v){
  var p;
  given.delete(this);
  if(typeof v==='string'&&v&&(p=this.parentNode)&&shadowHost(p)&&styleNode(this)){
   v=scope(v,shadowHost(p),this);
   if(live(v)){
    if(canon[v]!==this){t.set.call(this,'');park(this,v);}
    return;}
   t.set.call(this,v);keep(this,v);return;}
  if(typeof v==='string'&&(p=this.parentNode)&&nested(p,this)){
   t.set.call(this,takeNested(owner(p),this,v));return;}
  t.set.call(this,v);
  if(typeof v==='string'&&v.length>=4096&&!p)setText.set(this,{v:v,g:domGen()});}});
})();
/* Slots (VitaSurf). A host's own children are drawn only through a
 * <slot> in its shadow tree: the first whose name matches their slot
 * attribute, or the first unnamed one for a child without one; a child
 * no slot takes is not drawn. Before boxes are built the engine calls
 * NV.__vitaSlotPass, which works out where each goes and hands that to
 * NV.__vitaSlots; box construction then walks the composed tree, the
 * host's shadow tree in its place and each slot's children in it. */
(function(){
 var HOSTS=[],last=-1,lastLen=-1,had=false,prev=[];
 function pass(){
  var g=domGen(),i,j,h,r,l,c,nodes=[],slots=[],ss,s,name,byName,live=[];
  if(g>=0&&g===last&&HOSTS.length===lastLen)return;
  last=g;
  if(HOSTS.length>=4096){
   for(i=0;i<HOSTS.length;i++)if(ceInDoc(HOSTS[i]))live.push(HOSTS[i]);
   HOSTS=live;}
  var filled=HOSTS.length?NV.__vitaFilledHosts(HOSTS):HOSTS;
  for(i=0;i<filled.length;i++){
   h=filled[i];
   r=SH_ROOT(h);
   if(!r)continue;
   l=[];
   for(c=h.firstChild;c;c=c.nextSibling)
    if(c.nodeType===1||c.nodeType===3)l.push(c);
   if(!l.length)continue;
   byName=Object.create(null);
   if(!manual(r)){
    ss=r.querySelectorAll('slot');
    for(j=0;j<ss.length;j++){
     name=OWN_GET.call(ss[j],'name')||'';
     if(!(name in byName))byName[name]=ss[j];}}
   for(j=0;j<l.length;j++){
    c=l[j];
    if(manual(r))s=manualSlot(c,r);
    else{
     name=c.nodeType===1?(OWN_GET.call(c,'slot')||''):'';
     s=byName[name]||null;}
    nodes.push(c);slots.push(s);
    if(c.__vsSlot!==s)Object.defineProperty(c,'__vsSlot',
     {configurable:true,writable:true,enumerable:false,value:s});}}
  lastLen=HOSTS.length;
  /* what was drawn in a slot and no longer is */
  if(prev.length){
   var now=new Set(nodes);
   for(i=0;i<prev.length;i++)
    if(!now.has(prev[i])&&prev[i].__vsSlot)prev[i].__vsSlot=null;}
  prev=nodes;
  if(nodes.length||had)NV.__vitaSlots(nodes,slots);
  had=nodes.length>0;}
 if(typeof NV.__vitaSlots==='function')
  Object.defineProperty(NV,'__vitaSlotPass',{configurable:true,writable:true,
   enumerable:false,value:function(){try{pass();}catch(e){}}});
 function manual(r){return !!(r&&r.__vsInit&&r.__vsInit.slotAssignment==='manual');}
 /* the slot a child of a host in manual mode was assigned to, if that
    slot is in the host's tree and still lists it */
 function manualSlot(c,r){
  var s=c.__vsManualSlot;
  return s&&treeRoot(s)===r&&s.__vsManual&&s.__vsManual.indexOf(c)>=0?s:null;}
 /* slotchange (VitaSurf). A slot whose assigned nodes change hears it in
    the microtask after the change, as the DOM standard signals it. Only
    hosts a change touched are looked at, and only once some listener
    wants the event: Home Assistant has hundreds of hosts. */
 var dirty=new Set(),queued=false,watch=false;
 function touch(p){
  var r,h;
  if(!watch||!p)return;
  if(p.nodeType===1&&SH_ROOT(p))dirty.add(p);
  r=treeRoot(p);
  if(r&&r.nodeType===11&&(h=shadowHost(r)))dirty.add(h);
  if(!queued){queued=true;Promise.resolve().then(run);}}
 function same(a,b){
  if(a.length!==b.length)return false;
  for(var i=0;i<a.length;i++)if(a[i]!==b[i])return false;
  return true;}
 function run(){
  var hs=[],i,j,r,ss,now,old;
  queued=false;
  dirty.forEach(function(h){hs.push(h);});dirty.clear();
  for(i=0;i<hs.length;i++){
   r=SH_ROOT(hs[i]);
   if(!r)continue;
   ss=r.querySelectorAll('slot');
   for(j=0;j<ss.length;j++){
    now=ss[j].assignedNodes();old=ss[j].__vsSeen||[];
    if(same(now,old))continue;
    Object.defineProperty(ss[j],'__vsSeen',{configurable:true,writable:true,
     enumerable:false,value:now});
    try{ss[j].dispatchEvent(uaEvent(new Event('slotchange',{bubbles:true})));}catch(e){}}}}
 var ael=P.addEventListener;
 if(ael)P.addEventListener=function(t){
  if(t==='slotchange')watch=true;
  return ael.apply(this,arguments);};
 ['appendChild','insertBefore','removeChild','replaceChild'].forEach(function(k){
  var f=P[k];
  if(!f)return;
  P[k]=function(n,o){
   if(!watch)return f.call(this,n,o);
   var h=NV.__vitaSlotHosts(this,n),r=f.call(this,n,o),i;
   if(h!==null){for(i=0;i<h.length;i++)dirty.add(h[i]);
    if(!queued){queued=true;Promise.resolve().then(run);}}
   return r;};});
 var sa=P.setAttribute,ra=P.removeAttribute;
 P.setAttribute=function(n,v){
  var r=sa.call(this,n,v);
  if(watch&&(n==='slot'||n==='name'))touch(this.parentNode||this);
  return r;};
 if(ra)P.removeAttribute=function(n){
  var r=ra.call(this,n);
  if(watch&&(n==='slot'||n==='name'))touch(this.parentNode||this);
  return r;};
 var ih=Object.getOwnPropertyDescriptor(P,'innerHTML');
 if(ih&&ih.set)Object.defineProperty(P,'innerHTML',{configurable:true,get:ih.get,
  set:function(v){ih.set.call(this,v);if(watch)touch(this);}});
 /* slot.assign(...nodes), for a tree made with slotAssignment manual */
 P.assign=function(){
  if(this.tagName!=='SLOT')return;
  var list=[],i,n,o;
  for(i=0;i<arguments.length;i++){
   n=arguments[i];
   if(!n||(n.nodeType!==1&&n.nodeType!==3))
    throw new TypeError("Failed to execute 'assign' on 'HTMLSlotElement': parameter is not of type 'Element' or 'Text'.");
   if(list.indexOf(n)<0)list.push(n);}
  for(i=0;i<(this.__vsManual||[]).length;i++){
   o=this.__vsManual[i];
   if(list.indexOf(o)<0&&o.__vsManualSlot===this)o.__vsManualSlot=null;
   if(o.parentNode)touch(o.parentNode);}
  for(i=0;i<list.length;i++){
   n=list[i];o=n.__vsManualSlot;
   if(o&&o!==this&&o.__vsManual)o.__vsManual=o.__vsManual.filter(function(x){return x!==n;});
   Object.defineProperty(n,'__vsManualSlot',{configurable:true,writable:true,
    enumerable:false,value:this});
   if(n.parentNode)touch(n.parentNode);}
  Object.defineProperty(this,'__vsManual',{configurable:true,writable:true,
   enumerable:false,value:list});
  touch(this);};
 NV.__vsManualSlot=manualSlot;NV.__vsManualRoot=manual;
 /* the iframes in shadow trees, for the log: where each is and whether
    it has a box, a few seconds after a page makes shadow roots */
 var ifSeen=0,ifScans=0,ifPending=false;
 function iframeScan(){
  var i,j,r,fs,f,b,src,o,n=0;
  ifPending=false;
  for(i=0;i<HOSTS.length&&i<256;i++){
   r=SH_ROOT(HOSTS[i]);
   if(!r)continue;
   fs=r.querySelectorAll('iframe');
   for(j=0;j<fs.length;j++){
    f=fs[j];
    if(++n<=ifSeen)continue;
    b=f.getBoundingClientRect();src=OWN_GET.call(f,'src')||'';
    try{o=src?(new URL(src,location.href).origin===location.origin?
     'from this origin':'from another origin'):'with no src';}
    catch(e){o='with a src that is not a URL';}
    shNote('an <iframe> '+o+' in <'+HOSTS[i].localName+'>\'s '+
     (SH_HOST(r,true)?'closed':'open')+' tree, '+
     (ceInDoc(f)?'in the page':'not in the page')+', '+
     (b.width>0||b.height>0?Math.round(b.width)+'x'+Math.round(b.height):'no box')+
     (f.contentWindow?'':', no window'));}}
  if(n>ifSeen)ifSeen=n;}
 var att=P.attachShadow;
 P.attachShadow=function(){
  var r=att.apply(this,arguments);
  HOSTS.push(this);
  if(!ifPending&&ifScans<4){ifPending=true;ifScans++;setTimeout(iframeScan,4000);}
  return r;};
 Object.defineProperty(P,'assignedSlot',{configurable:true,
  get:function(){
   /* found when asked, as the DOM standard's "find a slot" is: the
      first slot in the host's tree with the name, or the pass's for
      manual assignment */
   var h=this.parentNode,r,s=null,name,ss,j;
   if(!h||h.nodeType!==1||(this.nodeType!==1&&this.nodeType!==3)||
      !(r=SH_ROOT(h)))return null;
   if(manual(r))s=manualSlot(this,r);
   else{
    name=this.nodeType===1?(OWN_GET.call(this,'slot')||''):'';
    ss=r.querySelectorAll('slot');
    for(j=0;j<ss.length;j++)
     if((OWN_GET.call(ss[j],'name')||'')===name){s=ss[j];break;}}
   /* a closed shadow tree's slot is its own business */
   if(s&&SH_HOST(r,true))return null;
   return s;}});
})();
/* <template>. libdom parses the children into the template element, so
 * content used to be the element itself -- and stamping a template then
 * put a <template> into the page instead of its children. Every Polymer
 * or lit component that stamps its own template rendered nothing and its
 * node lookups came back undefined, which is what YouTube's
 * this.guide.addEventListener was failing on.
 *
 * Move the children into a real fragment the first time content is read
 * and keep that fragment on the element: a component prepares its
 * template once, mutates the content, and stamps the same fragment over
 * and over, so handing back a fresh copy each time would lose the
 * preparation. Every other tag keeps the content attribute property,
 * which <meta> needs. */
/* whether any template's has been */
var contentRead=false;
(function(){
 var d=Object.getOwnPropertyDescriptor(P,'content');
 Object.defineProperty(P,'content',{configurable:true,
  get:function(){
   if(this.tagName!=='TEMPLATE')return d.get.call(this);
   if(!Object.prototype.hasOwnProperty.call(this,'__content')){
    /* The template's own document, not the page's: a template that came
     * out of DOMParser or createHTMLDocument belongs to another
     * document, and its children cannot move into a fragment made
     * here. Polymer parses its templates that way, so every node
     * lookup came back undefined. */
    var f=(this.ownerDocument||D).createDocumentFragment();
    Object.defineProperty(f,'__tplContent',{value:true});
    contentRead=true;
    NV.__vitaTakeContent(this,f);
    Object.defineProperty(this,'__content',
     {configurable:true,writable:true,value:f});
   }
   return this.__content;},
  set:function(v){if(this.tagName!=='TEMPLATE')d.set.call(this,v);}});
 /* what the templates in a tree just parsed hold, before a script can look
    for anything there; those in a template before it. With no other new
    template since the last sweep, the next has none to look for */
 var take=Object.getOwnPropertyDescriptor(P,'content').get;
 NV.__vitaTemplatesIn=function(root,before){
  var t=QS.call(root,'template'),i;
  for(i=t.length;i--;)take.call(t[i]);
  if(before===allTplSeen)allTplSeen=ALL_TPL();};
})();
/* A template cloned before its content was read carries its children
 * with it, and after, it does not; give the clone the same fragment
 * treatment either way, and so each template inside what is cloned, which
 * had been left empty: Polymer reads the templates in a template as it
 * prepares it, and YouTube's dom-ifs then stamped nothing. */
(function(){
 var clone=P.cloneNode;
 function carry(from,to){
  if(!from.__content)return;
  var f=(to.ownerDocument||D).createDocumentFragment(),
   src=kidsOf(from.__content),i;
  Object.defineProperty(f,'__tplContent',{value:true});
  /* a template's content, whose elements are nothing yet (VitaSurf):
     copying a template with templates in it had made custom elements of
     what those hold, and Polymer keeps its bindings there */
  CEclone++;
  try{for(i=0;i<src.length;i++)OWN_APPEND.call(f,src[i].cloneNode(true));}
  finally{CEclone--;}
  Object.defineProperty(to,'__content',
   {configurable:true,writable:true,value:f});}
 P.cloneNode=function(deep){
  var c=clone.call(this,deep),a,b,i;
  if(deep&&contentRead&&c){
   if(this.tagName==='TEMPLATE')carry(this,c);
   if(this.firstChild&&(a=QS.call(this,'template')).length){
    b=QS.call(c,'template');
    for(i=0;i<a.length;i++)if(b[i])carry(a[i],b[i]);}}
  /* A copy of a defined custom element is upgraded as it is made, as
   * the specification has it, so a property set on it before it is
   * inserted (Lit binds its template's values that way) reaches the
   * class's accessor. It is connected later, when it is inserted. */
  if(CEn&&c&&!CEclone&&(ceImporting||!ceInert(this)&&
     (!OTHER_DOCS||this.ownerDocument===D))){ceMade(c,true);ceRun();}
  return c;};
})();
/* A shadow root is the one kind of fragment an element holds. Only those
 * are instances of ShadowRoot: when every element was, Alpine's tree
 * walk, which asks each node whether it is one and then visits only its
 * children, descended through the whole page without processing a
 * single directive. */
W.ShadowRoot=function ShadowRoot(){throw new TypeError('Illegal constructor');};
REAL.ShadowRoot.prototype=Object.create(P);
Object.defineProperty(REAL.ShadowRoot,Symbol.hasInstance,{configurable:true,
 value:function(v){return !!v&&typeof v==='object'&&v.nodeType===11&&
  !!shadowHost(v);}});

/* --- reflected content attributes ---------------------------------------
 * Most element properties in the HTML specification are nothing but a
 * reflection of a content attribute. Adding one each time a site reads
 * one that is not here never ends, so define the whole set the
 * specification lists, by kind: string, boolean, long, or enumeration.
 * Each definer skips a name that already has a property, so the
 * hand-written ones above win.
 */
function defProp(n,d){if(!Object.prototype.hasOwnProperty.call(P,n))Object.defineProperty(P,n,d);}
/* the content attribute a reflected property names: the property's name
   in lower case, every one ASCII. Read a character at a time, since every realm's
   prelude lowers some eighty names, and a regular expression for each
   was most of that (VitaSurf) */
function attrName(p){
 for(var i=0,c;i<p.length;i++){c=p.charCodeAt(i);
  if(c>=65&&c<=90)return p.toLowerCase();}
 return p;}
function each(list,f){list.forEach(function(e){var p=typeof e==='string'?e:e[0];f(p,(typeof e==='string'?attrName(p):e[1]),e);});}
function reflectString(list){each(list,function(p,a){defProp(p,{configurable:true,
 get:function(){if(!reflectsOn(this,p))return undefined;
  var v=OWN_GET.call(this,a);return v===null?'':v;},
 set:function(v){if(ownStateFor(p,v)||!reflectsOn(this,p))return shadowProp(this,p,v);
  OWN_SET.call(this,a,String(v));}});});}
function reflectBool(list){each(list,function(p,a){defProp(p,{configurable:true,
 get:function(){if(!reflectsOn(this,p))return undefined;
  return OWN_HAS.call(this,a);},
 set:function(v){if(ownStateFor(p,v)||!reflectsOn(this,p))return shadowProp(this,p,v);
  if(v)OWN_SET.call(this,a,'');else OWN_DROP.call(this,a);}});});}
/* [property, attribute, default] */
function reflectLong(list){list.forEach(function(e){var p=e[0],a=e[1],d=e[2];defProp(p,{configurable:true,
 get:function(){if(!reflectsOn(this,p))return undefined;
  var v=OWN_GET.call(this,a);if(v===null||v==='')return d;v=parseInt(v,10);return isNaN(v)?d:v;},
 set:function(v){if(ownStateFor(p,v)||!reflectsOn(this,p))return shadowProp(this,p,v);
  OWN_SET.call(this,a,String(parseInt(v,10)||0));}});});}
/* [property, attribute, keywords, default]. An absent or unrecognised
 * value reports the default, which is what the keyword tables say. */
function reflectEnum(list){list.forEach(function(e){var p=e[0],a=e[1],k=e[2],d=e[3];defProp(p,{configurable:true,
 get:function(){if(!reflectsOn(this,p))return undefined;
  var v=OWN_GET.call(this,a);if(v===null)return d;v=String(v).toLowerCase();return k.indexOf(v)>=0?v:d;},
 set:function(v){if(ownStateFor(p,v)||!reflectsOn(this,p))return shadowProp(this,p,v);
  OWN_SET.call(this,a,String(v));}});});}

reflectString(['accessKey','autocapitalize','autocorrect','nonce','popover','slot',
 ['enterKeyHint','enterkeyhint'],['inputMode','inputmode'],['writingSuggestions','writingsuggestions'],
 'coords','shape','rev','charset','hreflang','download','ping','integrity','sizes','srcset','as','media',
 ['referrerPolicy','referrerpolicy'],['imageSizes','imagesizes'],['imageSrcset','imagesrcset'],
 ['useMap','usemap'],'lowsrc','align','summary','axis','headers','abbr','scope','profile','color','face',
 'accept',['acceptCharset','accept-charset'],'autocomplete',['dirName','dirname'],'pattern','min','max','step',
 ['formEnctype','formenctype'],['formMethod','formmethod'],['formTarget','formtarget'],
 'enctype','encoding','wrap','label','event','command','frameBorder','marginHeight','marginWidth',
 ['httpEquiv','http-equiv'],'scheme','code','codeBase','codeType','archive','standby','declare','frame','rules',
 'valign','ch','chOff','noResize','scrolling','vLink','aLink','link','text','bgColor','background',
 ['popoverTargetAction','popovertargetaction']]);

reflectBool(['autofocus','inert','reversed','open','loop','controls','muted','default','alpha','compact',
 ['noValidate','novalidate'],['formNoValidate','formnovalidate'],['noModule','nomodule'],
 ['isMap','ismap'],['noHref','nohref'],['itemScope','itemscope'],['noWrap','nowrap'],['noShade','noshade'],
 ['playsInline','playsinline'],['allowFullscreen','allowfullscreen'],['typeMustMatch','typemustmatch'],
 ['defaultChecked','checked'],['defaultSelected','selected'],'async','defer','seamless',
 'webkitdirectory','incremental',['disablePictureInPicture','disablepictureinpicture'],
 ['disableRemotePlayback','disableremoteplayback']]);

reflectLong([['tabIndex','tabindex',0],['maxLength','maxlength',-1],['minLength','minlength',-1],
 ['size','size',0],['cols','cols',20],['rows','rows',2],['span','span',1],['colSpan','colspan',1],
 ['rowSpan','rowspan',1],['start','start',1],['hspace','hspace',0],['vspace','vspace',0],
 ['border','border',0],['headingOffset','headingoffset',0]]);

reflectEnum([['contentEditable','contenteditable',['true','false','plaintext-only'],'inherit'],
 ['loading','loading',['eager','lazy'],'eager'],
 ['decoding','decoding',['sync','async','auto'],'auto'],
 ['fetchPriority','fetchpriority',['high','low','auto'],'auto']]);

/* A script's async is true while its force async is, or with the
   attribute, and setting it clears force async, as the HTML standard has
   it: an inserted script set to false runs in the order it was inserted
   (NV.__vitaScriptForceAsync, VitaSurf) */
Object.defineProperty(P,'async',{configurable:true,
 get:function(){return OWN_HAS.call(this,'async')||
  (this.tagName==='SCRIPT'&&NV.__vitaScriptForceAsync(this));},
 set:function(v){
  if(this.tagName==='SCRIPT')NV.__vitaScriptForceAsync(this,false);
  if(v)OWN_SET.call(this,'async','');else OWN_DROP.call(this,'async');}});
/* Three that reflect as booleans rather than as their keywords. */
Object.defineProperty(P,'draggable',{configurable:true,
 get:function(){return OWN_GET.call(this,'draggable')==='true';},
 set:function(v){OWN_SET.call(this,'draggable',v?'true':'false');}});
Object.defineProperty(P,'spellcheck',{configurable:true,
 get:function(){return OWN_GET.call(this,'spellcheck')!=='false';},
 set:function(v){OWN_SET.call(this,'spellcheck',v?'true':'false');}});
Object.defineProperty(P,'translate',{configurable:true,
 get:function(){return OWN_GET.call(this,'translate')!=='no';},
 set:function(v){OWN_SET.call(this,'translate',v?'yes':'no');}});
/* crossOrigin is null when the attribute is absent, and code tests it
 * against null rather than against the empty string. */
Object.defineProperty(P,'crossOrigin',{configurable:true,
 get:function(){var v=OWN_GET.call(this,'crossorigin');if(v===null)return null;
  return String(v).toLowerCase()==='use-credentials'?'use-credentials':'anonymous';},
 set:function(v){if(v===null)OWN_DROP.call(this,'crossorigin');else OWN_SET.call(this,'crossorigin',String(v));}});
Object.defineProperty(P,'isContentEditable',{configurable:true,get:function(){
 for(var n=this;n&&n.nodeType===1;n=n.parentNode){var v=OWN_GET.call(n,'contenteditable');
  if(v==='true'||v==='plaintext-only')return true;if(v==='false')return false;}
 return D.designMode==='on';}});
Object.defineProperty(P,'accessKeyLabel',{configurable:true,get:function(){return '';}});
/* outerText replaces the element with its text, a line break as a <br>,
   and joins the text that ends up beside another text node, as the HTML
   standard has it; it set innerText, keeping the element */
Object.defineProperty(P,'outerText',{configurable:true,
 get:function(){return this.innerText;},
 set:function(v){
  var parent=this.parentNode,doc=this.ownerDocument||D,next,prev,frag,s;
  if(!parent)throw new REAL.DOMException("Failed to set the 'outerText' property on 'HTMLElement': The element has no parent.",
   'NoModificationAllowedError');
  next=this.nextSibling;prev=this.previousSibling;
  s=v===null?'':String(v);
  frag=doc.createDocumentFragment();
  if(s==='')OWN_APPEND.call(frag,doc.createTextNode(''));
  else s.split(/\r\n|\r|\n/).forEach(function(part,i){
   if(i)OWN_APPEND.call(frag,doc.createElement('br'));
   if(part)OWN_APPEND.call(frag,doc.createTextNode(part));});
  OWN_REPLACE.call(parent,frag,this);
  function merge(t){
   var n=t&&t.nextSibling;
   if(!t||t.nodeType!==3||!n||n.nodeType!==3)return;
   t.data+=n.data;OWN_REMOVE.call(parent,n);}
  if(next&&next.previousSibling)merge(next.previousSibling);
  if(prev)merge(prev);}});
Object.defineProperty(P,'attributeStyleMap',{configurable:true,get:function(){return this.computedStyleMap();}});
Object.defineProperty(P,'currentCSSZoom',{configurable:true,get:function(){return 1;}});
/* formAction reflects as a URL, and falls back to the form's action. */
Object.defineProperty(P,'formAction',{configurable:true,get:function(){
 var v=OWN_GET.call(this,'formaction');if(v===null||v==='')return D.baseURI;
 try{return new URL(docQuery(v),D.baseURI).href;}catch(e){return v;}},
 set:function(v){OWN_SET.call(this,'formaction',String(v));}});
/* the ARIA attributes that name elements, given as the elements (VitaSurf):
   one, or a list of them */
var ARIA_REFS=['ariaActiveDescendantElement','ariaControlsElements','ariaDescribedByElements',
 'ariaDetailsElements','ariaErrorMessageElements','ariaFlowToElements','ariaLabelledByElements'];
function ariaRef(k,v){
 var l;
 if(v===null||v===undefined)return null;
 if(k==='ariaActiveDescendantElement'){
  if(typeof v!=='object'||v.nodeType!==1)throw new TypeError("Failed to convert value to 'Element'.");
  return v;}
 l=Array.from(v);
 l.forEach(function(e){if(!e||e.nodeType!==1)throw new TypeError("Failed to convert value to 'Element'.");});
 return Object.freeze(l);}
(function(){
 var SET=new WeakMap();
 ARIA_REFS.forEach(function(k){
  var one=k==='ariaActiveDescendantElement',
   a='aria-'+k.slice(4).replace(/Elements?$/,'').toLowerCase();
  Object.defineProperty(P,k,{configurable:true,get:function(){
   var t=OWN_GET.call(this,a),s=SET.get(this),root,l;
   /* what a script put there, until the attribute is written */
   if(s&&s[k]&&t==='')return s[k];
   if(t===null)return null;
   root=this.getRootNode();
   if(!root.getElementById)return one?null:Object.freeze([]);
   l=t.split(/[ \t\n\f\r]+/).map(function(i){return i&&root.getElementById(i);}).filter(Boolean);
   return one?l[0]||null:Object.freeze(l);},
  set:function(v){
   var s=SET.get(this);
   v=ariaRef(k,v);
   if(!s)SET.set(this,s={});
   if(v===null){s[k]=null;OWN_DROP.call(this,a);return;}
   OWN_SET.call(this,a,'');s[k]=v;}});});
 P.ariaNotify=D.ariaNotify=function(message){
  if(!arguments.length)throw new TypeError("Failed to execute 'ariaNotify' on 'Element': 1 argument required, but only 0 present.");};
})();
/* ElementInternals, for custom elements (VitaSurf). Everything is read
   when asked, not when the internals are made: a Web Awesome control
   (Home Assistant's login form) calls attachInternals() in its
   constructor and has its own form getter that reads this.internals.form,
   so reading the element's form while attaching found no internals yet,
   threw, and the control ran without them. */
(function(){
 var INTERNALS=new WeakMap(),FLAGS=['valueMissing','typeMismatch',
  'patternMismatch','tooLong','tooShort','rangeUnderflow','rangeOverflow',
  'stepMismatch','badInput','customError'];
 function notSupported(m){return new DOMException(m,'NotSupportedError');}
 function state(i){return INTERNALS.get(i._el);}
 function formAssociated(el){return !!(el.__ceDef&&el.__ceDef.form);}
 function needForm(i,what){
  if(!formAssociated(i._el))throw notSupported("Failed to read the '"+what+
   "' property from 'ElementInternals': The target element is not a "+
   "form-associated custom element.");}
 function formOwner(el){
  var id=OWN_GET.call(el,'form'),n;
  if(id!==null){n=D.getElementById(id);return n&&n.tagName==='FORM'?n:null;}
  for(n=el.parentNode;n&&n.nodeType===1;n=n.parentNode)
   if(n.tagName==='FORM')return n;
  return null;}
 function disabled(el){
  var n;
  if(OWN_HAS.call(el,'disabled'))return true;
  for(n=el.parentNode;n&&n.nodeType===1;n=n.parentNode)
   if(n.tagName==='FIELDSET'&&OWN_HAS.call(n,'disabled'))return true;
  return false;}
 /* its callbacks, where its form or whether it is disabled is another now */
 ceForm=function(el,first){
  var d=el.__ceDef,o=formOwner(el),x=disabled(el);
  function off(){if(x!==!!el.__ceOff){el.__ceOff=x;if(d.fd)ceQueue(el,[d.fd,[x]]);}}
  if(first)off();
  if(o!==(el.__ceOwner||null)){el.__ceOwner=o;if(d.fa)ceQueue(el,[d.fa,[o]]);}
  if(!first)off();};
 /* The states a custom element shows, for :state(); a set of strings */
 function CustomStateSet(){this._s=new Set();}
 /* and what the style engine matches :state() with */
 function stateTold(s){
  var v='\x01';
  s._s.forEach(function(x){v+=x+'\x01';});
  if(s._e)CE_STATE(s._e,v,true);}
 CustomStateSet.prototype={constructor:CustomStateSet,
  add:function(v){v=String(v);if(!this._s.has(v)){this._s.add(v);stateTold(this);}return this;},
  'delete':function(v){var r=this._s['delete'](String(v));if(r)stateTold(this);return r;},
  has:function(v){return this._s.has(String(v));},
  clear:function(){if(this._s.size){this._s.clear();stateTold(this);}},
  forEach:function(f,t){var me=this;this._s.forEach(function(v){f.call(t,v,v,me);});},
  values:function(){return this._s.values();},
  keys:function(){return this._s.values();},
  entries:function(){return this._s.entries();},
  get size(){return this._s.size;}};
 CustomStateSet.prototype[Symbol.iterator]=CustomStateSet.prototype.values;
 W.CustomStateSet=CustomStateSet;
 function ElementInternals(){throw new TypeError('Illegal constructor');}
 var EP=ElementInternals.prototype;
 Object.defineProperties(EP,{
  shadowRoot:{configurable:true,get:function(){
   return SH_ROOT(this._el)||null;}},
  form:{configurable:true,get:function(){
   needForm(this,'form');return formOwner(this._el);}},
  labels:{configurable:true,get:function(){
   needForm(this,'labels');
   var out=[],el=this._el,id=el.id,n;
   if(id)out=listOf(D.querySelectorAll('label[for="'+id+'"]'));
   for(n=el.parentNode;n&&n.nodeType===1;n=n.parentNode)
    if(n.tagName==='LABEL'&&out.indexOf(n)<0)out.push(n);
   return out;}},
  willValidate:{configurable:true,get:function(){
   needForm(this,'willValidate');
   var el=this._el;
   return !disabled(el)&&!OWN_HAS.call(el,'readonly')&&
    !(el.closest&&el.closest('datalist'));}},
  validity:{configurable:true,get:function(){
   needForm(this,'validity');
   var st=state(this);
   if(!st.validity)st.validity=makeValidity(function(){return st.flags;});
   return st.validity;}},
  validationMessage:{configurable:true,get:function(){
   needForm(this,'validationMessage');return state(this).message;}},
  states:{configurable:true,get:function(){return state(this).states;}},
  [Symbol.toStringTag]:{configurable:true,value:'ElementInternals'}});
 EP.setFormValue=function(value,st){
  needForm(this,'setFormValue');
  var s=state(this);s.value=value===undefined?null:value;
  s.state=st===undefined?s.value:st;};
 EP.setValidity=function(flags,message,anchor){
  needForm(this,'setValidity');
  var s=state(this),f={},any=false;
  flags=flags||{};
  FLAGS.forEach(function(k){f[k]=!!flags[k];if(f[k])any=true;});
  if(any&&(message===undefined||message===''))
   throw new TypeError("Failed to execute 'setValidity' on 'ElementInternals': "+
    'The second argument should not be empty if one or more flags in the '+
    'first argument are true.');
  s.flags=f;s.message=any?String(message):'';s.anchor=anchor||null;};
 EP.checkValidity=function(){
  var el=this._el;
  if(!this.willValidate||this.validity.valid)return true;
  el.dispatchEvent(uaEvent(new Event('invalid',{bubbles:false,cancelable:true})));
  return false;};
 EP.reportValidity=function(){return this.checkValidity();};
 /* the ARIA a custom element sets on itself through its internals */
 ['role','ariaAtomic','ariaAutoComplete','ariaBusy','ariaChecked',
  'ariaBrailleLabel','ariaBrailleRoleDescription','ariaColIndexText',
  'ariaRowIndexText','ariaRelevant',
  'ariaColCount','ariaColIndex','ariaColSpan','ariaCurrent','ariaDescription',
  'ariaDisabled','ariaExpanded','ariaHasPopup','ariaHidden','ariaInvalid',
  'ariaKeyShortcuts','ariaLabel','ariaLevel','ariaLive','ariaModal',
  'ariaMultiLine','ariaMultiSelectable','ariaOrientation','ariaPlaceholder',
  'ariaPosInSet','ariaPressed','ariaReadOnly','ariaRequired',
  'ariaRoleDescription','ariaRowCount','ariaRowIndex','ariaRowSpan',
  'ariaSelected','ariaSetSize','ariaSort','ariaValueMax','ariaValueMin',
  'ariaValueNow','ariaValueText'].forEach(function(k){
  Object.defineProperty(EP,k,{configurable:true,enumerable:true,
   get:function(){var a=state(this).aria;return k in a?a[k]:null;},
   set:function(v){state(this).aria[k]=v===null?null:String(v);}});});
 /* and the elements it is about */
 ARIA_REFS.forEach(function(k){
  Object.defineProperty(EP,k,{configurable:true,enumerable:true,
   get:function(){var a=state(this).aria;return k in a?a[k]:null;},
   set:function(v){state(this).aria[k]=ariaRef(k,v);}});});
 W.ElementInternals=ElementInternals;
 P.attachInternals=function(){
  var el=this,d;
  if(el.nodeType!==1)throw new TypeError('Illegal invocation');
  d=ceDefOf(el);
  if(!d||d.ext)throw notSupported("Failed to execute 'attachInternals'"+
   " on 'HTMLElement': Unable to attach ElementInternals to non-custom elements.");
  if(d.noInternals)throw notSupported("Failed to execute 'attachInternals' on "+
   "'HTMLElement': ElementInternals is disabled by disabledFeature static field.");
  if(el.__ceState!==1&&el.__ceState!==2)throw notSupported("Failed to execute "+
   "'attachInternals' on 'HTMLElement': The attachInternals() function cannot "+
   'be called prior to the execution of the custom element constructor.');
  if(INTERNALS.has(el))throw notSupported("Failed to execute 'attachInternals' on"+
   " 'HTMLElement': ElementInternals for the specified element was already attached.");
  var i=Object.create(EP);
  Object.defineProperty(i,'_el',{value:el});
  var s={flags:{},message:'',anchor:null,value:null,state:null,aria:{},
   states:new CustomStateSet()};
  s.states._e=el;el.__ceStates=s.states;
  INTERNALS.set(el,s);INTERNALS.set(i,s);
  if(formAssociated(el))NV.__vitaFaceSeen=true;
  return i;};
 /* what a form-associated custom element gives its form's data:
    undefined for any other element */
 NV.__vitaFaceValue=function(el){
  var s=INTERNALS.get(el);
  return s&&formAssociated(el)?s.value:undefined;};
})();
/* Popovers (VitaSurf). Whether one is shown is the element's own state,
 * kept in C: :popover-open matches it, and the UA sheet's
 * [popover]:not(:popover-open) rule hides one that is not shown, as
 * GitHub's tooltips are until they are wanted. There is no top layer,
 * so a shown popover is drawn where its own styles put it. The steps
 * follow HTML's: the validity checks, a cancelable beforetoggle before
 * showing, and a toggle event queued after, merged with one still
 * pending (which fires even when it comes back to where it started, as
 * HTML has it and Chrome does). Light dismiss of popover=auto is not done. */
var POPN=typeof NV.__vitaPopover==='function'?NV.__vitaPopover:null;
try{delete NV.__vitaPopover;}catch(e){}
function popShown(el){return !!POPN&&POPN(el)===true;}
function popValid(el,showing){
 if(!OWN_HAS.call(el,'popover'))
  throw new DOMException('Not supported on elements that do not have a valid value for the popover attribute','NotSupportedError');
 if(popShown(el)===showing)return false;
 if(!el.isConnected)
  throw new DOMException('Invalid on disconnected popover elements','InvalidStateError');
 if(el.tagName==='DIALOG'&&OWN_HAS.call(el,'open'))
  throw new DOMException('The dialog is already open as a dialog','InvalidStateError');
 return true;}
var POPTOGGLE=new WeakMap();
function popQueueToggle(el,oldS,newS){
 /* one still due is sent as part of this, and in this one's turn */
 var was=POPTOGGLE.get(el),t={oldState:was?was.oldState:oldS,newState:newS};
 POPTOGGLE.set(el,t);
 NV.__vitaQueueTask(function(){
  if(POPTOGGLE.get(el)!==t)return;
  POPTOGGLE.delete(el);
  try{el.dispatchEvent(uaEvent(new REAL.ToggleEvent('toggle',
   {oldState:t.oldState,newState:t.newState})));}catch(e){}});}
function popSet(el,open){if(POPN)POPN(el,open);}
/* A details element's open attribute came or went (qjs.c), whoever did it:
   its toggle event is due, and as one of a group opens, the others of the
   name in its tree close (VitaSurf). Only a tap had told the page. */
NV.__vitaDetails=function(el,open){
 var n,l,i;
 popQueueToggle(el,open?'closed':'open',open?'open':'closed');
 if(!open||!(n=OWN_GET.call(el,'name')))return;
 l=el;while(l.parentNode)l=l.parentNode;
 if(!l.querySelectorAll)return;
 l=l.querySelectorAll('details[name][open]');
 for(i=0;i<l.length;i++)
  if(l[i]!==el&&OWN_GET.call(l[i],'name')===n)OWN_DROP.call(l[i],'open');};
/* and those the page came with */
D.addEventListener('DOMContentLoaded',function(){
 var l=D.getElementsByTagName('details'),i;
 for(i=0;i<l.length;i++)
  if(OWN_HAS.call(l[i],'open')&&!POPTOGGLE.has(l[i]))
   popQueueToggle(l[i],'closed','open');});
P.showPopover=function(){
 if(!popValid(this,true))return;
 if(!this.dispatchEvent(uaEvent(new REAL.ToggleEvent('beforetoggle',
   {oldState:'closed',newState:'open',cancelable:true}))))return;
 /* a listener may have changed things */
 if(!popValid(this,true))return;
 popSet(this,true);
 popQueueToggle(this,'closed','open');};
P.hidePopover=function(){
 if(!popValid(this,false))return;
 this.dispatchEvent(uaEvent(new REAL.ToggleEvent('beforetoggle',
  {oldState:'open',newState:'closed'})));
 if(!popShown(this))return;
 popSet(this,false);
 popQueueToggle(this,'open','closed');};
P.togglePopover=function(opt){
 var force=opt!==null&&typeof opt==='object'?opt.force:opt;
 if(popShown(this)&&(force===undefined||!force))this.hidePopover();
 else if(force===undefined||force)this.showPopover();
 else popValid(this,false);
 return popShown(this);};
Object.defineProperty(P,'popoverTargetElement',{configurable:true,
 get:function(){var id=OWN_GET.call(this,'popovertarget');return id?D.getElementById(id):null;},
 set:function(v){if(v&&v.id)OWN_SET.call(this,'popovertarget',v.id);
  else shadowProp(this,'popoverTargetElement',v);}});
Object.defineProperty(P,'commandForElement',{configurable:true,
 get:function(){var id=OWN_GET.call(this,'commandfor');return id?D.getElementById(id):null;},
 set:function(v){if(v&&v.id)OWN_SET.call(this,'commandfor',v.id);
  else shadowProp(this,'commandForElement',v);}});

/* --- DOMTokenList -------------------------------------------------------
 * classList was an object literal with four methods. A real token list
 * is indexable, iterable and has replace and value, all of which code
 * uses, and relList, sandbox and part need the same thing.
 */
/* DOMException. There was none at all, so every call that the
 * specification says must throw returned quietly instead, and code that
 * branches on the name of what it caught never saw one. The web platform
 * tests for classList alone check this 405 times. */
function DOMException(message,name){
 var e=new Error();
 e._message=message===undefined?'':String(message);
 e._name=name===undefined?'Error':String(name);
 /* a page's class of them has its own */
 Object.setPrototypeOf(e,new.target&&new.target.prototype||DOMException.prototype);
 /* made before it had a name, which its stack begins with */
 var st=e.stack;
 if(typeof st==='string'&&st.slice(0,5)==='Error')
  e.stack=e._name+(e._message?': '+e._message:'')+st.slice(5);
 return e;}
DOMException.prototype=Object.create(Error.prototype);
DOMException.prototype.constructor=DOMException;
/* its attributes, read-only and its interface's: they had been properties of
   each exception, which a page could write and JSON.stringify gave */
[['name',function(e){return e._name;}],['message',function(e){return e._message;}],
 ['code',function(e){return EXCEPTION_CODES[e._name]||0;}]].forEach(function(k){
 Object.defineProperty(DOMException.prototype,k[0],{configurable:true,enumerable:true,
  get:function(){if(!this||this._name===undefined)throw new TypeError('Illegal invocation');
   return k[1](this);}});});
var EXCEPTION_CODES={IndexSizeError:1,HierarchyRequestError:3,WrongDocumentError:4,
 InvalidCharacterError:5,NoModificationAllowedError:7,NotFoundError:8,
 NotSupportedError:9,InUseAttributeError:10,InvalidStateError:11,SyntaxError:12,
 InvalidModificationError:13,NamespaceError:14,InvalidAccessError:15,
 TypeMismatchError:17,SecurityError:18,NetworkError:19,AbortError:20,
 URLMismatchError:21,QuotaExceededError:22,TimeoutError:23,
 InvalidNodeTypeError:24,DataCloneError:25};
(function(){
 var names={INDEX_SIZE_ERR:1,DOMSTRING_SIZE_ERR:2,HIERARCHY_REQUEST_ERR:3,
  WRONG_DOCUMENT_ERR:4,INVALID_CHARACTER_ERR:5,NO_DATA_ALLOWED_ERR:6,
  NO_MODIFICATION_ALLOWED_ERR:7,NOT_FOUND_ERR:8,NOT_SUPPORTED_ERR:9,
  INUSE_ATTRIBUTE_ERR:10,INVALID_STATE_ERR:11,SYNTAX_ERR:12,
  INVALID_MODIFICATION_ERR:13,NAMESPACE_ERR:14,INVALID_ACCESS_ERR:15,
  VALIDATION_ERR:16,TYPE_MISMATCH_ERR:17,SECURITY_ERR:18,NETWORK_ERR:19,
  ABORT_ERR:20,URL_MISMATCH_ERR:21,QUOTA_EXCEEDED_ERR:22,TIMEOUT_ERR:23,
  INVALID_NODE_TYPE_ERR:24,DATA_CLONE_ERR:25};
 Object.keys(names).forEach(function(k){
  DOMException[k]=names[k];DOMException.prototype[k]=names[k];});})();
W.DOMException=DOMException;
/* QuotaExceededError is an interface of its own now, a DOMException that
   says how much was asked for and how much there is. crypto.getRandomValues
   throws one, and a test for it checks the constructor, not just the name. */
function QuotaExceededError(message,options){
 var e=DOMException(message,'QuotaExceededError'),q=null,r=null;
 if(options!==undefined&&options!==null){
  if(options.quota!==undefined)q=Number(options.quota);
  if(options.requested!==undefined)r=Number(options.requested);}
 if((q!==null&&!(q>=0))||(r!==null&&!(r>=0)))
  throw new RangeError('quota and requested must be finite and not negative');
 if(q!==null&&r!==null&&r<q)
  throw new RangeError('requested must not be less than quota');
 Object.setPrototypeOf(e,QuotaExceededError.prototype);
 Object.defineProperty(e,'quota',{configurable:true,value:q});
 Object.defineProperty(e,'requested',{configurable:true,value:r});
 return e;}
QuotaExceededError.prototype=Object.create(DOMException.prototype);
QuotaExceededError.prototype.constructor=QuotaExceededError;
W.QuotaExceededError=QuotaExceededError;

/* --- DOMTokenList -------------------------------------------------------
 * An ordered set of tokens over an attribute. It used to split on
 * whitespace and write back whatever it was given: an empty token or one
 * containing a space went in as-is where the specification says to throw,
 * duplicates survived, and the attribute was rewritten even when nothing
 * had changed.
 */
var WS_RE=/[ \t\r\n\f]/;
/* the tokens found good, up to 2000: a page asks of the same few again and
   again, and the expression was a fifth of an add() (VitaSurf) */
var TOKEN_OK=Object.create(null),TOKEN_OK_N=0;
function tokenCheck(t){
 if(typeof t==='string'&&TOKEN_OK[t]===1)return t;
 t=String(t);
 if(t==='')throw new DOMException('The token provided must not be empty.','SyntaxError');
 if(WS_RE.test(t))throw new DOMException(
  'The token provided contains HTML space characters, which are not valid in tokens.',
  'InvalidCharacterError');
 if(TOKEN_OK_N<2000){TOKEN_OK[t]=1;TOKEN_OK_N++;}
 return t;}
/* The private fields are hidden: a page that walks an object and calls
 * what it finds would otherwise call the helpers. */
function hide(o,k,v){try{Object.defineProperty(o,k,
 {value:v,writable:true,configurable:true,enumerable:false});}
 catch(e){o[k]=v;}}
function TokenList(el,attr){this._e=el;this._a=attr;
 var t=this._t();for(var i=0;i<t.length;i++)this[i]=t[i];
 this._n=t.length;}
/* how many there are now, and _n how many indices are set */
Object.defineProperty(TokenList.prototype,'length',{configurable:true,enumerable:true,
 get:function(){return this._tok().length;}});
/* Split on ASCII whitespace (VitaSurf): with nothing but spaces in it,
   which is nearly every class attribute, a plain string split, since a
   split on a regular expression goes through Symbol.split and its flags
   getter and was 3 % of GitHub's profile. Empty tokens are left for the
   caller, as the regular expression left them at the ends. */
function splitWS(v){
 if(v.indexOf('\t')<0&&v.indexOf('\n')<0&&v.indexOf('\r')<0&&v.indexOf('\f')<0)
  return v.split(' ');
 return v.split(/[ \t\r\n\f]+/);}
/* The attribute as an ordered set: split on whitespace, first occurrence
   of each token wins. Kept with the text it came from (VitaSurf): every
   contains(), add() and remove() read the attribute and split it again,
   and that was a fifth of cnn.com's script. _tok() is the kept list,
   not to be changed; _t() a copy the caller may change. While the
   document is as it was when the list was last read (domGen, which any
   attribute write moves), the attribute is not read either (VitaSurf):
   each read made a string of it to compare with the kept text, and
   contains() was still a tenth of cnn.com's script in build 975's log. */
TokenList.prototype._tok=function(){
 if(!this._e)return this._own||(this._own=[]);
 var g=GEN?GEN[0]:-1;
 if(g>=0&&this._kg===g&&this._kt)return this._kt;
 var v=OWN_GET.call(this._e,this._a);
 if(this._ks===v&&this._kt){this._kg=g;return this._kt;}
 var out=[],seen=new Set(),parts=v?splitWS(String(v)):[],i;
 for(i=0;i<parts.length;i++){
  if(parts[i]===''||seen.has(parts[i]))continue;
  seen.add(parts[i]);out.push(parts[i]);}
 this._ks=v;this._kt=out;this._kg=g;
 return out;};
TokenList.prototype._t=function(){
 var t=this._tok();return this._e?t.slice():t;};
/* The update steps write the attribute whether or not the set changed,
   and an observer sees a record for each write. The one case that
   writes nothing is an element that has no such attribute and no tokens
   to put in one. Not writing when the value happened to match was the
   wrong reading: toggle with a force argument is the only operation
   that returns without updating. */
TokenList.prototype._w=function(t){
 var next=t.join(' ');
 if(this._e){
  var had=OWN_GET.call(this._e,this._a);
  if(had===null&&next==='')return;
  OWN_SET.call(this._e,this._a,next);}
 else this._own=t;
 for(var i=0;i<Math.max(t.length,this._n);i++){
  if(i<t.length)this[i]=t[i];else delete this[i];}
 this._n=t.length;
 /* what was written is the list the next read would split it into,
    and the indices are set (VitaSurf): kept as both when the attribute
    reads back as written, where each change had the next read split
    the attribute again and set the indices again. t is the caller's
    own copy, unique and without empty tokens. */
 var now=this._e?OWN_GET.call(this._e,this._a):null;
 if(this._e&&this._kt!==undefined&&now===next){
  this._ks=next;this._kt=t;this._kg=domGen();
  if(this._v!==undefined)this._v=next;}
 /* a callback the write ran wrote it again: the indices follow what is
    there, as a list held across the write reads them */
 else if(this._e){this._sync();if(this._v!==undefined)this._v=now;}};
/* What add() of what is there and remove() of what is not come to: the
   attribute written again as it is, which observers hear of (VitaSurf).
   False where its text is not what the list would be written as. */
TokenList.prototype._again=function(l){
 var was=this._ks;
 if(!this._e||typeof was!=='string'||was===''||l.join(' ')!==was)return false;
 OWN_SET.call(this._e,this._a,was);
 if(OWN_GET.call(this._e,this._a)!==was)this._sync();
 return true;};
TokenList.prototype.item=function(i){
 var t=this._tok();i=Number(i)||0;return t[i]===undefined?null:t[i];};
TokenList.prototype.contains=function(c){return this._tok().indexOf(String(c))>=0;};
TokenList.prototype.add=function(){
 var i,t;
 if(arguments.length===1){
  t=this._tok();
  if(t.indexOf(tokenCheck(arguments[0]))>=0&&this._again(t))return;}
 for(i=0;i<arguments.length;i++)tokenCheck(arguments[i]);
 t=this._t();
 for(i=0;i<arguments.length;i++){
  var c=String(arguments[i]);
  if(t.indexOf(c)<0)t.push(c);}
 this._w(t);};
TokenList.prototype.remove=function(){
 var drop=[],i;
 if(arguments.length===1){
  i=this._tok();
  if(i.indexOf(tokenCheck(arguments[0]))<0&&this._again(i))return;}
 for(i=0;i<arguments.length;i++)drop.push(tokenCheck(arguments[i]));
 this._w(this._t().filter(function(c){return drop.indexOf(c)<0;}));};
TokenList.prototype.toggle=function(c,force){
 c=tokenCheck(c);
 var has=this.contains(c);
 if(has){
  if(force===undefined||force===false){this.remove(c);return false;}
  return true;}
 if(force===undefined||force===true){this.add(c);return true;}
 return false;};
TokenList.prototype.replace=function(a,b){
 a=tokenCheck(a);b=tokenCheck(b);
 var t=this._t(),i=t.indexOf(a);
 if(i<0)return false;
 var j=t.indexOf(b);
 if(j>=0&&j!==i){t.splice(i,1,b);t=t.filter(function(x,k){return x!==b||k===t.indexOf(b);});}
 else t[i]=b;
 this._w(t);
 return true;};
/* Three attributes have a defined set of valid tokens; every other token
   list has none and the specification says to throw for those. Throwing
   for all of them broke module loading outright: a bundler's preload
   helper asks link.relList whether it supports 'modulepreload' to choose
   between modulepreload and preload, and its `relList.supports &&` guard
   does not save it from a supports() that exists and throws. That threw
   out of the entry module, so claude.ai finished loading every one of its
   chunks and then mounted nothing. The sets below are the ones a browser
   reports, which is what a feature test is written against. */
var REL_TOKENS={
 LINK:('alternate canonical dns-prefetch icon apple-touch-icon manifest '+
  'modulepreload next preconnect prefetch preload prerender stylesheet')
  .split(' '),
 A:['noopener','noreferrer','opener'],
 AREA:['noopener','noreferrer','opener'],
 FORM:['noopener','noreferrer','opener']};
var SANDBOX_TOKENS=('allow-downloads allow-forms allow-modals '+
 'allow-orientation-lock allow-pointer-lock allow-popups '+
 'allow-popups-to-escape-sandbox allow-presentation allow-same-origin '+
 'allow-scripts allow-storage-access-by-user-activation '+
 'allow-top-navigation allow-top-navigation-by-user-activation').split(' ');
TokenList.prototype.supports=function(token){
 needArgs(arguments.length,1,'supports');
 var tag=this._e?String(this._e.tagName||'').toUpperCase():'',set=null;
 if(this._a==='rel')set=REL_TOKENS[tag]||null;
 else if(this._a==='sandbox'&&tag==='IFRAME')set=SANDBOX_TOKENS;
 if(set===null)throw new TypeError(
  'supports() is not supported for this attribute.');
 return set.indexOf(String(token).toLowerCase())>=0;};
/* a list's are Array's own, as WebIDL has them */
TokenList.prototype.forEach=AP.forEach;
TokenList.prototype.keys=AP.keys;
TokenList.prototype.values=AP.values;
TokenList.prototype.entries=AP.entries;
TokenList.prototype[Symbol.iterator]=TokenList.prototype.values;
TokenList.prototype.toString=function(){return this.value;};
Object.defineProperty(TokenList.prototype,'value',{configurable:true,
 get:function(){return this._e?(OWN_GET.call(this._e,this._a)||''):this._t().join(' ');},
 set:function(v){if(this._e)OWN_SET.call(this._e,this._a,String(v));
  else this._own=splitWS(String(v)).filter(function(x){return x;});}});
W.DOMTokenList=TokenList;
/* The same list on every read, as a browser hands back (VitaSurf). A
   fresh one per read cost an object, a split and a property per class,
   and Lit's classMap reads it for every class of every element it
   updates. Its indices are brought up to date on each read when the
   attribute has changed since, so they are no staler than a fresh
   list's would be; the methods read the attribute itself. */
TokenList.prototype._sync=function(){
 var t=this._t(),i;
 for(i=0;i<Math.max(t.length,this._n);i++){
  if(i<t.length)this[i]=t[i];else delete this[i];}
 this._n=t.length;};
Object.defineProperty(P,'classList',{configurable:true,
 get:function(){
  /* the attribute is read only when the document has changed since the
     list's indices were last brought up to date (VitaSurf): every read
     made a string of it, as contains() did */
  var tl=this.__vsClassList,g=GEN?GEN[0]:-1,v;
  if(tl!==undefined&&g>=0&&tl._vg===g)return tl;
  v=OWN_GET.call(this,'class');
  if(tl===undefined){
   tl=new TokenList(this,'class');
   tl._v=v;
   tl._vg=g;
   this.__vsClassList=tl;
   return tl;}
  if(tl._v!==v){tl._sync();tl._v=v;}
  /* reading neither changes the document: the tokens kept for the text
     just read hold at g too, so the method after needs no read */
  tl._vg=g;
  if(tl._kt!==undefined&&tl._ks===v)tl._kg=g;
  return tl;},
 set:function(v){OWN_SET.call(this,'class',String(v));}});
/* output.htmlFor is a token list; label.htmlFor is a string. Only
 * output's gets the list, which is what the specification says and what
 * a browser does -- a page that reads htmlFor almost always means the
 * label's. */
(function(){
 var d=Object.getOwnPropertyDescriptor(P,'htmlFor');
 Object.defineProperty(P,'htmlFor',{configurable:true,
  get:function(){
   if(this.tagName==='OUTPUT')return tokenList(this,'for');
   return d.get.call(this);},
  set:function(v){d.set.call(this,v);}});
})();
/* one list for an element's attribute, the same each time it is asked for */
var TOKEN_LISTS=new WeakMap();
function tokenList(el,a){
 var m=TOKEN_LISTS.get(el),l;
 if(!m)TOKEN_LISTS.set(el,m=Object.create(null));
 l=m[a];
 if(l)l._sync();else l=m[a]=new TokenList(el,a);
 return l;}
[['relList','rel'],['sandbox','sandbox'],['part','part'],['blocking','blocking']]
 .forEach(function(e){var a=e[1];
  Object.defineProperty(P,e[0],{configurable:true,get:function(){return tokenList(this,a);},
   set:function(v){OWN_SET.call(this,a,String(v));}});});

/* --- the URL decomposition members --------------------------------------
 * a.hostname, a.pathname and the rest. Routers read them off a link
 * rather than parsing href themselves, so a link without them takes out
 * the router. They come from the already-resolved href.
 */
function isURLEl(el){var t=el.tagName;return t==='A'||t==='AREA';}
function urlOf(el){
 var h=OWN_GET.call(el,'href');if(h===null)return null;
 try{return new URL(docQuery(h),OTHER_DOCS?el.baseURI:D.baseURI);}catch(e){return null;}}
/* On anything that is not a link these are the page's own property to
 * use, so an assignment keeps what it was given rather than vanishing. */
['protocol','username','password','hostname','port','pathname','search','hash'].forEach(function(k){
 Object.defineProperty(P,k,{configurable:true,
  get:function(){if(!isURLEl(this))return '';var u=urlOf(this);return u?u[k]:k==='protocol'?':':'';},
  set:function(v){
   if(!isURLEl(this))return shadowProp(this,k,v);
   var u=urlOf(this);
   if(!u)return;
   u[k]=v;OWN_SET.call(this,'href',u.href);}});});
Object.defineProperty(P,'origin',{configurable:true,get:function(){
 if(!isURLEl(this))return '';var u=urlOf(this);return u?u.origin:'';}});
/* host is a link's URL host; no other element has one (see above). */
Object.defineProperty(P,'host',{configurable:true,
 get:function(){
  if(this.nodeType===11)return shadowHost(this)||undefined;
  if(!isURLEl(this))return undefined;
  var u=urlOf(this);return u?u.host:'';},
 set:function(v){
  if(!isURLEl(this))return shadowProp(this,'host',v);
  var u=urlOf(this);
  if(!u)return;
  u.host=v;OWN_SET.call(this,'href',u.href);}});
/* an option's text: what is in it but its scripts, white space stripped
   and collapsed (VitaSurf) */
function optionText(o){
 var t='',walk=function(n){
  for(n=n.firstChild;n;n=n.nextSibling){
   if(n.nodeType===3||n.nodeType===4)t+=n.data;
   else if(n.nodeType===1&&n.localName!=='script')walk(n);}};
 walk(o);
 return t.replace(/[\t\n\f\r ]+/g,' ').replace(/^ | $/g,'');}
/* a.text is the link's text; every other tag keeps the text attribute. */
(function(){var d=Object.getOwnPropertyDescriptor(P,'text');
 Object.defineProperty(P,'text',{configurable:true,
  get:function(){var t=this.tagName;
   if(t==='OPTION')return optionText(this);
   return (t==='A'||t==='SCRIPT'||t==='TITLE')?this.textContent:d.get.call(this);},
  set:function(v){var t=this.tagName;
   if(t==='A'||t==='SCRIPT'||t==='OPTION'||t==='TITLE')this.textContent=String(v);else d.set.call(this,v);}});})();

/* --- form controls ------------------------------------------------------
 * The form association, the labels and the constraint validation API.
 * Validation here reports what the attributes say; there is no typed
 * value to check against, so a control with a value is valid.
 */
var CONTROLS='INPUT SELECT TEXTAREA BUTTON FIELDSET OBJECT OUTPUT IMG';
Object.defineProperty(P,'form',{configurable:true,get:function(){
 var c;
 /* a label's is its control's, a legend's its fieldset's */
 if(this.tagName==='LABEL'){c=this.control;return c?c.form:null;}
 if(this.tagName==='LEGEND'){c=this.parentNode;return c&&c.tagName==='FIELDSET'?c.form:null;}
 if(CONTROLS.indexOf(this.tagName)<0&&this.tagName!=='OPTION')return null;
 var f=OWN_HAS.call(this,'form')?formNamed(this):undefined;
 if(f!==undefined)return f;
 for(var n=this.parentNode;n&&n.nodeType===1;n=n.parentNode)if(n.tagName==='FORM')return n;
 return null;}});
/* the labels whose control this is, in tree order, one live list */
var LABELS=new WeakMap();
function labelable(e){
 return LABELABLE.indexOf(' '+e.tagName+' ')>=0&&!(e.tagName==='INPUT'&&inputType(e)==='hidden');}
Object.defineProperty(P,'labels',{configurable:true,get:function(){
 var el=this,l=LABELS.get(el);
 if(el.tagName==='INPUT'&&inputType(el)==='hidden')return null;
 if(!l)LABELS.set(el,l=liveNodeList(function(){
  return listOf(qsAll(treeTop(el),'label')).filter(function(b){return b.control===el;});}));
 return l;}});
/* --- the input element's types (VitaSurf, the HTML standard) ------------
 * Each type's value mode and value sanitization, its conversions between
 * a string and a number or a Date, min, max and step, stepUp and
 * stepDown, and the validity flags. An input's value stands apart from
 * its value attribute once set (libdom's dirty value flag), read and set
 * through __vitaInputValue; the attribute is its default value. Every
 * type but the button kinds had been a text field whose value was the
 * attribute: a range read "", a number held any text, and stepUp added
 * to whatever parseFloat found.
 */
var INPUT_TYPES={hidden:1,text:1,search:1,tel:1,url:1,email:1,password:1,
 date:1,month:1,week:1,time:1,'datetime-local':1,number:1,range:1,color:1,
 checkbox:1,radio:1,file:1,submit:1,image:1,reset:1,button:1};
function inputType(e){
 var v=OWN_GET.call(e,'type');if(v===null)return 'text';
 v=asciiLower(String(v));return INPUT_TYPES[v]===1?v:'text';}
function valueMode(ty){
 switch(ty){case 'hidden':case 'submit':case 'image':case 'reset':case 'button':return 'default';
  case 'checkbox':case 'radio':return 'on';case 'file':return 'filename';}
 return 'value';}
var NUMERIC_TYPES={date:1,month:1,week:1,time:1,'datetime-local':1,number:1,range:1};
var SELECTION_TYPES={text:1,search:1,url:1,tel:1,password:1};
var REQUIRED_TYPES={text:1,search:1,url:1,tel:1,email:1,password:1,date:1,month:1,
 week:1,time:1,'datetime-local':1,number:1,checkbox:1,radio:1,file:1};
var PATTERN_TYPES={text:1,search:1,url:1,tel:1,email:1,password:1};
/* a valid floating-point number, which min, max and step are read as too */
var FLOAT_RE=/^-?(?:[0-9]+(?:\.[0-9]+)?|\.[0-9]+)(?:[eE][-+]?[0-9]+)?$/;
function floatOf(s){
 s=String(s);if(!FLOAT_RE.test(s))return NaN;
 var n=Number(s);return isFinite(n)?n:NaN;}
function pad(n,w){var s=String(n);while(s.length<w)s='0'+s;return s;}
function daysIn(y,m){return m===2?((y%4===0&&y%100!==0)||y%400===0?29:28):
 (m===4||m===6||m===9||m===11?30:31);}
function utcDay(y,m,d){var t=new Date(0);t.setUTCFullYear(y,m-1,d);return t.getTime();}
var MAX_MS=8.64e15;
function parseDate(s){
 var m=/^([0-9]{4,})-([0-9]{2})-([0-9]{2})$/.exec(s);if(!m)return NaN;
 var y=+m[1],mo=+m[2],d=+m[3];
 if(y<1||mo<1||mo>12||d<1||d>daysIn(y,mo))return NaN;
 var t=utcDay(y,mo,d);return t>MAX_MS?NaN:t;}
function parseMonth(s){
 var m=/^([0-9]{4,})-([0-9]{2})$/.exec(s);if(!m)return NaN;
 var y=+m[1],mo=+m[2];if(y<1||mo<1||mo>12)return NaN;
 if(utcDay(y,mo,1)>MAX_MS)return NaN;
 return (y-1970)*12+mo-1;}
/* the ISO weeks a year has: 53 when it begins on a Thursday, or on a
   Wednesday in a leap year */
function weeksIn(y){var d=new Date(utcDay(y,1,1)).getUTCDay();
 return d===4||(d===3&&daysIn(y,2)===29)?53:52;}
function weekStart(y){/* the Monday of week 1 */
 var t=utcDay(y,1,4),d=new Date(t).getUTCDay();return t-((d+6)%7)*864e5;}
function parseWeek(s){
 var m=/^([0-9]{4,})-W([0-9]{2})$/.exec(s);if(!m)return NaN;
 var y=+m[1],w=+m[2];if(y<1||w<1||w>weeksIn(y))return NaN;
 var t=weekStart(y)+(w-1)*6048e5;return t>MAX_MS?NaN:t;}
var TIME_RE=/^([0-9]{2}):([0-9]{2})(?::([0-9]{2})(?:\.([0-9]{1,3}))?)?$/;
function parseTime(s){
 var m=TIME_RE.exec(s);if(!m)return NaN;
 var h=+m[1],mi=+m[2],se=m[3]?+m[3]:0;
 if(h>23||mi>59||se>59)return NaN;
 return ((h*60+mi)*60+se)*1000+(m[4]?Math.round(+('0.'+m[4])*1000):0);}
function parseLocal(s){
 var m=/^([0-9]{4,}-[0-9]{2}-[0-9]{2})[T ](.*)$/.exec(s);if(!m)return NaN;
 var d=parseDate(m[1]),t=parseTime(m[2]);
 if(isNaN(d)||isNaN(t))return NaN;
 return d+t>MAX_MS?NaN:d+t;}
function fmtDate(t){var d=new Date(t);
 return pad(d.getUTCFullYear(),4)+'-'+pad(d.getUTCMonth()+1,2)+'-'+pad(d.getUTCDate(),2);}
function fmtTime(ms,shortest){
 ms=((ms%864e5)+864e5)%864e5;
 var h=Math.floor(ms/36e5),mi=Math.floor(ms/6e4)%60,se=Math.floor(ms/1000)%60,f=Math.round(ms%1000);
 var s=pad(h,2)+':'+pad(mi,2);
 if(se||f)s+=':'+pad(se,2);
 if(f){var fs=pad(f,3);if(shortest)fs=fs.replace(/0+$/,'');s+='.'+fs;}
 return s;}
function fmtWeek(t){
 var d=new Date(t),y=d.getUTCFullYear(),day=Math.floor(t/864e5)*864e5;
 var thu=day+(3-((d.getUTCDay()+6)%7))*864e5,ty=new Date(thu).getUTCFullYear();
 return pad(ty,4)+'-W'+pad(Math.floor((thu-weekStart(ty))/6048e5)+1,2);}
/* a string to a number, for each type (NaN for an error) */
function typeNumber(ty,s){
 switch(ty){case 'number':case 'range':return floatOf(s);
  case 'date':return parseDate(s);case 'month':return parseMonth(s);
  case 'week':return parseWeek(s);case 'time':return parseTime(s);
  case 'datetime-local':return parseLocal(s);}
 return NaN;}
/* a number to a string, for each type ('' for one out of range) */
function typeString(ty,n){
 if(!isFinite(n))return '';
 switch(ty){
  case 'number':case 'range':return String(n);
  case 'date':n=Math.floor(n/864e5)*864e5;return Math.abs(n)>MAX_MS||n<utcDay(1,1,1)?'':fmtDate(n);
  case 'month':{n=Math.floor(n);var y=1970+Math.floor(n/12),mo=((n%12)+12)%12+1;
   return y<1||utcDay(y,mo,1)>MAX_MS?'':pad(y,4)+'-'+pad(mo,2);}
  case 'week':return Math.abs(n)>MAX_MS||n<utcDay(1,1,1)?'':fmtWeek(n);
  case 'time':return fmtTime(Math.round(n),false);
  case 'datetime-local':{n=Math.round(n);var day=Math.floor(n/864e5)*864e5;
   return Math.abs(n)>MAX_MS||n<utcDay(1,1,1)?'':fmtDate(day)+'T'+fmtTime(n-day,true);}}
 return '';}
var STEP_SCALE={date:864e5,month:1,week:6048e5,time:1000,'datetime-local':1000,number:1,range:1};
var STEP_DEFAULT={date:1,month:1,week:1,time:60,'datetime-local':60,number:1,range:1};
function inMin(e,ty){
 var a=OWN_GET.call(e,'min'),n=a===null?NaN:typeNumber(ty,a);
 return isNaN(n)?(ty==='range'?0:null):n;}
function inMax(e,ty){
 var a=OWN_GET.call(e,'max'),n=a===null?NaN:typeNumber(ty,a);
 if(isNaN(n))n=ty==='range'?100:null;
 if(ty==='range'&&n<inMin(e,ty))n=inMin(e,ty);
 return n;}
/* the allowed value step, scaled; null for step="any" */
function inStep(e,ty){
 var a=OWN_GET.call(e,'step'),n;
 if(a!==null&&asciiLower(String(a))==='any')return null;
 n=a===null?NaN:floatOf(a);
 if(!(n>0))n=STEP_DEFAULT[ty];
 else if(ty==='date'||ty==='month'||ty==='week')n=Math.max(1,Math.round(n));
 return n*STEP_SCALE[ty];}
function inStepBase(e,ty){
 var a=OWN_GET.call(e,'min'),n=a===null?NaN:typeNumber(ty,a);
 if(!isNaN(n))return n;
 a=OWN_GET.call(e,'value');n=a===null?NaN:typeNumber(ty,a);
 if(!isNaN(n))return n;
 return ty==='week'?-2592e5:0;}
/* exact step arithmetic for decimal steps: 0.1+0.2 is not 0.3 */
function decimals(n){
 var s=String(n),e=s.indexOf('e'),k=s.indexOf('.'),d;
 if(e>=0){d=-Number(s.slice(e+1));s=s.slice(0,e);}else d=0;
 return Math.max(0,d+(k>=0?s.length-k-1:0));}
function stepFix(n,base,step){
 var d=Math.max(decimals(base),decimals(step));
 return d>0&&d<=15?Number(n.toFixed(d)):n;}
function stepAligned(v,base,step){
 var d=Math.max(decimals(v),decimals(base),decimals(step)),k;
 if(d>15)return Math.abs((v-base)/step-Math.round((v-base)/step))<1e-9;
 k=Math.pow(10,d);
 return (Math.round(v*k)-Math.round(base*k))%Math.round(step*k)===0;}
/* the step-aligned value nearest n, the greater on a tie; dir 1 or -1 for
   the nearest above or below */
function stepRound(n,base,step,dir){
 var q=(n-base)/step,i=dir>0?Math.ceil(q-1e-9):dir<0?Math.floor(q+1e-9):Math.floor(q+0.5+1e-9);
 return stepFix(base+i*step,base,step);}
function emailList(v){return v.split(',').map(function(p){return p.replace(/^[\t\n\f\r ]+|[\t\n\f\r ]+$/g,'');});}
function colourHex(s){
 var c=NV.__vitaCssColour(String(s));
 return c<0?'#000000':'#'+pad((c&0xffffff).toString(16),6);}
/* value sanitization */
function sanitize(e,ty,v){
 v=String(v);
 switch(ty){
  case 'text':case 'search':case 'tel':case 'password':return v.replace(/[\r\n]/g,'');
  case 'url':return v.replace(/[\r\n]/g,'').replace(/^[\t\n\f\r ]+|[\t\n\f\r ]+$/g,'');
  case 'email':v=v.replace(/[\r\n]/g,'');
   return OWN_HAS.call(e,'multiple')?emailList(v).join(','):v.replace(/^[\t\n\f\r ]+|[\t\n\f\r ]+$/g,'');
  case 'number':return isNaN(floatOf(v))?'':v;
  case 'range':{
   var mn=inMin(e,ty),mx=inMax(e,ty),n=floatOf(v),st=inStep(e,ty),b;
   if(isNaN(n))n=mx<mn?mn:mn+(mx-mn)/2;
   if(n<mn)n=mn;if(n>mx)n=mx;
   if(st!==null){b=inStepBase(e,ty);
    if(!stepAligned(n,b,st)){n=stepRound(n,b,st,0);
     if(n>mx)n=stepRound(mx,b,st,-1);if(n<mn)n=stepRound(mn,b,st,1);}}
   return String(n);}
  case 'color':return colourHex(v);
  case 'date':case 'month':case 'week':case 'time':
   return isNaN(typeNumber(ty,v))?'':v;
  case 'datetime-local':{var t=parseLocal(v);return isNaN(t)?'':typeString(ty,t);}}
 return v;}
/* the raw value: the attribute, or the value set apart from it */
function rawValue(e){
 var v=RANGE_V.get(e);
 if(v!==undefined&&!NV.__vitaInputValue(e,undefined))return v;
 v=NV.__vitaInputValue(e);return v===undefined?String(OWN_GET.call(e,'value')||''):v;}
var VALUE_TYPE=new WeakMap();
/* A range's value is kept as min, max and step change, clamped and
   stepped then, as browsers keep it: a range made with max 20 and then
   given max 200 stays at 20. One the parser makes has its attributes all
   at once, and starts from them. */
var RANGE_V=new WeakMap(),RANGE_ATTRS={min:1,max:1,step:1,value:1,type:1};
function rangeBefore(e){return inputType(e)==='range'?inputValueGet(e):null;}
function rangeAfter(e,n,was){
 if(inputType(e)!=='range'||was===null||n==='value'||n==='type'){RANGE_V.delete(e);return;}
 var nv=sanitize(e,'range',was);
 if(NV.__vitaInputValue(e,undefined))NV.__vitaInputValue(e,nv);
 else RANGE_V.set(e,nv);}
function inputValueGet(e){
 var ty=inputType(e),mode=valueMode(ty);
 if(mode==='default')return String(OWN_GET.call(e,'value')||'');
 if(mode==='on'){var a=OWN_GET.call(e,'value');return a===null?'on':a;}
 if(mode==='filename'){var fl=e.files;return fl&&fl.length?'C:\\fakepath\\'+fl[0].name:'';}
 var raw=rawValue(e),v=sanitize(e,ty,raw),was=VALUE_TYPE.get(e);
 /* a value script set under another type is sanitized for this one for
    good, as a change of type does */
 if(was!==undefined&&was!==ty&&v!==raw){VALUE_TYPE.set(e,ty);NV.__vitaInputValue(e,v);}
 return v;}
function inputValueSet(e,v){
 var ty=inputType(e),mode=valueMode(ty);
 if(mode==='default'||mode==='on'){OWN_SET.call(e,'value',String(v));return;}
 if(mode==='filename'){
  if(String(v)!=='')throw new DOMException("Failed to set the 'value' property on 'HTMLInputElement': This input element accepts a filename, which may only be programmatically set to the empty string.",'InvalidStateError');
  setFiles(e,null);return;}
 VALUE_TYPE.set(e,ty);
 NV.__vitaInputValue(e,sanitize(e,ty,v));}
NV.__vitaInputSanitized=function(e){return inputValueGet(e);};

function notNumeric(what){
 return new DOMException("Failed to set the '"+what+"' property on 'HTMLInputElement': This input element does not support "+(what==='valueAsDate'?'Date':'Number')+' values.','InvalidStateError');}
Object.defineProperty(P,'valueAsNumber',{configurable:true,
 get:function(){
  if(this.tagName!=='INPUT')return shadowProp(this,'valueAsNumber',undefined);
  var ty=inputType(this);return NUMERIC_TYPES[ty]===1?typeNumber(ty,this.value):NaN;},
 set:function(v){
  if(this.tagName!=='INPUT')return shadowProp(this,'valueAsNumber',v);
  var ty=inputType(this);v=Number(v);
  if(NUMERIC_TYPES[ty]!==1)throw notNumeric('valueAsNumber');
  if(v===Infinity||v===-Infinity)throw new TypeError("Failed to set the 'valueAsNumber' property on 'HTMLInputElement': The value provided is infinite.");
  this.value=isNaN(v)?'':typeString(ty,v);}});
var DATE_TYPES={date:1,month:1,week:1,time:1};
Object.defineProperty(P,'valueAsDate',{configurable:true,
 get:function(){
  if(this.tagName!=='INPUT')return shadowProp(this,'valueAsDate',undefined);
  var ty=inputType(this);if(DATE_TYPES[ty]!==1)return null;
  var n=typeNumber(ty,this.value);if(isNaN(n))return null;
  if(ty==='month'){var y=1970+Math.floor(n/12);n=utcDay(y,(n%12+12)%12+1,1);}
  return new Date(n);},
 set:function(v){
  if(this.tagName!=='INPUT')return shadowProp(this,'valueAsDate',v);
  var ty=inputType(this);
  if(DATE_TYPES[ty]!==1)throw notNumeric('valueAsDate');
  if(v!==null&&!(v instanceof Date))throw new TypeError("Failed to set the 'valueAsDate' property on 'HTMLInputElement': The provided value is not a Date.");
  var t=v===null?NaN:v.getTime();
  if(isNaN(t)){this.value='';return;}
  if(ty==='month'){var d=new Date(t);t=(d.getUTCFullYear()-1970)*12+d.getUTCMonth();}
  this.value=typeString(ty,t);}});
function stepBy(e,n,dir,name){
 var ty=e.tagName==='INPUT'?inputType(e):'';
 if(NUMERIC_TYPES[ty]!==1)throw new DOMException("Failed to execute '"+name+"' on 'HTMLInputElement': This form element is not steppable.",'InvalidStateError');
 var st=inStep(e,ty);
 if(st===null)throw new DOMException("Failed to execute '"+name+"' on 'HTMLInputElement': This form element does not have an allowed value step.",'InvalidStateError');
 n=n===undefined?1:Math.trunc(Number(n))||0;
 var mn=inMin(e,ty),mx=inMax(e,ty),b=inStepBase(e,ty);
 if(mn!==null&&mx!==null){
  if(mn>mx)return;
  if(stepRound(mn,b,st,1)>mx)return;}
 var v=typeNumber(ty,e.value);if(isNaN(v))v=0;
 var before=v;
 if(!stepAligned(v,b,st))v=stepRound(v,b,st,dir*n>=0?1:-1);
 else v=stepFix(v+st*n*dir,b,st);
 if(mn!==null&&v<mn)v=stepRound(mn,b,st,1);
 if(mx!==null&&v>mx)v=stepRound(mx,b,st,-1);
 if((dir>0&&v<before)||(dir<0&&v>before))return;
 e.value=typeString(ty,v);}
P.stepUp=function(n){return stepBy(this,n,1,'stepUp');};
P.stepDown=function(n){return stepBy(this,n,-1,'stepDown');};
['min','max','step'].forEach(function(a){Object.defineProperty(P,a,{configurable:true,
 get:function(){if(this.tagName!=='INPUT')return shadowProp(this,a,undefined);
  var v=OWN_GET.call(this,a);return v===null?'':v;},
 set:function(v){if(this.tagName!=='INPUT')return shadowProp(this,a,v);
  OWN_SET.call(this,a,String(v));}});});

/* --- constraint validation ------------------------------------------- */
var EMAIL_RE=/^[a-zA-Z0-9.!#$%&'*+\/=?^_`{|}~-]+@[a-zA-Z0-9](?:[a-zA-Z0-9-]{0,61}[a-zA-Z0-9])?(?:\.[a-zA-Z0-9](?:[a-zA-Z0-9-]{0,61}[a-zA-Z0-9])?)*$/;
function radioGroup(e){
 var n=OWN_GET.call(e,'name'),f=e.form,root,out=[],all,i;
 if(!n)return [e];
 root=f||(e.getRootNode?e.getRootNode():D);
 all=root.querySelectorAll?root.querySelectorAll('input'):[];
 for(i=0;i<all.length;i++){var r=all[i];
  if(OWN_GET.call(r,'name')===n&&inputType(r)==='radio'&&r.form===f)out.push(r);}
 if(out.indexOf(e)<0)out.push(e);
 return out;}
function patternOk(e,v){
 var p=OWN_GET.call(e,'pattern'),re;
 if(p===null)return true;
 try{re=new RegExp('^(?:'+p+')$','v');}catch(x){return true;}
 return re.test(v);}
function selectMissing(s){
 var o=s.options,i,sel=[];
 for(i=0;i<o.length;i++)if(o[i].selected)sel.push(o[i]);
 if(!sel.length)return true;
 if(s.multiple||(s.size|0)>1)return false;
 var first=o[0];
 return sel.length===1&&sel[0]===first&&first.value===''&&first.parentNode===s;}
/* the flags, worked out as they are read */
function validityFlags(e){
 var f={},tag=e.tagName,ty,v,n,mn,mx,st;
 if(tag==='INPUT'){
  ty=inputType(e);v=e.value;
  var mutable=!controlDisabled(e)&&!OWN_HAS.call(e,'readonly');
  if(REQUIRED_TYPES[ty]===1&&(OWN_HAS.call(e,'required')||
     (ty==='radio'&&radioGroup(e).some(function(r){return OWN_HAS.call(r,'required');})))&&
     (mutable||ty==='checkbox'||ty==='radio'||ty==='file')&&!controlDisabled(e)){
   if(ty==='checkbox')f.valueMissing=!e.checked;
   else if(ty==='radio'){var g=radioGroup(e);f.valueMissing=!g.some(function(r){return r.checked;});}
   else if(ty==='file')f.valueMissing=!(e.files&&e.files.length);
   else f.valueMissing=mutable&&v==='';}
  if(v!==''&&(ty==='email'||ty==='url')){
   if(ty==='email')f.typeMismatch=(OWN_HAS.call(e,'multiple')?emailList(v):[v]).some(function(x){return !EMAIL_RE.test(x);});
   else{try{new URL(v);}catch(x){f.typeMismatch=true;}}}
  if(v!==''&&PATTERN_TYPES[ty]===1)
   f.patternMismatch=(ty==='email'&&OWN_HAS.call(e,'multiple')?emailList(v):[v]).some(function(x){return !patternOk(e,x);});
  if(NUMERIC_TYPES[ty]===1&&v!==''&&!isNaN(n=typeNumber(ty,v))){
   mn=inMin(e,ty);mx=inMax(e,ty);
   if(ty==='time'&&mn!==null&&mx!==null&&mn>mx){
    if(n>mx&&n<mn)f.rangeUnderflow=f.rangeOverflow=true;}
   else{if(mn!==null&&n<mn)f.rangeUnderflow=true;if(mx!==null&&n>mx)f.rangeOverflow=true;}
   st=inStep(e,ty);
   if(st!==null&&!stepAligned(n,inStepBase(e,ty),st))f.stepMismatch=true;}}
 else if(tag==='TEXTAREA'){
  if(OWN_HAS.call(e,'required')&&!controlDisabled(e)&&!OWN_HAS.call(e,'readonly'))f.valueMissing=e.value==='';}
 else if(tag==='SELECT'){
  if(OWN_HAS.call(e,'required')&&!controlDisabled(e))f.valueMissing=selectMissing(e);}
 if(e.__customError)f.customError=true;
 return f;}
var VS_FLAGS=['valueMissing','typeMismatch','patternMismatch','tooLong','tooShort',
 'rangeUnderflow','rangeOverflow','stepMismatch','badInput','customError'];
var VS_OF=new WeakMap();
function ValidityState(){throw new TypeError('Illegal constructor');}
function makeValidity(fn){var v=Object.create(ValidityState.prototype);VS_OF.set(v,fn);return v;}
function vsFlags(v){var fn=VS_OF.get(v);if(!fn)throw new TypeError('Illegal invocation');return fn();}
VS_FLAGS.forEach(function(k){Object.defineProperty(ValidityState.prototype,k,{configurable:true,enumerable:true,
 get:function(){return !!vsFlags(this)[k];}});});
Object.defineProperty(ValidityState.prototype,'valid',{configurable:true,enumerable:true,get:function(){
 var f=vsFlags(this);for(var i=0;i<VS_FLAGS.length;i++)if(f[VS_FLAGS[i]])return false;return true;}});
Object.defineProperty(ValidityState.prototype,Symbol.toStringTag,{configurable:true,value:'ValidityState'});
W.ValidityState=ValidityState;
var VALIDITY=new WeakMap();
Object.defineProperty(P,'validity',{configurable:true,get:function(){
 var v=VALIDITY.get(this),el=this;
 if(!v){v=makeValidity(function(){return validityFlags(el);});VALIDITY.set(this,v);}
 return v;}});
function barred(e){
 var t=e.tagName;
 if(t!=='INPUT'&&t!=='SELECT'&&t!=='TEXTAREA'&&t!=='BUTTON')return true;
 if(t==='INPUT'){var ty=inputType(e);if(ty==='hidden'||ty==='reset'||ty==='button')return true;}
 if(t==='BUTTON'){var bt=asciiLower(String(OWN_GET.call(e,'type')||'submit'));if(bt==='reset'||bt==='button')return true;}
 if(controlDisabled(e))return true;
 if((t==='INPUT'||t==='TEXTAREA')&&OWN_HAS.call(e,'readonly'))return true;
 return !!closestTag(e,'DATALIST');}
Object.defineProperty(P,'willValidate',{configurable:true,get:function(){
 if(CONTROLS.indexOf(this.tagName)<0)return shadowProp(this,'willValidate',undefined);
 return !barred(this);}});
function validityMessage(e,f){
 if(f.customError)return e.__customError;
 var ty=e.tagName==='INPUT'?inputType(e):'';
 if(f.valueMissing){
  if(ty==='checkbox')return 'Please check this box if you want to proceed.';
  if(ty==='radio')return 'Please select one of these options.';
  if(ty==='file')return 'Please select a file.';
  if(e.tagName==='SELECT')return 'Please select an item in the list.';
  return 'Please fill out this field.';}
 if(f.typeMismatch)return ty==='email'?'Please enter an email address.':'Please enter a URL.';
 if(f.patternMismatch)return 'Please match the requested format.';
 if(f.rangeUnderflow)return 'Value must be greater than or equal to '+OWN_GET.call(e,'min')+'.';
 if(f.rangeOverflow)return 'Value must be less than or equal to '+OWN_GET.call(e,'max')+'.';
 if(f.stepMismatch)return 'Please enter a valid value.';
 return '';}
Object.defineProperty(P,'validationMessage',{configurable:true,get:function(){
 if(CONTROLS.indexOf(this.tagName)<0)return shadowProp(this,'validationMessage',undefined);
 if(barred(this))return '';
 return validityMessage(this,validityFlags(this));}});
P.setCustomValidity=function(m){
 needArgs(arguments.length,1,'setCustomValidity');
 Object.defineProperty(this,'__customError',
 {configurable:true,writable:true,enumerable:false,value:String(m)});};
/* each control that is a candidate and invalid hears invalid; a form
   asks every one of them */
function checkOne(e){
 if(barred(e)||e.validity.valid)return true;
 e.dispatchEvent(uaEvent(new Event('invalid',{bubbles:false,cancelable:true})));
 return false;}
function checkAll(form,report){
 var ok=true,first=null;
 formControls(form,true).forEach(function(c){
  if(c.tagName==='FIELDSET'||c.tagName==='OUTPUT'||c.tagName==='OBJECT')return;
  if(!checkOne(c)){ok=false;if(!first)first=c;}});
 if(report&&first&&first.focus)try{first.focus();}catch(x){}
 return ok;}
P.checkValidity=function(){
 if(this.tagName==='FORM')return checkAll(this,false);
 if(CONTROLS.indexOf(this.tagName)<0)return shadowProp(this,'checkValidity',undefined);
 return checkOne(this);};
P.reportValidity=function(){
 if(this.tagName==='FORM')return checkAll(this,true);
 var ok=this.checkValidity();
 if(!ok&&this.focus)try{this.focus();}catch(x){}
 return ok;};
/* Text selection inside a control: what a script last set, over the
 * value it can see. The types that have no selection give null and
 * refuse to set one. */
function selectionApplies(e){
 return e.tagName==='TEXTAREA'||(e.tagName==='INPUT'&&SELECTION_TYPES[inputType(e)]===1);}
function noSelection(e,what){
 return new DOMException("Failed to "+what+" on 'HTMLInputElement': The input element's type ('"+inputType(e)+"') does not support selection.",'InvalidStateError');}
/* The start, end and direction, and the value they were for. Nothing says
 * when the user has typed, so the value is compared: one set or typed since
 * leaves the caret at its end, and one that only follows the attribute or
 * the text keeps the place, clamped. */
var SEL_OF=new WeakMap(),SEL_TOLD=new WeakSet();
function selOf(e){
 var v=String(e.value||''),r=SEL_OF.get(e),n=v.length;
 if(!r){n=NV.__vitaInputValue(e,undefined)?n:0;
  SEL_OF.set(e,r={s:n,e:n,d:'forward',v:v});}
 else if(r.v!==v){
  if(NV.__vitaInputValue(e,undefined)){r.s=r.e=n;r.d='forward';}
  else{r.s=Math.min(r.s,n);r.e=Math.min(r.e,n);}
  r.v=v;}
 return r;}
function selTell(e){
 if(SEL_TOLD.has(e))return;
 SEL_TOLD.add(e);
 setTimeout(function(){SEL_TOLD.delete(e);
  e.dispatchEvent(uaEvent(new Event('selectionchange',{bubbles:true})));},0);}
function selSet(e,s,n,d){
 var r=selOf(e),len=r.v.length;
 n=Math.min(n,len);s=Math.min(s,n);d=d==='backward'?d:'forward';
 if(r.s===s&&r.e===n&&r.d===d)return;
 r.s=s;r.e=n;r.d=d;
 selTell(e);
 setTimeout(function(){e.dispatchEvent(uaEvent(new Event('select',{bubbles:true})));},0);}
/* the caret at the end, as a form's reset leaves it */
function selEnd(e){
 if(selectionApplies(e)){var v=String(e.value||''),n=v.length;
  SEL_OF.set(e,{s:n,e:n,d:'forward',v:v});}}
['selectionStart','selectionEnd'].forEach(function(k,end){Object.defineProperty(P,k,{configurable:true,
 get:function(){
  if(!selectionApplies(this))return this.tagName==='INPUT'?null:undefined;
  var r=selOf(this);return end?r.e:r.s;},
 set:function(v){
  if(!selectionApplies(this)){
   if(this.tagName==='INPUT')throw noSelection(this,"set the '"+k+"' property");
   return shadowProp(this,k,v);}
  var r=selOf(this);v=Number(v)>>>0;
  if(end)selSet(this,Math.min(r.s,v),v,r.d);else selSet(this,v,Math.max(r.e,v),r.d);}});});
Object.defineProperty(P,'selectionDirection',{configurable:true,
 get:function(){
  if(!selectionApplies(this))return this.tagName==='INPUT'?null:undefined;
  return selOf(this).d;},
 set:function(v){
  if(!selectionApplies(this)){
   if(this.tagName==='INPUT')throw noSelection(this,"set the 'selectionDirection' property");
   return shadowProp(this,'selectionDirection',v);}
  var r=selOf(this);selSet(this,r.s,r.e,String(v));}});
P.setSelectionRange=function(s,e,d){
 needArgs(arguments.length,2,'setSelectionRange');
 if(!selectionApplies(this))throw noSelection(this,"execute 'setSelectionRange'");
 selSet(this,Number(s)>>>0,Number(e)>>>0,d===undefined?'':String(d));};
P.setRangeText=function(rep,s,e,mode){
 var n=arguments.length,r,v,len,ns,ne,end;
 needArgs(n,1,'setRangeText');
 rep=String(rep);
 function bad(C,m,x){return new C("Failed to execute 'setRangeText' on '"+
  (mode===0?'HTMLInputElement':'HTMLTextAreaElement')+"': "+m,x);}
 var how=mode===undefined?'preserve':String(mode);mode=this.tagName==='INPUT'?0:1;
 if(n===2)throw bad(TypeError,'Overload resolution failed.');
 if(!/^(select|start|end|preserve)$/.test(how))
  throw bad(TypeError,"The provided value '"+how+"' is not a valid enum value of type SelectionMode.");
 if(!selectionApplies(this))throw noSelection(this,"execute 'setRangeText'");
 r=selOf(this);v=r.v;len=v.length;ns=r.s;ne=r.e;
 if(n===1){s=ns;e=ne;}
 else{s=Number(s)>>>0;e=Number(e)>>>0;}
 if(s>e)throw bad(DOMException,'The provided start value ('+s+') is larger than the provided end value ('+e+').','IndexSizeError');
 s=Math.min(s,len);e=Math.min(e,len);end=s+rep.length;
 this.value=v.slice(0,s)+rep+v.slice(e);
 if(how==='select'){ns=s;ne=end;}
 else if(how==='start')ns=ne=s;
 else if(how==='end')ns=ne=end;
 else{
  var by=rep.length-(e-s);
  if(ns>e)ns+=by;else if(ns>s)ns=s;
  if(ne>e)ne+=by;else if(ne>s)ne=end;}
 selSet(this,ns,ne,'');};
P.select=function(){
 if(!selectionApplies(this))return;
 if(D.activeElement!==this)this.focus();
 selSet(this,0,selOf(this).v.length,'');};
/* --- a file input's files (VitaSurf) -------------------------------------
 * The user chooses them from the console's folders (vita/input/
 * vita_picker.c), and a page has nothing but what was chosen. A click opens
 * the chooser, the user's or a script's own straight after one, as pages
 * hide the input behind a button of theirs.
 */
var FILES=new WeakMap(),PICKING=false;
function setFiles(el,files){
 var l=FILES.get(el);
 if(files===null){
  if(!l)return;
  /* the list a page may still hold is emptied, as in Chrome */
  Object.keys(l).forEach(function(k){delete l[k];});
  Object.defineProperty(l,'length',{configurable:true,value:0});
  NV.__vitaFileLabel(el,null);return;}
 if(files.length===0){FILES.set(el,files);NV.__vitaFileLabel(el,null);return;}
 FILES.set(el,files instanceof REAL.FileList?files:fileList(files));
 NV.__vitaFileLabel(el,files.length===1?files[0].name:files.length+' files');}
function pickFiles(el){
 var asked;
 if(PICKING||controlDisabled(el))return;
 if(!NV.__vitaUserActive('transient')){
  console.warn('File chooser dialog can only be shown with a user activation.');return;}
 asked=NV.__vitaPickFiles(el,OWN_GET.call(el,'accept')||'',
  OWN_HAS.call(el,'multiple')||OWN_HAS.call(el,'webkitdirectory'));
 if(asked)PICKING=true;
 else NV.__vitaQueueTask(function(){fireSimple(el,'cancel');});}
NV.__vitaFilesPicked=function(el,list){
 PICKING=false;
 if(list===null){fireSimple(el,'cancel');return;}
 setFiles(el,list.map(function(f){
  var file=new File([],f[0],{type:f[2],lastModified:f[3]});
  file._u=new Uint8Array(f[1]);return file;}));
 fireSimple(el,'input');fireSimple(el,'change');};
P.showPicker=function(){
 var t=this.tagName,ty=t==='INPUT'?inputType(this):'',on=t==='SELECT'?'HTMLSelectElement':'HTMLInputElement';
 if(t!=='INPUT'&&t!=='SELECT')throw new TypeError('Illegal invocation');
 if(controlDisabled(this)||(t==='INPUT'&&OWN_HAS.call(this,'readonly')&&
    !/^(?:file|color|checkbox|radio|range|button|submit|reset|image|hidden)$/.test(ty)))
  throw new DOMException("Failed to execute 'showPicker' on '"+on+"': "+(t==='SELECT'?'showPicker() cannot be used on disabled controls.':'showPicker() cannot be used on immutable controls.'),'InvalidStateError');
 if(!NV.__vitaUserActive('transient'))
  throw new DOMException("Failed to execute 'showPicker' on '"+on+"': showPicker() requires a user gesture.",'NotAllowedError');
 if(ty==='file')pickFiles(this);
 /* the keyboard is any other's */
 else this.focus();};
Object.defineProperty(P,'files',{configurable:true,
 get:function(){
  if(this.tagName!=='INPUT'||inputType(this)!=='file')return null;
  var f=FILES.get(this);
  if(!f)FILES.set(this,f=fileList([]));
  return f;},
 set:function(v){
  if(this.tagName!=='INPUT'||inputType(this)!=='file'||v===null)return;
  if(!(v instanceof REAL.FileList))throw new TypeError("Failed to set the 'files' property on 'HTMLInputElement': Failed to convert value to 'FileList'.");
  setFiles(this,v);}});
Object.defineProperty(P,'indeterminate',{configurable:true,
 get:function(){return this.tagName==='INPUT'?NV.__vitaIndeterminate(this):undefined;},
 set:function(v){
  if(this.tagName==='INPUT')NV.__vitaIndeterminate(this,!!v);
  else shadowProp(this,'indeterminate',v);}});
Object.defineProperty(P,'list',{configurable:true,get:function(){
 var id=OWN_GET.call(this,'list');var e=id?D.getElementById(id):null;
 return e&&e.tagName==='DATALIST'&&this.tagName==='INPUT'&&!/^(hidden|checkbox|radio|file|submit|image|reset|button|password)$/.test(inputType(this))?e:null;}});
/* what a field's list offers (vita_js_suggestions): each value, and what is
   said of it where that is something else */
NV.__vitaSuggestions=function(el){
 var l=el&&el.tagName==='INPUT'&&el.list,o=[],i,a,v,t;
 if(!l||!/^(text|search|url|tel|email|number|date|month|week|time|datetime-local)$/.test(inputType(el)))return o;
 a=l.getElementsByTagName('option');
 for(i=0;i<a.length&&o.length<200;i++){
  v=String(a[i].value);t=String(a[i].label||'').trim();
  if(a[i].disabled||v==='')continue;
  o.push(v,t&&t!==v?t:'');}
 return o;};
/* --- logins and form entries, for the browser to keep (vita_logins.c) ---- */
function fieldShown(i){
 var r=i.getBoundingClientRect();
 return r.width>0&&r.height>0&&!controlDisabled(i)&&!OWN_HAS.call(i,'readonly')&&W.getComputedStyle(i).visibility!=='hidden';}
function fieldTokens(i){return asciiLower(OWN_GET.call(i,'autocomplete')||'').split(/\s+/).filter(Boolean);}
/* the login a field is of, in its form or, with none, in its tree: the name
   is the field that says so, or the last before the first password */
function loginOf(el){
 var l=qsAll(el.form||treeTop(el),'input'),pws=[],named=null,before=null,i,t,a;
 for(i=0;i<l.length&&i<400;i++){
  t=inputType(l[i]);
  if(t==='password'){if(fieldShown(l[i]))pws.push(l[i]);}
  else if(/^(text|email|tel)$/.test(t)){
   a=fieldTokens(l[i]);
   if(a.indexOf('one-time-code')>=0||!fieldShown(l[i]))continue;
   if(a.indexOf('username')>=0||a.indexOf('webauthn')>=0)named=named||l[i];
   if(!pws.length)before=l[i];}}
 /* with no password asked for yet, one that names an account */
 if(!pws.length&&!named)
  named=before&&(inputType(before)==='email'||/user|login|e-?mail|account|identifier/i.test(before.name+' '+before.id))?before:null;
 return {user:named||(pws.length?before:null),pws:pws};}
/* the password there: a new one's where there is an old one with it */
function loginSecret(pws){
 var v=pws.filter(function(p){return p.value!=='';}),n=v.filter(function(p){return fieldTokens(p).indexOf('new-password')>=0;});
 if(n.length)return n[0].value;
 return v.length>2||v.length===2&&v[0].value!==v[1].value?v[1].value:v.length?v[0].value:'';}
var ENTRY_FIELDS=/^(name|given-name|family-name|additional-name|nickname|email|username|tel|tel-national|street-address|address-line1|address-line2|address-level1|address-level2|postal-code|country|country-name|organization|bday|url)$/;
var ENTRY_NAMES=[[/e-?mail/,'email'],[/phone|mobile|\btel\b/,'tel'],[/first.?name|given.?name|\bfname/,'given-name'],
 [/last.?name|family.?name|surname|\blname/,'family-name'],[/full.?name|your.?name|\bname\b/,'name'],
 [/zip|post.?code|postal/,'postal-code'],[/\bcity\b|\btown\b/,'address-level2'],[/(address|street).?(line)?.?2/,'address-line2'],
 [/address|street/,'street-address'],[/company|organi[sz]ation/,'organization']];
/* what a field asks for, where that is the user's own and may be kept */
function entryField(el){
 var a=fieldTokens(el),t=inputType(el),s,i;
 if(!/^(text|email|tel|url)$/.test(t)||a.indexOf('off')>=0||
    el.form&&fieldTokens(el.form).indexOf('off')>=0)return '';
 if(a.length)return ENTRY_FIELDS.test(s=a[a.length-1])?s:'';
 if(t==='email'||t==='tel')return t;
 s=(el.name+' '+el.id).toLowerCase().replace(/[_\-\[\]]+/g,' ');
 for(i=0;i<ENTRY_NAMES.length;i++)if(ENTRY_NAMES[i][0].test(s))return ENTRY_NAMES[i][1];
 return '';}
/* a field as vita_js_field gives it: what it is, "user", "password", "entry"
   or "", the page's origin, the name and the password there now, or the
   entry's text, and what an entry is kept under */
NV.__vitaField=function(el){
 var l,e;
 if(!el||el.tagName!=='INPUT'||NV.__vitaOpaque||!/^https?:$/.test(location.protocol))return [];
 l=loginOf(el);
 if(inputType(el)==='password'||el===l.user)
  return [el===l.user?'user':'password',location.origin,l.user?String(l.user.value):'',loginSecret(l.pws),l.pws.length?'':entryField(el)];
 e=entryField(el);
 return [e?'entry':'',location.origin,String(el.value),'',e];};
/* a kept login put there, heard of as if it were typed */
NV.__vitaFill=function(el,user,pass){
 var l=loginOf(el);
 function put(i,v){
  /* the interface's own value, over one a page's script has put on the
     field to see its script's writes by */
  var p=Object.getPrototypeOf(i),d;
  while(p&&!(d=Object.getOwnPropertyDescriptor(p,'value')))p=Object.getPrototypeOf(p);
  if(!d||!d.set||i.value===v)return;
  d.set.call(i,v);fireSimple(i,'input');fireSimple(i,'change');}
 if(l.user&&user!=='')put(l.user,user);
 if(l.pws.length)put(l.pws[0],pass);
 return !!(l.user||l.pws.length);};
/* whether the page asks for a password still, as it does when it refused one */
NV.__vitaAsksLogin=function(){
 var l=D.querySelectorAll('input[type=password]'),i;
 for(i=0;i<l.length&&i<50;i++)if(fieldShown(l[i]))return [location.origin];
 return [];};
/* a textarea's default is the text of its own text nodes; an output's its
   text until its value is set, and then what that was or is given */
var OUTPUT_DEFAULT=new WeakMap();
Object.defineProperty(P,'defaultValue',{configurable:true,
 get:function(){
  var t=this.tagName,c,v='';
  if(t==='INPUT')return OWN_GET.call(this,'value')||'';
  if(t==='OUTPUT')return OUTPUT_DEFAULT.has(this)?OUTPUT_DEFAULT.get(this):this.textContent;
  if(t!=='TEXTAREA')return undefined;
  for(c=this.firstChild;c;c=c.nextSibling)if(c.nodeType===3||c.nodeType===4)v+=c.data;
  return v;},
 set:function(v){
  var t=this.tagName;
  if(t==='INPUT')OWN_SET.call(this,'value',String(v));
  else if(t==='OUTPUT'){
   if(OUTPUT_DEFAULT.has(this))OUTPUT_DEFAULT.set(this,String(v));else this.textContent=String(v);}
  else if(t==='TEXTAREA')this.textContent=String(v);
  else shadowProp(this,'defaultValue',v);}});
Object.defineProperty(P,'textLength',{configurable:true,get:function(){return String(this.value||'').length;}});
Object.defineProperty(P,'colorSpace',{configurable:true,get:function(){return 'limited-srgb';}});

/* --- form, select and option --------------------------------------------
 * A GET form that a script submits navigates, because that is what a
 * search box on a page does and the page waits for it.
 */
/* The listed elements whose form owner is a form, in tree order: those
   under it that name no other form, and those elsewhere in its tree that
   name it (VitaSurf). form.elements leaves the image buttons out, as the
   HTML standard has it, and the entry list does not. */
var LISTED='input,select,textarea,button,fieldset,object,output';
var QS=P.querySelectorAll;
function qsAll(root,sel){return root===D?DQS.call(D,sel):QS.call(root,sel);}
var DQS=D.querySelectorAll;
function treeTop(n){var p;while((p=n.parentNode))n=p;return n;}
/* the form an element's form attribute names, or undefined without one
   that counts: only an element in a document has one followed */
function formNamed(el,top){
 var id=OWN_GET.call(el,'form'),f;
 if(id===null)return undefined;
 top=top||treeTop(el);
 if(top.nodeType!==9&&top.nodeType!==11)return undefined;
 f=id===''?null:top===D?D.getElementById(id):
  typeof top.getElementById==='function'?top.getElementById(id):null;
 return f&&f.tagName==='FORM'?f:null;}
function listedIn(form){
 if(!NV.__vitaFaceSeen)return listOf(qsAll(form,LISTED));
 /* and the form-associated custom elements, once a page has one */
 return listOf(form.getElementsByTagName('*')).filter(function(e){
  return e.matches(LISTED)||(e.localName.indexOf('-')>0&&
   NV.__vitaFaceValue(e)!==undefined);});}
function formControls(form,images){
 var a=listedIn(form),top=treeTop(form),out=null,other=[],i,x,f;
 if(top.nodeType===9||top.nodeType===11){
  x=qsAll(top,'[form]');
  for(i=0;i<x.length;i++){
   if(!x[i].matches(LISTED)&&x[i].localName.indexOf('-')<0)continue;
   f=formNamed(x[i],top);
   if(f===form){if(a.indexOf(x[i])<0)other.push(x[i]);}
   else if(a.indexOf(x[i])>=0)(out||(out=[])).push(x[i]);}}
 /* a form in this one, which only a script can make, has its own */
 if(qsAll(form,'form').length)a=a.filter(function(e){
  for(var n=e.parentNode;n&&n!==form;n=n.parentNode)
   if(n.tagName==='FORM')return formNamed(e,top)===form;
  return true;});
 if(out)a=a.filter(function(e){return out.indexOf(e)<0;});
 if(!images&&qsAll(form,'input[type]').length)a=a.filter(notImage);
 if(other.length){
  if(!images)other=other.filter(notImage);
  a=a.concat(other).sort(function(p,q){
   return p.compareDocumentPosition(q)&4?-1:1;});}
 return a;}
function notImage(e){
 return e.tagName!=='INPUT'||
  String(OWN_GET.call(e,'type')||'').toLowerCase()!=='image';}
/* one collection a form or fieldset, live */
var ELEMENTS=new WeakMap();
Object.defineProperty(P,'elements',{configurable:true,get:function(){
 var self=this,t=this.tagName,c;
 if(t!=='FORM'&&t!=='FIELDSET')return [];
 c=ELEMENTS.get(this);
 if(c===undefined){
  c=t==='FORM'?
   liveCollection(function(){return formControls(self,false);},
    FormControls.prototype):
   liveCollection(function(){return listedIn(self);},null,true);
  ELEMENTS.set(this,c);}
 return c;}});
/* Named access (VitaSurf), asked by the bindings (named_ask in qjs.c)
   for a name or an index a page read from a form, the document or the
   window: the element or elements that have it now, or undefined. */
var PAST=new WeakMap();   /* a form's past names map */
function namedBy(e,n){return OWN_GET.call(e,'id')===n||OWN_GET.call(e,'name')===n;}
function radioList(items){
 return liveCollection(items,RADIO_LIST.prototype);}
/* a form's controls and a select's options */
function indexedOf(n){return n.tagName==='SELECT'?n.options:ELEMENTS_OF(n);}
NV.__vitaFormAt=function(form,i){return indexedOf(form)[i];};
NV.__vitaFormLength=function(form){return indexedOf(form).length;};
/* a RadioNodeList's value is its checked radio's */
function RADIO_LIST(){throw new TypeError('Illegal constructor');}
function radioOf(list,f){
 var a=list.__vitaItems(),i;
 for(i=0;i<a.length;i++)
  if(a[i].tagName==='INPUT'&&inputType(a[i])==='radio'&&f(a[i]))return a[i];
 return null;}
var ELEMENTS_GET=Object.getOwnPropertyDescriptor(P,'elements').get;
function ELEMENTS_OF(form){return ELEMENTS_GET.call(form);}
function imagesOf(form,n){
 return listOf(qsAll(form,'img')).filter(function(e){
  if(!namedBy(e,n))return false;
  for(var p=e.parentNode;p;p=p.parentNode)if(p.tagName==='FORM')return p===form;
  return false;});}
var RADIOS=new WeakMap();   /* a form's RadioNodeLists by name */
NV.__vitaFormNamed=function(form,n){
 var has=function(e){return namedBy(e,n);},
  find=function(){return formControls(form,false).filter(has);},
  a=find(),past,e;
 if(!a.length){find=function(){return imagesOf(form,n);};a=find();}
 past=PAST.get(form);
 if(!a.length){
  e=past&&past.get(n);
  if(!e)return undefined;
  /* its name then, while it is still the form's */
  if(e.tagName==='IMG'?!form.contains(e):
     formControls(form,true).indexOf(e)<0){past.delete(n);return undefined;}
  return e;}
 if(a.length>1){
  e=RADIOS.get(form);
  if(!e)RADIOS.set(form,e=new Map());
  if(!e.has(n)){
   if(e.size>31)e.clear();
   e.set(n,radioList(function(){
    var l=formControls(form,false).filter(has);
    return l.length?l:imagesOf(form,n);}));}
  return e.get(n);}
 if(!past)PAST.set(form,past=new Map());
 past.set(n,a[0]);
 return a[0];};
/* an attribute selector's string */
function attrString(n){
 return '"'+n.replace(/["\\\n\r\f]/g,function(c){
  return '\\'+c.charCodeAt(0).toString(16)+' ';})+'"';}
function oneOrAll(a,find){
 if(!a.length)return undefined;
 if(a.length>1)return liveCollection(find,null);
 return a[0].tagName==='IFRAME'?a[0].contentWindow:a[0];}
NV.__vitaDocumentNamed=function(d,n){
 var q=attrString(n),find=function(){
  return listOf(DQS.call(D,'embed[name='+q+'],form[name='+q+'],iframe[name='+q+
   '],img[name='+q+'],object[name='+q+'],object[id='+q+'],img[id='+q+
   '][name]')).filter(function(e){
   return namedBy(e,n)&&(e.tagName!=='IMG'||OWN_GET.call(e,'name')!=='');});};
 return oneOrAll(find(),find);};
NV.__vitaWindowNamed=function(w,n){
 var q=attrString(n),a=DQS.call(D,'iframe[name='+q+'],frame[name='+q+']'),i,find;
 for(i=0;i<a.length;i++)
  if(OWN_GET.call(a[i],'name')===n&&a[i].contentWindow)return a[i].contentWindow;
 find=function(){
  return listOf(DQS.call(D,'[id='+q+'],embed[name='+q+'],form[name='+q+
   '],img[name='+q+'],object[name='+q+']')).filter(function(e){
   return namedBy(e,n);});};
 a=find();
 return a.length>1?liveCollection(find,null):a[0];};
Object.defineProperty(P,'length',{configurable:true,get:function(){
 /* On character data it is the number of characters, which is what code
    walking text reads before it slices. */
 if(this.nodeType===3||this.nodeType===8)return String(this.textContent||'').length;
 var t=this.tagName;
 if(t==='FORM')return ELEMENTS_OF(this).length;
 if(t==='SELECT')return this.options.length;
 return undefined;},set:function(v){
 if(this.tagName==='SELECT')optionsLength(this,v);
 else if(this.tagName!=='FORM')shadowProp(this,'length',v);}});
/* A select's options, and those selected, are each one live collection
   (VitaSurf). options had been the collection getElementsByTagName()
   gives, its prototype changed under it, and could not be written:
   options[i] = new Option(...), options.length = 0, options.add() and
   options.remove(), how forms were built before frameworks, did
   nothing, nor did select[i], select.length = n or select.add() with an
   index. */
var FIRING=new WeakSet();   /* the forms a submit event is being sent to */
var OPTIONS=new WeakMap(),SELECTED=new WeakMap(),OPTIONS_OF=new WeakMap();
function optionList(sel){return listOf(sel.getElementsByTagName('option'));}
Object.defineProperty(P,'options',{configurable:true,get:function(){
 var self=this,t=this.tagName,c;
 if(t!=='SELECT'&&t!=='DATALIST')return undefined;
 c=OPTIONS.get(this);
 if(!c){
  c=t==='SELECT'?NV.__vitaLiveCollection(REAL.HTMLOptionsCollection.prototype,
    function(){return optionList(self);},true,function(o,i,v){optionSet(self,i,v);}):
   liveCollection(function(){return optionList(self);},null,true);
  OPTIONS.set(this,c);
  if(t==='SELECT')OPTIONS_OF.set(c,this);}
 return c;}});
Object.defineProperty(P,'selectedOptions',{configurable:true,get:function(){
 var self=this,c;
 if(this.tagName!=='SELECT')return undefined;
 c=SELECTED.get(this);
 if(!c){
  c=liveCollection(function(){
   return optionList(self).filter(function(o){return NV.__vitaSelected(o);});});
  SELECTED.set(this,c);}
 return c;}});
function optionRemove(sel,i){
 var o=optionList(sel)[i|0];
 if(o)OWN_REMOVE.call(o.parentNode,o);}
function isOption(o){return !!o&&o.nodeType===1&&o.tagName==='OPTION';}
/* what a value given for an index does: null takes the option there out,
   an option replaces it or goes after the last, blank ones filling up to
   the index */
function optionSet(sel,i,v){
 var a=optionList(sel);
 if(v===null||v===undefined){optionRemove(sel,i);return;}
 if(!isOption(v))
  throw new TypeError("Failed to set an indexed property on 'HTMLOptionsCollection': "+
   "parameter 2 is not of type 'HTMLOptionElement'.");
 if(i<a.length){OWN_REPLACE.call(a[i].parentNode,v,a[i]);return;}
 if(i>=100000)return;
 optionsMore(sel,i-a.length,v);}
function optionsMore(sel,n,last){
 var f=D.createDocumentFragment();
 while(n-->0)OWN_APPEND.call(f,OWN_MAKE.call(D,'option'));
 if(last)OWN_APPEND.call(f,last);
 OWN_APPEND.call(sel,f);}
function optionsLength(sel,v){
 var a=optionList(sel),n=v>>>0,i;
 if(n>a.length){if(n<=100000)optionsMore(sel,n-a.length,null);return;}
 for(i=a.length-1;i>=n;i--)OWN_REMOVE.call(a[i].parentNode,a[i]);}
function optionAdd(sel,o,before,where){
 var ref=null;
 if(!isOption(o)&&!(o&&o.nodeType===1&&o.tagName==='OPTGROUP'))
  throw new TypeError("Failed to execute 'add' on '"+where+
   "': The provided value is not of type '(HTMLOptGroupElement or HTMLOptionElement)'.");
 if(before!==null&&before!==undefined){
  if(before.nodeType===1){
   ref=before;
   if(!sel.contains(ref)||ref===sel)
    throw new REAL.DOMException("Failed to execute 'add' on '"+where+
     "': The node before which the new node is to be inserted is not a child of this node.",
     'NotFoundError');
  }else ref=optionList(sel)[before|0]||null;}
 if(ref===o)return;
 if(ref)OWN_INSERT.call(ref.parentNode,o,ref);else OWN_APPEND.call(sel,o);}
P.add=function(o,before){
 if(this.tagName!=='SELECT')throw new TypeError('Illegal invocation');
 optionAdd(this,o,before,'HTMLSelectElement');};
NV.__vitaOptionSet=function(sel,i,v){optionSet(sel,i,v);};
/* A select is itself an indexed collection of its options. */
P.item=function(i){
 if(this.tagName!=='SELECT')return shadowProp(this,'item',undefined);
 var o=this.options;i=Number(i)>>>0;return o&&i<o.length?o[i]:null;};
P.namedItem=function(n){
 if(this.tagName!=='SELECT')return shadowProp(this,'namedItem',undefined);
 var o=this.options,i;n=String(n);
 for(i=0;o&&i<o.length;i++){
  if(o[i].id===n||OWN_GET.call(o[i],'name')===n)return o[i];}
 return null;};
Object.defineProperty(P,'selectedIndex',{configurable:true,get:function(){
 if(this.tagName==='OPTION')return this.parentNode?this.parentNode.selectedIndex:-1;
 if(this.tagName!=='SELECT')return undefined;
 var o=this.options;for(var i=0;i<o.length;i++)if(NV.__vitaSelected(o[i]))return i;
 return -1;},
 set:function(v){
  if(this.tagName!=='SELECT')return shadowProp(this,'selectedIndex',v);
  NV.__vitaSelect(this,v|0);}});
/* A checkbox's or radio button's checkedness and an option's selectedness
   stand apart from their attributes, as the HTML standard has them; libdom
   keeps them, with a radio's group and a select's one option (VitaSurf).
   They had been the attributes, so script checking a radio left its group
   checked, a click changed the markup, and an option set selected by
   script had the page built again. */
[['checked','INPUT','__vitaChecked'],['selected','OPTION','__vitaSelected']]
 .forEach(function(r){
 var state=NV[r[2]];
 Object.defineProperty(P,r[0],{configurable:true,enumerable:true,
  get:function(){return this.tagName===r[1]?state(this):undefined;},
  set:function(v){
   if(this.tagName===r[1])state(this,!!v);else shadowProp(this,r[0],v);}});});
/* an option's label is its text without a label attribute */
(function(){var d=Object.getOwnPropertyDescriptor(P,'label');
 Object.defineProperty(P,'label',{configurable:true,
  get:function(){return (this.tagName==='OPTION'&&d.get.call(this))||
   (this.tagName==='OPTION'?optionText(this):d.get.call(this));},
  set:d.set});})();
Object.defineProperty(P,'index',{configurable:true,get:function(){
 if(this.tagName!=='OPTION')return undefined;
 var p=this.parentNode;while(p&&p.tagName==='OPTGROUP')p=p.parentNode;
 return p&&p.options?listOf(p.options).indexOf(this):0;}});
/* item and namedItem stay off the element prototype on purpose: code
 * tests for them to tell a collection from an element, and an element
 * that answers to both gets iterated as a collection. The collections
 * themselves carry them, above. */
/* select.value is the selected option's value, and option.value falls
 * back to its text; every other tag keeps the value attribute. */
(function(){var d=Object.getOwnPropertyDescriptor(P,'value');
 Object.defineProperty(P,'value',{configurable:true,
  get:function(){var t=this.tagName;
   if(t==='SELECT'){var i=this.selectedIndex,o=this.options;return i>=0&&o[i]?o[i].value:'';}
   if(t==='OPTION'){var v=OWN_GET.call(this,'value');return v===null?optionText(this):v;}
   if(t==='TEXTAREA')return NV.__vitaInputValue(this);
   if(t==='OUTPUT')return this.textContent;
   if(t==='INPUT')return inputValueGet(this);
   return d.get.call(this);},
  set:function(v){var t=this.tagName;
   if(t==='SELECT'){var o=this.options,i,n=-1;v=String(v);
    for(i=0;i<o.length&&n<0;i++)if(o[i].value===v)n=i;
    NV.__vitaSelect(this,n);return;}
   if(t==='TEXTAREA'){NV.__vitaInputValue(this,v===null?'':String(v));return;}
   if(t==='INPUT'){inputValueSet(this,v===null?'':v);return;}
   if(t==='OUTPUT'){
    if(!OUTPUT_DEFAULT.has(this))OUTPUT_DEFAULT.set(this,this.textContent);
    this.textContent=String(v);return;}
   d.set.call(this,v);}});})();
/* requestSubmit fires submit (a SubmitEvent naming its submitter) and
   goes on unless it is cancelled; submit() does neither */
P.requestSubmit=function(submitter){
 if(this.tagName!=='FORM')return;
 if(submitter!==undefined&&submitter!==null){
  if(!isSubmitButton(submitter))throw new TypeError("Failed to execute 'requestSubmit' on 'HTMLFormElement': The specified element is not a submit button.");
  if(submitter.form!==this)throw new DOMException("Failed to execute 'requestSubmit' on 'HTMLFormElement': The specified element is not owned by this form element.",'NotFoundError');}
 else submitter=null;
 formSubmit(this,submitter,false);};
/* The window a form or link target names (VitaSurf): _self, _parent,
   _top, or a frame by name, looked for here, then in the frames around
   this one. A name found nowhere, and _blank, stay here: there is one
   window on the Vita. */
function targetWindow(name){
 var n=String(name||'').trim(),l=n.toLowerCase(),w,seen=0;
 if(!n||l==='_self'||l==='_blank')return W;
 if(l==='_top')return W.top;
 if(l==='_parent')return W.parent;
 function find(win){
  var f,i;
  try{f=win.document.getElementsByTagName('iframe');}catch(e){return null;}
  for(i=0;i<f.length;i++){
   if(OWN_GET.call(f[i],'name')===n&&f[i].contentWindow)return f[i].contentWindow;}
  for(i=0;i<f.length;i++){
   var c=f[i].contentWindow,r=c&&c!==win?find(c):null;
   if(r)return r;}
  return null;}
 for(w=W;w&&seen<16;seen++){
  var r=find(w);if(r)return r;
  if(w===w.parent)break;w=w.parent;}
 return W;}
P.submit=function(){if(this.tagName==='FORM')formSubmit(this,null,true);};
/* A form the user submitted, with a tap on a button or Enter in a field,
   goes the same way (js_submit, js_implicit_submit in qjs.c): an image
   button brings where it was clicked. */
NV.__vitaSubmit=function(form,submitter,x,y){
 if(!form||form.tagName!=='FORM')return false;
 if(submitter&&!isSubmitButton(submitter))submitter=null;
 if(submitter&&submitter.tagName==='INPUT')submitter.__vsImageXY=[x|0,y|0];
 formSubmit(form,submitter,false);
 return true;};
/* implicit submission: the default button is clicked, if it is not
   disabled; with none, the form goes when only one field could take
   Enter */
NV.__vitaImplicitSubmit=function(form){
 if(!form||form.tagName!=='FORM')return false;
 var els=formControls(form,true),def=null,blocking=0,i,e;
 for(i=0;i<els.length;i++){e=els[i];
  if(!def&&isSubmitButton(e))def=e;
  if(e.tagName==='INPUT'&&/^(text|search|url|tel|email|password|date|month|week|time|datetime-local|number)$/.test(inputType(e)))blocking++;}
 if(def){if(!controlDisabled(def))def.click();return true;}
 if(blocking<=1)formSubmit(form,null,false);
 return true;};
/* The HTML standard's form submission (VitaSurf): the method, action,
   enctype and target, the submitter's own formmethod and the rest first;
   a GET puts the entries in the query, a POST to http or https sends
   them as the body its enctype names, and a dialog form closes its
   dialog. */
function formSubmit(form,submitter,fromMethod){
 if(!inDocument(form)||BUILDING.has(form))return;
 if(!(NV.__vitaSandbox&64)){
  console.warn("Blocked form submission to '"+(OWN_GET.call(form,'action')||'')+"' because the form's "+
   "frame is sandboxed and the 'allow-forms' permission is not set.");
  return;}
 if(!fromMethod){
  if(FIRING.has(form))return;
  var go;FIRING.add(form);
  try{go=form.dispatchEvent(uaEvent(new REAL.SubmitEvent('submit',
   {bubbles:true,cancelable:true,submitter:submitter})));}
  finally{FIRING.delete(form);}
  if(!go)return;}
 function attr(n,sn){return submitter&&OWN_HAS.call(submitter,sn)?
  OWN_GET.call(submitter,sn):OWN_GET.call(form,n);}
 var method=String(attr('method','formmethod')||'').toLowerCase();
 if(method!=='post'&&method!=='dialog')method='get';
 if(method==='dialog'){
  var dlg=closestTag(form,'DIALOG');
  if(!dlg||typeof dlg.close!=='function')return;
  if(submitter&&!(submitter.tagName==='INPUT'&&
     String(OWN_GET.call(submitter,'type')).toLowerCase()==='image'))
   dlg.close(String(submitter.value));
  else dlg.close();
  return;}
 var enc=formCharset(form),list=formEntryList(form,submitter,enc);
 if(list===null||!inDocument(form))return;
 var action=attr('action','formaction'),u;
 try{u=new URL(action===null||action===''?D.URL:action,D.baseURI);}catch(e){return;}
 var enctype=String(attr('enctype','formenctype')||'').toLowerCase();
 if(enctype!=='multipart/form-data'&&enctype!=='text/plain')
  enctype='application/x-www-form-urlencoded';
 var target=attr('target','formtarget');
 if(target===null||target===''){var bt=D.querySelector('base[target]');
  target=bt?OWN_GET.call(bt,'target'):'';}
 var win=targetWindow(target),scheme=u.protocol,href=u.href,body=null,type=null;
 if(method==='post'&&(scheme==='http:'||scheme==='https:')){
  if(enctype==='multipart/form-data'){var mp=formMultipart(list,enc);body=mp.body;type=mp.type;}
  else if(enctype==='text/plain'){body=encodeText(formTextPlain(list),enc).buffer;type='text/plain';}
  else{body=formUrlencoded(list,true,enc);type='application/x-www-form-urlencoded';}}
 else if(method==='get'&&/^(https?|ftp|data|file):$/.test(scheme)){
  /* the entries replace the action's query, whatever the enctype */
  var pre=href.split('#')[0],q=pre.indexOf('?');
  if(q>=0)pre=pre.slice(0,q);
  href=pre+'?'+formUrlencoded(list,true,enc)+u.hash;}
 if(!NV.__vitaPolicy('form',href,null))return;
 /* Navigating in the middle of a dispatch tears down the page the
    dispatch is walking; let the current task finish first. */
 setTimeout(function(){try{
  if(body!==null){var wn=NV.__vitaNativesOf(win);
   if(wn)wn.__vitaNavigatePost(href,body,type);}
  else win.location.href=href;}catch(e){}},0);}
P.reset=function(){
 if(this.tagName!=='FORM')return;
 if(!this.dispatchEvent(uaEvent(new Event('reset',{bubbles:true,cancelable:true}))))return;
 formControls(this,true).forEach(function(c){
  if(c.tagName==='SELECT'){NV.__vitaSelect(c,null);return;}
  if(c.type==='checkbox'||c.type==='radio'){NV.__vitaChecked(c,null);return;}
  if(c.tagName==='INPUT'){
   if(valueMode(inputType(c))==='value'){RANGE_V.delete(c);NV.__vitaInputValue(c,null);selEnd(c);}
   else if(inputType(c)==='file')setFiles(c,null);
   return;}
  if(c.tagName==='TEXTAREA'){NV.__vitaInputValue(c,null);selEnd(c);}
  else if(c.tagName==='OUTPUT'){
   var dv=c.defaultValue;OUTPUT_DEFAULT.delete(c);c.textContent=dv;}});
 /* and its custom elements that asked to hear of it */
 var l,i,d;
 if(CEforms){
  l=CE_LIST(D.documentElement.contains(this)?D.documentElement:this,false);
  for(i=0;i<l.length;i++)
   if(l[i].__ceOwner===this&&l[i].__ceState===2&&(d=l[i].__ceDef).fr)
    ceQueue(l[i],[d.fr,CE_NONE]);
  if(CEQ.length)ceRun();}};

/* --- image, script and link ---------------------------------------------
 * An image that has not loaded reports complete false and zero natural
 * dimensions, which is what lazy-loading code branches on; one that has
 * laid out reports its box.
 */
/* the picture's own size and whether it is in, from the image itself
   (VitaSurf): they had been the box's laid out size */
Object.defineProperty(P,'complete',{configurable:true,get:function(){
 if(this.tagName!=='IMG')return true;
 var s=NV.__vitaImageState(this);return s?s[2]:true;}});
['naturalWidth','naturalHeight'].forEach(function(k,n){Object.defineProperty(P,k,{configurable:true,
 get:function(){if(this.tagName!=='IMG')return 0;
  var s=NV.__vitaImageState(this);return s?s[n]:0;}});});
/* the image srcset, sizes and a <picture> chose (VitaSurf); a media
   element, or a node of another document, keeps its src */
Object.defineProperty(P,'currentSrc',{configurable:true,get:function(){
 var u=this.tagName==='IMG'?NV.__vitaCurrentSrc(this):null;
 return u!==null?u:(this.src||'');}});
['x','y'].forEach(function(k,n){Object.defineProperty(P,k,{configurable:true,
 get:function(){var b=NV.__vitaBox(this);return b?b[n]:0;}});});
P.decode=function(){
 var i=this;
 function no(){return new DOMException('The source image cannot be decoded.','EncodingError');}
 if(i.tagName!=='IMG')return Promise.reject(new TypeError('Illegal invocation'));
 return new Promise(function(yes,fail){
  function look(){	/* whether it is settled */
   var s=NV.__vitaImageState(i);
   if(s&&!s[2])return false;
   if(s&&s[0]>0)yes();else fail(no());
   return true;}
  function heard(){
   i.removeEventListener('load',heard);i.removeEventListener('error',heard);
   look()||fail(no());}
  if(!NV.__vitaCurrentSrc(i)){fail(no());return;}
  NV.__vitaImageAsk(i);
  if(look())return;
  i.addEventListener('load',heard);i.addEventListener('error',heard);});};
Object.defineProperty(P,'sheet',{configurable:true,get:function(){return null;}});
/* --- frames -------------------------------------------------------------
 * An iframe's window and document (VitaSurf). An iframe NetSurf loads is
 * a window of its own whose scripts run in this page's runtime, so its
 * global is the real window: a same-origin frame's contentWindow is that
 * global and its contentDocument that document, and the frame sees this
 * page as its parent and its iframe as frameElement. A cross-origin frame
 * is seen through a window that has only what a browser allows across
 * origins -- postMessage, location to navigate, closed, focus -- and
 * refuses the rest. postMessage between windows carries a copy of the
 * data with the sender's origin and window.
 *
 * An iframe NetSurf has no window for -- one with no src, or hidden --
 * falls back to a stand-in: this window seen through the frame, with a
 * blank document of its own when same origin. A page that makes a blank
 * iframe to write into, or to take a clean copy of the built-ins from --
 * claude.ai's bundle among them -- had thrown on the first property it
 * read when both were null.
 */
(function(){
 var NF=NV.__vitaFrameGlobal,NP=NV.__vitaParentGlobal,NT=NV.__vitaTopGlobal,
  NE=NV.__vitaFrameElement,NX=NV.__vitaEntryGlobal,NS=NV.__vitaFrameStart,
  NO=NV.__vitaFrameOf,NG=NV.__vitaFrameGone;
 ['__vitaFrameGlobal','__vitaParentGlobal','__vitaTopGlobal','__vitaFrameGone',
  '__vitaFrameElement','__vitaEntryGlobal','__vitaFrameStart',
  '__vitaFrameOf'].forEach(
  function(k){delete NV[k];});
 function call(f,a){try{return f?f(a):null;}catch(e){return null;}}
 /* an iframe's page, its window made now if layout has not made it: a
    blank or srcdoc-less frame has its document at once, as in a browser,
    and anything else starts loading sooner */
 function frameGlobal(el){
  var g=call(NF,el);
  if(!g&&el.tagName==='IFRAME')g=call(NS,el);
  if(g&&NV.__vitaSyncFrames)NV.__vitaSyncFrames();
  return g;}
 /* a new src or srcdoc navigates the frame at once, as in a browser */
 Object.defineProperty(P,'srcdoc',{configurable:true,
  get:function(){
   if(this.tagName!=='IFRAME')return undefined;
   var v=OWN_GET.call(this,'srcdoc');return v===null?'':v;},
  set:function(v){
   if(this.tagName!=='IFRAME'){Object.defineProperty(this,'srcdoc',
    {value:v,writable:true,configurable:true,enumerable:true});return;}
   OWN_SET.call(this,'srcdoc',String(v));}});
 ['setAttribute','removeAttribute'].forEach(function(m){
  var orig=P[m];
  /* the name first, which is a string compare, and the element's tag,
     a read of the node, only for src or srcdoc */
  P[m]=function(n,v){
   var r=orig.call(this,n,v),l=typeof n==='string'?n.length:-1,k;
   if((l===3||l===6||l<0)&&((k=String(n).toLowerCase())==='src'||
      k==='srcdoc')&&this.tagName==='IFRAME'&&this.isConnected)call(NS,this);
   return r;};});
 /* origins, as keys to compare: a file page's is the scheme, as the
    frames of a local page are one site; about:blank and about:srcdoc
    have their maker's. Any other about: page is one of NetSurf's own,
    such as the error page a failed load leaves in a frame, and is
    opaque: a browser's error page is no site's either. */
 function hrefOf(g){try{return String(g.location.href);}catch(e){return '';}}
 function inherits(h){return /^about:(blank|srcdoc)([?#]|$)/i.test(h);}
 /* An address's origin and key, kept by its text (VitaSurf): every
    contentWindow read parsed the frame's and this page's address two
    or three times over, and an ad library polling its slots on
    yahoo.com spent a fifth of its script there in build 835's log. */
 var ORIGINS=new Map();
 function originOfHref(h,base){
  var k=base===undefined?h:h+'\n'+base,o=ORIGINS.get(k);
  if(o===undefined){
   try{var u=base===undefined?new URL(h):new URL(h,base);
    o=[u.origin,u.protocol];}catch(e){o=null;}
   if(ORIGINS.size>=128)ORIGINS.clear();
   ORIGINS.set(k,o);}
  return o;}
 function keyOfHref(h){
  if(/^about:/i.test(h))return 'opaque '+h;
  var o=originOfHref(h);
  return !o?'null':o[1]==='file:'?'file:':o[0];}
 /* a blank or srcdoc page's origin is its parent's, which may be one
    too: the parent's own realm answers for it, up the frames, where a
    srcdoc frame in a srcdoc frame had been given none (VitaSurf) */
 function natOf(g){try{return NV.__vitaNativesOf(g);}catch(e){return null;}}
 function myKey(){
  var h,p,pn;
  /* a sandbox's page has an origin of its own (thread_sandbox) */
  if(NV.__vitaOpaque)return 'sandbox '+NV.__vitaOpaque;
  h=hrefOf(W);
  if(inherits(h)&&(p=call(NP)||openerGlobal())){
   pn=p!==W?natOf(p):null;
   if(pn&&typeof pn.__vitaOriginKey==='function')return pn.__vitaOriginKey();
   var ph=hrefOf(p);return inherits(ph)?'null':keyOfHref(ph);}
  return keyOfHref(h);}
 function keyOf(g){
  if(g===W)return myKey();
  var h,gn=natOf(g);
  if(gn&&gn.__vitaOpaque)return 'sandbox '+gn.__vitaOpaque;
  h=hrefOf(g);
  if(!inherits(h))return keyOfHref(h);
  return gn&&typeof gn.__vitaOriginKey==='function'?gn.__vitaOriginKey():myKey();}
 /* what event.origin says for a window */
 function originOf(g){
  var h,p,n=g===W?NV:natOf(g);
  if(n&&n.__vitaOpaque)return 'null';
  h=hrefOf(g);
  if(/^about:/i.test(h)&&!inherits(h))return 'null';
  if(inherits(h)){
   if(g!==W){
    return n&&typeof n.__vitaOriginOf==='function'?n.__vitaOriginOf():originOf(W);}
   p=call(NP)||openerGlobal();
   if(!p||p===W)return 'null';
   n=natOf(p);
   return n&&typeof n.__vitaOriginOf==='function'?n.__vitaOriginOf():originOf(p);}
  try{return new URL(h).origin;}catch(e){return 'null';}}
 NV.__vitaOriginKey=myKey;
 NV.__vitaOriginOf=function(){return originOf(W);};
 var CROSS=new WeakMap();
 /* a raw global as this page may see it */
 /* A frame of another origin is seen through one window for as long as
    the frame lives, whatever page it shows, as a browser's WindowProxy
    is (VitaSurf): keyed by its iframe element and reaching the page it
    shows now. It was one per page, so the window a page took from the
    frame when it was made, still blank, was not the source of the
    messages its page later sent, and a page that matches the two --
    the claude.ai challenge's widget does -- never heard its frame. */
 var CROSS_EL=new WeakMap();
 function frameView(el){
  var r=CROSS_EL.get(el);
  if(!r){r=crossWindow(function(){return call(NF,el);},el);CROSS_EL.set(el,r);}
  return r;}
 function view(g){
  if(!g||g===W)return g?W:null;
  var gn=natOf(g),id=gn&&gn.__vitaWinId&&!gn.__vitaInFrame()?gn.__vitaWinId():0;
  if(id&&id!==NV.__vitaWinId())return winView(id);
  if(keyOf(g)===myKey())return g;
  return crossView(g);}
 /* What frames of one origin inside one another see of a window of another
    is one object (VitaSurf), the outermost of them's, which the others'
    pages do not outlast. Each had its own, so in a blank frame of an
    advertisement's frame the walk up from it, while(w!==top)w=w.parent,
    met its parent's window for the top and never its own: healthline.com
    lost ten seconds to each of two scripts that begin with one. */
 function crossView(g){
  var el=call(NO,g),p,pn,r;
  if(el)return frameView(el);
  p=call(NP);
  pn=p&&p!==W&&p!==g&&keyOf(p)===myKey()?natOf(p):null;
  if(pn&&typeof pn.__vitaCrossView==='function')return pn.__vitaCrossView(g);
  r=CROSS.get(g);
  if(!r){r=crossWindow(function(){return g;},null);CROSS.set(g,r);}
  return r;}
 NV.__vitaCrossView=crossView;
 NV.__vitaParentWindow=function(){return call(NP);};
 function frameGone(){return NV.__vitaGone===true||call(NG)===true;}
 NV.__vitaIsGone=frameGone;
 /* whether this page is a frame's */
 NV.__vitaInFrame=function(){return !!call(NP);};
 NV.__vitaParentNatives=function(){var p=call(NP);return p?natOf(p):null;};
 function openerGlobal(){
  var id=call(NP)?0:NV.__vitaWinOpener(NV.__vitaWinId());
  return id&&NV.__vitaWinGlobal(id)||null;}
 /*
  * Another top window (VitaSurf): one this page's script opened, the one
  * that opened this, or any other of theirs. It is seen through one object
  * for as long as it lives, whatever page it shows, as a browser's
  * WindowProxy is: all of a page of this origin, and of another's what the
  * standard lets through. Until its first page comes it is a blank one of
  * this origin, which a page may write its document into.
  */
 var WINS=new Map();
 function winView(id){
  if(!id)return null;
  var r=WINS.get(id);
  if(!r)WINS.set(id,r=makeWin(id));
  return r;}
 /* window's own functions that mind what they are called on */
 var OWN=' addEventListener removeEventListener dispatchEvent getComputedStyle setTimeout '+
  'clearTimeout setInterval clearInterval requestAnimationFrame cancelAnimationFrame alert '+
  'confirm prompt fetch open scroll scrollTo scrollBy matchMedia getSelection stop print '+
  'queueMicrotask structuredClone atob btoa createImageBitmap ';
 function makeWin(id){
  var self,blank=null,later={};
  function cur(){return NV.__vitaWinGlobal(id)||null;}
  function gone(){return NV.__vitaWinGlobal(id)===undefined;}
  function mine(k){
   var g=cur();
   if(!g)return null;
   if(keyOf(g)!==myKey())deny(k);
   return g;}
  function nav(v){
   var u;
   v=String(v);
   if(/^\s*javascript:/i.test(v)){var g=mine('location');if(g)g.location.href=v;return;}
   try{u=new URL(docQuery(v),D.baseURI).href;}
   catch(e){throw new DOMException("Failed to set the 'href' property on 'Location': '"+v+"' is not a valid URL.",'SyntaxError');}
   NV.__vitaWinGo(id,u);}
  /* the document of a window with no page: what is written is its page's */
  function blankDoc(){
   if(blank)return blank;
   var d=D.implementation.createHTMLDocument(''),text=null,due=false;
   function put(s){
    if(text===null)text='';
    text+=s;
    if(!due){due=true;setTimeout(show,0);}}
   function show(){
    due=false;
    if(text===null)return;
    var u=URL.createObjectURL(new Blob([text],{type:'text/html;charset=utf-8'}));
    text=null;blank=null;
    NV.__vitaWinGo(id,u);}
   [['write',function(){put(Array.prototype.join.call(arguments,''));}],
    ['writeln',function(){put(Array.prototype.join.call(arguments,'')+'\n');}],
    ['open',function(){text='';return d;}],['close',function(){}]].forEach(function(m){
    Object.defineProperty(d,m[0],{value:m[1],configurable:true,writable:true});});
   Object.defineProperty(d,'defaultView',{configurable:true,get:function(){return self;}});
   blank=d;
   /* a page may build it with nodes instead */
   setTimeout(function(){
    if(blank===d&&text===null&&(kidsOf(d.body).length||d.title))put('<!DOCTYPE html>'+d.documentElement.outerHTML);},0);
   return d;}
  var loc=Object.create(null);
  Object.defineProperty(loc,'href',{enumerable:true,
   get:function(){return cur()?mine('href').location.href:'about:blank';},set:nav});
  loc.replace=loc.assign=nav;
  loc.toString=function(){return loc.href;};
  loc.reload=function(){var g=mine('reload');if(g)g.location.reload();};
  var fns={
   postMessage:function postMessage(m,o,t){
    var g=cur();
    msgSent(m,'another window');
    if(g)return g.postMessage.apply(g,arguments);},
   close:function close(){NV.__vitaWinClose(id);},
   focus:function focus(){if(NV.__vitaUserActive('transient'))NV.__vitaWinFront(id);},
   blur:function blur(){}};
  self=new Proxy(Object.create(null),{
   get:function(t,k){
    var g,v;
    if(Object.prototype.hasOwnProperty.call(fns,k))return fns[k];
    if(k==='closed')return gone();
    if(k==='window'||k==='self'||k==='frames'||k==='top'||k==='parent')return self;
    if(k==='opener')return winView(NV.__vitaWinOpener(id))===self?null:
     NV.__vitaWinOpener(id)===NV.__vitaWinId()?topView():winView(NV.__vitaWinOpener(id));
    if(k==='location'){g=cur();return g&&keyOf(g)===myKey()?g.location:loc;}
    g=cur();
    if(!g){
     if(gone())return k==='length'?0:undefined;
     if(k==='document')return blankDoc();
     if(k===Symbol.toStringTag)return 'Window';
     /* what a blank window has as this one does */
     if(k==='length')return 0;
     if(k==='name')return '';
     if(Object.prototype.hasOwnProperty.call(later,k))return later[k];
     v=W[k];
     return typeof v==='function'&&typeof k==='string'&&OWN.indexOf(' '+k+' ')>=0?function(){}:v;}
    if(keyOf(g)!==myKey()){
     if(k==='length')return g.length;
     if(k==='then'||typeof k==='symbol')return undefined;
     deny(k);}
    v=g[k];
    return typeof v==='function'&&typeof k==='string'&&OWN.indexOf(' '+k+' ')>=0?v.bind(g):v;},
   set:function(t,k,v){
    if(k==='location'){nav(v);return true;}
    var g=mine(k);
    if(g)g[k]=v;else later[k]=v;
    return true;},
   has:function(t,k){
    if(k in fns||k==='closed'||k==='location')return true;
    var g=mine(k);return k in (g||W);},
   ownKeys:function(){var g=mine('keys');return g?Object.keys(g):[];},
   getOwnPropertyDescriptor:function(t,k){
    var g=mine(k),d=g&&Object.getOwnPropertyDescriptor(g,k);
    if(d)d.configurable=true;
    return d||undefined;},
   defineProperty:function(t,k,d){var g=mine(k);if(g)Object.defineProperty(g,k,d);return true;},
   deleteProperty:function(t,k){var g=mine(k);if(g)delete g[k];return true;},
   getPrototypeOf:function(){var g=cur();
    return g&&keyOf(g)===myKey()?Object.getPrototypeOf(g):null;},
   setPrototypeOf:function(){deny('prototype');}});
  return self;}
 function topView(){var t=call(NT);return t?view(t):W;}
 var openerIs;	/* what a page has said its opener is */
 Object.defineProperty(W,'opener',{configurable:true,enumerable:true,
  get:function(){
   if(openerIs!==undefined)return openerIs;
   if(call(NP))return null;
   return winView(NV.__vitaWinOpener(NV.__vitaWinId()));},
  set:function(v){openerIs=v;}});
 W.close=function close(){
  if(call(NP))return;
  if(!NV.__vitaWinClose(NV.__vitaWinId()))
   console.warn('Scripts may close only the windows that were opened by them.');};
 /* The page gets another window, or the one of that name, shown in front;
    without a touch behind it, nothing, as pop-ups are blocked. One that is
    to know nothing of this one (noopener) opens here, as a link to _blank
    does, and so does any there is no room for. */
 W.open=function open(url,target,features){
  var abs='',name=target===undefined||String(target)===''?'_blank':String(target),
   t=name.toLowerCase(),f=String(features===undefined||features===null?'':features),w,id,alone;
  url=url===undefined?'':String(url);
  if(url!==''){
   try{abs=new URL(docQuery(url),D.baseURI).href;}
   catch(e){throw new DOMException("Failed to execute 'open' on 'Window': Unable to open a window with invalid URL '"+url+"'.",'SyntaxError');}}
  alone=/(?:^|[\s,])(?:noopener|noreferrer)(?:\s*=\s*(?:1|yes|true))?(?=[\s,]|$)/i.test(f);
  if(t==='_self'||t==='_parent'||t==='_top'){
   w=targetWindow(t);if(abs)w.location.href=abs;return alone?null:w;}
  if(t!=='_blank'){
   w=name===W.name&&name?W:namedFrame(W.top||W,name,0);
   if(w){if(abs)w.location.href=abs;return alone?null:w;}
   id=NV.__vitaWinFind(name);
   if(id){
    if(abs&&!/^javascript:/i.test(abs))NV.__vitaWinGo(id,abs);
    NV.__vitaWinFront(id);
    return alone?null:id===NV.__vitaWinId()?topView():winView(id);}}
  if(!(NV.__vitaSandbox&4)){
   console.warn("Blocked opening '"+(abs||'about:blank')+"' in a new window because the request was "+
    "made in a sandboxed frame whose 'allow-popups' permission is not set.");
   return null;}
  if(!NV.__vitaUserActive('transient')){
   console.warn('A window was not opened: a page may open one only as it is touched.');
   return null;}
  if(!alone)id=NV.__vitaWinOpen(/^javascript:|^about:blank$/i.test(abs)?'':abs,t==='_blank'?'':name);
  if(!id){if(abs)goTo(abs);return null;}
  return winView(id);};
 function deny(k){
  throw new DOMException('Blocked a frame from accessing a cross-origin frame'+
   (typeof k==='string'?' (property "'+k+'")':'')+'.','SecurityError');}
 /* cur() is the page the window shows now, or null before its frame has
    one; el its iframe, when it is one of this page's frames */
 function crossWindow(cur,el){
  function nav(v){
   var g=cur();
   /* a sandboxed page moves its own frames, and the top window where its
      sandbox says so */
   if(!el&&(NV.__vitaSandbox&0x13)!==0x13&&!(g===call(NT)&&(NV.__vitaSandbox&16||
      NV.__vitaSandbox&32&&NV.__vitaUserActive('transient'))))
    throw new DOMException("Failed to set a named property 'href' on 'Location': The current "+
     "window does not have permission to navigate the target frame to '"+v+"'.",'SecurityError');
   if(g)g.location.href=String(v);
   else if(el)OWN_SET.call(el,'src',String(v));}
  var self,loc;
  /* What another origin may see, as HTML's cross-origin objects have it: a
     list of members, each an accessor or a method, none enumerable, and
     nothing at all of any other name but these, which are undefined. */
  var BARE=['then',Symbol.toStringTag,Symbol.hasInstance,Symbol.isConcatSpreadable];
  function shown(members){
   var own=Object.prototype.hasOwnProperty;
   function desc(k){
    if(own.call(members,k))return members[k];
    if(BARE.indexOf(k)>=0)return {value:undefined,writable:false,enumerable:false,configurable:true};
    deny(k);}
   return new Proxy(Object.create(null),{
    get:function(t,k){
     var d=desc(k);
     if('value' in d)return d.value;
     if(!d.get)deny(k);
     return d.get.call(self);},
    set:function(t,k,v){
     var d=own.call(members,k)?members[k]:null;
     if(!d||!d.set)deny(k);
     d.set.call(self,v);return true;},
    has:function(t,k){return !!desc(k);},
    ownKeys:function(){return Object.keys(members).concat(BARE);},
    getOwnPropertyDescriptor:function(t,k){return desc(k);},
    defineProperty:function(t,k){deny(k);},
    deleteProperty:function(t,k){deny(k);},
    preventExtensions:function(){return false;},
    getPrototypeOf:function(){return null;},
    setPrototypeOf:function(t,p){return p===null;}});}
  function attribute(k,get,set){
   return {get:named('get '+k,get),set:set&&named('set '+k,set),enumerable:false,configurable:true};}
  function method(k,f){return {value:named(k,f),writable:false,enumerable:false,configurable:true};}
  function named(n,f){Object.defineProperty(f,'name',{value:n,configurable:true});return f;}
  loc=shown({
   href:{get:undefined,set:named('set href',{set(v){nav(v);}}.set),enumerable:false,configurable:true},
   replace:method('replace',{replace(v){var g=cur();if(g)g.location.replace(String(v));else nav(v);}}.replace)});
  self=shown({
   window:attribute('window',{get(){return self;}}.get),
   self:attribute('self',{get(){return self;}}.get),
   location:attribute('location',{get(){return loc;}}.get,{set(v){nav(v);}}.set),
   close:method('close',{close(){}}.close),
   closed:attribute('closed',{get(){return false;}}.get),
   focus:method('focus',{focus(){}}.focus),
   blur:method('blur',{blur(){}}.blur),
   frames:attribute('frames',{get(){return self;}}.get),
   length:attribute('length',{get(){return 0;}}.get),
   top:attribute('top',{get(){return view(call(NT)||W);}}.get),
   opener:attribute('opener',{get(){return null;}}.get),
   parent:attribute('parent',{get(){
    /* the window around it, or itself where it is the top one */
    var g=cur(),gn=g&&natOf(g),p;
    if(!gn||typeof gn.__vitaParentWindow!=='function')
     return el?W:view(call(NT)||W);
    p=gn.__vitaParentWindow();
    return p?view(p):self;}}.get),
   postMessage:method('postMessage',{postMessage(m){
    var g=cur();
    msgSent(m,el?'its frame':'another window');
    /* before its page is there the frame's blank start has no one
       listening, and the message goes nowhere */
    if(g)return g.postMessage.apply(g,arguments);}}.postMessage)});
  return self;}
 /* a page's own global of the name, `var parent`, takes its place */
 function ownOf(k,v){Object.defineProperty(W,k,{value:v,writable:true,configurable:true,enumerable:true});}
 Object.defineProperties(W,{
  /* a frame taken out of its document has nothing around it, from that
     moment on */
  closed:{configurable:true,enumerable:true,get:function(){return frameGone();}},
  parent:{configurable:true,enumerable:true,get:function(){
   if(frameGone())return null;
   var p=call(NP);return p?view(p):W;},
   set:function(v){ownOf('parent',v);}},
  top:{configurable:true,enumerable:true,get:function(){
   if(frameGone())return null;
   var t=call(NT);return t?view(t):W;}},
  frameElement:{configurable:true,enumerable:true,get:function(){
   if(frameGone())return null;
   var p=call(NP);
   if(!p||keyOf(p)!==myKey())return null;
   return call(NE);}}});
 /* window[n] is the nth frame's window. A browser's window has as many
    of these as it has frames, and none when it has none; ten were made
    for every page, which Object.keys(window) showed. They follow the
    frames now: when the page loads, before each script runs, when
    window.length is read and when a frame's window is made or asked for;
    a tree that has not changed since is not looked through again. */
 /* the frames change only with the tree's shape (VitaSurf): kept while
    it keeps it, where any attribute write had them looked for again */
 var fgen=-1,frames=null;
 function frameEls(){
  var t=treeGen();
  if(t<0||t!==fgen||!frames){frames=D.querySelectorAll('iframe,frame');fgen=t;}
  return frames;}
 var indexed=0,syncedAt=-2;
 function indexGetter(n){return function(){
  var e=frameEls()[n];return e?e.contentWindow:undefined;};}
 function syncIndexes(){
  var g=treeGen(),count,n;
  if(g>=0&&g===syncedAt)return indexed;
  syncedAt=g;
  count=frameEls().length;
  if(count>100)count=100;
  for(n=indexed;n<count;n++)
   Object.defineProperty(W,n,{configurable:true,get:indexGetter(n)});
  for(n=count;n<indexed;n++)delete W[n];
  indexed=count;
  return count;}
 NV.__vitaSyncFrames=syncIndexes;
 Object.defineProperty(W,'length',{configurable:true,enumerable:true,
  get:function(){return syncIndexes();},set:function(v){ownOf('length',v);}});
 D.addEventListener('DOMContentLoaded',syncIndexes);
 W.addEventListener('load',syncIndexes);
 /*
  * postMessage from whichever window called it: the page whose script
  * the runtime entered is the sender, the data is copied here, into the
  * receiving window's own objects, and the event is queued here.
  */
 W.postMessage=function postMessage(message,options){
  var o=otherCall(this,'postMessage');if(o)return o.apply(this,arguments);
  if(arguments.length<1)
   throw new TypeError("Failed to execute 'postMessage' on 'Window': 1 argument required, but only 0 present.");
  var to=(options!==null&&typeof options==='object')?options.targetOrigin:options,
   src=call(NX)||W,data,ev,ports,copy;
  /* the ports handed over: postMessage(m, origin, [port]) or
     postMessage(m, {targetOrigin, transfer: [port]}) */
  to=to===undefined?'/':String(to);
  /* '/' is the sender's own origin, which a page that is of no site
     shares with its blank frames alone */
  if(to==='/')to=src===W||keyOf(src)===myKey()?'*':'none';
  else if(to!=='*'){
   try{to=new URL(to).origin;}
   catch(e){throw new DOMException("Invalid target origin '"+to+"' in a call to 'postMessage'.",'SyntaxError');}}
  copy=NV.__vitaCloneFor(message,options!==null&&typeof options==='object'?options:arguments[2]);
  data=copy.data;ports=copy.ports;
  if(to!=='*'&&(NV.__vitaOpaque||to!==originOf(W))){
   msgNote(src,message,'dropped: its target origin is not this window\'s');
   return;}
  ev=uaEvent(new REAL.MessageEvent('message',{data:data,origin:src===W?originOf(W):originOf(src),
   source:view(src),ports:ports}));
  NV.__vitaQueueTask(function(){
   var tr=msgTraceStart(src,ev,data,ports);
   msgNote(src,message,'delivered'+(to==='*'?' (to any origin)':''));
   NV.__vitaDispatch(null,ev);
   if(tr)setTimeout(function(){msgTraceEnd(tr);},50);});};
 NV.__vitaOwnCalls.postMessage=W.postMessage;
 /* What a page did with the first few messages another window sent it
    (VitaSurf): which of the event's fields and which of the data's keys
    it read, and what it sent on in the next moment. Names only. The
    claude.ai challenge's widget sends its page "init" and asks for its
    parameters, and the page never answers; this says how far its
    handling got. */
 var TRACE_LEFT=4,SENT=null;
 function msgKind(m){
  try{var w=m&&typeof m==='object'?(typeof m.event==='string'?m.event:
   typeof m.type==='string'?m.type:''):'';
   return /^[\w.:-]{1,24}$/.test(w)?w:'';}catch(e){return '';}}
 function msgTraceStart(src,ev,data,ports){
  var tr,kind=msgKind(data);
  if(TRACE_LEFT<=0||src===W||!kind||ports.length||!data||typeof data!=='object'||
   Array.isArray(data))return null;
  if(kind==='meow'||kind==='food')return null;
  TRACE_LEFT--;
  tr={kind:kind,read:[],sent:[]};
  function note(n){if(tr.read.indexOf(n)<0&&tr.read.length<40)tr.read.push(n);}
  ['source','origin','data','ports','lastEventId'].forEach(function(k){
   var v=ev[k];
   try{Object.defineProperty(ev,k,{configurable:true,enumerable:true,
    get:function(){note('event.'+k);return v;}});}catch(e){}});
  Object.keys(data).forEach(function(k){
   var v=data[k];
   if(!/^[\w$-]{1,32}$/.test(k))return;
   try{Object.defineProperty(data,k,{configurable:true,enumerable:true,
    get:function(){note('data.'+k);return v;},
    set:function(x){v=x;}});}catch(e){}});
  SENT=tr.sent;
  return tr;}
 function msgTraceEnd(tr){
  if(SENT===tr.sent)SENT=null;
  if(typeof MN!=='function')return;
  try{MN('the page\'s handling of "'+tr.kind+'" read '+
   (tr.read.length?tr.read.join(', '):'nothing of it')+'; it sent '+
   (tr.sent.length?tr.sent.join(', '):'nothing')+' in the next 50 ms');}catch(e){}}
 function msgSent(m,where){
  if(!SENT||SENT.length>=8)return;
  var k=msgKind(m);
  SENT.push((k?'"'+k+'"':'a message')+' to '+where);}
 /* the log's line for a message: where from, and its kind when the data
    names one with a short word, as {event: "ready"} does; nothing else
    of the data is written */
 var MN=NV.__vitaMessageNote;
 try{delete NV.__vitaMessageNote;}catch(e){}
 function msgNote(src,m,what){
  var k='',w;
  if(typeof MN!=='function')return;
  try{
   if(m&&typeof m==='object'){
    w=typeof m.event==='string'?m.event:typeof m.type==='string'?m.type:'';
    if(/^[\w.:-]{1,24}$/.test(w))k=' "'+w+'"';}
   else if(typeof m==='string')k=' (a string of '+m.length+')';}
  catch(e){}
  try{MN('a message'+k+' '+(src===W?'from this window':
   keyOf(src)===myKey()?'from a window of this origin':
   'from a window of another origin')+', '+what);}catch(e){}}
 var FRAMES=new WeakMap();
 function sameOrigin(el){
  var src=OWN_GET.call(el,'src'),box=OWN_GET.call(el,'sandbox');
  if(box!==null&&!/(?:^|\s)allow-same-origin(?:\s|$)/i.test(box))return false;
  if(OWN_HAS.call(el,'srcdoc')||src===null)return true;
  src=String(src).trim();
  if(src===''||/^(about:|javascript:)/i.test(src))return true;
  var o=originOfHref(src,D.baseURI);
  return !!o&&!NV.__vitaOpaque&&o[0]===location.origin;}
 function refuse(){
  throw new DOMException('Blocked a frame from accessing a cross-origin '+
   'frame.','SecurityError');}
 function frameWindow(el){
  var f=FRAMES.get(el);
  if(f)return f;
  var doc=null,listeners={},own,proxy;
  function document(){
   if(!sameOrigin(el))refuse();
   if(!doc){doc=D.implementation.createHTMLDocument('');
    try{Object.defineProperty(doc,'defaultView',{configurable:true,
     get:function(){return proxy;}});}catch(e){}}
   return doc;}
  own={
   frameElement:el,opener:null,closed:false,length:0,
   postMessage:function(data){
    var l=(listeners.message||[]).slice(),ev;
    if(!l.length)return;
    ev={type:'message',data:data,origin:location.origin,source:W,
     ports:[],lastEventId:''};
    setTimeout(function(){l.forEach(function(fn){
     try{fn.call(proxy,ev);}catch(e){reportError(e);}});},0);},
   addEventListener:function(t,fn){
    if(typeof fn!=='function')return;
    t=String(t);(listeners[t]=listeners[t]||[]);
    if(listeners[t].indexOf(fn)<0)listeners[t].push(fn);},
   removeEventListener:function(t,fn){
    var a=listeners[String(t)],i=a?a.indexOf(fn):-1;
    if(i>=0)a.splice(i,1);},
   dispatchEvent:function(ev){
    (listeners[ev&&ev.type]||[]).slice().forEach(function(fn){
     fn.call(proxy,ev);});
    return !(ev&&ev.defaultPrevented);}};
  Object.defineProperties(own,{
   document:{configurable:true,get:document},
   window:{configurable:true,get:function(){return proxy;}},
   self:{configurable:true,get:function(){return proxy;}},
   frames:{configurable:true,get:function(){return proxy;}},
   parent:{configurable:true,enumerable:true,get:function(){return W;}},
   top:{configurable:true,enumerable:true,get:function(){return W.top;}},
   name:{configurable:true,get:function(){return OWN_GET.call(el,'name')||'';}},
   location:{configurable:true,get:function(){
    var src=OWN_GET.call(el,'src');
    return {
     get href(){if(!sameOrigin(el))refuse();
      return src?new URL(src,D.baseURI).href:'about:blank';},
     set href(v){OWN_SET.call(el,'src',String(v));},
     assign:function(v){OWN_SET.call(el,'src',String(v));},
     replace:function(v){OWN_SET.call(el,'src',String(v));},
     reload:function(){},
     toString:function(){return this.href;}};}}});
  proxy=new Proxy(own,{
   get:function(t,k){
    if(k in t)return t[k];
    if(k===Symbol.toStringTag)return 'Window';
    return W[k];},
   has:function(t,k){return k in t||k in W;},
   set:function(t,k,v){t[k]=v;return true;}});
  FRAMES.set(el,proxy);
  return proxy;}
 function isFrame(el){return el.tagName==='IFRAME'||el.tagName==='FRAME';}
 Object.defineProperty(P,'contentWindow',{configurable:true,get:function(){
  if(!isFrame(this))return this.tagName==='OBJECT'?null:undefined;
  if(!this.isConnected)return null;
  var g=frameGlobal(this);
  /* another origin's frame is the same window before its page comes as
     after -- while the blank start made for script stands in, which is
     of this origin -- and through every page it goes on to show */
  if(!sameOrigin(this)||(g&&keyOf(g)!==myKey()))return frameView(this);
  /* view(g) would compare the two keys again and give g */
  return g&&g!==W?g:g?view(g):frameWindow(this);}});
 Object.defineProperty(P,'contentDocument',{configurable:true,get:function(){
  if(!isFrame(this))return this.tagName==='OBJECT'?null:undefined;
  if(!this.isConnected)return null;
  var g=frameGlobal(this);
  if(g)return keyOf(g)===myKey()?g.document:null;
  if(!sameOrigin(this))return null;
  return frameWindow(this).document;}});
})();

var SVG_NS='http://www.w3.org/2000/svg';
/* The SVG element an SVG element sits in (VitaSurf): null for the
   outermost one, and not there at all on an HTML element. */
['ownerSVGElement','viewportElement'].forEach(function(k){
 Object.defineProperty(P,k,{configurable:true,get:function(){
  if(this.namespaceURI!==SVG_NS)return undefined;
  for(var n=this.parentNode;n&&n.nodeType===1;n=n.parentNode)
   if(n.namespaceURI===SVG_NS&&n.localName==='svg')return n;
  return null;}});});

/* --- Range --------------------------------------------------------------
 * The DOM standard's (VitaSurf): boundary points that follow the document as
 * it changes, checked as they are set. Each range's points are in RS; those a
 * page can hold are in LIVE too, weakly, and while there are any the bindings
 * tell of each node that goes and comes (__vitaRangeGone, __vitaRangeCame,
 * __vitaRangeEmptied, __vitaRangeText).
 */
var RS=new WeakMap(),LIVE=[],liveOn=false,liveSweep=64,liveCalls=0,LiveRef=W.WeakRef;
function rangeErr(name,msg){return new DOMException(msg,name);}
function rangeState(r){
 var s=RS.get(r);
 if(!s)throw new TypeError('Illegal invocation');
 return s;}
/* a range a page gives, which may be another frame's */
function rangeGiven(r,fn,on,which){
 if(r instanceof Range)return rangeState(r);
 if(!r||typeof r!=='object'||Object.prototype.toString.call(r)!=='[object Range]'||!isNode(r.startContainer))
  throw new TypeError("Failed to execute '"+fn+"' on '"+on+"': parameter "+which+" is not of type 'Range'.");
 return {sc:r.startContainer,so:r.startOffset,ec:r.endContainer,eo:r.endOffset};}
function liveTidy(){
 LIVE=LIVE.filter(function(w){return w.deref()!==undefined;});
 liveSweep=Math.max(64,LIVE.length*2);
 if(!LIVE.length&&liveOn){liveOn=false;NV.__vitaLiveRanges(false);}}
function liveAdd(s){
 if(LIVE.length>=liveSweep)liveTidy();
 LIVE.push(new LiveRef(s));
 if(!liveOn){liveOn=true;NV.__vitaLiveRanges(true);}}
/* a range of the prelude's own, which follows nothing unless live */
function rangeOf(a,ao,b,bo,live){
 var r=Object.create(Range.prototype),s={sc:a,so:ao,ec:b,eo:bo};
 RS.set(r,s);if(live)liveAdd(s);
 return r;}
function Range(){
 if(!new.target)throw new TypeError("Failed to construct 'Range': Please use the 'new' operator, this DOM object constructor cannot be called as a function.");
 var s={sc:D,so:0,ec:D,eo:0};
 RS.set(this,s);liveAdd(s);}
/* a node's length: its data's for text, a comment or a processing
   instruction, else its children's count */
function isTextNode(n){return n.nodeType===3||n.nodeType===4;}
function isCharData(n){var t=n.nodeType;return t===3||t===4||t===7||t===8;}
function nodeLen(n){return isCharData(n)?String(n.data||'').length:n.nodeType===10?0:kidsOf(n).length;}
function indexOfNode(n){var i=0;while((n=n.previousSibling))i++;return i;}
function rootOf(n){return n.getRootNode();}
function inclAncestor(a,b){return a===b||isAncestor(a,b);}
/* the child of p that holds n */
function childHolding(p,n){while(n.parentNode!==p)n=n.parentNode;return n;}
/* -1, 0 or 1 for (a,ao) against (b,bo) in tree order; both are in one tree */
function cmpPoint(a,ao,b,bo){
 if(a===b)return ao<bo?-1:ao>bo?1:0;
 if(isAncestor(a,b))return indexOfNode(childHolding(a,b))<ao?1:-1;
 if(isAncestor(b,a))return indexOfNode(childHolding(b,a))<bo?-1:1;
 var p=a.compareDocumentPosition(b);
 return p&1?1:p&4?-1:1;}
/* a point a page gives: a node that may hold one and an offset in it */
function rangePoint(n,o,fn){
 if(!isNode(n))throw new TypeError("Failed to execute '"+fn+"' on 'Range': parameter 1 is not of type 'Node'.");
 if(n.nodeType===10)throw rangeErr('InvalidNodeTypeError',"Failed to execute '"+fn+"' on 'Range': The node provided is of type '"+n.nodeName+"'.");
 o=toULong(o);
 if(o>nodeLen(n))throw rangeErr('IndexSizeError',"Failed to execute '"+fn+"' on 'Range': The offset "+o+" is larger than the node's length ("+nodeLen(n)+").");
 return o;}
function rangeParent(n,fn){
 if(!isNode(n))throw new TypeError("Failed to execute '"+fn+"' on 'Range': parameter 1 is not of type 'Node'.");
 var p=n.parentNode;
 if(!p)throw rangeErr('InvalidNodeTypeError',"Failed to execute '"+fn+"' on 'Range': the given Node has no parent.");
 return p;}
function rangeBound(s,start,n,o){
 var other=rootOf(n)!==rootOf(s.sc);
 if(start){
  if(other||cmpPoint(n,o,s.ec,s.eo)>0){s.ec=n;s.eo=o;}
  s.sc=n;s.so=o;}
 else{
  if(other||cmpPoint(n,o,s.sc,s.so)<0){s.sc=n;s.so=o;}
  s.ec=n;s.eo=o;}
 rangeTold(s);}
function RP(name,fn){Range.prototype[name]=/Contents$|^insertNode$/.test(name)&&name!=='selectNodeContents'?held(fn):fn;}
/* AbstractRange has the points, for Range and StaticRange */
function AbstractRange(){throw new TypeError('Illegal constructor');}
[['startContainer','sc'],['startOffset','so'],['endContainer','ec'],['endOffset','eo']].forEach(function(k){
 Object.defineProperty(AbstractRange.prototype,k[0],{configurable:true,enumerable:true,get:function(){return rangeState(this)[k[1]];}});});
Object.defineProperty(AbstractRange.prototype,'collapsed',{configurable:true,enumerable:true,get:function(){
 var s=rangeState(this);return s.sc===s.ec&&s.so===s.eo;}});
Object.setPrototypeOf(Range.prototype,AbstractRange.prototype);
Object.setPrototypeOf(Range,AbstractRange);
function StaticRange(init){
 if(!new.target)throw new TypeError("Failed to construct 'StaticRange': Please use the 'new' operator, this DOM object constructor cannot be called as a function.");
 needArgs(arguments.length,1,'StaticRange');
 var i=init===null||init===undefined?{}:init,s={},self=this;
 [['endContainer','ec'],['endOffset','eo'],['startContainer','sc'],['startOffset','so']].forEach(function(k){
  var v=i[k[0]];
  if(v===undefined)throw new TypeError("Failed to construct 'StaticRange': Failed to read the '"+k[0]+"' property from 'StaticRangeInit': Required member is undefined.");
  if(/C/.test(k[0])){
   if(!isNode(v))throw new TypeError("Failed to construct 'StaticRange': Failed to read the '"+k[0]+"' property from 'StaticRangeInit': Failed to convert value to 'Node'.");}
  else v=toULong(v);
  s[k[1]]=v;});
 [s.sc,s.ec].forEach(function(n){if(n.nodeType===10||n.nodeType===2)
  throw rangeErr('InvalidNodeTypeError',"Failed to construct 'StaticRange': Neither startContainer nor endContainer can be a DocumentType or Attribute node.");});
 RS.set(self,s);}
Object.setPrototypeOf(StaticRange.prototype,AbstractRange.prototype);
Object.setPrototypeOf(StaticRange,AbstractRange);
W.Range=Range;W.AbstractRange=AbstractRange;W.StaticRange=StaticRange;
P.createEvent=function(t){return D.createEvent(t);};
D.createRange=P.createRange=function(){var d=this&&this.nodeType===9?this:D;return rangeOf(d,0,d,0,true);};
/* any document's, not the page's alone */
P.createTreeWalker=D.createTreeWalker;P.createNodeIterator=D.createNodeIterator;
Object.defineProperty(Range.prototype,'commonAncestorContainer',{configurable:true,get:function(){
 var s=rangeState(this),n=s.sc;
 while(!inclAncestor(n,s.ec))n=n.parentNode;
 return n;}});
RP('setStart',function(n,o){needArgs(arguments.length,2,'setStart');var s=rangeState(this);rangeBound(s,true,n,rangePoint(n,o,'setStart'));});
RP('setEnd',function(n,o){needArgs(arguments.length,2,'setEnd');var s=rangeState(this);rangeBound(s,false,n,rangePoint(n,o,'setEnd'));});
RP('setStartBefore',function(n){var s=rangeState(this),p=rangeParent(n,'setStartBefore');rangeBound(s,true,p,indexOfNode(n));});
RP('setStartAfter',function(n){var s=rangeState(this),p=rangeParent(n,'setStartAfter');rangeBound(s,true,p,indexOfNode(n)+1);});
RP('setEndBefore',function(n){var s=rangeState(this),p=rangeParent(n,'setEndBefore');rangeBound(s,false,p,indexOfNode(n));});
RP('setEndAfter',function(n){var s=rangeState(this),p=rangeParent(n,'setEndAfter');rangeBound(s,false,p,indexOfNode(n)+1);});
RP('selectNode',function(n){
 var s=rangeState(this),p=rangeParent(n,'selectNode'),i=indexOfNode(n);
 s.sc=s.ec=p;s.so=i;s.eo=i+1;rangeTold(s);});
RP('selectNodeContents',function(n){
 var s=rangeState(this);rangePoint(n,0,'selectNodeContents');
 s.sc=s.ec=n;s.so=0;s.eo=nodeLen(n);rangeTold(s);});
RP('collapse',function(toStart){
 var s=rangeState(this);
 if(toStart){s.ec=s.sc;s.eo=s.so;}else{s.sc=s.ec;s.so=s.eo;}
 rangeTold(s);});
RP('cloneRange',function(){var s=rangeState(this);return rangeOf(s.sc,s.so,s.ec,s.eo,true);});
RP('detach',function(){});
RP('compareBoundaryPoints',function(how,other){
 needArgs(arguments.length,2,'compareBoundaryPoints');
 var s=rangeState(this),q,a,ao,b,bo;
 how=toULong(how)%65536;
 q=rangeGiven(other,'compareBoundaryPoints','Range',2);
 if(how>3)throw rangeErr('NotSupportedError',"Failed to execute 'compareBoundaryPoints' on 'Range': The comparison method provided must be one of 'START_TO_START', 'START_TO_END', 'END_TO_END', or 'END_TO_START'.");
 if(rootOf(s.sc)!==rootOf(q.sc))throw rangeErr('WrongDocumentError',"Failed to execute 'compareBoundaryPoints' on 'Range': The source range is in a different document than this range.");
 if(how===0||how===3){a=s.sc;ao=s.so;}else{a=s.ec;ao=s.eo;}
 if(how===0||how===1){b=q.sc;bo=q.so;}else{b=q.ec;bo=q.eo;}
 return cmpPoint(a,ao,b,bo);});
RP('comparePoint',function(n,o){
 needArgs(arguments.length,2,'comparePoint');
 var s=rangeState(this);
 if(!isNode(n))rangePoint(n,o,'comparePoint');
 if(rootOf(n)!==rootOf(s.sc))throw rangeErr('WrongDocumentError',"Failed to execute 'comparePoint' on 'Range': The node provided and the Range are not in the same tree.");
 o=rangePoint(n,o,'comparePoint');
 return cmpPoint(n,o,s.sc,s.so)<0?-1:cmpPoint(n,o,s.ec,s.eo)>0?1:0;});
RP('isPointInRange',function(n,o){
 needArgs(arguments.length,2,'isPointInRange');
 var s=rangeState(this);
 if(!isNode(n))rangePoint(n,o,'isPointInRange');
 if(rootOf(n)!==rootOf(s.sc))return false;
 o=rangePoint(n,o,'isPointInRange');
 return cmpPoint(n,o,s.sc,s.so)>=0&&cmpPoint(n,o,s.ec,s.eo)<=0;});
RP('intersectsNode',function(n){
 needArgs(arguments.length,1,'intersectsNode');
 var s=rangeState(this),p,i;
 if(!isNode(n))rangePoint(n,0,'intersectsNode');
 if(rootOf(n)!==rootOf(s.sc))return false;
 p=n.parentNode;
 if(!p)return true;
 i=indexOfNode(n);
 return cmpPoint(p,i,s.ec,s.eo)<0&&cmpPoint(p,i+1,s.sc,s.so)>0;});
Range.prototype.createContextualFragment=held(function(html){
 /* the DOM Parsing standard's: in the context of the range's start, an
    <html> read as a body */
 needArgs(arguments.length,1,'createContextualFragment');
 var c=this.startContainer;
 if(c&&c.nodeType!==1)c=c.parentNode;
 var f=parseInContext(c&&c.nodeType===1?c:null,html),all,i,j,o,n,a;
 /* its scripts run once it is inserted, where innerHTML's never do */
 all=f.querySelectorAll('script');
 for(i=0;i<all.length;i++){
  o=all[i];
  n=o.ownerDocument.createElementNS(o.namespaceURI,o.nodeName.toLowerCase());
  a=o.attributes;
  for(j=0;j<a.length;j++)OWN_SET.call(n,a[j].name,a[j].value);
  n.textContent=o.textContent;
  OWN_REPLACE.call(o.parentNode,n,o);}
 return f;});
/* CSSOM View's: the rectangles of each element that is all in it, of whose
   parent that is not so, and of each piece of text in it; the caret's for a
   collapsed one in a text. It had given its element's (VitaSurf) */
function rangeRects(r,shown){
 /* shown: those of what is drawn in it alone, not of its elements */
 var out=[],s=r.startContainer,e=r.endContainer,root=r.commonAncestorContainer;
 function text(n,a,b){pageRects(NV.__vitaTextRects(n,a,b)).forEach(function(q){out.push(q);});}
 if(s===e&&s.nodeType===3){text(s,r.startOffset,r.endOffset);return out;}
 if(r.collapsed)return out;
 (function walk(n,whole){
  var c,i,l,all;
  if(n.nodeType===3){
   i=n===s?r.startOffset:0;l=n===e?r.endOffset:n.data.length;
   if(l>i)text(n,i,l);
   return;}
  for(c=n.firstChild,i=0;c;c=c.nextSibling,i++){
   /* whole says so for all of them; else each is looked at */
   if(whole){walk(c,true);continue;}
   if(cmpPoint(n,i+1,s,r.startOffset)<=0)continue;
   if(cmpPoint(n,i,e,r.endOffset)>=0)break;
   all=cmpPoint(n,i,s,r.startOffset)>=0&&cmpPoint(n,i+1,e,r.endOffset)<=0;
   if(all&&c.nodeType===1&&(!shown||/^(IMG|VIDEO|CANVAS|INPUT|BUTTON|SELECT|TEXTAREA)$/.test(c.tagName)))Array.prototype.push.apply(out,arrayFrom(c.getClientRects()));
   walk(c,all);}
 })(root.nodeType===3?root.parentNode:root,false);
 return out;}
Range.prototype.getClientRects=function(){return rangeRects(this);};
Range.prototype.getBoundingClientRect=function(){
 var l=rangeRects(this),i,r,x0,y0,x1,y1,any=false;
 for(i=0;i<l.length;i++){
  r=l[i];
  if(!r.width&&!r.height)continue;
  if(!any){x0=r.left;y0=r.top;x1=r.right;y1=r.bottom;any=true;continue;}
  x0=Math.min(x0,r.left);y0=Math.min(y0,r.top);x1=Math.max(x1,r.right);y1=Math.max(y1,r.bottom);}
 return any?new REAL.DOMRect(x0,y0,x1-x0,y1-y0):l.length?l[0]:new REAL.DOMRect(0,0,0,0);};
/* The DOM standard's extract, clone and delete (VitaSurf): a range that
   starts or ends inside a text node takes that part of it, and an element
   the range only partly holds is cloned with the part inside; they had
   moved whole nodes alone, so a range within one text node did nothing,
   and an editor's selection could not be cut, deleted or wrapped. */
function rangeContains(s,n){
 return cmpPoint(n,0,s.sc,s.so)>0&&cmpPoint(n,nodeLen(n),s.ec,s.eo)<0;}
function rangePartial(s,n){
 return inclAncestor(n,s.sc)!==inclAncestor(n,s.ec);}
/* the point a delete or extract leaves the range at */
function rangeCollapsePoint(s){
 var ref=s.sc;
 if(inclAncestor(ref,s.ec))return [ref,s.so];
 while(ref.parentNode&&!inclAncestor(ref.parentNode,s.ec))ref=ref.parentNode;
 return [ref.parentNode,indexOfNode(ref)+1];}
function rangeCut(s,clone){
 var f=(s.sc.ownerDocument||s.sc).createDocumentFragment(),a=s.sc,ao=s.so,
  e=s.ec,eo=s.eo,c,k,common,first=null,last=null,kids=[],at;
 if(a===e&&ao===eo)return f;
 if(a===e&&isCharData(a)){
  c=a.cloneNode(false);c.data=a.data.substring(ao,eo);OWN_APPEND.call(f,c);
  if(!clone){a.replaceData(ao,eo-ao,'');s.sc=s.ec=a;s.so=s.eo=ao;}
  return f;}
 common=a;while(!inclAncestor(common,e))common=common.parentNode;
 if(!inclAncestor(a,e))for(k=common.firstChild;k;k=k.nextSibling)if(rangePartial(s,k)){first=k;break;}
 if(!inclAncestor(e,a))for(k=common.lastChild;k;k=k.previousSibling)if(rangePartial(s,k)){last=k;break;}
 for(k=common.firstChild;k;k=k.nextSibling)if(rangeContains(s,k)){
  if(k.nodeType===10)throw hierarchy("Failed to execute '"+(clone?'cloneContents':'extractContents')+"' on 'Range': A DocumentType node cannot be inserted here.");
  kids.push(k);}
 at=clone?null:rangeCollapsePoint(s);
 if(first&&isCharData(first)){
  c=a.cloneNode(false);c.data=a.data.substring(ao);OWN_APPEND.call(f,c);
  if(!clone)a.replaceData(ao,a.data.length-ao,'');}
 else if(first){
  c=first.cloneNode(false);OWN_APPEND.call(f,c);
  OWN_APPEND.call(c,rangeCut({sc:a,so:ao,ec:first,eo:nodeLen(first)},clone));}
 kids.forEach(function(n){OWN_APPEND.call(f,clone?n.cloneNode(true):n);});
 if(last&&isCharData(last)){
  c=e.cloneNode(false);c.data=e.data.substring(0,eo);OWN_APPEND.call(f,c);
  if(!clone)e.replaceData(0,eo,'');}
 else if(last){
  c=last.cloneNode(false);OWN_APPEND.call(f,c);
  OWN_APPEND.call(c,rangeCut({sc:last,so:0,ec:e,eo:eo},clone));}
 if(at){s.sc=s.ec=at[0];s.so=s.eo=at[1];}
 return f;}
RP('extractContents',function(){var s=rangeState(this),f=rangeCut(s,false);rangeTold(s);return f;});
RP('cloneContents',function(){return rangeCut(rangeState(this),true);});
RP('deleteContents',function(){
 var s=rangeState(this),a=s.sc,ao=s.so,e=s.ec,eo=s.eo,gone=[],common,at;
 if(a===e&&ao===eo)return;
 if(a===e&&isCharData(a)){a.replaceData(ao,eo-ao,'');s.sc=s.ec=a;s.so=s.eo=ao;rangeTold(s);return;}
 common=a;while(!inclAncestor(common,e))common=common.parentNode;
 (function walk(n){for(var c=n.firstChild;c;c=c.nextSibling){
  if(rangeContains(s,c))gone.push(c);else if(rangePartial(s,c))walk(c);}})(common);
 at=rangeCollapsePoint(s);
 if(isCharData(a))a.replaceData(ao,a.data.length-ao,'');
 gone.forEach(function(n){if(n.parentNode)OWN_REMOVE.call(n.parentNode,n);});
 if(isCharData(e))e.replaceData(0,eo,'');
 s.sc=s.ec=at[0];s.so=s.eo=at[1];rangeTold(s);});
RP('insertNode',function(node){
 needArgs(arguments.length,1,'insertNode');
 needNode(node,'insertNode',1);
 var s=rangeState(this),a=s.sc,ref,parent,off,count;
 if(a.nodeType===7||a.nodeType===8||(isTextNode(a)&&!a.parentNode)||a===node)
  throw hierarchy("Failed to execute 'insertNode' on 'Range': The node to be inserted cannot be inserted here.");
 ref=isTextNode(a)?a:(kidsOf(a)[s.so]||null);
 parent=ref?ref.parentNode:a;
 preInsert(parent,node,ref,'insertNode');
 if(isTextNode(a))ref=a.splitText(s.so);
 if(node===ref)ref=ref.nextSibling;
 if(node.parentNode)OWN_REMOVE.call(node.parentNode,node);
 off=ref?indexOfNode(ref):kidsOf(parent).length;
 count=node.nodeType===11?kidsOf(node).length:1;
 OWN_INSERT.call(parent,node,ref);
 if(s.sc===s.ec&&s.so===s.eo){s.ec=parent;s.eo=off+count;}
 rangeTold(s);});
RP('surroundContents',function(wrap){
 needArgs(arguments.length,1,'surroundContents');
 needNode(wrap,'surroundContents',1);
 var s=rangeState(this),k,common=this.commonAncestorContainer,f;
 for(k=common.firstChild;k;k=k.nextSibling)if(!isTextNode(k)&&rangePartial(s,k))
  throw rangeErr('InvalidStateError',"Failed to execute 'surroundContents' on 'Range': The Range has partially selected a non-Text node.");
 k=wrap.nodeType;
 if(k===9||k===10||k===11)throw rangeErr('InvalidNodeTypeError',"Failed to execute 'surroundContents' on 'Range': The node provided is of type '"+wrap.nodeName+"'.");
 f=this.extractContents();
 while(wrap.firstChild)OWN_REMOVE.call(wrap,wrap.firstChild);
 this.insertNode(wrap);OWN_APPEND.call(wrap,f);this.selectNode(wrap);});
RP('toString',function(){
 var s=rangeState(this),a=s.sc,e=s.ec,out='';
 if(a===e&&isTextNode(a))return a.data.substring(s.so,s.eo);
 if(isTextNode(a))out+=a.data.substring(s.so);
 (function walk(n){for(var c=n.firstChild;c;c=c.nextSibling){
  if(isTextNode(c)){if(rangeContains(s,c))out+=c.data;}else if(c.firstChild)walk(c);}})(this.commonAncestorContainer);
 if(isTextNode(e))out+=e.data.substring(0,s.eo);
 return out;});
['START_TO_START','START_TO_END','END_TO_END','END_TO_START'].forEach(function(k,i){
 var d={value:i,enumerable:true};
 Object.defineProperty(Range,k,d);Object.defineProperty(Range.prototype,k,d);});

/* what the bindings tell while a page holds a range: n is about to leave its
   parent; count nodes from first are in; el is about to lose all it has; and
   a text's part from off, was characters long, is len now */
function liveEach(f){
 var i,s;
 if(++liveCalls%512===0)liveTidy();
 for(i=0;i<LIVE.length;i++){
  s=LIVE[i].deref();
  if(s!==undefined&&f(s))rangeTold(s);}}
NV.__vitaRangeGone=function(n){
 /* its place is counted only for a range that is there */
 var p=null,i=-1;
 function at(){return i<0?i=indexOfNode(n):i;}
 liveEach(function(s){
  var was=false;
  if(p===null)p=n.parentNode;
  if(!p)return false;
  if(s.sc===p){if(s.so>at()){s.so--;was=true;}}
  else if(inclAncestor(n,s.sc)){s.so=at();s.sc=p;was=true;}
  if(s.ec===p){if(s.eo>at()){s.eo--;was=true;}}
  else if(inclAncestor(n,s.ec)){s.eo=at();s.ec=p;was=true;}
  return was;});};
NV.__vitaRangeCame=function(first,count){
 var p=null,i=-1;
 liveEach(function(s){
  if(p===null)p=first.parentNode;
  if(!p||(s.sc!==p&&s.ec!==p))return;
  if(i<0)i=indexOfNode(first);
  if(s.sc===p&&s.so>i)s.so+=count;
  if(s.ec===p&&s.eo>i)s.eo+=count;});};
NV.__vitaRangeEmptied=function(el){
 liveEach(function(s){
  var was=false;
  if(inclAncestor(el,s.sc)){s.sc=el;s.so=0;was=true;}
  if(inclAncestor(el,s.ec)){s.ec=el;s.eo=0;was=true;}
  return was;});};
/* normalize() put what one text has at another's end */
function rangesMerged(n,into,was){
 var p=n.parentNode,i=indexOfNode(n);
 liveEach(function(s){
  if(s.sc===n){s.sc=into;s.so+=was;}else if(s.sc===p&&s.so===i){s.sc=into;s.so=was;}
  if(s.ec===n){s.ec=into;s.eo+=was;}else if(s.ec===p&&s.eo===i){s.ec=into;s.eo=was;}});}
/* the part of a text one of the character data methods is changing; its
   whole, when its data is set */
var textPart=null;
NV.__vitaRangeText=function(n,was,len){
 var o=0,c=was,t=textPart;
 if(t){o=t[0];c=t[1];len=t[2];}
 function to(at){return at<=o?at:at<=o+c?o:at+len-c;}
 liveEach(function(s){
  if(s.sc===n)s.so=to(s.so);
  if(s.ec===n)s.eo=to(s.eo);
  return s.sc===n||s.ec===n;});};

/* --- Selection ----------------------------------------------------------
 * The Selection API's (VitaSurf): one range of the document's, and which end
 * it was made from. What a page selects shows (selMarks), as what a held
 * finger does (__vitaSelect).
 */
var SEL={r:null,back:false,told:false},SEL_IS=new WeakSet();
function Selection(){throw new TypeError('Illegal constructor');}
var theSelection=Object.create(Selection.prototype);
SEL_IS.add(theSelection);
function selOwn(o){if(!SEL_IS.has(o))throw new TypeError('Illegal invocation');}
/* the selection's range, while it is in the document */
function selRange(){
 var r=SEL.r;
 return r&&rootOf(RS.get(r).sc)===D?r:null;}
function selPut(r,back){SEL.r=r;SEL.back=!!(r&&back);selTold();}
/* a range's points moved: the selection's, if it is that one */
function rangeTold(s){if(SEL.r&&RS.get(SEL.r)===s)selTold();}
function selTold(){
 if(SEL.told)return;
 SEL.told=true;
 setTimeout(function(){
  SEL.told=false;
  selMarks();
  D.dispatchEvent(uaEvent(new Event('selectionchange')));},0);}
function selErr(name,fn,msg){return new DOMException("Failed to execute '"+fn+"' on 'Selection': "+msg,name);}
/* a point a page gives it; false where it is not the document's */
function selPoint(n,o,fn){
 if(!isNode(n))throw new TypeError("Failed to execute '"+fn+"' on 'Selection': parameter 1 is not of type 'Node'.");
 if(n.nodeType===10)throw selErr('InvalidNodeTypeError',fn,"the node provided is of type '"+n.nodeName+"'.");
 o=toULong(o);
 if(o>nodeLen(n))throw selErr('IndexSizeError',fn,'The offset '+o+" is larger than the node's length ("+nodeLen(n)+').');
 return o;}
function selEnds(){
 var r=selRange(),s=r&&RS.get(r);
 return !s?null:SEL.back?{a:s.ec,ao:s.eo,f:s.sc,fo:s.so}:{a:s.sc,ao:s.so,f:s.ec,fo:s.eo};}
function selGet(k,get){
 Object.defineProperty(Selection.prototype,k,{configurable:true,enumerable:true,get:function(){selOwn(this);return get();}});}
selGet('anchorNode',function(){var e=selEnds();return e?e.a:null;});
selGet('anchorOffset',function(){var e=selEnds();return e?e.ao:0;});
selGet('focusNode',function(){var e=selEnds();return e?e.f:null;});
selGet('focusOffset',function(){var e=selEnds();return e?e.fo:0;});
selGet('isCollapsed',function(){var r=selRange();return !r||r.collapsed;});
selGet('rangeCount',function(){return selRange()?1:0;});
selGet('type',function(){var r=selRange();return !r?'None':r.collapsed?'Caret':'Range';});
selGet('direction',function(){var r=selRange();return !r||r.collapsed?'none':SEL.back?'backward':'forward';});
function SM(name,fn){Selection.prototype[name]=function(){selOwn(this);return fn.apply(this,arguments);};
 Object.defineProperty(Selection.prototype[name],'name',{configurable:true,value:name});
 Object.defineProperty(Selection.prototype[name],'length',{configurable:true,value:fn.length});}
SM('getRangeAt',function(i){
 needArgs(arguments.length,1,'getRangeAt');
 var r=selRange();
 if(toULong(i)!==0||!r)throw selErr('IndexSizeError','getRangeAt',toULong(i)+' is not a valid index.');
 return r;});
SM('addRange',function(r){
 needArgs(arguments.length,1,'addRange');
 if(rootOf(rangeGiven(r,'addRange','Selection',1).sc)!==D||selRange())return;
 if(!RS.has(r))r=rangeOf(r.startContainer,r.startOffset,r.endContainer,r.endOffset,true);
 selPut(r,false);});
SM('removeRange',function(r){
 needArgs(arguments.length,1,'removeRange');
 rangeGiven(r,'removeRange','Selection',1);
 if(r!==selRange())throw selErr('NotFoundError','removeRange','The given range isn\'t in document.');
 selPut(null);});
SM('removeAllRanges',function(){if(SEL.r)selPut(null);});
SM('empty',function(){if(SEL.r)selPut(null);});
function selCollapse(fn){return function(n,o){
 needArgs(arguments.length,1,fn);
 if(n===null||n===undefined){if(SEL.r)selPut(null);return;}
 o=selPoint(n,o===undefined?0:o,fn);
 if(rootOf(n)!==D)return;
 selPut(rangeOf(n,o,n,o,true));};}
SM('collapse',selCollapse('collapse'));
SM('setPosition',selCollapse('setPosition'));
SM('collapseToStart',function(){
 var r=selRange(),s;
 if(!r)throw selErr('InvalidStateError','collapseToStart','there is no selection.');
 s=RS.get(r);selPut(rangeOf(s.sc,s.so,s.sc,s.so,true));});
SM('collapseToEnd',function(){
 var r=selRange(),s;
 if(!r)throw selErr('InvalidStateError','collapseToEnd','there is no selection.');
 s=RS.get(r);selPut(rangeOf(s.ec,s.eo,s.ec,s.eo,true));});
/* from an anchor to a focus, whichever is first */
function selSpan(a,ao,f,fo){
 var back=cmpPoint(f,fo,a,ao)<0;
 selPut(back?rangeOf(f,fo,a,ao,true):rangeOf(a,ao,f,fo,true),back);}
SM('extend',function(n,o){
 needArgs(arguments.length,1,'extend');
 var e;
 if(!isNode(n))selPoint(n,o,'extend');
 if(rootOf(n)!==D)return;
 e=selEnds();
 if(!e)throw selErr('InvalidStateError','extend',"This Selection object doesn't have any Ranges.");
 o=selPoint(n,o===undefined?0:o,'extend');
 selSpan(e.a,e.ao,n,o);});
SM('setBaseAndExtent',function(a,ao,f,fo){
 needArgs(arguments.length,4,'setBaseAndExtent');
 ao=selPoint(a,ao,'setBaseAndExtent');fo=selPoint(f,fo,'setBaseAndExtent');
 if(rootOf(a)!==D||rootOf(f)!==D)return;
 selSpan(a,ao,f,fo);});
SM('selectAllChildren',function(n){
 needArgs(arguments.length,1,'selectAllChildren');
 selPoint(n,0,'selectAllChildren');
 if(rootOf(n)!==D)return;
 selPut(rangeOf(n,0,n,isCharData(n)?0:nodeLen(n),true));});
SM('containsNode',function(n,partial){
 needArgs(arguments.length,1,'containsNode');
 if(!isNode(n))selPoint(n,0,'containsNode');
 var r=selRange(),s,p,i;
 if(!r||rootOf(n)!==D)return false;
 s=RS.get(r);p=n.parentNode;
 if(!p)return !!partial;
 i=indexOfNode(n);
 if(partial)return cmpPoint(p,i,s.ec,s.eo)<0&&cmpPoint(p,i+1,s.sc,s.so)>0;
 return cmpPoint(p,i,s.sc,s.so)>=0&&cmpPoint(p,i+1,s.ec,s.eo)<=0;});
Object.defineProperty(Selection.prototype.containsNode,'length',{configurable:true,value:1});
SM('deleteFromDocument',function(){var r=selRange();if(r)r.deleteContents();});
SM('getComposedRanges',function(){
 var r=selRange(),s=r&&RS.get(r);
 return s?[new StaticRange({startContainer:s.sc,startOffset:s.so,endContainer:s.ec,endOffset:s.eo})]:[];});
/* a step of the caret or the selection's focus over the text findIndex has */
SM('modify',function(alter,way,by){
 var e=selEnds(),ix,k,at,t,n,p,back,c=null,y,lo=0;
 if(!e)return;
 alter=asciiLower(String(alter));way=asciiLower(String(way));by=asciiLower(String(by));
 if(!/^(move|extend)$/.test(alter)||!/^(forward|backward|left|right)$/.test(way))return;
 back=way==='backward'||way==='left';
 ix=findIndex();t=ix.text;n=t.length;
 if(!ix.nodes.length)return;
 at=findPlace(ix,e.f,e.fo);
 /* in what can be edited, no further than it */
 for(p=e.f.nodeType===1?e.f:e.f.parentElement;p&&p.isContentEditable;p=p.parentElement)c=p;
 if(c){lo=findPlace(ix,c,0);k=c.lastChild;n=k?Math.max(lo,findPlaceAfter(ix,c)):lo;}
 function line(i){c=findRange(ix,Math.min(i,n-1),1).getBoundingClientRect();return c.top;}
 switch(by){
 case 'character':at+=back?-1:1;break;
 case 'word':
  if(back){while(at>0&&!WORD_CHAR.test(t.charAt(at-1)))at--;while(at>0&&WORD_CHAR.test(t.charAt(at-1)))at--;}
  else{while(at<n&&!WORD_CHAR.test(t.charAt(at)))at++;while(at<n&&WORD_CHAR.test(t.charAt(at)))at++;}
  break;
 case 'line':case 'lineboundary':
  y=line(at);
  for(k=0;k<2000&&(back?at>lo:at<n);k++){if(Math.abs(line(back?at-1:at)-y)>2)break;at+=back?-1:1;}
  break;
 case 'sentence':case 'sentenceboundary':
  if(back){at--;while(at>0&&!/[.!?\n]\s*$/.test(t.slice(Math.max(0,at-3),at)))at--;}
  else{while(at<n&&!/[.!?\n]/.test(t.charAt(at)))at++;at++;}
  break;
 case 'paragraph':case 'paragraphboundary':
  if(back){at--;while(at>0&&t.charAt(at-1)!=='\n')at--;}
  else{while(at<n&&t.charAt(at)!=='\n')at++;if(by==='paragraph')at++;}
  break;
 case 'documentboundary':at=back?lo:n;break;
 default:return;}
 at=Math.max(lo,Math.min(at,n));
 /* the end of a line is the end of its text, not the next line's start */
 if(by==='lineboundary'&&!back)while(at>lo&&t.charAt(at-1)==='\n')at--;
 p=at>0&&(at>=n||(by==='lineboundary'&&!back))?findAt(ix,at,true):findAt(ix,at,false);
 if(alter==='move')selPut(rangeOf(p[0],p[1],p[0],p[1],true));
 else selSpan(e.a,e.ao,p[0],p[1]);});
var WORD_CHAR=/[\p{L}\p{N}\p{M}_'\u2019]/u;
/* what it says as it shows */
SM('toString',function(){
 var r=selRange(),s=r&&RS.get(r),a,t;
 if(!r||r.collapsed)return '';
 a=r.commonAncestorContainer;
 if(a.nodeType!==1)a=a.nodeType===9?a.documentElement:a.parentElement;
 t=a?NV.__vitaShownText(a,s.sc,s.so,s.ec,s.eo):null;
 return t===null?String(r):t;});
W.Selection=Selection;
/* --- text selected with a finger (js_pick_text, qjs.c) ------------------ */
/* the letters a word is of: those of one script with no spaces between its
   words go together, and nothing else with them */
function wordKind(c){
 return !c?0:/[\u3041-\u309f]/.test(c)?2:/[\u30a0-\u30ff\u31f0-\u31ff]/.test(c)?3:
  /[\u3400-\u9fff\uf900-\ufaff]/.test(c)?4:WORD_CHAR.test(c)||/[\ud800-\udfff]/.test(c)?1:0;}
/* the word nearest a point of the page, as places in the text of ix: near,
   only one that is under it, or almost */
function wordAt(ix,x,y,near){
 var s=viewport(),c=caretAt(D,x-s[0],y-s[1]),t=ix.text,a,b,k;
 if(!c||near&&!(c[2]<=6&&c[3]<=12))return null;
 a=findPlace(ix,c[0],c[1]);
 k=wordKind(t.charAt(a));
 if(!k&&a>0&&wordKind(t.charAt(a-1)))k=wordKind(t.charAt(--a));
 if(!k&&/^\s?$/.test(t.charAt(a))){if(near)return null;return [a,a];}
 b=a+1;
 if(k){while(a>0&&wordKind(t.charAt(a-1))===k)a--;while(b<t.length&&wordKind(t.charAt(b))===k)b++;}
 return [a,b];}
var pickedWord=null;	/* the word it began on, a live Range */
/* the selection drawn out from there, told of only when it moves */
function pickSpan(a,ao,f,fo){
 var e=selEnds();
 if(!e||e.a!==a||e.ao!==ao||e.f!==f||e.fo!==fo)selSpan(a,ao,f,fo);}
NV.__vitaPick=function(op,x,y){
 var ix,w,a,b,el,p,v,s;
 switch(op){
 case 0:
  s=viewport();el=D.elementFromPoint(x-s[0],y-s[1]);
  if(!el||/^(INPUT|TEXTAREA|SELECT|OPTION|BUTTON|IFRAME|VIDEO|AUDIO|CANVAS|OBJECT|EMBED|IMG)$/.test(el.tagName))return false;
  for(p=el;p&&p.nodeType===1;p=p.parentElement){
   if(p.tagName==='BUTTON')return false;
   v=W.getComputedStyle(p).userSelect;
   if(v==='none')return false;
   if(v&&v!=='auto')break;}
  ix=findIndex();w=wordAt(ix,x,y,true);
  if(!w||!el.dispatchEvent(uaEvent(new Event('selectstart',{bubbles:true,cancelable:true}))))return false;
  a=findAt(ix,w[0],false);b=findAt(ix,w[1],true);
  pickedWord=rangeOf(a[0],a[1],b[0],b[1],true);
  selPut(rangeOf(a[0],a[1],b[0],b[1],true));
  return true;
 case 1:
  if(!pickedWord)return false;
  s=RS.get(pickedWord);ix=findIndex();w=wordAt(ix,x,y,false);
  if(!w)return false;
  if(w[0]<findPlace(ix,s.sc,s.so)){a=findAt(ix,w[0],false);pickSpan(s.ec,s.eo,a[0],a[1]);}
  else if(w[1]>=findPlace(ix,s.ec,s.eo)){b=findAt(ix,w[1],true);pickSpan(s.sc,s.so,b[0],b[1]);}
  return true;
 case 2:
  p=D.body||D.documentElement;
  pickedWord=null;selPut(rangeOf(p,0,p,kidsOf(p).length,true));
  return true;
 case 3:return NV.__vitaCopy();
 case 4:pickedWord=null;selPut(null);return true;}
 return false;};
D.getSelection=W.getSelection=function getSelection(){return theSelection;};
/* a document with no window has none */
P.getSelection=function(){return null;};
/* whether layout has yet to catch up with the document, and its pass
   count */
var LAYOUT_STATE=NV.__vitaLayoutState;
try{delete NV.__vitaLayoutState;}catch(e){}
function layoutState(){try{return LAYOUT_STATE?LAYOUT_STATE():[false,0];}catch(e){return [false,0];}}
/* its colour on the page, which goes where layout puts the text */
var selShown=0,selWatch=0,selLaid='';
function selMarks(){
 var r=selRange(),v,l,out=[],i;
 if(r&&!r.collapsed){
  v=viewport();l=rangeRects(r,true);
  for(i=0;i<l.length&&out.length<8000;i++)
   if(l[i].width>0&&l[i].height>0)out.push(Math.round(l[i].left+v[0]),Math.round(l[i].top+v[1]),Math.round(l[i].right+v[0]),Math.round(l[i].bottom+v[1]));}
 if(!out.length&&!selShown)return;
 selShown=out.length;selLaid=String(layoutState()[1]);
 NV.__vitaMarks(out);
 if(selShown&&!selWatch)selWatch=setInterval(function(){
  var s=layoutState();
  if(!s[0]&&String(s[1])!==selLaid)selMarks();},300);
 else if(!selShown&&selWatch){clearInterval(selWatch);selWatch=0;}}

/* --- document and window gaps ------------------------------------------- */
Object.defineProperty(D,'children',{configurable:true,get:function(){
 var e=D.documentElement;return e?[e]:[];}});
Object.defineProperty(D,'childElementCount',{configurable:true,get:function(){return D.children.length;}});
Object.defineProperty(D,'firstElementChild',{configurable:true,get:function(){return D.documentElement;}});
Object.defineProperty(D,'lastElementChild',{configurable:true,get:function(){return D.documentElement;}});
Object.defineProperty(D,'contentType',{configurable:true,get:function(){return 'text/html';}});
Object.defineProperty(D,'compatMode',{configurable:true,get:function(){return NV.__vitaQuirks()?'BackCompat':'CSS1Compat';}});
Object.defineProperty(D,'doctype',{configurable:true,get:function(){
 return {name:'html',publicId:'',systemId:'',nodeType:10};}});
Object.defineProperty(D,'scrollingElement',{configurable:true,get:function(){
 if(!NV.__vitaQuirks())return D.documentElement;
 return D.body&&scrollsPage(D.body)?D.body:null;}});
Object.defineProperty(D,'lastModified',{configurable:true,get:function(){
 var t=new Date();
 function two(n){return (n<10?'0':'')+n;}
 return two(t.getMonth()+1)+'/'+two(t.getDate())+'/'+t.getFullYear()+' '+two(t.getHours())+':'+two(t.getMinutes())+':'+two(t.getSeconds());}});
/* The document's encoding, as the parser settled it. NV.__vitaEncoding is
   the one NetSurf actually decoded with; a page with no declaration is
   not UTF-8 just because we would like it to be. */
['characterSet','charset','inputEncoding'].forEach(function(k){
 Object.defineProperty(D,k,{configurable:true,get:function(){
  return (typeof NV.__vitaEncoding==='function'&&NV.__vitaEncoding())||'UTF-8';}});});
D.designMode='off';
D.dir='';
var DOC_LISTS={};   /* these collections, each one object (VitaSurf) */
['anchors','applets','embeds','plugins','scripts','forms','images','links'].forEach(function(k){
 if(Object.prototype.hasOwnProperty.call(D,k))return;
 Object.defineProperty(D,k,{configurable:true,get:function(){
  switch(k){
  case 'anchors':case 'links':case 'applets':
   return DOC_LISTS[k]||(DOC_LISTS[k]=liveCollection(function(){
    return k==='applets'?[]:listOf(D.querySelectorAll(
     k==='anchors'?'a[name]':'a[href],area[href]'));}));
  case 'embeds':case 'plugins':return D.getElementsByTagName('embed');
  case 'scripts':return D.getElementsByTagName('script');
  case 'forms':return D.getElementsByTagName('form');
  default:return D.getElementsByTagName('img');}}});});
/* document.all is every element, one object, and [[IsHTMLDDA]]: typeof
   "undefined", false as a condition, == null (VitaSurf), so a page's
   "if (document.all)" does not take its Internet Explorer path. A proxy
   over the '*' collection, which getElementsByTagName('*') gives as an
   ordinary object */
(function(){var all=null;
Object.defineProperty(D,'all',{configurable:true,get:function(){
 if(all===null){
  ALL_OF=liveCollection(function(){return listOf(D.getElementsByTagName('*'));},null,true);
  all=ALL_P=NV.__vitaHTMLDDA(new Proxy(ALL_OF,{get:function(t,k){
   return typeof k==='symbol'||k==='item'||k==='namedItem'||k==='constructor'?
    AC_PROTO[k]:t[k];},getPrototypeOf:function(){return AC_PROTO;}}));}
 return all;}});})();
Object.defineProperty(D,'timeline',{configurable:true,enumerable:true,
 get:function(){return webAnim().timeline;}});
['alinkColor','bgColor','fgColor','linkColor','vlinkColor'].forEach(function(k){D[k]='';});
D.append=P.append;D.prepend=P.prepend;D.replaceChildren=P.replaceChildren;
D.captureEvents=function(){};D.releaseEvents=function(){};D.clear=function(){};
/*
 * Find in page (VitaSurf): the Start menu's, which vita_input.c asks for by
 * __vitaFindText, and window.find(). The page's text is put in one string, white
 * space as it shows and a line between blocks, so that a phrase is found
 * across a link or the end of a line; it is made again when the document has
 * changed. What is hidden is passed over.
 */
var FIND_CHARS=2000000,FIND_SEEN=500,findText=null,findLast=null;
function findIndex(){
 var g=domGen(),s='',parts=[],size=0,nodes=[],starts=[],maps=[],space=true;
 if(findText&&findText.gen===g&&g>=0)return findText;
 function put(t){parts.push(t);size+=t.length;}
 (function walk(n){
  var c,d,t,m,i,k,block;
  for(c=n.firstChild;c&&size<FIND_CHARS;c=c.nextSibling){
   if(c.nodeType===3){
    d=c.data;t='';m=[];
    for(i=0;i<d.length;i++){
     k=d.charCodeAt(i);
     if(k===32||k===9||k===10||k===13||k===12||k===160){if(space)continue;space=true;t+=' ';}
     else{space=false;t+=d.charAt(i);}
     m.push(i);}
    if(t){nodes.push(c);starts.push(size);maps.push(m);put(t);}
    continue;}
   if(c.nodeType!==1)continue;
   d=c.tagName;
   if(/^(SCRIPT|STYLE|NOSCRIPT|TEMPLATE|TEXTAREA|SELECT|TITLE|IFRAME|OBJECT|AUDIO|VIDEO|CANVAS)$/.test(d))continue;
   block=UA_DISPLAY[d]!=='inline';
   if(block&&size){put('\n');space=true;}
   walk(c.shadowRoot||c);
   if(block){put('\n');space=true;}}
 })(D.body||D.documentElement);
 s=parts.join('');
 findText={gen:g,text:s,low:findLow(s),nodes:nodes,starts:starts,maps:maps};
 return findText;}
/* in small letters, each where it was */
function findLow(s){
 var l=s.toLowerCase();
 return l.length===s.length?l:s.replace(/[A-Z]+/g,function(t){return t.toLowerCase();});}
/* the node and offset a place in the string is at */
function findAt(ix,at,end){
 var lo=0,hi=ix.starts.length-1,mid,m;
 if(end)at--;
 while(lo<hi){mid=(lo+hi+1)>>1;if(ix.starts[mid]<=at)lo=mid;else hi=mid-1;}
 m=ix.maps[lo];mid=Math.min(at-ix.starts[lo],m.length-1);
 return [ix.nodes[lo],m[mid]+(end?1:0)];}
function findRange(ix,at,len){
 var a=findAt(ix,at,false),b=findAt(ix,at+len,true);
 return rangeOf(a[0],a[1],b[0],b[1],false);}
/* the end of the last text in an element, in the string */
function findPlaceAfter(ix,el){
 for(var k=ix.nodes.length-1;k>=0;k--)if(isAncestor(el,ix.nodes[k]))return ix.starts[k]+ix.maps[k].length;
 return 0;}
/* where in the string a place in the document is */
function findPlace(ix,n,o){
 var lo=0,hi=ix.nodes.length-1,mid,k=ix.nodes.indexOf(n),m;
 if(k<0){
  /* the first text at or after it */
  while(lo<hi){mid=(lo+hi)>>1;if(cmpPoint(ix.nodes[mid],0,n,o)<0)lo=mid+1;else hi=mid;}
  return cmpPoint(ix.nodes[lo],0,n,o)<0?ix.text.length:ix.starts[lo];}
 m=ix.maps[k];
 for(lo=0;lo<m.length&&m[lo]<o;lo++);
 return ix.starts[k]+lo;}
function findShows(r){
 var b=r.getBoundingClientRect(),e=r.startContainer.parentNode;
 return b.width>0&&b.height>0&&!!e&&computedStyle(e).visibility==='visible';}
/* the matches of text, in order, as places in the string */
function findAll(ix,text,strict){
 var out=[],hay=strict?ix.text:ix.low,at=0,seen=0;
 text=String(text).replace(/[\t\n\f\r \u00a0]+/g,' ');
 if(!strict)text=findLow(text);
 if(!text.trim())return out;
 while((at=hay.indexOf(text,at))>=0&&out.length<10000){
  if(seen++>=FIND_SEEN||findShows(findRange(ix,at,text.length)))out.push(at);
  at+=text.length;}
 out.len=text.length;
 return out;}
/* bring a match into sight and say where it is on the page */
function findShow(r){
 var b=r.getBoundingClientRect(),v=viewport(),how=b.top>=0&&b.bottom<=v[3]?'nearest':'center';
 intoView(r.startContainer.parentNode,how,'nearest',ivPage('instant'),'instant',b);
 b=r.getClientRects()[0]||r.getBoundingClientRect();v=viewport();
 return [Math.round(b.left+v[0]),Math.round(b.top+v[1]),Math.round(b.width),Math.round(b.height)];}
/* way: 0 the first in sight or after it, 1 the next, -1 the one before; gives
   how many there are, which this is, and where; or none */
NV.__vitaFindText=function(text,way){
 var ix=findIndex(),l=findAll(ix,text,false),i,k=-1,r;
 if(!l.length){findLast=null;return [0,0,0,0,0,0];}
 if(way&&findLast&&findLast.text===text){
  /* from where the last one was, whatever has come and gone since */
  for(i=0;i<l.length&&k<0;i++){
   r=findAt(ix,l[i],false);
   if(r[0]===findLast.node&&r[1]===findLast.off)k=i;}
  k=k<0?Math.min(findLast.at,l.length-1):(k+way+l.length)%l.length;}
 else for(i=0;i<l.length&&k<0;i++)
  if(i>=FIND_SEEN||findRange(ix,l[i],l.len).getBoundingClientRect().bottom>0)k=i;
 if(k<0)k=0;
 r=findRange(ix,l[k],l.len);
 findLast={text:text,node:r.startContainer,off:r.startOffset,at:k};
 return [l.length,k+1].concat(findShow(r));};
/* window.find(), which selects what it finds; not a standard, but in every
   browser */
W.find=function find(text,strict,back,wrap){
 var sel=W.getSelection(),ix,l,i,at=-1,p,k=-1,r;
 text=arguments.length?String(text):'';
 if(!text)return false;
 ix=findIndex();l=findAll(ix,text,!!strict);
 if(sel&&sel.rangeCount){
  r=sel.getRangeAt(0);
  for(i=0;i<l.length;i++){
   p=findAt(ix,l[i],false);
   if(back?cmpPoint(p[0],p[1],r.startContainer,r.startOffset)<0:
     cmpPoint(p[0],p[1],r.endContainer,r.endOffset)>=0){k=i;if(!back)break;}}}
 else k=back?l.length-1:l.length?0:-1;
 if(k<0&&wrap&&l.length)k=back?l.length-1:0;
 if(k<0)return false;
 r=findRange(ix,l[k],l.len);findShow(r);
 if(sel){r=RS.get(r);selPut(rangeOf(r.sc,r.so,r.ec,r.eo,true));}
 return true;};

/* the text nearest a point, among those of the element there: [node, offset],
   or an element and 0 where it has none */
function caretAt(d,x,y){
 var s=viewport(),el,best=null,seen=0;
 x=Number(x);y=Number(y);
 el=isFinite(x)&&isFinite(y)?d.elementFromPoint(x,y):null;
 if(!el)return null;
 x=Math.round(x+s[0]);y=Math.round(y+s[1]);
 (function walk(n){
  for(var c=n.firstChild,a;c&&seen<2000;c=c.nextSibling){
   seen++;
   if(c.nodeType===3){
    a=NV.__vitaTextAt(c,x,y);
    if(a&&(!best||a[1]<best[1][1]||a[1]===best[1][1]&&a[2]<best[1][2]))best=[c,a];}
   else if(c.nodeType===1)walk(c);}})(el);
 /* and how far from it, down and across */
 return best?[best[0],best[1][0],best[1][1],best[1][2]]:[el,0,Infinity,Infinity];}
D.caretRangeFromPoint=function(x,y){
 var c=caretAt(this,x,y),r;
 if(!c)return null;
 r=this.createRange();r.setStart(c[0],c[1]);r.collapse(true);
 return r;};
(function(){
 var AT=new WeakMap();
 function CaretPosition(){throw new TypeError('Illegal constructor');}
 function at(o){var c=AT.get(o);if(!c)throw new TypeError('Illegal invocation');return c;}
 Object.defineProperty(CaretPosition.prototype,'offsetNode',{configurable:true,enumerable:true,
  get:function(){return at(this)[0];}});
 Object.defineProperty(CaretPosition.prototype,'offset',{configurable:true,enumerable:true,
  get:function(){return at(this)[1];}});
 CaretPosition.prototype.getClientRect=function getClientRect(){
  var c=at(this),r=D.createRange();
  r.setStart(c[0],c[1]);r.collapse(true);
  return r.getBoundingClientRect();};
 W.CaretPosition=CaretPosition;
 D.caretPositionFromPoint=function(x,y){
  var c=caretAt(this,x,y),p;
  if(!c)return null;
  p=Object.create(REAL.CaretPosition.prototype);AT.set(p,c);
  return p;};
})();
P.getHTML=function(){return this.innerHTML;};
/* setHTML and Document.parseHTML, which take out what could run script, are
   not here: the text went in as it was, where a page that finds neither
   filters it itself */
P.setHTMLUnsafe=function(h){this.innerHTML=String(h);declarativeShadows(this);};
P.moveBefore=function(n,ref){return OWN_INSERT.call(this,n,ref||null);};
/* An attribute node, which getAttributeNode used to fake with an object
 * literal. Sanitizers walk these and read ownerElement off them. */
function Attr(el,name,value){
 this._e=el;this._v=value===undefined?'':String(value);this._g=-1;
 this.name=String(name);this.localName=this.name;
 this.prefix=null;this.namespaceURI=null;this.specified=true;
}
/* Live, like the thing it stands for: reading gives what the element
   says now and writing puts it back, rather than a copy taken once. */
(function(){
 /* _g is the tree generation _v was read at: until something writes
    an attribute, the value the map was filled with is still the one
    the element has, and Alpine reads .value off every attribute of
    every element it starts (VitaSurf). */
 function get(){
  if(!this._e)return this._v;
  var g=domGen();
  if(g>=0&&this._g===g)return this._v;
  var v=this.namespaceURI
   ?this._e.getAttributeNS(this.namespaceURI,this.localName)
   :OWN_GET.call(this._e,this.name);
  if(v===null)return this._v;
  this._v=v;this._g=g;
  return v;}
 function set(v){
  this._v=String(v);this._g=-1;
  if(!this._e)return;
  if(this.namespaceURI)this._e.setAttributeNS(this.namespaceURI,this.name,this._v);
  else OWN_SET.call(this._e,this.name,this._v);}
 ['value','nodeValue','textContent'].forEach(function(k){
  Object.defineProperty(Attr.prototype,k,{configurable:true,enumerable:true,
   get:get,set:set});});})();
Object.defineProperty(Attr.prototype,'ownerElement',{configurable:true,
 get:function(){return this._e||null;}});
Object.defineProperty(Attr.prototype,'ownerDocument',{configurable:true,
 get:function(){return this._e&&this._e.ownerDocument||this._d||D;}});
Attr.prototype.isEqualNode=function(o){
 return !!o&&o.nodeType===2&&o.name===this.name&&o.value===this.value;};
/* the prelude's alone to make */
W.Attr=({Attr:function(){throw new TypeError('Illegal constructor');}}).Attr;
W.Attr.prototype=Attr.prototype;W.Attr.prototype.constructor=W.Attr;
/* One attribute node per element, namespace and local name, kept so
   identity holds: el.attributes[0], el.getAttributeNode(n) and
   getAttributeNodeNS all have to be the same object, and code compares
   them. */
var rawAttrs=null;
function attrMap(el){
 var m=el._attrs;
 if(!m){m=Object.create(null);
  Object.defineProperty(el,'_attrs',{value:m,configurable:true});}
 return m;}
function attrKeyOf(ns,local){return (ns===null||ns===undefined?'':ns)+'|'+local;}
function attrNodeFor(el,raw,g){
 var m=attrMap(el),k=attrKeyOf(raw.namespace,raw.localName||raw.name),a=m[k];
 if(!a||a._e!==el){
  a=new Attr(el,raw.name,raw.value);
  a.namespaceURI=raw.namespace===undefined?null:raw.namespace;
  a.localName=raw.localName||raw.name;
  a.prefix=raw.prefix===undefined?null:raw.prefix;
  m[k]=a;}
 if(g!==undefined&&g>=0){a._v=String(raw.value);a._g=g;}
 return a;}
/* Removing the attribute leaves the node behind with the value it had
   and no owner, which is what the node's own removal means. */
function detachAttr(el,ns,local){
 var m=el._attrs,k=attrKeyOf(ns,local),a=m&&m[k];
 if(a&&a._e===el){a._v=a.value;a._e=null;delete m[k];}}
/* An HTML element's attribute names are lower case however they were
   written, so the node for Foo and for foo is the one node. */
function attrKey(el,n){
 n=String(n);
 return el.namespaceURI!=='http://www.w3.org/1999/xhtml'?n:n.toLowerCase();}
function rawAttrList(el){return rawAttrs?rawAttrs.call(el):[];}
function rawByName(el,n){
 var name=attrKey(el,n),raw=rawAttrList(el),i;
 for(i=0;i<raw.length;i++)if(raw[i].name===name)return raw[i];
 return null;}
function rawByNS(el,ns,local){
 var raw=rawAttrList(el),i,want=(ns===''||ns===undefined)?null:ns;
 local=String(local);
 for(i=0;i<raw.length;i++)
  if((raw[i].namespace||null)===want&&(raw[i].localName||raw[i].name)===local)
   return raw[i];
 return null;}
/* The one name browsers actually refuse: the empty string. Everything
   else the tests list -- ":", "0:a", "invalid^Name", a backslash -- is
   accepted, so a stricter reading of the Name production would be wrong
   here. */
function checkAttrName(n){
 if(n===''||/[\0\t\n\f\r \/>=]/.test(n))throw new DOMException(
  'The string contains invalid characters.','InvalidCharacterError');}
(function(){
 var orig=P.setAttribute;
 /* each argument is made a string once, as WebIDL's DOMString has it,
    and the layers under this one see strings (VitaSurf): a name given
    as an object had its toString called by each of them */
 P.setAttribute=function(n,v){
  needArgs(arguments.length,2,'setAttribute');
  n=domString(n,'setAttribute');v=domString(v,'setAttribute');
  checkAttrName(n);
  return orig.call(this,n,v);};})();
function domString(v,fn){
 if(typeof v==='string')return v;
 if(typeof v==='symbol')throw new TypeError("Failed to execute '"+fn+
  "' on 'Element': Cannot convert a Symbol value to a string");
 return String(v);}
/* The namespace rules a qualified name has to satisfy before it can be
   set. Without them xmlns:x could be put in any namespace at all, and a
   prefix could be used with none. */
var XML_NS='http://www.w3.org/XML/1998/namespace',
    XMLNS_NS='http://www.w3.org/2000/xmlns/';
/* The XML Name production, relaxed the way browsers relax it: below
   U+00C0 only a letter or an underscore may start a name and only a
   letter, digit, hyphen, stop or underscore may continue it; from
   U+00C0 up everything is allowed. That is what makes "1foo", "-foo",
   ".foo" and "fo o" invalid and "\u0BC6foo" valid. A colon is handled
   by the caller, which splits the prefix off first. */
function nameStartOk(c){
 return (c>=0x61&&c<=0x7a)||(c>=0x41&&c<=0x5a)||c===0x5f||c>=0xc0;}
function namePartOk(c){
 return nameStartOk(c)||(c>=0x30&&c<=0x39)||c===0x2d||c===0x2e||c===0xb7;}
function nameOk(n){
 if(n==='')return false;
 if(!nameStartOk(n.charCodeAt(0)))return false;
 for(var i=1;i<n.length;i++)if(!namePartOk(n.charCodeAt(i)))return false;
 return true;}
function nsExtract(ns,qname,what){
 qname=String(qname);
 ns=(ns===''||ns===null||ns===undefined)?null:String(ns);
 if(qname===''||(what==='setAttributeNS'||what==='createAttributeNS')&&
    /[\0\t\n\f\r \/>=]/.test(qname))throw new DOMException(
  'The string contains invalid characters.','InvalidCharacterError');
 var c=qname.indexOf(':'),prefix=null,local=qname;
 if(c>=0){
  prefix=qname.slice(0,c);local=qname.slice(c+1);
  if(prefix===''||local===''||local.indexOf(':')>=0)throw new DOMException(
   'The string contains invalid characters.','InvalidCharacterError');}
 if(prefix!==null&&ns===null)throw new DOMException(
  'A prefix needs a namespace.','NamespaceError');
 if(prefix==='xml'&&ns!==XML_NS)throw new DOMException(
  'The xml prefix belongs to the XML namespace.','NamespaceError');
 if((qname==='xmlns'||prefix==='xmlns')&&ns!==XMLNS_NS)throw new DOMException(
  'xmlns belongs to the XMLNS namespace.','NamespaceError');
 if(ns===XMLNS_NS&&qname!=='xmlns'&&prefix!=='xmlns')throw new DOMException(
  'The XMLNS namespace needs the xmlns prefix.','NamespaceError');
 return {ns:ns,prefix:prefix,localName:local,qname:qname};}
(function(){
 var orig=P.setAttributeNS;
 P.setAttributeNS=function(ns,qname,value){
  needArgs(arguments.length,3,'setAttributeNS');
  nsExtract(ns,qname,'setAttributeNS');
  return orig.call(this,ns,qname,value);};})();
P.getAttributeNode=function(n){
 var raw=rawByName(this,n);
 return raw?attrNodeFor(this,raw):null;};
P.getAttributeNodeNS=function(ns,n){
 var raw=rawByNS(this,ns,n);
 return raw?attrNodeFor(this,raw):null;};
P.setAttributeNode=function(a){
 if(!a||a.nodeType!==2)throw new TypeError('not an attribute');
 if(a._e&&a._e!==this)
  throw new DOMException('attribute is in use on another element',
                         'InUseAttributeError');
 var ns=a.namespaceURI||null,local=a.localName||a.name,
     raw=rawByNS(this,ns,local),
     old=raw?attrNodeFor(this,raw):null,value=a.value;
 if(old&&old!==a)detachAttr(this,ns,local);
 if(ns===null)OWN_SET.call(this,a.name,value);
 else this.setAttributeNS(ns,a.name,value);
 a._e=this;attrMap(this)[attrKeyOf(ns,local)]=a;
 return old||null;};
(function(set){P.setAttributeNodeNS=function(a){return set.call(this,a);};})(P.setAttributeNode);
/* what a page holds of its attributes has one less */
function attrGone(el){var c=el._attrMap;if(c)nnmFresh(c.m);}
P.removeAttributeNode=function(a){
 needArgs(arguments.length,1,'removeAttributeNode');
 if(!a||a.nodeType!==2)throw new TypeError("Failed to execute 'removeAttributeNode' on 'Element': parameter 1 is not of type 'Attr'.");
 if(a._e!==this)
  throw new DOMException("Failed to execute 'removeAttributeNode' on 'Element': The node provided is owned by another element.",
                         'NotFoundError');
 var ns=a.namespaceURI||null,local=a.localName||a.name;
 detachAttr(this,ns,local);
 /* by name it is the lower case one of an HTML element */
 if(ns===null&&a.name===a.name.toLowerCase()){OWN_DROP.call(this,a.name);attrGone(this);}
 else this.removeAttributeNS(ns,local);
 return a;};
(function(){
 var origRm=P.removeAttribute,origRmNS=P.removeAttributeNS;
 P.removeAttribute=function(n){
  needArgs(arguments.length,1,'removeAttribute');
  n=domString(n,'removeAttribute');
  var m=this._attrs,c=this._attrMap,st=c?NV.__vitaAttrStamp.call(this):0,raw,k;
  if(c&&c.s!==st)st=-2;
  /* only where the page has the attribute's node: every attribute had been
     listed, twice, for each that Polymer takes off its templates */
  if(m){
   k=m['|'+n]?n:asciiLower(n);
   if(m['|'+k]&&m['|'+k].name===k)detachAttr(this,null,k);
   else{k=null;if((raw=rawByName(this,n)))detachAttr(this,raw.namespace||null,raw.localName||raw.name);}}
  origRm.call(this,n);
  if(!c)return;
  /* what a page holds of its attributes has one less */
  if(st!==-2&&m&&k){nnmDrop(c.m,k);c.s=NV.__vitaAttrStamp.call(this);}
  else nnmFresh(c.m);};
 P.removeAttributeNS=function(ns,n){
  detachAttr(this,(ns===''||ns===undefined)?null:ns,String(n));
  origRmNS.apply(this,arguments);attrGone(this);};})();
/* --- live collections ---------------------------------------------------
 * getElementsByTagName and friends return a collection that reflects the
 * document as it is now, not as it was when the call was made. Ours were
 * plain arrays taken once, so a page that kept document.forms, or
 * element.children, and looked at it again after changing the tree saw
 * the old answer. The specification is explicit about which are live:
 * getElementsBy*, children, forms, options and the rest are, and
 * querySelectorAll is not.
 *
 * A collection also answers to the id and the name of what it holds, so
 * document.forms.login is the form with that name. Those are properties
 * of the collection, and they come and go with the elements.
 */
function HTMLCollection(){throw new TypeError('Illegal constructor');}
Object.defineProperty(HTMLCollection.prototype,'length',{configurable:true,
 get:NV.__vitaListLength});
HTMLCollection.prototype.item=function(i){
 var a=this.__vitaItems();i=i>>>0;
 return i<a.length?a[i]:null;};
HTMLCollection.prototype.namedItem=function(n){
 var a=this.__vitaItems(),i,name=String(n);
 if(name==='')return null;
 for(i=0;i<a.length;i++)if(a[i].getAttribute&&OWN_GET.call(a[i],'id')===name)
  return a[i];
 for(i=0;i<a.length;i++)
  if(a[i].getAttribute&&OWN_GET.call(a[i],'name')===name&&
     nameIn(this,a[i]))return a[i];
 return null;};
HTMLCollection.prototype[Symbol.iterator]=Array.prototype.values;
/* An HTML element answers to its name attribute in a collection, but in
   document.all only these tags do. */
var ALL_TAGS=' A BUTTON EMBED FORM FRAME FRAMESET IFRAME IMG INPUT MAP META '+
 'OBJECT SELECT TEXTAREA ',ALL_OF=null,ALL_P=null;
function nameIn(c,e){
 return ALL_OF!==null&&(c===ALL_OF||c===ALL_P)?ALL_TAGS.indexOf(' '+e.tagName+' ')>=0:
  e.namespaceURI==='http://www.w3.org/1999/xhtml';}
/* an array index, by its characters (VitaSurf) */
function indexKey(k){
 if(typeof k!=='string')return -1;
 var n=k.length,c,i;
 if(n===0||n>10)return -1;
 c=k.charCodeAt(0);
 if(c===48)return n===1?0:-1;
 if(c<49||c>57)return -1;
 for(i=1;i<n;i++){c=k.charCodeAt(i);if(c<48||c>57)return -1;}
 c=+k;
 return c<=0xfffffffe?c:-1;}
/* The collection is made in C (__vitaLiveCollection in qjs.c), which
   reads an index or a name when it is asked for, which is what makes it
   live: an index from the items the function gives, kept until the C
   side says the tree changed (a loop over a collection reads .length
   and [i] each step, and each read had been a whole-document walk), a
   name the prototype chain does not have from namedItem(). It had been
   a Proxy whose get trap ran here for every read. */
NV.__vitaLiveList=function(f){return liveCollection(function(){return listOf(f());});};
function liveCollection(items,proto,shapeOnly){
 return NV.__vitaLiveCollection(proto||HTMLCollection.prototype,items,!!shapeOnly);}
/* the names a collection's items give it, for a listing of its keys:
   each id, and each HTML element's name, once and in order, leaving out any that is an index */
NV.__vitaCollectionNames=function(a){
 var out=[],seen=Object.create(null),i,n;
 for(i=0;i<a.length;i++){
  if(!a[i].getAttribute)continue;
  n=OWN_GET.call(a[i],'id');
  if(n&&!seen[n]&&indexKey(n)<0){seen[n]=1;out.push(n);}
  n=OWN_GET.call(a[i],'name');
  if(n&&!seen[n]&&indexKey(n)<0&&nameIn(null,a[i])){seen[n]=1;out.push(n);}}
 return out;};
/* A NodeList holds anything, answers to no name, and has the iteration
   helpers a collection does not. */
function NodeList(){throw new TypeError('Illegal constructor');}
/* what Object.prototype.toString calls them (VitaSurf) */
Object.defineProperty(HTMLCollection.prototype,Symbol.toStringTag,
 {configurable:true,value:'HTMLCollection'});
Object.defineProperty(NodeList.prototype,Symbol.toStringTag,
 {configurable:true,value:'NodeList'});
Object.defineProperty(NodeList.prototype,'length',{configurable:true,
 get:NV.__vitaListLength});
NodeList.prototype.item=function(i){
 i=i>>>0;
 return i<this.length?this[i]:null;};
/* these are Array's own, as in a browser */
['forEach','keys','values','entries'].forEach(function(k){
 NodeList.prototype[k]=Array.prototype[k];});
NodeList.prototype[Symbol.iterator]=Array.prototype.values;
/* A form's controls answer to the name of any of them, not only the
   tags a plain collection names. */
function FormControls(){throw new TypeError('Illegal constructor');}
FormControls.prototype=Object.create(HTMLCollection.prototype);
FormControls.prototype.constructor=FormControls;
FormControls.prototype.namedItem=function(n){
 var self=this,name=String(n),a,find=function(){
  return self.__vitaItems().filter(function(e){return namedBy(e,name);});};
 if(name==='')return null;
 a=find();
 return a.length>1?radioList(find):a[0]||null;};
function liveNodeList(items){return liveCollection(items,NodeList.prototype);}
/* A collection the code here wants to walk as an array. */
function listOf(c){
 var a=[],i,n;
 if(!c)return a;
 if(Array.isArray(c))return c.slice();
 n=c.length||0;
 for(i=0;i<n;i++)a.push(c[i]);
 return a;}


/* The other collection names. The real one is defined above; these used
   to be a stub whose length was always zero, and it was clobbering it. */
/* HTMLOptionsCollection is the one that is not just another name for
   HTMLCollection: what it is written to goes to its select. */
W.HTMLOptionsCollection=function HTMLOptionsCollection(){throw new TypeError('Illegal constructor');};
REAL.HTMLOptionsCollection.prototype=Object.create(HTMLCollection.prototype);
REAL.HTMLOptionsCollection.prototype.constructor=REAL.HTMLOptionsCollection;
(function(OP){
 function sel(c){
  var s=OPTIONS_OF.get(c);
  if(!s)throw new TypeError('Illegal invocation');
  return s;}
 Object.defineProperty(OP,'selectedIndex',{configurable:true,enumerable:true,
  get:function(){return sel(this).selectedIndex;},
  set:function(v){sel(this).selectedIndex=v;}});
 Object.defineProperty(OP,'length',{configurable:true,enumerable:true,
  get:function(){return sel(this).options.__vitaItems().length;},
  set:function(v){optionsLength(sel(this),v);}});
 OP.add=function(o,before){optionAdd(sel(this),o,before,'HTMLOptionsCollection');};
 OP.remove=function(i){optionRemove(sel(this),i);};
})(REAL.HTMLOptionsCollection.prototype);
W.HTMLFormControlsCollection=FormControls;
/* document.all's own, over the same collection */
W.HTMLAllCollection=function HTMLAllCollection(){throw new TypeError('Illegal constructor');};
var AC_PROTO=W.HTMLAllCollection.prototype;
(function(p){
 function of(o){if(o!==ALL_P)throw new TypeError('Illegal invocation');return ALL_OF;}
 Object.defineProperty(p,'length',{configurable:true,enumerable:true,get:function(){return of(this).length;}});
 p.item=function item(){var n=arguments[0];return n===undefined?null:/^\d+$/.test(String(n))?of(this)[n]||null:of(this).namedItem(n);};
 p.namedItem=function(n){return of(this).namedItem(n);};
 Object.defineProperty(p,Symbol.iterator,{configurable:true,writable:true,value:Array.prototype.values});
 Object.defineProperty(p,Symbol.toStringTag,{configurable:true,value:'HTMLAllCollection'});})(W.HTMLAllCollection.prototype);

/* kept with the window, through every page it shows (VitaSurf) */
Object.defineProperty(W,'name',{configurable:true,enumerable:true,
 get:function(){return NV.__vitaWinName?NV.__vitaWinName():'';},
 set:function(v){if(NV.__vitaWinName)NV.__vitaWinName(String(v));}});
(function(s){Object.defineProperty(W,'status',{configurable:true,enumerable:true,
 get:function(){return s;},set:function(v){s=String(v);}});})('');
W.external={AddSearchProvider(){},IsSearchProviderInstalled(){}};
/* about:blank and about:srcdoc have the origin of the page that made
   them, which for a frame is its parent */
function inheritsOrigin(){
 return /^about:(blank|srcdoc)([?#]|$)/i.test(String(location.href))&&W.parent!==W;}
/* the parent's, kept: a frame's window outlives its place in the page */
var origin_kept;
Object.defineProperty(W,'origin',{configurable:true,enumerable:true,set:function(v){
 Object.defineProperty(W,'origin',{configurable:true,enumerable:true,writable:true,value:v});},get:function(){
 if(NV.__vitaOpaque)return 'null';
 if(inheritsOrigin()){
  if(origin_kept===undefined)try{origin_kept=W.parent.origin;}catch(e){return 'null';}
  return origin_kept;}
 try{return new URL(location.href).origin;}catch(e){return 'null';}}});
if(inheritsOrigin())try{origin_kept=W.parent.origin;}catch(e){}
/* a potentially trustworthy origin, as Secure Contexts has it: https,
   wss and file, and the loopback addresses and localhost names */
function trustworthy(href){
 var u;
 try{u=new URL(href);if(u.protocol==='blob:')u=new URL(u.origin);}catch(e){return false;}
 var p=u.protocol,h=u.hostname;
 if(p==='https:'||p==='wss:'||p==='file:')return true;
 if(p!=='http:'&&p!=='ws:')return false;
 return h==='localhost'||/\.localhost$/.test(h)||h==='[::1]'||
  /^127\.\d+\.\d+\.\d+$/.test(h);}
Object.defineProperty(W,'isSecureContext',{configurable:true,enumerable:true,get:function(){
 return secureHere();}});
/* a blank or srcdoc frame is as its maker is, whose page a sandbox keeps
   from it */
function secureHere(){
 var p;
 if(!inheritsOrigin())return trustworthy(String(location.href));
 if(secure_kept===undefined){
  p=NV.__vitaParentNatives&&NV.__vitaParentNatives();
  secure_kept=!!(p&&p.__vitaSecure&&p.__vitaSecure());}
 return secure_kept;}
var secure_kept;
NV.__vitaSecure=secureHere;
W.crossOriginIsolated=false;
W.originAgentCluster=false;
W.clientInformation=navigator;
['screenX','screenLeft'].forEach(function(k){W[k]=0;});
['screenY','screenTop'].forEach(function(k){W[k]=0;});
function BarProp(){}
Object.defineProperty(BarProp.prototype,'visible',{configurable:true,enumerable:true,
 get:function(){return true;}});
W.BarProp=BarProp;
['locationbar','menubar','personalbar','scrollbars','statusbar','toolbar'].forEach(function(k){
 W[k]=new BarProp();});
Object.defineProperty(W,'visualViewport',{configurable:true,get:function(){
 var s=viewport();
 return {offsetLeft:0,offsetTop:0,pageLeft:s[0],pageTop:s[1],width:s[2],height:s[3],
  scale:1,addEventListener:function(){},removeEventListener:function(){},dispatchEvent:function(){return true;},
  onresize:null,onscroll:null};}});
/* one of its own each: a function has one name and one length */
W.moveBy=function(){};W.moveTo=function(){};W.resizeBy=function(){};W.resizeTo=function(){};
W.captureEvents=function(){};W.releaseEvents=function(){};
W.fetchLater=function(){return {activated:false};};
/* older names of things, and what a page of one window never has */
Object.defineProperty(W,'offscreenBuffering',{value:true,writable:true,configurable:true});
defineHandlers(W,['appinstalled','beforeinstallprompt']);
W.webkitRequestAnimationFrame={webkitRequestAnimationFrame:function(f){return requestAnimationFrame(f);}}.webkitRequestAnimationFrame;
W.webkitCancelAnimationFrame={webkitCancelAnimationFrame:function(n){cancelAnimationFrame(n);}}.webkitCancelAnimationFrame;
[['webkitHidden','hidden'],['webkitVisibilityState','visibilityState']].forEach(function(k){
 Object.defineProperty(D,k[0],{configurable:true,enumerable:true,get:function(){return D[k[1]];}});});
D.wasDiscarded=D.prerendering=D.xmlStandalone=D.pictureInPictureEnabled=false;
D.xmlVersion=D.xmlEncoding=D.pointerLockElement=D.pictureInPictureElement=D.rootElement=null;
D.onfreeze=D.onresume=null;D.exitPointerLock=function exitPointerLock(){};
/* a page's own cookies are its own; a frame of another site's is given what
   the cookies' own rules leave it */
D.hasStorageAccess=function hasStorageAccess(){return Promise.resolve(true);};
D.requestStorageAccess=function requestStorageAccess(){return Promise.resolve();};

history.scrollRestoration='auto';
Object.defineProperty(location,'ancestorOrigins',{configurable:true,get:function(){
 return NV.__vitaStaticList([],REAL.DOMStringList.prototype);}});
/* HTML has three compatibility modes, and oscpu and taintEnabled are Gecko's
   alone, with its date and an appVersion cut at the first semicolon; the
   other date had been here beside them. With "Ask for mobile sites" on it is
   what the name sent has */
(function(){var v=navigator.userAgent.replace(/^Mozilla\//,''),chrome=/ Chrome\//.test(v);
 navigator.appVersion=chrome||v.indexOf(';')<0?v:v.slice(0,v.indexOf(';'))+')';
 navigator.productSub=chrome?'20030107':'20100101';})();
navigator.oscpu='';
navigator.vendorSub='';
navigator.pdfViewerEnabled=false;
W.UserActivation=function(){};
Object.defineProperties(W.UserActivation.prototype,{
 hasBeenActive:{configurable:true,enumerable:true,get:function(){return !!NV.__vitaUserActs&&NV.__vitaUserActs()>0;}},
 isActive:{configurable:true,enumerable:true,get:function(){return !!NV.__vitaUserActive&&NV.__vitaUserActive('transient');}}});
navigator.userActivation=Object.create(W.UserActivation.prototype);
navigator.registerProtocolHandler=GAP('navigator.registerProtocolHandler');
navigator.unregisterProtocolHandler=GAP('navigator.unregisterProtocolHandler');
navigator.taintEnabled=function(){return false;};

/* --- odds and ends the specifications list ------------------------------- */
/* The animation an element hands back: already finished, and now with
 * the members code reads off one. */
if(REAL.AbortSignal&&!REAL.AbortSignal.any)REAL.AbortSignal.any=function(sigs){
 var c=new AbortController();
 [].forEach.call(sigs||[],function(s){
  if(s.aborted)c.abort(s.reason);
  else if(s.addEventListener)s.addEventListener('abort',function(){c.abort(s.reason);});});
 return c.signal;};

/* --- inline style -------------------------------------------------------
 * style was a stub whose setters did nothing, so a menu that opens itself
 * with el.style.display stayed shut and a script that read the value back
 * saw an empty string. Back it with the element's style attribute
 * instead: setAttribute marks the page dirty, so the change restyles and
 * repaints the way the page expects it to.
 */
/* a dashed CSS name in camel case, each "-x" of a lower-case ASCII
   letter made "X", as /-([a-z])/g with an upper-casing replacement does,
   read a character at a time: every realm made some 210 names so
   (VitaSurf) */
function camelOf(n){
 var i=n.indexOf('-'),s=0,o='',c;
 if(i<0)return n;
 for(;i>=0;i=n.indexOf('-',s)){
  c=n.charCodeAt(i+1);
  if(c>=97&&c<=122){o+=n.slice(s,i)+String.fromCharCode(c-32);s=i+2;}
  else{o+=n.slice(s,i+1);s=i+1;}}
 return o+n.slice(s);}
function cssName(p){return String(p)
 .replace(/^(webkit|moz|ms|epub)([A-Z])/,function(m,a,b){return '-'+a+'-'+b.toLowerCase();})
 .replace(/[A-Z]/g,function(c){return '-'+c.toLowerCase();});}
/* The declarations of a style text, split at the semicolons outside any
 * string or bracket (VitaSurf): a custom property may hold a block with
 * semicolons of its own. */
function splitDecls(t){
 /* most style text has no bracket, string or escape at all, and a walk
    over every character of it was 2% of a Home Assistant load's script
    time; the rest is searched from one special character to the next */
 if(!/[(\[{"'\\]/.test(t))return t.split(';');
 var out=[],st=0,depth=0,q='',re=/[;()[\]{}"'\\]/g,m,c;
 while((m=re.exec(t))){
  c=m[0];
  if(q){
   if(c==='\\')re.lastIndex++;
   else if(c===q)q='';
   continue;}
  if(c==='"'||c==="'")q=c;
  else if(c==='\\')re.lastIndex++;
  else if(c==='('||c==='['||c==='{')depth++;
  else if(c===';'){if(depth===0){out.push(t.slice(st,m.index));st=m.index+1;}}
  else if(depth>0)depth--;}
 out.push(t.slice(st));
 return out;}
/* A value as the style attribute can hold it (VitaSurf). A value set
 * through the CSSOM is parsed on its own, where the end closes whatever
 * it left open; the attribute holds every declaration in one text, and
 * there a bracket or string left open runs on over all the ones after
 * it. Home Assistant's dark theme sets a variable cut off at
 * "@layer wa-utilities{@supports (scrollbar-gutter", and the hundred
 * theme colours after it, the dark backgrounds among them, were lost.
 * So what is open is closed. A closing bracket with nothing open makes
 * the value invalid, and null is returned, as a browser drops it. */
/* It jumps between the characters that matter, and a value with none of
 * them is what it was (VitaSurf): it had read every character, twice for
 * each property set, and the Guardian's advertising script setting
 * styles was a fifth of its script in build 874's log. */
var CV_ANY=/[()[\]{}"'\\]/,CV_RE=/[()[\]{}"'\\]/g;
function closeValue(v){
 if(!CV_ANY.test(v))return v;
 var stack=[],q='',re=CV_RE,m,c,k;
 re.lastIndex=0;
 while((m=re.exec(v))){
  c=m[0];
  if(c==='\\'){re.lastIndex++;continue;}
  if(q){if(c===q)q='';continue;}
  if(c==='"'||c==="'")q=c;
  else if(c==='(')stack.push(')');
  else if(c==='[')stack.push(']');
  else if(c==='{')stack.push('}');
  else{
   if(!stack.length||stack[stack.length-1]!==c){re.lastIndex=0;return null;}
   stack.pop();}}
 if(!q&&!stack.length)return v;
 if(q)v+=q;
 for(k=stack.length-1;k>=0;k--)v+=stack[k];
 return v;}
/* The declarations of a style attribute as the CSSOM holds them
 * (VitaSurf): a value is taken only if it is one of its property's, as
 * libcss judges it, and kept as it reads back; a shorthand is kept as
 * its longhands and written as the shorthand again where they make one.
 * Every value had been taken as it was, so style.width = 'NaNpx' threw
 * the good width away, style.margin left an earlier margin-top winning
 * over it, style.backgroundColor = '' took nothing of a background, and
 * a longhand of a shorthand read back as nothing.
 *
 * A shorthand this cannot take apart (one with var(), a grid template,
 * a mask) stays one declaration, "whole", and the order of the list
 * says which wins, as it does in the attribute. */
var SH=null,SH_OF=null,SH_KIND=null;
function shInit(){
 var sides=['top','right','bottom','left'],i;
 SH=Object.create(null);SH_OF=Object.create(null);SH_KIND=Object.create(null);
 function add(n,kind,l){SH[n]=l;SH_KIND[n]=kind;
  for(var j=0;j<l.length;j++)(SH_OF[l[j]]||(SH_OF[l[j]]=[])).push(n);}
 function side(p,s){return sides.map(function(x){return p+x+(s||'');});}
 var image=['source','slice','width','outset','repeat'].map(function(x){return 'border-image-'+x;});
 /* the widest first: what a longhand is folded into is tried in this order */
 add('border','border',side('border-','-width').concat(side('border-','-style'),side('border-','-color'),image));
 add('border-width','box',side('border-','-width'));
 add('border-style','box',side('border-','-style'));
 add('border-color','box',side('border-','-color'));
 for(i=0;i<4;i++)add('border-'+sides[i],'side',['border-'+sides[i]+'-width','border-'+sides[i]+'-style','border-'+sides[i]+'-color']);
 add('border-image','whole',image);
 add('margin','box',side('margin-'));add('padding','box',side('padding-'));add('inset','box',sides);
 add('scroll-margin','box',side('scroll-margin-'));add('scroll-padding','box',side('scroll-padding-'));
 add('border-radius','radius',['border-top-left-radius','border-top-right-radius','border-bottom-right-radius','border-bottom-left-radius']);
 add('overflow','pair',['overflow-x','overflow-y']);
 add('gap','pair',['row-gap','column-gap']);
 add('overscroll-behavior','pair',['overscroll-behavior-x','overscroll-behavior-y']);
 add('place-content','pair',['align-content','justify-content']);
 add('place-items','pair',['align-items','justify-items']);
 add('place-self','pair',['align-self','justify-self']);
 ['margin','padding','inset'].forEach(function(p){['inline','block'].forEach(function(a){
  add(p+'-'+a,'pair',[p+'-'+a+'-start',p+'-'+a+'-end']);});});
 add('background','background',['background-image','background-position-x','background-position-y','background-size',
  'background-repeat','background-attachment','background-origin','background-clip','background-color']);
 add('background-position','position',['background-position-x','background-position-y']);
 add('font','font',['font-style','font-variant','font-weight','font-stretch','font-size','line-height','font-family']);
 add('flex','flex',['flex-grow','flex-shrink','flex-basis']);
 add('flex-flow','flow',['flex-direction','flex-wrap']);
 add('list-style','list',['list-style-position','list-style-image','list-style-type']);
 add('outline','outline',['outline-color','outline-style','outline-width']);
 add('text-decoration','decoration',['text-decoration-line','text-decoration-thickness','text-decoration-style','text-decoration-color']);
 add('transition','transition',['transition-property','transition-duration','transition-timing-function','transition-delay']);
 add('animation','animation',['animation-duration','animation-timing-function','animation-delay','animation-iteration-count',
  'animation-direction','animation-fill-mode','animation-play-state','animation-name']);
 add('columns','columns',['column-width','column-count']);
 add('grid','whole',['grid-template-rows','grid-template-columns','grid-template-areas','grid-auto-rows','grid-auto-columns','grid-auto-flow']);
 add('grid-template','whole',['grid-template-rows','grid-template-columns','grid-template-areas']);
 add('grid-area','lines',['grid-row-start','grid-column-start','grid-row-end','grid-column-end']);
 add('grid-row','lines',['grid-row-start','grid-row-end']);
 add('grid-column','lines',['grid-column-start','grid-column-end']);
 add('mask','whole',['mask-image','mask-position','mask-size','mask-repeat','mask-origin','mask-clip','mask-composite','mask-mode']);
 add('text-emphasis','whole',['text-emphasis-style','text-emphasis-color']);
 add('column-rule','side',['column-rule-width','column-rule-style','column-rule-color']);}
var ST_ALIAS={'grid-gap':'gap','grid-row-gap':'row-gap','grid-column-gap':'column-gap','word-wrap':'overflow-wrap'};
/* a value cut at the white space, or the commas, outside its brackets
   and strings */
function topSplit(v,comma){
 if(!/["'(]/.test(v))return v.split(comma?/\s*,\s*/:/\s+/);
 var out=[],st=0,depth=0,q='',i,c,n=v.length;
 for(i=0;i<n;i++){c=v.charCodeAt(i);
  if(c===92){i++;continue;}
  if(q){if(c===q)q=0;continue;}
  if(c===34||c===39)q=c;
  else if(c===40)depth++;
  else if(c===41)depth--;
  else if(depth===0&&(comma?c===44:c===32)){if(i>st)out.push(v.slice(st,i).trim());st=i+1;}}
 if(st<n)out.push(v.slice(st).trim());
 return out;}
var ST_WIDE=/^(?:inherit|initial|unset|revert|revert-layer)$/;
var ST_STYLE=/^(?:none|hidden|dotted|dashed|solid|double|groove|ridge|inset|outset|auto)$/;
var ST_WIDTH=/^(?:thin|medium|thick|[-+.\d].*|(?:calc|min|max|clamp)\(.*)$/;
var ST_TIME=/^[-+.\d].*s$/;
var ST_EASE=/^(?:ease|ease-in|ease-out|ease-in-out|linear|step-start|step-end|(?:cubic-bezier|steps|linear)\(.*)$/;
function four(t){var n=t.length;return n<1||n>4?null:[t[0],n>1?t[1]:t[0],n>2?t[2]:t[0],n>3?t[3]:n>1?t[1]:t[0]];}
function lineOf(t,dw,ds,dc){
 /* a width, a style and a colour in any order */
 var w,s,c,i;
 for(i=0;i<t.length;i++){
  if(s===undefined&&ST_STYLE.test(t[i]))s=t[i];
  else if(w===undefined&&ST_WIDTH.test(t[i]))w=t[i];
  else if(c===undefined)c=t[i];
  else return null;}
 return [w===undefined?dw:w,s===undefined?ds:s,c===undefined?dc:c];}
function layersOf(v,n,one){
 /* a comma list's layers, each made n values, as n comma lists */
 var ls=topSplit(v,true),out=[],i,j,r;
 for(j=0;j<n;j++)out.push([]);
 for(i=0;i<ls.length;i++){
  r=one(topSplit(ls[i]),i===ls.length-1);if(!r)return null;
  for(j=0;j<n;j++)out[j].push(r[j]);}
 return out.map(function(l){return l.join(', ');});}
function posOf(t){
 var a=t[0],b=t[1];
 if(t.length>2)return null;
 if(b===undefined)return a==='top'||a==='bottom'?['center',a]:[a,'center'];
 return a==='top'||a==='bottom'||b==='left'||b==='right'?[b,a]:[a,b];}
function bgOf(t,last){
 var r=[undefined,undefined,undefined,undefined,undefined,undefined,undefined,undefined,undefined],
  pos=[],size=null,rep=[],i,x,p;
 for(i=0;i<t.length;i++){x=t[i];
  if(x==='/'){size=[];continue;}
  if(/^(?:repeat|no-repeat|repeat-x|repeat-y|space|round)$/.test(x))rep.push(x);
  else if(x==='scroll'||x==='fixed'||x==='local')r[5]=x;
  else if(/^(?:border|padding|content)-box$/.test(x)||x==='text'){if(r[6]===undefined)r[6]=r[7]=x;else r[7]=x;}
  else if(size&&size.length<2&&/^(?:cover|contain|auto|[-+.\d].*|(?:calc|min|max|clamp)\(.*)$/.test(x))size.push(x);
  else if(/^(?:left|right|top|bottom|center|[-+.\d].*|(?:calc|min|max|clamp)\(.*)$/.test(x))pos.push(x);
  else if(x==='none'||/^(?:url|image-set|cross-fade|(?:-webkit-)?image-set|[a-z-]*gradient)\(/.test(x)){if(r[0]!==undefined)return null;r[0]=x;}
  else if(last&&r[8]===undefined)r[8]=x;
  else return null;}
 if(pos.length){p=posOf(pos);if(!p)return null;r[1]=p[0];r[2]=p[1];}
 if(size)r[3]=size.join(' ');
 if(rep.length)r[4]=rep.join(' ');
 return r;}
/* a shorthand's canonical value as its longhands', in SH's order, or
   null when it is to stay whole */
function shExpand(n,v){
 var kind=SH_KIND[n],l=SH[n],t,r,i,x,s,b;
 if(kind==='whole')return null;
 if(ST_WIDE.test(v))return l.map(function(){return v;});
 switch(kind){
 case 'box':return four(topSplit(v));
 case 'side':return lineOf(topSplit(v),'medium','none','currentcolor');
 case 'border':
  r=lineOf(topSplit(v),'medium','none','currentcolor');if(!r)return null;
  t=[];for(i=0;i<12;i++)t.push(r[i>>2]);
  for(i=0;i<5;i++)t.push('initial');
  return t;
 case 'outline':r=lineOf(topSplit(v),'initial','initial','initial');return r&&[r[2],r[1],r[0]];
 case 'radius':
  t=v.split(' / ');r=four(topSplit(t[0]));if(!r)return null;
  if(t.length<2)return r;
  s=four(topSplit(t[1]));if(!s)return null;
  return r.map(function(a,j){return a===s[j]?a:a+' '+s[j];});
 case 'pair':t=topSplit(v);
  return t.length>2||/\b(?:first|last|safe|unsafe|legacy)\b/.test(v)?null:[t[0],t.length>1?t[1]:t[0]];
 case 'position':return layersOf(v,2,posOf);
 case 'background':
  t=topSplit(v,true);b=[];
  for(i=0;i<t.length;i++){r=bgOf(topSplit(t[i]),i===t.length-1);if(!r)return null;b.push(r);}
  r=[];
  for(i=0;i<8;i++){x=[];s=false;
   for(var j=0;j<b.length;j++){if(b[j][i]!==undefined)s=true;
    x.push(b[j][i]===undefined?['none','0%','0%','auto','repeat','scroll','padding-box','border-box'][i]:b[j][i]);}
   r.push(s?x.join(', '):'initial');}
  x=b[b.length-1][8];r.push(x===undefined?'initial':x);
  return r;
 case 'font':
  t=topSplit(v);r=['normal','normal','normal','normal',undefined,'normal',undefined];
  for(i=0;i<t.length;i++){x=t[i];
   if(x==='normal')continue;
   if(x==='italic'||x==='oblique')r[0]=x;
   else if(x==='small-caps')r[1]=x;
   else if(/^(?:bold|bolder|lighter|[1-9]\d*)$/.test(x))r[2]=x;
   else if(/^(?:(?:ultra|extra|semi)-(?:condensed|expanded)|condensed|expanded)$/.test(x))r[3]=x;
   else break;}
  if(i>=t.length-1||!/^(?:(?:xx?-)?(?:small|large)|xxx-large|medium|smaller|larger|[.\d].*[a-z%]|0|(?:calc|min|max|clamp)\(.*)$/.test(t[i]))return null;
  r[4]=t[i++];
  if(t[i]==='/'){r[5]=t[i+1];i+=2;}
  r[6]=canonFamily(t.slice(i).join(' '));
  return r[6]?r:null;
 case 'flex':
  if(v==='none')return ['0','0','auto'];
  if(v==='auto')return ['1','1','auto'];
  t=topSplit(v);r=[];
  for(i=0;i<t.length;i++)
   if(/^(?:\d*\.)?\d+$/.test(t[i])&&r.length<2&&s===undefined)r.push(t[i]);
   else if(s===undefined)s=t[i]==='0'?'0px':t[i];
   else if(i===2&&!r.length)return null;
   else r.push(t[i]);
  return r.length>2?null:[r.length?r[0]:'1',r.length>1?r[1]:'1',s!==undefined?s:r.length?'0%':'auto'];
 case 'flow':
  t=topSplit(v);r=['row','nowrap'];
  for(i=0;i<t.length;i++)r[/wrap/.test(t[i])?1:0]=t[i];
  return r;
 case 'list':
  t=topSplit(v);r=['initial','initial','initial'];
  for(i=0;i<t.length;i++){x=t[i];
   if(x==='inside'||x==='outside')r[0]=x;
   else if(/^(?:url|[a-z-]*gradient|image-set)\(/.test(x))r[1]=x;
   else if(x==='none'&&r[2]!=='initial')r[1]='none';
   else r[2]=x;}
  return r;
 case 'decoration':
  t=topSplit(v);r=['','initial','initial','initial'];
  for(i=0;i<t.length;i++){x=t[i];
   if(/^(?:none|underline|overline|line-through|blink)$/.test(x))r[0]+=(r[0]?' ':'')+x;
   else if(/^(?:solid|double|dotted|dashed|wavy)$/.test(x))r[2]=x;
   else if(x==='auto'||x==='from-font'||ST_WIDTH.test(x))r[1]=x;
   else r[3]=x;}
  if(!r[0])r[0]='none';
  return r;
 case 'transition':
  return layersOf(v,4,function(t){
   var r=['all','0s','ease','0s'],d=0,i,x;
   for(i=0;i<t.length;i++){x=t[i];
    if(ST_TIME.test(x))r[d++?3:1]=x;
    else if(ST_EASE.test(x))r[2]=x;
    else if(x==='allow-discrete')return null;
    else if(x!=='normal')r[0]=x;}
   return r;});
 case 'animation':
  return layersOf(v,8,function(t){
   var r=['0s','ease','0s','1','normal','none','running','none'],g=[],d=0,i,x;
   for(i=0;i<t.length;i++){x=t[i];
    if(ST_TIME.test(x))r[d++?2:0]=x;
    else if(!g[1]&&ST_EASE.test(x))g[1]=r[1]=x;
    else if(!g[3]&&/^(?:infinite|[.\d]+)$/.test(x))g[3]=r[3]=x;
    else if(!g[4]&&/^(?:normal|reverse|alternate|alternate-reverse)$/.test(x))g[4]=r[4]=x;
    else if(!g[5]&&/^(?:none|forwards|backwards|both)$/.test(x))g[5]=r[5]=x;
    else if(!g[6]&&/^(?:running|paused)$/.test(x))g[6]=r[6]=x;
    else r[7]=x;}
   return r;});
 case 'columns':
  t=topSplit(v);r=['auto','auto'];
  for(i=0;i<t.length;i++)if(/^\d+$/.test(t[i]))r[1]=t[i];else if(t[i]!=='auto')r[0]=t[i];
  return r;
 case 'lines':
  t=v.split(' / ');
  function end(a){return a===undefined||/^(?:auto|span\b.*|[-+]?\d.*)$/.test(a)?'auto':a;}
  if(l.length===2)return t.length>2?null:[t[0],t.length>1?t[1]:end(t[0])];
  if(t.length>4)return null;
  if(t.length<2)t[1]=end(t[0]);
  if(t.length<3)t[2]=end(t[0]);
  if(t.length<4)t[3]=end(t[1]);
  return t;}
 return null;}
function omit(vals,defs,none){
 var o='',i;
 for(i=0;i<vals.length;i++)if(vals[i]!=='initial'&&vals[i]!==defs[i])o+=(o?' ':'')+vals[i];
 return o||none;}
function box4(a){return a[3]!==a[1]?a.join(' '):a[2]!==a[0]?a[0]+' '+a[1]+' '+a[2]:a[1]!==a[0]?a[0]+' '+a[1]:a[0];}
function zipped(a,one){
 /* comma lists of one length back to layers */
 var ls=a.map(function(x){return topSplit(x,true);}),n=ls[0].length,o=[],i;
 for(i=1;i<ls.length;i++)if(ls[i].length!==n)return null;
 for(i=0;i<n;i++)o.push(one(ls.map(function(l){return l[i];})));
 return o.join(', ');}
/* longhands' values as the shorthand's, or null where it has no such
   value */
function shCompose(n,a){
 var i,w=0,r,s,x,k,ls,m;
 for(i=0;i<a.length;i++){if(a[i].indexOf('var(')>=0)return null;if(ST_WIDE.test(a[i])&&a[i]!=='initial')w++;}
 for(i=1;i<a.length&&a[i]===a[0];i++);
 if(i===a.length&&ST_WIDE.test(a[0]))return a[0];
 if(w)return null;
 switch(SH_KIND[n]){
 case 'box':return a.indexOf('initial')>=0?null:box4(a);
 case 'side':return omit(a,['medium','none','currentcolor'],'none');
 case 'border':
  for(i=0;i<12;i++)if(a[i]!==a[i&12])return null;
  for(;i<17;i++)if(a[i]!=='initial')return null;
  return omit([a[0],a[4],a[8]],['medium','none','currentcolor'],'none');
 case 'outline':return omit(a,[],'none');
 case 'radius':
  if(a.indexOf('initial')>=0)return null;
  r=[];s=[];
  for(i=0;i<4;i++){x=topSplit(a[i]);r.push(x[0]);s.push(x.length>1?x[1]:x[0]);}
  x=box4(r);k=box4(s);return x===k?x:x+' / '+k;
 case 'pair':return a.indexOf('initial')>=0?null:a[0]===a[1]?a[0]:a[0]+' '+a[1];
 case 'position':return a.indexOf('initial')>=0?null:zipped(a,function(p){return p[0]+' '+p[1];});
 case 'background':
  ls=[];m=1;
  for(i=0;i<8;i++){ls.push(a[i]==='initial'?null:topSplit(a[i],true));if(ls[i])m=ls[i].length;}
  for(i=0;i<8;i++)if(ls[i]&&ls[i].length!==m)return null;
  if((ls[1]===null)!==(ls[2]===null)||(ls[6]===null)!==(ls[7]===null))return null;
  r=[];
  for(k=0;k<m;k++){s='';
   if(ls[0]&&(m===1||ls[0][k]!=='none'))s=ls[0][k];
   if(ls[3]&&!ls[1])return null;
   if(ls[1])s+=(s?' ':'')+ls[1][k]+' '+ls[2][k];
   if(ls[3])s+=' / '+ls[3][k];
   if(ls[4])s+=(s?' ':'')+ls[4][k];
   if(ls[5])s+=(s?' ':'')+ls[5][k];
   if(ls[6])s+=(s?' ':'')+ls[6][k]+' '+ls[7][k];
   if(k===m-1&&a[8]!=='initial')s+=(s?' ':'')+a[8];
   r.push(s||'none');}
  return r.join(', ');
 case 'font':
  if(a.indexOf('initial')>=0)return null;
  if(a[1]!=='normal'&&a[1]!=='small-caps'||/%/.test(a[3]))return null;
  r=omit(a.slice(0,4),['normal','normal','normal','normal'],'');
  return (r?r+' ':'')+a[4]+(a[5]==='normal'?'':' / '+a[5])+' '+a[6];
 case 'flex':return a.indexOf('initial')>=0?null:a.join(' ');
 case 'flow':return omit(a,['row','nowrap'],a[0]);
 case 'list':return omit(a,[],'none');
 case 'decoration':return omit(a,a[0]==='none'?['none']:[],'none');
 case 'transition':
  if(a.indexOf('initial')>=0)return null;
  return zipped(a,function(t){
   /* a delay alone would read as the duration */
   var o=t[0]==='all'?'':t[0];
   if(t[1]!=='0s'||t[3]!=='0s')o+=(o?' ':'')+t[1];
   if(t[2]!=='ease')o+=(o?' ':'')+t[2];
   if(t[3]!=='0s')o+=(o?' ':'')+t[3];
   return o||'all';});
 case 'animation':
  if(a.indexOf('initial')>=0)return null;
  return zipped(a,function(t){return t.join(' ')==='0s ease 0s 1 normal none running none'?'none':t.join(' ');});
 case 'columns':return omit(a,['auto','auto'],'auto');
 case 'lines':
  if(a.indexOf('initial')>=0)return null;
  function end(s,e){return e==='auto'?/^(?:auto|span\b.*|[-+]?\d.*)$/.test(s):e===s&&!/^(?:span\b.*|[-+]?\d.*)$/.test(s);}
  if(a.length===2)return end(a[0],a[1])?a[0]:a[0]+' / '+a[1];
  r=a.slice();
  if(end(r[1],r[3])){r.pop();if(end(r[0],r[2])){r.pop();if(end(r[0],r[1]))r.pop();}}
  return r.join(' / ');}
 return null;}

/* A value as it reads back (VitaSurf): keywords in lower case, numbers
   written one way, a length of 0 as 0px, colours as rgb(), a url quoted,
   and one space where white space may stand. */
var CN_WORD=/^[a-z][a-z-]*$/,CN_NUM=/^(?:-?[1-9]\d{0,5}(?:\.\d{0,2}[1-9])?|-?0\.\d{0,2}[1-9])(?:px|%|em|rem|vh|vw|s|ms|deg)?$/;
var CN_TOKEN=/"(?:\\[\s\S]|[^"\\])*"|'(?:\\[\s\S]|[^'\\])*'|url\(\s*[^"'\s)][^)]*\)|url\(\s*\)|\/\*[\s\S]*?\*\/|#[0-9a-zA-Z]+|[-+]?(?:\d+\.?\d*|\.\d+)(?:e[-+]?\d+)?(?:%|[a-z]+)?|-{0,2}[a-z_\u0080-\uffff\\](?:\\[\s\S]|[\w\u0080-\uffff-])*\(?|\s+|[\s\S]/gi;
var CN_NUMBER=/^([-+]?(?:\d+\.?\d*|\.\d+)(?:e[-+]?\d+(?![a-z]))?)(%|[a-z]*)$/i;
/* names whose words are the author's, whose case stays */
var CN_CASE=/^(?:font|font-family|animation|animation-name|grid.*|counter-.*|content|quotes|will-change|container.*|view-transition.*|anchor.*|position-anchor|position-try.*|list-style.*|font-feature-settings|font-variation-settings|page)$/;
/* properties whose bare 0 is a length */
var CN_ZERO=/^(?:(?:min-|max-)?(?:width|height|inline-size|block-size)|top|right|bottom|left|inset.*|margin.*|padding.*|border(?!-image|-collapse).*|(?:row-|column-)?gap|outline.*|letter-spacing|word-spacing|text-indent|font-size|flex-basis|vertical-align|background(?:-position.*|-size)?|mask(?:-position.*|-size)?|object-position|transform-origin|perspective.*|box-shadow|text-shadow|scroll-(?:margin|padding).*|translate|column-rule.*|column-width|shape-margin|text-decoration.*|text-underline-offset|clip.*|filter|backdrop-filter|transform|grid-(?:template|auto)-(?:rows|columns))$/;
var CN_ZFN=/^(?:translate(?:x|y|z|3d)?|blur|drop-shadow|inset|circle|ellipse|polygon|rect|perspective|minmax|fit-content|repeat)\($/i;
var CN_AFN=/^(?:rotate[xyz]?|skew[xy]?|hue-rotate)\($/i;
var CN_CFN=/^(?:rgba?|hsla?|hwb)\($/i;
/* properties whose one value reads back as something more */
var CN_FORM=/^(?:object-position|transform-origin|perspective-origin|background-size|mask-size|aspect-ratio|(?:fill-|stroke-)?opacity)$/;
function canonColour(s){
 var c=NV.__vitaCssColour(s,true),a;
 if(c<0)return null;
 a=Math.floor(c/16777216);c%=16777216;
 s=(c>>16)+', '+((c>>8)&255)+', '+(c&255);
 if(a===255)return 'rgb('+s+')';
 c=Math.round(a/2.55)/100;
 if(Math.round(c*255)!==a)c=Math.round(a/.255)/1000;
 return 'rgba('+s+', '+c+')';}
function canonNumber(t,m){
 var x=+m[1],s,u=m[2].toLowerCase();
 if(x!==0&&x<1e-6&&x>-1e-6)x=0;
 s=String(x);
 if(s.length>7&&x>-1e6&&x<1e6)s=String(+x.toPrecision(6));
 return (s==='0'&&m[1].charAt(0)==='-'?'0':s)+u;}
function canonValue(n,v){
 if((CN_WORD.test(v)||CN_NUM.test(v))&&!CN_FORM.test(n))return v;
 if(v.indexOf('var(')>=0||v.indexOf('env(')>=0)return v;
 var t=v.match(CN_TOKEN),o='',sp=false,fns=[],keep=CN_CASE.test(n),zero=CN_ZERO.test(n),i,x,m,c,e,d,f;
 for(i=0;i<t.length;i++){x=t[i];c=x.charCodeAt(0);
  if(c<=32||c===47&&x.length>1){sp=true;continue;}
  f=fns.length?fns[fns.length-1]:'';
  if(c===44){o+=', ';sp=false;continue;}
  if(c===41){o+=')';fns.pop();sp=false;continue;}
  if(c===47){o+=f&&!/^(?:inset|circle|ellipse|rect|color|lab|lch|oklab|oklch)\($/.test(f)&&f!=='('?(sp?' / ':'/'):' / ';sp=false;
   while(i+1<t.length&&t[i+1].charCodeAt(0)<=32){i++;sp=o.charCodeAt(o.length-1)!==32;}
   continue;}
  if(sp&&o&&o.charCodeAt(o.length-1)!==40&&o.charCodeAt(o.length-1)!==32)o+=' ';
  sp=false;
  if(c===40){o+='(';fns.push('(');continue;}
  if(c===35){o+=canonColour(x)||x;continue;}
  if(c===39){o+=x.indexOf('"')<0&&x.indexOf('\\')<0?'"'+x.slice(1,-1)+'"':x;continue;}
  if(c===34){o+=x;continue;}
  if((m=CN_NUMBER.exec(x))){
   x=canonNumber(x,m);
   if(x==='0'){
    if(!f||CN_ZFN.test(f)){if(zero)x='0px';}
    else if(CN_AFN.test(f))x='0deg';}
   o+=x;continue;}
  if(x.charCodeAt(x.length-1)===41&&/^url\(/i.test(x)){
   x=x.slice(4,-1).trim();o+='url("'+x.replace(/"/g,'\\"')+'")';continue;}
  if(x.charCodeAt(x.length-1)===40){
   if(CN_CFN.test(x)){
    for(e=i+1,d=1;e<t.length&&d>0;e++){if(t[e].charCodeAt(t[e].length-1)===40)d++;else if(t[e]===')')d--;}
    m=canonColour(t.slice(i,e).join(''));
    if(m){o+=m;i=e-1;continue;}}
   if(!keep)x=x.toLowerCase().replace(/^(translate|rotate|scale|skew)([xyz])\($/,function(a,b,z){return b+z.toUpperCase()+'(';});
   fns.push(x);o+=x;continue;}
  o+=keep||c===45&&x.charCodeAt(1)===45?x:x.toLowerCase();}
 switch(n){
 case 'box-shadow':case 'text-shadow':
  return o==='none'?o:topSplit(o,true).map(canonShadow).join(', ');
 case 'filter':case 'backdrop-filter':
  return o.indexOf('drop-shadow(')<0?o:o.replace(/drop-shadow\(((?:[^()]|\([^()]*\))*)\)/g,
   function(a,b){return 'drop-shadow('+canonShadow(b)+')';});
 case 'font-family':return canonFamily(o);
 case 'object-position':case 'transform-origin':case 'perspective-origin':
  if(ST_WIDE.test(o))return o;
  t=topSplit(o);return t.length>2?o:posOf(t).join(' ');
 case 'background-size':case 'mask-size':
  return topSplit(o,true).map(function(l){return /^(?:-?[.\d]|calc\()[^ ]*$/.test(l)?l+' auto':l;}).join(', ');
 case 'opacity':case 'fill-opacity':case 'stroke-opacity':
  return /^-?[\d.]+%$/.test(o)?String(+(parseFloat(o)/100).toPrecision(6)):o;
 case 'aspect-ratio':return /^[\d.]+$/.test(o)?o+' / 1':o;}
 return o;}
/* a shadow with its colour first and inset last, as Chrome writes it */
function canonShadow(l){
 var len='',col='',ins='';
 topSplit(l).forEach(function(y){
  if(y==='inset')ins=' inset';
  else if(/^(?:-?[.\d]|calc\(|min\(|max\(|clamp\()/.test(y))len+=(len?' ':'')+y;
  else col=y+' ';});
 return col+len+ins;}
/* a family name of several words in quotes */
/* a font's name in quotes is a word where it may be one, and names of more
   than a word are in quotes, as Chrome has them */
var FAMILY_WORD=/^-?(?:[_a-z]|[^\x00-\x7f])(?:[-\w]|[^\x00-\x7f])*$/i,
 FAMILY_KEPT=/^(?:serif|sans-serif|cursive|fantasy|monospace|system-ui|math|inherit|initial|unset|revert|revert-layer|default)$/i;
function canonFamily(v){
 return topSplit(v,true).map(function(f){
  var c=f.charCodeAt(0),t;
  if(c===34||c===39){t=f.slice(1,-1);return FAMILY_WORD.test(t)&&!FAMILY_KEPT.test(t)?t:f;}
  if(f.indexOf('\\')>=0)f=f.replace(/\\([^0-9a-f\n])/gi,'$1');
  return f.indexOf(' ')>0&&f.indexOf('(')<0?'"'+f+'"':f;}).join(', ');}
/* Whether libcss takes the value for the property; a property it does
   not know is let be, as a value nothing here reads harms nothing. */
var ST_KNOWN=new Map(),ST_LEN=/^(?:-?(?:\d+\.?\d*|\.\d+)(?:px|em|rem|vh|vw)|0)$/,
 ST_LENP=/^(?:(?:(?:min|max)-)?(?:width|height)|top|right|bottom|left|(?:margin|padding)(?:-(?:top|right|bottom|left))?)$/,
 /* a transform as scripts write one at every frame, and whether it
    reads back as it stands */
 ST_MOVE=/^(?:(?:translate\(T(?:, ?T)?\)|translate[XYZ]\(T\)|translate3d\(T, ?T, ?T\)|scale\(N(?:, ?N)?\)|scale[XY]\(N\)|scale3d\(N, ?N, ?N\)|rotateZ?\((?:Ndeg|Nrad|0)\))(?: (?=.)|$))+$/,
 ST_PLAIN=/,\S|[( ]0[,)]|[( -]\.|\.\d*0(?!\d)|\d\.(?!\d)|[\d.]{7}|[( ]-?0\d/,
 /* a colour of whole numbers */
 ST_RGB=/^rgba?\((\d{1,3}), ?(\d{1,3}), ?(\d{1,3})(?:, ?(0|1|0?\.\d{1,2}))?\)$/,ST_COLOUR=/^(?:color|(?:background|border-(?:top|right|bottom|left)|outline|caret|text-decoration|column-rule)-color|fill|stroke)$/;
ST_MOVE=new RegExp(ST_MOVE.source.replace(/T/g,'(?:N(?:px|%|em|rem|vw|vh)|0)').replace(/N/g,'-?(?:\\d+\\.?\\d*|\\.\\d+)'));
function stKnown(n){
 var k=ST_KNOWN.get(n);
 if(k===undefined){k=NV.__vitaCSSSupports('('+n+':inherit)');ST_KNOWN.set(n,k);}
 return k;}
function stValid(n,v){
 if(ST_WIDE.test(v))return true;
 if(ST_LENP.test(n)&&ST_LEN.test(v))return v.charCodeAt(0)!==45||/^(?:t|r|b|l|ma[^x])/.test(n);
 if(n==='opacity'&&/^(?:\d+\.?\d*|\.\d+)$/.test(v))return true;
 if(/[;!{}]/.test(v)&&/[;!{}]/.test(v.replace(/"(?:\\[\s\S]|[^"\\])*"|'(?:\\[\s\S]|[^'\\])*'|url\([^)]*\)/g,'')))return false;
 if(v.indexOf('var(')>=0||v.indexOf('env(')>=0)return true;
 if(/^transition|^animation/.test(n)&&/(?:^|[\s,])0(?:$|[\s,])/.test(v)&&/^(?:transition|animation)-(?:delay|duration)$/.test(n))return false;
 return !stKnown(n)||NV.__vitaCSSSupports('('+n+':'+v+')');}
/* What is known of a property's name, worked out once: whether a plain
   length may be taken as it is, or a plain colour, whether it is a
   logical one, the longhands it has and the shorthands it is in, and what
   its last values came to. */
var ST_INFO=new Map();
function nameInfo(n){
 var i=ST_INFO.get(n);
 if(i!==undefined)return i;
 if(SH===null)shInit();
 i={len:ST_LENP.test(n)&&!SH[n],neg:/^(?:t|r|b|l|ma[^x])/.test(n),col:ST_COLOUR.test(n),
  lg:ST_LOGICAL.test(n),l:SH[n],of:SH_OF[n],m:new Map(),old:new Map()};
 if(ST_INFO.size>1024)ST_INFO.clear();
 ST_INFO.set(n,i);
 return i;}
/* What a declaration set comes to, or null when it is dropped:
   {v: its value, x: its longhands' values, or null, n: the shorthand's
   name, t: its longhands written as it again}. Kept by its text for the
   declarations a page sets over and over. */
/* a number from 0 to 1 that reads back as it is */
var ST_UNIT=/^(?:0|1|0\.\d{0,4}[1-9])$/;
function moveText(v){
 if(!ST_PLAIN.test(v))return v;
 /* translations alone: a space after each comma and 0 as 0px, with no
    function called for each number */
 if(v.indexOf('scale')<0&&v.indexOf('rotate')<0){
  v=v.replace(/,(?=\S)/g,', ').replace(/([( ])0(?=[,)])/g,'$10px');
  if(!ST_PLAIN.test(v))return v;}
 return canonValue('transform',v);}
function rgbText(m){
 var a=m[4],s=Math.min(255,+m[1])+', '+Math.min(255,+m[2])+', '+Math.min(255,+m[3]);
 return a===undefined||+a===1?'rgb('+s+')':'rgba('+s+', '+(+a)+')';}
function canonDecl(n,v,i){
 var r,c;
 if(i.len){if(CN_NUM.test(v)&&ST_LEN.test(v)&&(i.neg||v.charCodeAt(0)!==45))return {v:v,x:null};}
 else if(n==='transform'){if(ST_MOVE.test(v))return {v:moveText(v),x:null};}
 else if(n==='opacity'){if(ST_UNIT.test(v))return {v:v,x:null};}
 else if(i.col&&(c=ST_RGB.exec(v)))return {v:rgbText(c),x:null};
 r=i.m.get(v);
 if(r!==undefined)return r;
 r=i.old.get(v);
 if(r===undefined){
  r=null;c=closeValue(v);
  if(c!==null&&stValid(n,c)){
   c=canonValue(n,c);r={v:c,x:null,n:n,t:undefined};
   if(i.l&&c.indexOf('var(')<0&&c.indexOf('env(')<0)r.x=shExpand(n,c);}}
 if(v.length<8192){
  if(i.m.size>=32){i.old=i.m;i.m=new Map();}
  i.m.set(v,r);}
 return r;}
/* A list of declarations: l the declarations, ix each one's place by
   name, s the attribute's text they came from, own that s is what was
   written from them, whole and lg that some are whole shorthands or
   logical properties, whose place in the list counts. */
function newDecls(){return {s:'',l:[],ix:new Map(),own:true,whole:0,lg:false};}
var ST_LOGICAL=/^(?:(?:margin|padding|border|inset)-(?:inline|block)|(?:min-|max-)?(?:inline|block)-size)/;
function declsReindex(c){
 var i,l=c.l;c.ix.clear();c.whole=0;
 for(i=0;i<l.length;i++){c.ix.set(l[i][0],i);if(SH[l[i][0]])c.whole++;}}
function declsPut(c,n,v,pr,parse,src,inf){
 /* one declaration in; whether it changed anything. src is what the
    shorthand it came from came to */
 var at=c.ix.get(n),l=c.l,i,m;
 if(inf===undefined&&(n.charCodeAt(0)!==45||n.charCodeAt(1)!==45))inf=nameInfo(n);
 if(inf!==undefined&&inf.lg)c.lg=true;
 if(at!==undefined){
  if(parse&&l[at][2]&&!pr)return false;
  /* one written again in the attribute, or whose priority changes, goes
     to the end, as in Chrome */
  m=inf!==undefined&&at<l.length-1&&(parse||l[at][2]!==pr);
  if(!m&&inf!==undefined&&(c.whole||c.lg))for(i=at+1;i<l.length&&!m;i++)
   m=c.lg&&(inf.lg||ST_LOGICAL.test(l[i][0]))||SH[l[i][0]]!==undefined&&SH[l[i][0]].indexOf(n)>=0;
  if(!m){
   if(l[at][1]===v&&l[at][2]===pr)return false;
   l[at]=[n,v,pr,undefined,src];return true;}
  l.splice(at,1);declsReindex(c);}
 c.ix.set(n,l.length);l.push([n,v,pr,undefined,src]);
 if(inf!==undefined&&inf.l)c.whole++;
 return true;}
function declsDrop(c,names){
 var l=c.l,k=l.length;
 c.l=l.filter(function(d){return names.indexOf(d[0])<0;});
 if(c.l.length===k)return false;
 declsReindex(c);return true;}
function declsSet(c,n,v,pr,parse){
 var r,long,i,ch=false,inf;
 if(n.charCodeAt(0)===45&&n.charCodeAt(1)===45){
  if(!parse&&closeValue(v)===null)return false;return declsPut(c,n,v,pr,parse);}
 inf=nameInfo(n);r=canonDecl(n,v,inf);
 if(r===null)return false;
 long=inf.l;
 if(!long)return declsPut(c,n,r.v,pr,parse,undefined,inf);
 if(r.x===null){
  /* whole: what it sets goes, and it goes last */
  if(!(parse&&long.some(function(x){var a=c.ix.get(x);return a!==undefined&&c.l[a][2]&&!pr;})))
   declsDrop(c,long.concat(Object.keys(SH).filter(function(s){
    return s!==n&&c.ix.has(s)&&SH[s].every(function(x){return long.indexOf(x)>=0;});})));
  return declsPut(c,n,r.v,pr,parse);}
 if(c.whole)ch=declsDrop(c,Object.keys(SH).filter(function(s){
  return c.ix.has(s)&&SH[s].every(function(x){return long.indexOf(x)>=0;});}));
 for(i=0;i<long.length;i++)if(declsPut(c,long[i],r.x[i],pr,parse,r))ch=true;
 return ch;}
/* a shorthand's value from its longhands in the list, '' without them */
function declsFold(c,n){
 var l=SH[n],a=[],i,at,pr;
 for(i=0;i<l.length;i++){
  at=c.ix.get(l[i]);if(at===undefined)return null;
  if(i===0)pr=c.l[at][2];else if(c.l[at][2]!==pr)return null;
  a.push(c.l[at][1]);}
 return shCompose(n,a);}
function declsText(c){
 var l=c.l,n=l.length,out=[],i,j,d,sh,done=null,t,s,k,r;
 for(i=0;i<n;i++){d=l[i];
  if(d[0].charCodeAt(0)===45){out.push(d[3]===undefined?declText(d):d[3]);continue;}
  if(done!==null&&done.has(d[0]))continue;
  t=null;sh=SH_OF[d[0]];
  if(sh!==undefined){
   r=d[4];
   if(r!==undefined&&done===null&&(sh[0]===r.n||SH[sh[0]].length>n)){
    /* a shorthand's longhands as they were set: its text is known */
    s=r.x.length;
    for(k=1;k<s&&i+k<n&&l[i+k][4]===r&&l[i+k][2]===d[2];k++);
    if(k===s&&d[0]===SH[r.n][0]){
     if(r.t===undefined)r.t=shCompose(r.n,r.x);
     if(r.t!==null){out.push(r.n+': '+r.t+(d[2]?' !important;':';'));i+=s-1;continue;}}}
   for(j=0;j<sh.length&&t===null;j++){s=SH[sh[j]];
    if(s.length>n||done!==null&&s.some(function(x){return done.has(x);}))continue;
    t=declsFold(c,sh[j]);
    if(t!==null){if(done===null)done=new Set();for(k=0;k<s.length;k++)done.add(s[k]);
     t=sh[j]+': '+t+(d[2]?' !important;':';');}}}
  out.push(t===null?declText(d):t);}
 return out.join(' ');}
/* A name as declarations hold it: -webkit- off a property that stands
   without it, as Chrome's aliases are, and null for another browser's. */
function declName(n){
 if(n.charCodeAt(0)===45){
  if(n.charCodeAt(1)===45)return n;
  if(n.slice(0,8)==='-webkit-'){
   if(/^-webkit-(?:transform|transition|animation|flex|align|justify|order$|border-.*radius|box-shadow|box-sizing|filter|backface|perspective|user-select|appearance|background-(?:size|clip|origin)|column|opacity|shape|mask(?:$|-(?:image|size|position|repeat|clip|origin)$)|clip-path|text-emphasis|backdrop-filter|print-color-adjust)/.test(n))n=n.slice(8);
   return n;}
  if(/^-(?:moz|ms|o|khtml)-/.test(n))return null;}
 return ST_ALIAS[n]||n;}
/* a name in a style attribute, or null for one that is no property's */
var ST_NAMES=new Map();
function styleAttrName(n){
 var a=ST_NAMES.get(n);
 if(a===undefined){
  a=declName(n.toLowerCase());
  if(a!==null&&!/^[a-z-][\w-]*$/.test(a))a=null;
  if(ST_NAMES.size>1024)ST_NAMES.clear();
  ST_NAMES.set(n,a);}
 return a;}
function parseDecls(t,quirks){
 var c=newDecls();
 if(SH===null)shInit();
 t=String(t||'');
 if(t.indexOf('/*')>=0)t=cssStrip(t);
 splitDecls(t).forEach(function(d){
  var i=d.indexOf(':');if(i<0)return;
  var n=d.slice(0,i).trim(),v=d.slice(i+1).trim(),pr='',m;
  if(!n)return;
  if(v.indexOf('!')>=0&&(m=/!\s*important$/i.exec(v))){pr='important';v=v.slice(0,m.index).trim();}
  if(n.charCodeAt(0)!==45||n.charCodeAt(1)!==45){
   /* only a custom property may be set to nothing */
   if(!v)return;
   n=styleAttrName(n);
   if(n===null)return;
   /* a length without its unit is pixels in a quirks mode attribute */
   if(quirks&&/^[-+]?[\d.]+$/.test(v)&&(ST_LENP.test(n)||n==='font-size'))v+='px';}
  declsSet(c,n,v,pr,true);});
 return c;}
function CSSStyleDeclaration(el){this._e=el;}
/* The parsed style attribute of each element, while the attribute still
 * reads the same. Home Assistant's theme sets some 600 variables on one
 * element through setProperty, and parsing and writing the whole
 * attribute for each of them took 14 s on the Vita. */
var STYLE_PARSED=new WeakMap();
function styleOf(e){
 var s=OWN_GET.call(e,'style')||'',c=STYLE_PARSED.get(e);
 if(c&&c.s===s)return c;
 c=parseDecls(s,document.compatMode==='BackCompat');
 c.s=s;c.own=s==='';
 STYLE_PARSED.set(e,c);return c;}
/* A declaration's text, kept on it (VitaSurf): a value changed in place
   writes the attribute out again, every declaration of it, and each was
   read a character at a time to close what it left open; an element
   holding a theme's hundreds of variables did that for every one set.
   A declaration is replaced, not changed, so what is kept stays true. */
function declText(d){
 if(d[3]!==undefined)return d[3];
 var v=closeValue(d[1]);
 return d[3]=d[0]+':'+(v===null?' '+d[1]:/^\s*$/.test(v)?' ':' '+v)+(d[2]?' !'+d[2]:'')+';';}
CSSStyleDeclaration.prototype._d=function(){
 return this._e?styleOf(this._e):this._own||(this._rule?ruleDecls(this):(SH===null&&shInit(),this._own=newDecls()));};
function styleWrite(st,c,text){
 c.s=text===undefined?declsText(c):text;c.own=true;
 if(st._e){STYLE_PARSED.set(st._e,c);OWN_SET.call(st._e,'style',c.s);}
 else{st._own=c;if(st._rule){st._b=null;sheetDirty(st._rule);}}}
function styleGet(st,n){
 if(st._rule&&!st._own&&(st._reads=(st._reads|0)+1)<4)return ruleGet(st,n);
 var c=st._d(),at=c.ix.get(n);
 if(at!==undefined)return c.l[at][1];
 return c.l.length&&SH[n]?declsFold(c,n)||'':'';}
function styleSet(st,n,v,pr){
 if(v===null||(v=String(v))===''){styleDrop(st,n);return;}
 if(n.charCodeAt(0)!==45||n.charCodeAt(1)!==45){v=v.trim();if(v===''){styleDrop(st,n);return;}}
 var c=st._d(),k=c.l.length,s=c.s,i;
 if(!declsSet(c,n,v,pr,false))return;
 /* a new one that is part of no shorthand goes on the end, so the rest
    need not be written again */
 if(c.l.length===k+1&&(c.own||n.charCodeAt(1)===45&&n.charCodeAt(0)===45)&&!c.whole&&c.l[k][0]===n&&(n.charCodeAt(0)===45||!SH_OF[n])){
  /* not /\s+$/: that tries every space in 30 KB of attribute */
  i=s.length;
  while(i>0&&s.charCodeAt(i-1)<=32)i--;
  if(i<s.length)s=s.slice(0,i);
  if(s&&s.charAt(s.length-1)!==';')s+=';';
  k=c.own;styleWrite(st,c,s+(s?' ':'')+declText(c.l[c.l.length-1]));c.own=k;
  return;}
 styleWrite(st,c);}
function styleDrop(st,n){
 var c=st._d(),old=styleGet(st,n);
 if(c.l.length&&declsDrop(c,SH[n]?SH[n].concat(n):[n]))styleWrite(st,c);
 return old;}
function styleName(n){n=String(n);
 return n.charCodeAt(0)===45&&n.charCodeAt(1)===45?n:declName(n.toLowerCase());}
CSSStyleDeclaration.prototype.getPropertyValue=function(n){
 if(!this._e&&this._cs)return csValue(this,n);
 n=styleName(n);return n===null?'':styleGet(this,n);};
CSSStyleDeclaration.prototype.getPropertyPriority=function(n){
 if(!this._e&&this._cs)return '';
 n=styleName(n);if(n===null)return '';
 var c=this._d(),at=c.ix.get(n);
 if(at!==undefined)return c.l[at][2];
 return c.l.length&&SH[n]&&SH[n].every(function(x){var i=c.ix.get(x);return i!==undefined&&c.l[i][2];})?'important':'';};
function csRefuseCall(m,n){
 throw new DOMException("Failed to execute '"+m+"' on 'CSSStyleDeclaration': These styles are computed, "+
  "and therefore the '"+n+"' property is read-only.",'NoModificationAllowedError');}
CSSStyleDeclaration.prototype.setProperty=function(n,v,pr){
 if(!this._e&&this._cs)csRefuseCall('setProperty',n);
 n=styleName(n);if(n===null)return;
 if(pr===undefined||pr===null||pr==='')pr='';
 else if(String(pr).toLowerCase()==='important')pr='important';
 else return;
 styleSet(this,n,v,pr);};
CSSStyleDeclaration.prototype.removeProperty=function(n){
 if(!this._e&&this._cs)csRefuseCall('removeProperty',n);
 n=styleName(n);return n===null?'':styleDrop(this,n);};
CSSStyleDeclaration.prototype.item=function(i){
 if(!this._e&&this._cs)return csNames(this)[i>>>0]||'';
 var d=this._d().l[i>>>0];return d?d[0]:'';};
/* style[0] and on: getters on the prototype, made as far as the longest
   length any style has been asked for, since a loop over the indices
   reads that first */
var STYLE_INDEXED=0;
Object.defineProperty(CSSStyleDeclaration.prototype,'length',{configurable:true,
 get:function(){
  var n=!this._e&&this._cs?csNames(this).length:this._d().l.length;
  while(STYLE_INDEXED<n)(function(i){
   Object.defineProperty(CSSStyleDeclaration.prototype,i,{configurable:true,
    get:function(){
     if(!this._e&&this._cs)return csNames(this)[i];
     var d=this._d().l[i];return d?d[0]:undefined;}});})(STYLE_INDEXED++);
  return n;}});
Object.defineProperty(CSSStyleDeclaration.prototype,Symbol.iterator,{configurable:true,writable:true,
 value:Array.prototype[Symbol.iterator]});
Object.defineProperty(CSSStyleDeclaration.prototype,'cssText',{configurable:true,
 get:function(){if(!this._e&&this._cs)return '';var c=this._d();return c.own?c.s:declsText(c);},
 set:function(v){
  if(!this._e&&this._cs)throw new DOMException("Failed to set the 'cssText' property on 'CSSStyleDeclaration': "+
   "These styles are computed, and therefore read-only.",'NoModificationAllowedError');
  styleWrite(this,parseDecls(v,false));}});
Object.defineProperty(CSSStyleDeclaration.prototype,'parentRule',{configurable:true,
 get:function(){return this._rule||null;}});
/* The property names a declaration has members for: what libcss reads,
 * as Chrome names them, and -webkit-'s the same (VitaSurf). Some 170 that
 * libcss draws had no member, so style.fill, style.scale, style.rotate
 * or React's style.WebkitLineClamp made a property of the object and
 * changed nothing. Made by the first element's style that is read, as
 * most of a page's frames read none. */
var styleReady=false;
function styleInstall(){
 var keys=[],args=[],flags=[],a,i,n,camel;
 function add(k,n,f){keys.push(k);args.push(n);flags.push(f);}
 styleReady=true;
 a=('accent-color align-content align-items align-self all anchor-name animation animation-delay '+
 'animation-direction animation-duration animation-fill-mode animation-iteration-count animation-name '+
 'animation-play-state animation-timeline animation-timing-function appearance aspect-ratio '+
 'backdrop-filter backface-visibility background background-attachment background-blend-mode '+
 'background-clip background-color background-image background-origin background-position '+
 'background-position-x background-position-y background-repeat background-size block-size border '+
 'border-block border-block-color border-block-end border-block-end-color border-block-end-style '+
 'border-block-end-width border-block-start border-block-start-color border-block-start-style '+
 'border-block-start-width border-block-style border-block-width border-bottom border-bottom-color '+
 'border-bottom-left-radius border-bottom-right-radius border-bottom-style border-bottom-width '+
 'border-collapse border-color border-end-end-radius border-end-start-radius border-image '+
 'border-image-outset border-image-repeat border-image-slice border-image-source border-image-width '+
 'border-inline border-inline-color border-inline-end border-inline-end-color border-inline-end-style '+
 'border-inline-end-width border-inline-start border-inline-start-color border-inline-start-style '+
 'border-inline-start-width border-inline-style border-inline-width border-left border-left-color '+
 'border-left-style border-left-width border-radius border-right border-right-color border-right-style '+
 'border-right-width border-spacing border-start-end-radius border-start-start-radius border-style '+
 'border-top border-top-color border-top-left-radius border-top-right-radius border-top-style '+
 'border-top-width border-width bottom box-decoration-break box-shadow box-sizing break-after '+
 'break-before break-inside caption-side caret-color clear clip clip-path color color-scheme '+
 'column-count column-fill column-gap column-rule column-rule-color column-rule-style '+
 'column-rule-width column-span column-width columns contain contain-intrinsic-height '+
 'contain-intrinsic-size contain-intrinsic-width container container-name container-type content '+
 'content-visibility counter-increment counter-reset counter-set cursor direction display empty-cells '+
 'field-sizing fill fill-opacity fill-rule filter flex flex-basis flex-direction flex-flow flex-grow '+
 'flex-shrink flex-wrap float font font-family font-feature-settings font-kerning font-optical-sizing '+
 'font-size font-size-adjust font-stretch font-style font-synthesis font-variant font-variant-caps '+
 'font-variant-ligatures font-variant-numeric font-variation-settings font-weight forced-color-adjust '+
 'gap grid grid-area grid-auto-columns grid-auto-flow grid-auto-rows grid-column grid-column-end '+
 'grid-column-gap grid-column-start grid-gap grid-row grid-row-end grid-row-gap grid-row-start '+
 'grid-template grid-template-areas grid-template-columns grid-template-rows height hyphens '+
 'image-rendering initial-letter inline-size inset inset-block inset-block-end inset-block-start '+
 'inset-inline inset-inline-end inset-inline-start isolation justify-content justify-items '+
 'justify-self left letter-spacing line-break line-height list-style list-style-image '+
 'list-style-position list-style-type margin margin-block margin-block-end margin-block-start '+
 'margin-bottom margin-inline margin-inline-end margin-inline-start margin-left margin-right '+
 'margin-top mask mask-composite mask-image mask-mode mask-position mask-repeat mask-size '+
 'max-block-size max-height max-inline-size max-width min-block-size min-height min-inline-size '+
 'min-width mix-blend-mode object-fit object-position opacity order orphans outline outline-color '+
 'outline-offset outline-style outline-width overflow overflow-block overflow-clip-margin '+
 'overflow-inline overflow-wrap overflow-x overflow-y overscroll-behavior overscroll-behavior-x '+
 'overscroll-behavior-y padding padding-block padding-block-end padding-block-start padding-bottom '+
 'padding-inline padding-inline-end padding-inline-start padding-left padding-right padding-top '+
 'page-break-after page-break-before page-break-inside perspective perspective-origin place-content '+
 'place-items place-self pointer-events position position-anchor position-area position-try '+
 'position-try-fallbacks position-visibility print-color-adjust quotes resize right rotate row-gap '+
 'scale scroll-behavior scroll-margin scroll-margin-block scroll-margin-block-end '+
 'scroll-margin-block-start scroll-margin-bottom scroll-margin-inline scroll-margin-inline-end '+
 'scroll-margin-inline-start scroll-margin-left scroll-margin-right scroll-margin-top scroll-padding '+
 'scroll-padding-block scroll-padding-block-end scroll-padding-block-start scroll-padding-bottom '+
 'scroll-padding-inline scroll-padding-inline-end scroll-padding-inline-start scroll-padding-left '+
 'scroll-padding-right scroll-padding-top scroll-snap-align scroll-snap-stop scroll-snap-type '+
 'scrollbar-color scrollbar-gutter scrollbar-width shape-image-threshold shape-margin shape-outside '+
 'shape-rendering speak stroke stroke-dasharray stroke-dashoffset stroke-linecap stroke-linejoin '+
 'stroke-miterlimit stroke-opacity stroke-width tab-size table-layout text-align text-align-last '+
 'text-decoration text-decoration-color text-decoration-line text-decoration-skip-ink '+
 'text-decoration-style text-decoration-thickness text-emphasis text-emphasis-color '+
 'text-emphasis-position text-emphasis-style text-indent text-orientation text-overflow text-rendering '+
 'text-shadow text-size-adjust text-transform text-underline-offset text-underline-position text-wrap '+
 'text-wrap-mode text-wrap-style top touch-action transform transform-origin transform-style '+
 'transition transition-behavior transition-delay transition-duration transition-property '+
 'transition-timing-function translate unicode-bidi user-select vertical-align view-transition-class '+
 'view-transition-name visibility white-space white-space-collapse widows width will-change word-break '+
 'word-spacing word-wrap writing-mode z-index zoom').split(' ');
 for(i=0;i<a.length;i++){n=a[i];camel=camelOf(n);
  add(camel,ST_ALIAS[n]||n,5);
  if(camel!==n)add(n,ST_ALIAS[n]||n,1);}
 a=('align-content align-items align-self animation animation-delay animation-direction '+
 'animation-duration animation-fill-mode animation-iteration-count animation-name animation-play-state '+
 'animation-timing-function appearance backface-visibility background-clip background-origin '+
 'background-size border-bottom-left-radius border-bottom-right-radius border-image border-radius '+
 'border-top-left-radius border-top-right-radius box-align box-decoration-break box-direction box-flex '+
 'box-ordinal-group box-orient box-pack box-reflect box-shadow box-sizing clip-path column-count '+
 'column-gap column-rule column-rule-color column-rule-style column-rule-width column-span '+
 'column-width columns filter flex flex-basis flex-direction flex-flow flex-grow flex-shrink flex-wrap '+
 'font-feature-settings font-smoothing justify-content line-break line-clamp locale margin-after '+
 'margin-before margin-end margin-start mask mask-box-image mask-box-image-outset '+
 'mask-box-image-repeat mask-box-image-slice mask-box-image-source mask-box-image-width mask-clip '+
 'mask-composite mask-image mask-origin mask-position mask-position-x mask-position-y mask-repeat '+
 'mask-size opacity order padding-after padding-before padding-end padding-start perspective '+
 'perspective-origin print-color-adjust shape-image-threshold shape-margin shape-outside '+
 'tap-highlight-color text-emphasis text-emphasis-color text-emphasis-position text-emphasis-style '+
 'text-fill-color text-orientation text-security text-size-adjust text-stroke text-stroke-color '+
 'text-stroke-width transform transform-origin transform-style transition transition-delay '+
 'transition-duration transition-property transition-timing-function user-drag user-modify user-select '+
 'writing-mode').split(' ');
 for(i=0;i<a.length;i++){n='-webkit-'+a[i];camel=camelOf(n);
  add('w'+camel.slice(1),declName(n),1);add(camel,declName(n),1);add(n,declName(n),1);}
 add('cssFloat','float',5);
 /* each a getter and setter made in C that pass the property's name to
    these (__vitaAccessors, vita/js/ifaces.c): a closure pair for each of
    four hundred names was a tenth of the prelude */
 NV.__vitaAccessors(CSSStyleDeclaration.prototype,keys,args,
  declRead,declWrite,flags);}
W.CSSStyleDeclaration=CSSStyleDeclaration;
/* One object an element, as [SameObject] has it; the state is the
 * attribute. */
var STYLE_OBJ=new WeakMap();
Object.defineProperty(P,'style',{configurable:true,
 get:function(){var s=STYLE_OBJ.get(this);
  if(s===undefined){if(!styleReady)styleInstall();s=new CSSStyleDeclaration(this);STYLE_OBJ.set(this,s);}
  return s;},
 set:function(v){this.style.cssText=v;}});

/* --- the style sheet interfaces ----------------------------------------- */
/* A sheet's rules as script sees them (VitaSurf). The rules are read from
 * the sheet's text when first asked for; insertRule(), deleteRule(),
 * replaceSync() and a rule's style change that list, and the list is
 * written back to the engine as text once the task that changed it ends,
 * so a library adding a thousand rules one at a time costs one parse.
 * Emotion, which MUI uses, and styled-components in production style a
 * page this way and nothing else: with insertRule doing nothing, those
 * pages had no styles at all. */
/* the end of a string that begins at i with the quote q: the index past
   its closing quote, or past the end if it has none; a backslash is
   looked for only up to the quote, so a sheet of many strings is not
   read to its end for each */
function cssStrEnd(t,i,q){
 var n=t.length,qs=q===34?'"':"'",j,b;
 for(i++;;){j=t.indexOf(qs,i);if(j<0)return n+1;
  b=j-i<64?-1:t.slice(i,j).indexOf('\\');
  if(b<0&&j-i<64)for(var k=i;k<j;k++)if(t.charCodeAt(k)===92){b=k-i;break;}
  if(b<0)return j+1;
  i+=b+2;}}
/* The scanners below jump from one character that matters to the next
   with a global expression's test() (VitaSurf), where they read every
   character and cssStrip built its result one character at a time: a
   page's script reading the cssRules of 1 MB of inline STYLEs spent some
   8 s of Amazon's load there in build 832's log. What follows a backslash is
   none that matters: the quotes of Tailwind's .content-\[\'\'\] had been a
   string's, and the sheet without a rule from there. */
var CSS_STRIP=/\/\*|["'\\]/g,CSS_SPLIT=/["'{};\\]/g,CSS_DECL=/["'()[\]{};\\]/g;
function cssStrip(t){
 /* comments out, strings kept */
 if(t.indexOf('/*')<0)return t;
 var o='',i=0,last=0,n=t.length,re=CSS_STRIP,c,e;
 re.lastIndex=0;
 while(re.test(t)){i=re.lastIndex-1;c=t.charCodeAt(i);
  if(c===92){re.lastIndex=i+2;continue;}
  if(c===42){i--;o+=t.slice(last,i);e=t.indexOf('*/',i+2);last=e<0?n:e+2;
   if(e<0)break;re.lastIndex=last;continue;}
  e=cssStrEnd(t,i,c);if(e>n)break;re.lastIndex=e;}
 if(last===0)return t;
 return last<n?o+t.slice(last):o;}
function cssSplit(t){
 /* the top-level rules of a sheet or a block, as text */
 var out=[],n=t.length,start=0,depth=0,re=CSS_SPLIT,i,c,r;
 re.lastIndex=0;
 while(re.test(t)){i=re.lastIndex-1;c=t.charCodeAt(i);
  if(c===34||c===39){i=cssStrEnd(t,i,c);if(i>=n)break;re.lastIndex=i;continue;}
  if(c===92){re.lastIndex=i+2;continue;}
  if(c===123)depth++;
  else if(c===125){if(depth>0)depth--;if(depth===0){r=t.slice(start,i+1).trim();if(r)out.push(r);start=i+1;}}
  else if(depth===0){r=t.slice(start,i+1).trim();if(r.length>1)out.push(r);start=i+1;}}
 /* the last may be left open: the end closes it */
 if(depth>0&&start<n&&(r=t.slice(start).trim()))out.push(r+'}'.repeat(depth));
 return out;}
/* where a rule's block starts, or -1: not at a brace that is in a string or
   escaped, as in an @import of a data: address with rules in it */
function cssBrace(t){
 var i=t.indexOf('{'),k=0,c;
 if(i<0||!/["'\\]/.test(t.slice(0,i)))return i;
 for(;k<t.length;k++){c=t.charCodeAt(k);
  if(c===123)return k;
  if(c===92)k++;
  else if(c===34||c===39)k=cssStrEnd(t,k,c)-1;}
 return -1;}
function cssDecls(body){
 /* declarations in order: [name, value, important] */
 var out=[],n=body.length,start=0,depth=0,re=CSS_DECL,i,c,p,k,name,v,imp,m;
 re.lastIndex=0;
 for(;;){
  if(re.test(body)){i=re.lastIndex-1;c=body.charCodeAt(i);
   if(c===92){re.lastIndex=i+2;continue;}
   if(c===34||c===39){i=cssStrEnd(body,i,c);if(i>=n)i=-1;else{re.lastIndex=i;continue;}}
   else if(c===40||c===123||c===91){depth++;continue;}
   else if(c===41||c===125||c===93){depth--;continue;}
   else if(depth!==0)continue;}
  else i=-1;
  p=i<0?body.slice(start):body.slice(start,i);start=i+1;
  k=p.indexOf(':');
  if(k>=0){name=p.slice(0,k).trim();
   if(name){v=p.slice(k+1).trim();imp=false;
    if(v.indexOf('!')>=0&&(m=/!\s*important\s*$/i.exec(v))){imp=true;v=v.slice(0,m.index).trim();}
    if(name.charCodeAt(0)!==45||name.charCodeAt(1)!==45)name=name.toLowerCase();
    out.push([name,v,imp]);}}
  if(i<0)break;}
 return out;}
function camelToDash(p){return p==='cssFloat'?'float':p.replace(/[A-Z]/g,function(c){return '-'+c.toLowerCase();}).replace(/^(webkit|moz|ms)-/,'-$1-');}
/* An @font-face rule's descriptors, which are no properties, read from its
   text when first asked for (VitaSurf). */
function RuleStyle(rule,body){this._rule=rule;this._b=body||'';this._dd=null;}
Object.defineProperty(RuleStyle.prototype,'_d',{configurable:true,
 get:function(){var d=this._dd;if(d===null){d=this._dd=cssDecls(this._b);this._b='';}return d;},
 set:function(v){this._dd=v;this._b='';}});
RuleStyle.prototype.getPropertyValue=function(p){p=String(p);
 for(var i=this._d.length-1;i>=0;i--)if(this._d[i][0]===p||this._d[i][0]===p.toLowerCase())return this._d[i][1];return '';};
RuleStyle.prototype.getPropertyPriority=function(p){
 for(var i=this._d.length-1;i>=0;i--)if(this._d[i][0]===String(p))return this._d[i][2]?'important':'';return '';};
RuleStyle.prototype.setProperty=function(p,v,pri){p=String(p);if(p.slice(0,2)!=='--')p=p.toLowerCase();
 v=v==null?'':String(v);
 if(v===''){this.removeProperty(p);return;}
 var imp=String(pri||'').toLowerCase()==='important';
 for(var i=0;i<this._d.length;i++)if(this._d[i][0]===p){this._d[i][1]=v;this._d[i][2]=imp;this._d[i][3]=undefined;sheetDirty(this._rule);return;}
 this._d.push([p,v,imp]);sheetDirty(this._rule);};
RuleStyle.prototype.removeProperty=function(p){p=String(p);var old=this.getPropertyValue(p);
 var before=this._d.length;this._d=this._d.filter(function(d){return d[0]!==p;});
 if(this._d.length!==before)sheetDirty(this._rule);return old;};
RuleStyle.prototype.item=function(i){return this._d[i]?this._d[i][0]:'';};
Object.defineProperty(RuleStyle.prototype,'length',{configurable:true,get:function(){return this._d.length;}});
Object.defineProperty(RuleStyle.prototype,'cssText',{configurable:true,
 get:function(){return this._d.map(function(d){return d[0]+': '+d[1]+(d[2]?' !important':'')+';';}).join(' ');},
 set:function(v){this._d=cssDecls(String(v));sheetDirty(this._rule);}});
Object.defineProperty(RuleStyle.prototype,'parentRule',{configurable:true,get:function(){return this._rule;}});
/* style.color = 'red' on a rule, as on an element; one handler for
   every rule, where each had been given two closures of its own */
var RULE_STYLE_TRAPS={get:function(t,k){if(typeof k==='string'&&!(k in t)&&/^[a-zA-Z]+$/.test(k))return t.getPropertyValue(camelToDash(k));return t[k];},
 set:function(t,k,v){if(typeof k==='string'&&!(k in t)&&/^[a-zA-Z]+$/.test(k)){t.setProperty(camelToDash(k),v);return true;}t[k]=v;return true;}};
function ruleStyleProxy(rs){return new Proxy(rs,RULE_STYLE_TRAPS);}
function CSSRule(){this.parentRule=null;this.parentStyleSheet=null;}
CSSRule.STYLE_RULE=1;CSSRule.CHARSET_RULE=2;CSSRule.IMPORT_RULE=3;CSSRule.MEDIA_RULE=4;
CSSRule.FONT_FACE_RULE=5;CSSRule.PAGE_RULE=6;CSSRule.KEYFRAMES_RULE=7;CSSRule.KEYFRAME_RULE=8;
CSSRule.NAMESPACE_RULE=10;CSSRule.COUNTER_STYLE_RULE=11;CSSRule.SUPPORTS_RULE=12;
CSSRule.FONT_FEATURE_VALUES_RULE=14;
['COUNTER_STYLE_RULE','FONT_FEATURE_VALUES_RULE','STYLE_RULE','CHARSET_RULE','IMPORT_RULE','MEDIA_RULE','FONT_FACE_RULE','PAGE_RULE','KEYFRAMES_RULE',
 'KEYFRAME_RULE','NAMESPACE_RULE','SUPPORTS_RULE'].forEach(function(k){CSSRule.prototype[k]=CSSRule[k];});
/* The kinds of rule, each an interface under another (VitaSurf). */
CSSRule.prototype._kind=0;
Object.defineProperty(CSSRule.prototype,'type',{configurable:true,enumerable:true,
 get:function(){return this._kind;}});
function ruleKind(name,base,type){
 var C=W[name]=function(){};
 C.prototype=Object.create(base.prototype,{constructor:{value:C,writable:true,configurable:true}});
 if(type)C.prototype._kind=type;
 return C;}
var CSSStyleRule=ruleKind('CSSStyleRule',CSSRule,1),CSSGroupingRule=ruleKind('CSSGroupingRule',CSSRule),
 CSSConditionRule=ruleKind('CSSConditionRule',CSSGroupingRule),CSSKeyframesRule=ruleKind('CSSKeyframesRule',CSSRule,7),
 /* the at-rules with a block of rules, and those with one of declarations or
    of descriptors, by their names */
 RULE_GROUPS={media:ruleKind('CSSMediaRule',CSSConditionRule,4),
  supports:ruleKind('CSSSupportsRule',CSSConditionRule,12),
  container:ruleKind('CSSContainerRule',CSSConditionRule),
  layer:ruleKind('CSSLayerBlockRule',CSSGroupingRule),
  scope:ruleKind('CSSScopeRule',CSSGroupingRule),
  'starting-style':ruleKind('CSSStartingStyleRule',CSSGroupingRule)},
 RULE_STYLES={page:ruleKind('CSSPageRule',CSSGroupingRule,6),margin:ruleKind('CSSMarginRule',CSSRule),
  frame:ruleKind('CSSKeyframeRule',CSSRule,8),declarations:ruleKind('CSSNestedDeclarations',CSSRule),
  'position-try':ruleKind('CSSPositionTryRule',CSSRule)},
 RULE_DESCS={'font-face':ruleKind('CSSFontFaceRule',CSSRule,5),
  property:ruleKind('CSSPropertyRule',CSSRule),'counter-style':ruleKind('CSSCounterStyleRule',CSSRule,11),
  'view-transition':ruleKind('CSSViewTransitionRule',CSSRule),
  'font-feature-values':ruleKind('CSSFontFeatureValuesRule',CSSRule),
  'font-palette-values':ruleKind('CSSFontPaletteValuesRule',CSSRule)},
 CSSImportRule=ruleKind('CSSImportRule',CSSRule,3),CSSNamespaceRule=ruleKind('CSSNamespaceRule',CSSRule,10),
 CSSLayerStatementRule=ruleKind('CSSLayerStatementRule',CSSRule);
/* A style rule's declarations (VitaSurf): the declaration block an element's
   style has, on the rule's text, read when something first asks. Values had
   been what the sheet's author wrote, and font-size was not found under
   font. The engine is given the text as it was until a script writes. */
function ruleStyle(rule,body){
 if(!styleReady)styleInstall();
 var s=new CSSStyleDeclaration();s._rule=rule;s._b=body;return s;}
/* its declarations; what follows a nested rule is not among them */
function ruleDecls(st){
 var b=st._b,c;
 if(b.indexOf('{')>=0)b=nestSplit(b)[0];
 c=st._own=parseDecls(b,false);c.own=false;
 return c;}
/* One property of a rule nothing has read, from the declarations that bear on
   it alone: a script that looks through a sheet for one had every value of
   every rule put in its one form, 120 us a rule natively and not 7. */
function ruleGet(st,n){
 var b=st._b,l=st._l,own,t='',i,a,c;
 if(SH===null)shInit();
 if(!l){if(b.indexOf('{')>=0)b=nestSplit(b)[0];l=st._l=cssDecls(b);}
 own=SH[n];
 for(i=0;i<l.length;i++){a=styleAttrName(l[i][0]);
  if(a===n||a!==null&&(SH[a]&&(SH[a].indexOf(n)>=0||own&&SH[a].some(function(x){return own.indexOf(x)>=0;}))||
    own&&own.indexOf(a)>=0))t+=l[i][0]+':'+l[i][1]+(l[i][2]?'!important':'')+';';}
 if(t==='')return '';
 c=new CSSStyleDeclaration();c._own=parseDecls(t,false);
 return styleGet(c,n);}
/* a block of declarations and rules in its parts: whether each is a rule, and
   its text; declarations with nothing between them are one */
function blockParts(b){
 var out=[],n=b.length,start=0,i=0,c,e,t;
 function put(rule,end){
  t=b.slice(start,end).trim();start=end;
  if(t===''||t===';')return;
  if(!rule&&out.length&&!out[out.length-1][0])out[out.length-1][1]+=t;else out.push([rule,t]);}
 for(;i<n;i++){c=b.charCodeAt(i);
  if(c===34||c===39)i=cssStrEnd(b,i,c)-1;
  else if(c===92)i++;
  else if(c===40){e=bracketEnd(b,i,'(',')');if(e<0)break;i=e;}
  else if(c===59)put(/^\s*@/.test(b.slice(start,i)),i+1);
  else if(c===123){e=bracketEnd(b,i,'{','}');if(e<0)e=n-1;
   /* a custom property may have braces in its value */
   if(!/^\s*--/.test(b.slice(start,i)))put(true,e+1);
   i=e<i?i:Math.max(i,e);}}
 put(/^\s*@/.test(b.slice(start)),n);
 return out;}
function nestSplit(b){
 var l=blockParts(b),d='';
 if(l.length&&!l[0][0])d=l.shift()[1];
 return [d,l.map(function(x){return x[1];}).join('\n')];}
Object.defineProperty(CSSStyleRule.prototype,'style',{configurable:true,enumerable:true,
 get:function(){return this._st||(this._st=ruleStyle(this,this._body||''));},
 set:function(v){this.style.cssText=v;}});
/* A selector as a rule gives it back (VitaSurf), in CSSOM's one form for
   what may be written many ways, as Chrome has it: "a > b, c", names in
   lower case, "::before", [x="y"], nth-child(2n+1). A script looks its rule
   up by this text. The sheet the engine reads keeps what was written. */
var SEL_NAME=/(?:[-\w]|[^\x00-\x7f]|\\(?:[0-9a-f]{1,6}\s?|[^\n]))+/iy,
 SEL_LISTS=/^(?:is|not|where|has|host|host-context|slotted|matches|cue|-webkit-any)$/,
 SEL_NTH=/^nth-(?:last-)?(?:child|of-type)$/,
 SEL_ANB=/^\s*(?:(even|odd)|([+-]?\d*)n(?:\s*([+-])\s*(\d+))?|([+-]?\d+))\s*(?:of\s+([^]*))?$/i;
function selNth(t){
 var m=SEL_ANB.exec(t),a,b,o;
 if(!m)return t.trim();
 if(m[1]){a=2;b=m[1].toLowerCase()==='odd'?1:0;}
 else if(m[5]!==undefined){a=0;b=+m[5];}
 else{a=m[2]===''||m[2]==='+'?1:m[2]==='-'?-1:+m[2];b=m[3]?+(m[3]+m[4]):0;}
 o=a===0?''+(b||0):(a===1?'':a===-1?'-':a)+'n'+(b>0?'+'+b:b<0?b:'');
 return m[6]?o+' of '+selText(m[6]):o;}
function bracketEnd(t,i,open,close){	/* the bracket that closes the one at i */
 for(var n=t.length,d=0,c;i<n;i++){c=t[i];
  if(c==='\\')i++;
  else if(c==='"'||c==="'")i=cssStrEnd(t,i,c.charCodeAt(0))-1;
  else if(c===open)d++;
  else if(c===close&&--d===0)return i;}
 return -1;}
function selAttr(t){
 var m=/^\s*([^\s~|^$*=]+)\s*(?:([~|^$*]?=)\s*("(?:[^"\\]|\\[^])*"|'(?:[^'\\]|\\[^])*'|[^\s"']+)\s*([is])?\s*)?$/i.exec(t),v;
 if(!m)return '['+t+']';
 v=m[3];
 if(v!==undefined){
  if(/^["']/.test(v))v=v.slice(1,-1);
  v='"'+v.replace(/\\(["'\\])/g,'$1').replace(/["\\]/g,'\\$&')+'"';}
 return '['+m[1].toLowerCase()+(m[2]?m[2]+v+(m[4]?' '+m[4].toLowerCase():''):'')+']';}
function selText(t){
 var o='',i=0,n=t.length,c,m,e,k,gap=false,fresh=true;
 /* gap: white space since the last part; fresh: nothing of a compound yet */
 function part(x){if(gap&&!fresh)o+=' ';gap=false;fresh=false;o+=x;}
 function name(){SEL_NAME.lastIndex=i;m=SEL_NAME.exec(t);if(m)i=SEL_NAME.lastIndex;return m?m[0]:null;}
 while(i<n){c=t[i];
  if(c===' '||c==='\n'||c==='\t'||c==='\r'||c==='\f'){gap=true;i++;continue;}
  if(c===','){o+=', ';i++;gap=false;fresh=true;continue;}
  if(c==='>'||c==='+'||c==='~'){o+=(fresh?'':' ')+c+' ';i++;gap=false;fresh=true;continue;}
  if(c==='.'||c==='#'){i++;k=name();if(k===null)return t;part(c+k);continue;}
  if(c==='['){e=bracketEnd(t,i,'[',']');if(e<0)return t;part(selAttr(t.slice(i+1,e)));i=e+1;continue;}
  if(c===':'){
   i++;k=':';if(t[i]===':'){k='::';i++;}
   e=name();if(e===null)return t;
   e=e.toLowerCase();
   if(/^(?:before|after|first-line|first-letter)$/.test(e))k='::';
   if(t[i]==='('){
    m=bracketEnd(t,i,'(',')');if(m<0)return t;
    c=t.slice(i+1,m);i=m+1;
    e+='('+(SEL_NTH.test(e)?selNth(c):SEL_LISTS.test(e)?selText(c):c.trim().replace(/\s+/g,' '))+')';}
   part(k+e);continue;}
  if(c==='*'){i++;
   if(t[i]==='|'){i++;continue;}
   part(/[.#:[]/.test(t[i]||' ')?'':'*');continue;}
  if(c==='&'){i++;part('&');continue;}
  k=name();if(k===null)return t;
  part(k.indexOf('\\')<0?k.toLowerCase():k);}
 return o;}
/* an accessor, as a browser's is, so that setting it marks the sheet
   changed like every other change to a rule */
Object.defineProperty(CSSStyleRule.prototype,'selectorText',{configurable:true,
 get:function(){
  var t=this._sel;
  if(t===undefined)return '';
  if(this._selOf!==t){this._selOf=t;this._selIs=selText(t);
   if(this.parentRule&&nestedIn(this))this._selIs=topSplit(this._selIs,true).map(function(x){
    return x.indexOf('&')<0?'& '+x:x;}).join(', ');}
  return this._selIs;},
 set:function(v){this._sel=String(v);sheetDirty(this);}});
/* The rules in a rule, made when something first asks. In a style rule, at any
   depth, declarations may stand among them, which are a rule of their own. */
function inStyle(r){
 for(;r;r=r.parentRule)if(r instanceof CSSStyleRule||r instanceof RULE_GROUPS.scope)return true;
 return false;}
/* directly in a style rule, whatever conditions are between */
function nestedIn(r){
 for(r=r.parentRule;r&&!(r instanceof RULE_GROUPS.scope);r=r.parentRule)if(r instanceof CSSStyleRule)return true;
 return false;}
function ruleKids(r){
 var l=r._kids;
 if(l)return l;
 l=r instanceof CSSStyleRule?blockParts(nestSplit(r._body)[1]):r instanceof RULE_STYLES.page?
  blockParts(nestSplit(r._in)[1]):inStyle(r)?blockParts(r._in):cssSplit(r._in).map(function(x){return [true,x];});
 return r._kids=ruleList(l.map(function(x){return x[0]?makeRule(x[1],r.parentStyleSheet,r):
  styleBlock('declarations',x[1],r.parentStyleSheet,r);}).filter(Boolean));}
[CSSGroupingRule,CSSStyleRule,CSSKeyframesRule].forEach(function(C){
 Object.defineProperty(C.prototype,'cssRules',{configurable:true,enumerable:true,
  get:function(){return ruleKids(this);}});});
[CSSGroupingRule,CSSStyleRule].forEach(function(C){
 C.prototype.insertRule=function insertRule(text,index){
  return rulesInsert(ruleKids(this),this.parentStyleSheet,this,text,index);};
 C.prototype.deleteRule=function deleteRule(index){
  rulesDelete(ruleKids(this),index,'CSS'+(this instanceof CSSStyleRule?'Style':'Grouping')+'Rule');sheetDirty(this);};});
/* What the engine is given back for a rule: its text as it was written, or
   put together again once a script has changed it or what is in it. */
function ruleRaw(r){
 var b,st=r._st,l;
 if(!r._mod)return r instanceof CSSStyleRule?r._sel+'{'+r._body+'}':r._text;
 if(r instanceof CSSStyleRule){b=nestSplit(r._body);
  return r._sel+'{'+(st&&st._b===null?st.cssText:b[0]+(b[0]?';':''))+(r._kids?rawAll(r._kids):b[1])+'}';}
 if(st)b=st._b===null?st.cssText:st._b;
 if(r instanceof RULE_STYLES.declarations)return b;
 if(r instanceof RULE_STYLES.page)b=(st&&st._b===null?st.cssText:nestSplit(r._in)[0]+';')+rawAll(ruleKids(r));
 else if(!st)b=r._dt?r._dt.cssText:rawAll(ruleKids(r));
 return ruleHead(r,true)+'{'+b+'}';}
function rawAll(l){return AP.map.call(l,ruleRaw).join('\n');}
/* the part of an at-rule before its block, as written or as told */
function ruleHead(r,raw){
 var n=r._at,c=r._cond;
 if(r instanceof RULE_STYLES.frame)return c;
 if(r instanceof CSSKeyframesRule)return '@'+n+' '+cssIdent(r._name);
 if(n==='media')c=r.media.mediaText;
 else if(!raw&&n==='container')c=condText(c);
 return '@'+n+(c?' '+c:'');}
/* a container's condition with its spaces where Chrome has them */
function condText(c){
 return c.replace(/\(\s*([-\w]+)\s*:\s*/g,'($1: ').replace(/\s*([<>]=?|=)\s*/g,' $1 ').replace(/\s+/g,' ').replace(/\s*\)/g,')').trim();}
/* a name as an identifier, its odd characters escaped */
function cssIdent(n){return n.replace(/[^-\w\u0080-\uffff]/g,'\\$&').replace(/^(-?)(\d)/,function(m,a,b){return a+'\\3'+b+' ';});}
function ruleBlock(head,l){
 return head+' {\n'+l.map(function(x){return '  '+x+'\n';}).join('')+'}';}
function textAll(l){return AP.map.call(l,function(x){return x.cssText;});}
Object.defineProperty(CSSRule.prototype,'cssText',{configurable:true,enumerable:true,
 set:function(v){},get:function(){return ruleText(this);}});
function ruleText(r){
 var b,l,st=r._st,h;
 if(r instanceof CSSStyleRule){
  /* one whose style nothing has read is told from its text alone: a
     session recorder reads every rule's so, and it is ten times the work
     to put each value in its one form */
  if(st&&st._own)b=st.cssText;
  else{b=r._body;if(b.indexOf('{')>=0)b=nestSplit(b)[0];
   b=cssDecls(b).map(function(d){
    return d[0]+': '+(d[1]==='0'&&ST_LENP.test(d[0])?'0px':d[1])+(d[2]?' !important':'')+';';}).join(' ');
   if(b.indexOf('url(')>=0)b=b.replace(/url\(\s*([^"')\s][^)]*?)\s*\)/g,'url("$1")');}
  if(r._kids?r._kids.length:r._body.indexOf('{')>=0&&ruleKids(r).length){
   l=textAll(r._kids);if(b)l.unshift(b);
   return ruleBlock(r.selectorText,l);}
  return r.selectorText+' {'+(b?' '+b+' ':' ')+'}';}
 if(r instanceof RULE_STYLES.declarations)return r.style.cssText;
 h=ruleHead(r,false);
 if(r instanceof CSSKeyframesRule)return ruleBlock(h,textAll(ruleKids(r))).replace('{','{ ');
 if(r instanceof RULE_STYLES.page){
  b=[r.style.cssText].concat(textAll(ruleKids(r))).filter(Boolean).join(' ');return h+' { '+(b?b+' ':'')+'}';}
 if(r._dt){
  if(r._at==='font-feature-values'&&!r._mod)b=cssSplit(r._dt._b||'').map(function(x){
   var i=x.indexOf('{');
   return x.slice(0,i).trim()+' { '+cssDecls(x.slice(i+1,-1)).map(function(d){return d[0]+': '+d[1]+';';}).join(' ')+' }';}).join(' ');
  else if(r._at==='font-face')b=r._dt._d.map(function(d){
   return d[0]+': '+(d[0]==='src'?d[1].replace(/url\(\s*([^"')\s][^)]*?)\s*\)/gi,'url("$1")').replace(/'([^']*)'/g,'"$1"'):
    d[0]==='font-family'?canonFamily(d[1]):d[1])+';';}).join(' ');
  else b=r._dt.cssText;
  return h+' { '+(b?b+' ':'')+'}';}
 if(r._in!==undefined&&r instanceof CSSGroupingRule)return ruleBlock(h,textAll(ruleKids(r)));
 if(r.style){b=r.style.cssText;return h+' { '+(b?b+' ':'')+'}';}
 return r._told||r._text;}
/* a rule of declarations: a keyframe, a page, what stands among nested rules */
function styleBlock(kind,body,sheet,parent,cond){
 var r=new RULE_STYLES[kind]();
 r.parentStyleSheet=sheet;r.parentRule=parent;r._in=body;r._cond=cond||'';
 r._text=kind==='declarations'?body:cond+'{'+body+'}';
 return r;}
Object.keys(RULE_STYLES).forEach(function(k){
 Object.defineProperty(RULE_STYLES[k].prototype,'style',{configurable:true,enumerable:true,
  get:function(){return this._st||(this._st=ruleStyle(this,
   k==='frame'?cssDecls(this._in).filter(function(d){return !d[2];}).map(function(d){return d[0]+':'+d[1];}).join(';'):this._in));},
  set:function(v){this.style.cssText=v;}});});
function member(C,name,get,set){
 Object.defineProperty(C.prototype,name,{configurable:true,enumerable:true,get:get,set:set||undefined});}
/* where in a layout the frame is: from and to are 0% and 100% */
function keyText(t){
 var l=String(t).split(',').map(function(x){x=x.trim().toLowerCase();
  x=x==='from'?'0%':x==='to'?'100%':x;
  return /^\+?(?:\d+\.?\d*|\.\d+)%$/.test(x)&&parseFloat(x)<=100?parseFloat(x)+'%':null;});
 return l.indexOf(null)<0?l.join(', '):null;}
member(RULE_STYLES.frame,'keyText',function(){return this._cond;},function(v){
 var k=keyText(v);
 if(k===null)throw new DOMException("Failed to set the 'keyText' property on 'CSSKeyframeRule': The key '"+v+"' is invalid and cannot be parsed",'SyntaxError');
 this._cond=k;sheetDirty(this);});
member(RULE_STYLES.margin,'name',function(){return this._at;});
member(RULE_STYLES.page,'selectorText',function(){return this._cond;},function(v){this._cond=String(v).trim();sheetDirty(this);});
member(RULE_STYLES['position-try'],'name',function(){return this._cond;});
member(CSSKeyframesRule,'name',function(){return this._name;},function(v){this._name=String(v);sheetDirty(this);});
member(CSSKeyframesRule,'length',function(){return ruleKids(this).length;});
CSSKeyframesRule.prototype.appendRule=function(text){
 var k=frameRule(String(text).trim(),this);
 if(k){AP.push.call(ruleKids(this),k);sheetDirty(this);}};
function frameAt(r,key){
 var l=ruleKids(r),k=keyText(key),i;
 for(i=l.length-1;i>=0&&l[i]._cond!==k;i--);
 return i;}
CSSKeyframesRule.prototype.findRule=function(key){return ruleKids(this)[frameAt(this,key)]||null;};
CSSKeyframesRule.prototype.deleteRule=function(key){
 var i=frameAt(this,key);if(i>=0){AP.splice.call(ruleKids(this),i,1);sheetDirty(this);}};
function frameRule(t,parent){
 var b=cssBrace(t),k=b<0?null:keyText(t.slice(0,b));
 return k===null?null:styleBlock('frame',t.slice(b+1,t.lastIndexOf('}')),parent.parentStyleSheet,parent,k);}
member(CSSConditionRule,'conditionText',function(){
 return this._at==='media'?this.media.mediaText:this._at==='container'?condText(this._cond):this._cond;});
member(RULE_GROUPS.media,'media',function(){return this._ml||(this._ml=new MediaList(this._cond,null,this));},
 function(v){this.media.mediaText=v;});
var CONTAINER_NAME=/^(?!(?:not|and|or|style|scroll-state)\b)-?[_a-z\u0080-\uffff][-\w\u0080-\uffff]*(?=\s|$)/i;
member(RULE_GROUPS.container,'containerName',function(){var m=CONTAINER_NAME.exec(this._cond);return m?m[0]:'';});
member(RULE_GROUPS.container,'containerQuery',function(){return condText(this._cond.replace(CONTAINER_NAME,''));});
member(RULE_GROUPS.container,'conditions',function(){
 return this._cl||(this._cl=Object.freeze([Object.freeze({name:this.containerName,query:this.containerQuery})]));});
member(RULE_GROUPS.layer,'name',function(){return this._cond;});
function scopeEdge(r,end){
 var c=r._cond,e=c.charAt(0)==='('?bracketEnd(c,0,'(',')'):-1,m;
 if(!end)return e<0?null:selText(c.slice(1,e));
 m=/^\s*to\s*\(([^]*)\)\s*$/i.exec(c.slice(e+1));return m?selText(m[1]):null;}
member(RULE_GROUPS.scope,'start',function(){return scopeEdge(this,false);});
member(RULE_GROUPS.scope,'end',function(){return scopeEdge(this,true);});
member(RULE_DESCS['font-face'],'style',function(){return this._dt;});
member(RULE_DESCS.property,'name',function(){return this._cond;});
[['property','syntax inherits initial-value'],['view-transition','navigation types'],
 ['font-palette-values','font-family base-palette override-colors'],
 ['counter-style','system symbols additive-symbols negative prefix suffix range pad speak-as fallback']].forEach(function(k){
 k[1].split(' ').forEach(function(d){
  member(RULE_DESCS[k[0]],d.replace(/-(.)/g,function(m,c){return c.toUpperCase();}),function(){
   var v=this._dt.getPropertyValue(d);
   return d==='syntax'?v.replace(/^["']|["']$/g,''):d==='inherits'?v.toLowerCase()==='true':
    d==='initial-value'?v||null:d==='types'?v&&v!=='none'?v.split(/\s+/):[]:v;},
   /* a counter style's may be written; its style tells the sheet */
   k[0]==='counter-style'?function(v){this._dt.setProperty(d,String(v));}:undefined);});});
member(RULE_DESCS['counter-style'],'name',function(){return this._cond;},function(v){this._cond=String(v);sheetDirty(this);});
member(RULE_DESCS['font-palette-values'],'name',function(){return this._cond;});
member(RULE_DESCS['font-feature-values'],'fontFamily',function(){return this._cond;},function(v){this._cond=String(v);sheetDirty(this);});
member(CSSLayerStatementRule,'nameList',function(){return this._names;});
['href','layerName','supportsText','media'].forEach(function(k,i){
 member(CSSImportRule,k,function(){return this._imp[i];},k==='media'?function(v){this._imp[i].mediaText=v;}:undefined);});
/* the sheet it has come to, or null (VitaSurf) */
member(CSSImportRule,'styleSheet',function(){
 var s=this.parentStyleSheet,top=s,u;
 if(this._sheet||!s)return this._sheet||null;
 while(top.parentStyleSheet)top=top.parentStyleSheet;
 try{u=new REAL.URL(this._imp[0],s.href||D.baseURI).href;}catch(e){return null;}
 if(!top.ownerNode||!NV.__vitaLinkSheet(top.ownerNode,false,u))return null;
 s=new CSSStyleSheet(SHEET_NEW,null);
 s._constructed=false;s._rules=null;s._from=[top.ownerNode,u];
 s.href=u;s.parentStyleSheet=this.parentStyleSheet;s.ownerRule=this;
 return this._sheet=s;});
member(CSSNamespaceRule,'namespaceURI',function(){return this._imp[0];});
member(CSSNamespaceRule,'prefix',function(){return this._imp[1];});
var RULE_URL=/^\s*(?:url\(\s*(?:"([^"]*)"|'([^']*)'|([^)"']*?))\s*\)|"([^"]*)"|'([^']*)')\s*/i;
function ruleUrl(t){var m=RULE_URL.exec(t);return m?[m[1]||m[2]||m[3]||m[4]||m[5]||'',t.slice(m[0].length)]:null;}
function ruleUrlText(u){return 'url("'+u.replace(/["\\]/g,'\\$&')+'")';}
/* A rule from its text, or null for one no browser has: @charset is no rule,
   and one that is not known is dropped with its block. */
function makeRule(text,sheet,parent){
 var t=String(text).trim(),r,brace=cssBrace(t),m,name,cond,body,k,u;
 function made(C){r=new C();r.parentStyleSheet=sheet;r.parentRule=parent;r._text=t;r._at=name;r._cond=cond;return r;}
 if(parent&&parent instanceof CSSKeyframesRule)return frameRule(t,parent);
 if(t.charAt(0)!=='@'){
  if(brace<0)return null;
  r=new CSSStyleRule();r.parentStyleSheet=sheet;r.parentRule=parent;
  r._sel=t.slice(0,brace).trim();
  r._body=t.slice(brace+1,/\}\s*$/.test(t)?t.lastIndexOf('}'):t.length);
  return r;}
 m=/^@(-?[\w-]+)/.exec(t);
 if(!m)return null;
 name=m[1].toLowerCase();
 cond=(brace<0?t.replace(/;\s*$/,''):t.slice(0,brace)).slice(m[0].length).trim();
 body=brace<0?null:t.slice(brace+1,/\}\s*$/.test(t)?t.lastIndexOf('}'):t.length);
 if(body===null){
  if(name==='layer'){
   if(!cond)return null;
   made(CSSLayerStatementRule);r._names=Object.freeze(cond.split(',').map(function(x){return x.trim();}));
   r._told='@layer '+r._names.join(', ')+';';return r;}
  if(name==='import'&&(u=ruleUrl(cond))){
   made(CSSImportRule);k=[u[0],null,null,null];
   m=/^layer(?:\(\s*([^)]*?)\s*\))?(?=\s|$)\s*/i.exec(u[1]);if(m){k[1]=m[1]||'';u[1]=u[1].slice(m[0].length);}
   if(/^supports\(/i.test(u[1])){m=bracketEnd(u[1],8,'(',')');if(m>0){k[2]=u[1].slice(9,m).trim();u[1]=u[1].slice(m+1).trim();}}
   k[3]=new MediaList(u[1],null,r);r._imp=k;
   r._told='@import '+ruleUrlText(k[0])+(k[1]===null?'':k[1]?' layer('+k[1]+')':' layer')+(k[2]===null?'':' supports('+k[2]+')')+
    (k[3].mediaText?' '+k[3].mediaText:'')+';';
   return r;}
  if(name==='namespace'){
   m=/^(?!url\()[-\w\u0080-\uffff]+/i.exec(cond);k=m?m[0]:'';u=ruleUrl(cond.slice(k.length));
   if(!u)return null;
   made(CSSNamespaceRule);r._imp=[u[0],k];r._told='@namespace '+(k?k+' ':'')+ruleUrlText(u[0])+';';return r;}
  return null;}
 if(HAS.call(RULE_GROUPS,name)){made(RULE_GROUPS[name]);r._in=body;return r;}
 if(name==='keyframes'||name==='-webkit-keyframes'){
  made(CSSKeyframesRule);r._in=body;
  r._name=/^["']/.test(cond)?cond.slice(1,-1):cond.replace(/\\(.)/g,'$1');return r;}
 if(name==='page'||name==='position-try'||parent&&parent instanceof RULE_STYLES.page){
  made(RULE_STYLES[name]||RULE_STYLES.margin);r._in=body;return r;}
 if(HAS.call(RULE_DESCS,name)){made(RULE_DESCS[name]);r._dt=ruleStyleProxy(new RuleStyle(r,body));return r;}
 return null;}
/* the rules of a sheet's text: an @import after anything but a layer's name,
   and an @namespace after a rule of any kind but those, are not among them */
function sheetRules(text,sheet){
 var late=false,out=[],l=cssSplit(cssStrip(text)),i,r;
 for(i=0;i<l.length;i++){
  r=makeRule(l[i],sheet,null);
  if(r===null)continue;
  if(r instanceof CSSImportRule||r instanceof CSSNamespaceRule){if(late)continue;}
  else if(!(r instanceof CSSLayerStatementRule))late=true;
  out.push(r);}
 return ruleList(out);}
/* a CSSRuleList: the array the code here writes to, so that one a page
   holds is as the sheet is, under the interface's prototype */
function ruleList(a){return Object.setPrototypeOf(a,REAL.CSSRuleList.prototype);}
function insertFails(parent,why,name){
 return new DOMException("Failed to execute 'insertRule' on '"+(!parent?'CSSStyleSheet':parent instanceof CSSStyleRule?'CSSStyleRule':
  'CSSGroupingRule')+"': "+why,name);}
function rulesInsert(list,sheet,parent,text,index){
 index=index===undefined?0:index>>>0;
 text=String(text);
 if(index>list.length)throw insertFails(parent,parent?'the index '+index+' must be less than or equal to the length of the rule list.':
  'The index provided ('+index+') is larger than the maximum index ('+list.length+').','IndexSizeError');
 var parts=cssSplit(cssStrip(text)),r=null,i,x;
 if(parts.length===1&&(parts[0].charAt(0)==='@'||selWhole(parts[0])))r=makeRule(parts[0],sheet,parent);
 else if(parent&&inStyle(parent)&&(i=cssStrip(text).trim())&&i.indexOf('{')<0&&parseDecls(i,false).l.length)
  r=styleBlock('declarations',i,sheet,parent);
 if(r===null)throw insertFails(parent,"Failed to parse the rule '"+text+"'.",'SyntaxError');
 if(r instanceof CSSImportRule||r instanceof CSSNamespaceRule){
  x=r instanceof CSSImportRule;
  if(parent)throw insertFails(parent,"'@"+(x?'import':'namespace')+"' rules cannot be inserted inside a group rule.",'HierarchyRequestError');
  /* only before every other kind, and a namespace into none */
  if(!x&&AP.some.call(list,function(q){return !(q instanceof CSSImportRule||q instanceof CSSNamespaceRule);}))
   throw insertFails(parent,'Failed to insert the rule','InvalidStateError');
  for(i=0;i<index;i++)if(!(list[i] instanceof CSSImportRule||list[i] instanceof CSSLayerStatementRule||!x&&list[i] instanceof CSSNamespaceRule))
   throw insertFails(parent,'Failed to insert the rule.','HierarchyRequestError');}
 else if(!parent&&!(r instanceof CSSLayerStatementRule))
  /* those are together at the start, but for the names of layers */
  for(i=index;i<list.length&&(list[i] instanceof CSSLayerStatementRule||list[i] instanceof CSSImportRule||
    list[i] instanceof CSSNamespaceRule);i++)if(!(list[i] instanceof CSSLayerStatementRule))
   throw insertFails(parent,'Failed to insert the rule.','HierarchyRequestError');
 AP.splice.call(list,index,0,r);
 sheetDirty(parent||sheet);
 return index;}
/* whether a rule's selector closes what it opens */
function selWhole(t){
 var s=t.slice(0,Math.max(cssBrace(t),0)).trim();
 return s!==''&&(s.indexOf('(')<0||bracketEnd(s,s.indexOf('('),'(',')')>0);}
function rulesDelete(list,index,on){index=index>>>0;
 if(index>=list.length)throw new DOMException("Failed to execute 'deleteRule' on '"+(on||'CSSStyleSheet')+"': "+(on?'the index '+index+
  ' is greater than the length of the rule list.':"The index provided ("+index+") is larger than the maximum index ("+(list.length-1)+")."),'IndexSizeError');
 AP.splice.call(list,index,1);}
/* A sheet's list is its element's media attribute until script writes to
   it, and from then its own until the attribute is written (VitaSurf): it
   had been read once, and what script wrote went nowhere. An @media
   rule's is its condition. */
function MediaList(t,sheet,rule){this._m=mediaSplit(t);this._sh=sheet||null;this._r=rule||null;
 this._at=t===undefined?null:t;}
function mediaSplit(t){return t?mqText(String(t)).split(', ').filter(Boolean):[];}
function mediaNow(l){
 var o=l._sh&&l._sh.ownerNode,a;
 if(o){a=OWN_GET.call(o,'media');if(a!==l._at){l._at=a;l._m=mediaSplit(a);l._sh._mt=null;}}
 return l._m;}
function mediaWrote(l){
 var r=l._r;
 if(l._sh)sheetState(l._sh,l._m.join(', '));
 else if(r)sheetDirty(r);}
Object.defineProperty(MediaList.prototype,'mediaText',{configurable:true,
 get:function(){return mediaNow(this).join(', ');},
 set:function(v){mediaNow(this);this._m=v===null?[]:mediaSplit(v);mediaWrote(this);}});
Object.defineProperty(MediaList.prototype,'length',{configurable:true,get:function(){return mediaNow(this).length;}});
MediaList.prototype.item=function(i){var m=mediaNow(this)[i>>>0];return m===undefined?null:m;};
MediaList.prototype.appendMedium=function(m){
 var l=mediaNow(this);m=mqText(String(m));
 if(m===''||l.indexOf(m)>=0)return;
 this._m=l.concat([m]);mediaWrote(this);};
MediaList.prototype.deleteMedium=function(m){
 var l=mediaNow(this),t=mqText(String(m)),k=l.filter(function(x){return x!==t;});
 if(k.length===l.length)throw new DOMException("Failed to execute 'deleteMedium' on 'MediaList': Failed to delete '"+m+"'.",'NotFoundError');
 this._m=k;mediaWrote(this);};
MediaList.prototype.toString=function(){return this.mediaText;};
/* tell the engine whether a sheet is off, and the media list script gave
   it, null while it is the attribute's */
function sheetState(s,media){
 if(media!==undefined)s._mt=media;
 if(s._constructed){sheetDirty(s);return;}
 if(NV.__vitaSheetState&&s.ownerNode)try{NV.__vitaSheetState(s.ownerNode,s._off,s._mt);}catch(e){}}
var SHEET_NEW={};
function CSSStyleSheet(opts){
 /* new CSSStyleSheet() makes a constructed sheet; an element's sheet is
    made with SHEET_NEW and its owner */
 var owner=opts===SHEET_NEW?arguments[1]:null;
 this.ownerNode=owner;this.ownerRule=null;this.parentStyleSheet=null;
 this._off=false;this._mt=null;this.type='text/css';
 this.href=owner&&owner.tagName==='LINK'?owner.href:null;this.title=owner?owner.title||null:null;
 var om=opts&&opts.media,o0=!owner&&opts&&!!opts.disabled;
 this._ml=new MediaList(owner?OWN_GET.call(owner,'media'):om instanceof MediaList?om.mediaText:om||'',this);
 if(o0)this._off=true;
 this._constructed=!owner;this._rules=owner?null:ruleList([]);this._src=null;this._adopters=[];
 this._pending=null;
 this._ver=0;this._tv=-1;this._tc='';}
/* A LINK's sheet, or one an @import has (VitaSurf): its text the first time, or 0 none yet, 1
   failed, 2 another origin's, 3 what script made of it, 4 as it was read
   (enum html_link_sheet). Its rules had been none for every page, and a
   script's change to one went nowhere. */
function linkRules(s,what){
 var t=s._from?NV.__vitaLinkSheet(s._from[0],s._rules===null,s._from[1]):NV.__vitaLinkSheet(s.ownerNode,s._rules===null);
 if(t===2)throw new DOMException(what+'Cannot access '+(/ute/.test(what)?'StyleSheet to '+/'(\w+)'/.exec(what)[1]:'rules'),'SecurityError');
 if(s._rules===null){
  if(t===0)return ruleList([]);
  s._rules=typeof t==='string'?sheetRules(t,s):ruleList([]);}
 return s._rules;}
/* what a LINK's sheet names is by its own address, not the page's */
function sheetAbsolute(t,base){
 return t.replace(/(url\(\s*)(?:"([^"]*)"|'([^']*)'|([^)"'\s][^)\s]*))(\s*\))|(@import\s+)(?:"([^"]*)"|'([^']*)')/gi,
  function(all,a,q,r,u,z,im,iq,ir){
   var v=im?iq||ir||'':q||r||u||'';
   if(v===''||v.charAt(0)==='#'||/^data:/i.test(v))return all;
   try{v=new REAL.URL(v,base).href;}catch(e){return all;}
   return (im||a)+'"'+v+'"'+(im?'':z);});}
function sheetHas(s,what){
 var o=s.ownerNode;
 return s._from||o&&o.tagName==='LINK'?linkRules(s,what+" 'CSSStyleSheet': "):s.cssRules;}
Object.defineProperty(CSSStyleSheet.prototype,'cssRules',{configurable:true,get:function(){
 var o=this.ownerNode;
 if(this._from||o&&o.tagName==='LINK')return linkRules(this,"Failed to read the 'cssRules' property from 'CSSStyleSheet': ");
 if(o&&isStyle(o)){var t=o.textContent||'';
  /* the element's text, unless script has changed the rules since it
     was last read, and then only until the text itself changes */
  if(this._rules===null||t!==this._src){this._src=t;
   this._rules=sheetRules(t,this);}}
 else if(this._rules===null){
  /* a constructed sheet's text, read into rules once they are asked
     for (VitaSurf) */
  this._rules=this._pending!==null?sheetRules(this._pending,this):ruleList([]);
  this._pending=null;}
 return this._rules;}});
/* switched off, or its media written, a sheet leaves the cascade at once
   (VitaSurf): a page's themes are often sheets switched on and off so, and
   all of them had applied */
Object.defineProperty(CSSStyleSheet.prototype,'disabled',{configurable:true,enumerable:true,
 get:function(){return this._off;},
 set:function(v){v=!!v;if(v===this._off)return;this._off=v;sheetState(this);}});
Object.defineProperty(CSSStyleSheet.prototype,'media',{configurable:true,enumerable:true,
 get:function(){return this._ml;},set:function(v){this._ml.mediaText=v;}});
Object.defineProperty(CSSStyleSheet.prototype,'rules',{configurable:true,get:function(){return sheetHas(this,"Failed to read the 'rules' property from");}});
CSSStyleSheet.prototype.insertRule=function(text,index){return rulesInsert(sheetHas(this,"Failed to execute 'insertRule' on"),this,null,text,index);};
CSSStyleSheet.prototype.deleteRule=function(index){rulesDelete(sheetHas(this,"Failed to execute 'deleteRule' on"),index);sheetDirty(this);};
CSSStyleSheet.prototype.addRule=function(sel,style,index){
 this.insertRule(sel+' { '+(style||'')+' }',index===undefined?this.cssRules.length:index);return -1;};
CSSStyleSheet.prototype.removeRule=function(index){this.deleteRule(index===undefined?0:index);};
CSSStyleSheet.prototype.replaceSync=function(text){
 if(!this._constructed)throw new DOMException("Failed to execute 'replaceSync' on 'CSSStyleSheet': Can't call replaceSync on non-constructed CSSStyleSheets.",'NotAllowedError');
 var t=String(text);
 /* The text is kept and read into rules only when cssRules is asked
    for (VitaSurf): a component library makes a sheet for each kind of
    component, and nearly all are only adopted, which needs the text.
    Every one had been split into rules and declarations in script, 15%
    of old.reddit.com's login page. */
 if(!/@import/i.test(t)){this._rules=null;this._pending=t;sheetDirty(this);return;}
 /* @import is not allowed in a constructed sheet and is dropped */
 this._pending=null;
 this._rules=ruleList(AP.filter.call(sheetRules(t,this),function(r){return !(r instanceof CSSImportRule);}));
 sheetDirty(this);};
CSSStyleSheet.prototype.replace=function(text){var s=this;
 try{s.replaceSync(text);}catch(e){return Promise.reject(e);}
 return Promise.resolve(s);};
function rulesText(l){return rawAll(l);}
CSSStyleSheet.prototype._text=function(){
 /* A constructed sheet's text is kept until it changes (VitaSurf): every
    shadow root that adopts the sheet writes it out, and a component
    library adopts the same large sheet in each of hundreds of
    components, which had made the text again from every rule each
    time. Every change goes through sheetDirty, which moves _ver on. */
 if(this._constructed&&this._off)return '';
 if(this._constructed&&this._tv===this._ver)return this._tc;
 var t=this._constructed&&this._rules===null&&this._pending!==null?this._pending:
  rulesText(this.cssRules);
 if(this._constructed&&this._ml.length&&t)t='@media '+this._ml.mediaText+'{'+t+'\n}';
 if(this._constructed){this._tv=this._ver;this._tc=t;}
 return t;};
/* a <style>, a graphic's too, whose name is in small letters */
function isStyle(n){var t=n.tagName;return t==='STYLE'||t==='style'&&n.namespaceURI==='http://www.w3.org/2000/svg';}
var sheetsDirty=[],sheetsFlush=false;
function sheetDirty(r){
 /* a rule or a sheet: find the sheet and write it back soon; what holds the
    rule is not as it was written either */
 var s=r;
 if(!(r instanceof CSSStyleSheet)){s=r.parentStyleSheet;for(;r;r=r.parentRule)r._mod=true;}
 if(!s)return;
 s._ver=(s._ver|0)+1;
 if(s.ownerNode&&isStyle(s.ownerNode))s._src=s.ownerNode.textContent||'';
 if(sheetsDirty.indexOf(s)<0)sheetsDirty.push(s);
 if(!sheetsFlush){sheetsFlush=true;Promise.resolve().then(sheetsWrite);NV.__vitaSheetsPending(sheetsWrite);}}
function sheetsWrite(){
 var list=sheetsDirty,seen=[];sheetsDirty=[];sheetsFlush=false;
 list.forEach(function(s){
  var o=s.ownerNode;
  if(o&&(isStyle(o)||o.tagName==='LINK'))
   try{NV.__vitaSetSheetText(o,isStyle(o)?s._text():sheetAbsolute(s._text(),s.href));}catch(e){}
  s._adopters.forEach(function(a){if(seen.indexOf(a)<0){seen.push(a);adoptWrite(a);}});});}
var sheetOf=new WeakMap();
/* a LINK has none until it is there */
function hasSheet(el){return el.tagName!=='LINK'||NV.__vitaLinkWhich(el)!==null;}
function elementSheet(el){
 var s=sheetOf.get(el),w;
 /* another address is another sheet, once it is there */
 if(el.tagName==='LINK'){w=NV.__vitaLinkWhich(el);
  if(w&&(!s||s._which!==w[0])){s=new CSSStyleSheet(SHEET_NEW,el);s._which=w[0];s.href=w[1];sheetOf.set(el,s);}}
 if(!s){s=new CSSStyleSheet(SHEET_NEW,el);sheetOf.set(el,s);}
 return s;}
W.CSSRule=CSSRule;W.MediaList=MediaList;
W.CSSStyleSheet=CSSStyleSheet;W.StyleSheet=CSSStyleSheet;
/* connected, in the document's own tree or a shadow tree in it */
function inDoc(n){for(;n;n=n.parentNode||shadowHost(n))if(n===D)return true;return false;}
/* one list for a document or shadow root, as it is when it is read */
var SHEETS_OF=new WeakMap();
function sheetList(root,items){
 var l=SHEETS_OF.get(root);
 if(!l)SHEETS_OF.set(root,l=liveCollection(items,REAL.StyleSheetList.prototype));
 return l;}
Object.defineProperty(D,'styleSheets',{configurable:true,get:function(){
 return sheetList(D,function(){
  return listOf(D.querySelectorAll('style,link[rel~="stylesheet"]:not([disabled])')).filter(hasSheet).map(elementSheet);});}});
Object.defineProperty(P,'sheet',{configurable:true,get:function(){
 var t=this.tagName;
 if(!isStyle(this)&&t!=='LINK')return undefined;
 if(t==='LINK'){
  if(!/(^|\s)stylesheet(\s|$)/i.test(OWN_GET.call(this,'rel')||''))return null;
  /* a disabled link has none, and another once it is not (VitaSurf) */
  if(OWN_HAS.call(this,'disabled')){sheetOf.delete(this);return null;}
  if(inDoc(this)&&!hasSheet(this))return null;}
 if(inDoc(this))return elementSheet(this);
 /* one this page made that is in a frame's: that window's sheet for it */
 if(NV.__vitaConnected(this,2)){var l=this.ownerDocument.styleSheets,i;
  for(i=0;i<l.length;i++)if(l[i].ownerNode===this)return l[i];}
 /* in a document with no window, made by createHTMLDocument or DOMParser,
    which a page has parse a rule for it: a sheet that styles nothing */
 if(isStyle(this)&&inOther(this))return elementSheet(this);
 return null;}});
function inOther(n){
 var p;
 while((p=n.parentNode||shadowHost(n)))n=p;
 return n!==D&&n.nodeType===9;}
/* a STYLE's disabled is its sheet's, not an attribute (VitaSurf) */
(function(){
 var d=Object.getOwnPropertyDescriptor(P,'disabled'),get=d.get,set=d.set;
 d.get=function(){if(isStyle(this)){var s=this.sheet;return !!s&&s.disabled;}
  return get.call(this);};
 d.set=function(v){if(isStyle(this)){var s=this.sheet;if(s)s.disabled=v;return;}
  if(v&&this.tagName==='LINK')sheetOf.delete(this);
  set.call(this,v);};
 Object.defineProperty(P,'disabled',d);})();
/* adoptedStyleSheets (VitaSurf): the document's are one sheet the engine
   reads from a <style> that is never put in the document; a shadow
   root's are <style> elements inside it, scoped as its own are. */
var adoptedOf=new WeakMap(),adoptEl=new WeakMap();
/* The text of a list of sheets, the same string while they are the same
   (VitaSurf): the document's list was joined into a new string at each
   write, which every lookup by text then hashed whole. */
var adoptTexts=new Map(),adoptIds=new WeakMap(),adoptNext=0;
function adoptText(list){
 var key='',i,s,id,t;
 if(list.length===1)return list[0]._text();
 for(i=0;i<list.length;i++){s=list[i];id=adoptIds.get(s);
  if(id===undefined){id=++adoptNext;adoptIds.set(s,id);}
  key+=id+'.'+(s._ver|0)+(s.disabled?'d':'')+' ';}
 t=adoptTexts.get(key);
 if(t===undefined){
  if(adoptTexts.size>=64)adoptTexts.clear();
  t=list.map(function(s){return s._text();}).join('\n');adoptTexts.set(key,t);}
 return t;}
/* CSS.registerProperty's, as the rules they are the same as, after all else */
var adoptRules='';
NV.__vitaCssRegister=function(rule){adoptRules+='\n'+rule;adoptWrite(D);};
NV.__vitaCloseValue=closeValue;
function adoptWrite(target){
 var list=adoptedOf.get(target)||[],text,el;
 if(target===D){
  text=adoptText(list)+adoptRules;el=adoptEl.get(target);
  /* marked so the engine keeps it in the cascade though it is not
     in the document, as no other <style> out of it is */
  if(!el){el=OWN_MAKE.call(D,'style');OWN_SET.call(el,'data-adopted','document');adoptEl.set(target,el);}
  if(NV.__vitaSetSheetText)try{NV.__vitaSetSheetText(el,text);}catch(e){}
 }else adoptWriteShadow(target,list);}
/* A shadow root's sheets each go in a <style> of their own (VitaSurf):
   joined into one, a library sheet that every kind of component adopts
   with one of its own was a different text in each kind, and so a
   different sheet to parse and index, where on its own it is the same
   text and parsed once. reddit.com's login page parsed seven 325 KB
   sheets so, 500 to 750 ms each. */
var adoptSet=new WeakMap();
function adoptWriteShadow(target,list){
 var texts=[],els=adoptEl.get(target),i,t,el;
 for(i=0;i<list.length;i++){t=list[i]._text();if(t!=='')texts.push(t);}
 if(!els){els=[];adoptEl.set(target,els);}
 for(i=0;i<texts.length;i++){
  el=els[i];
  if(!el){el=OWN_MAKE.call(D,'style');OWN_SET.call(el,'data-adopted','');els[i]=el;}
  /* in first and then given its text, which is scoped as it is set,
     where the text written before had been read back and written again */
  if(el.parentNode!==target){
   if(el.firstChild)el.textContent='';
   adoptSet.delete(el);
   try{OWN_APPEND.call(target,el);}catch(e){}}
  if(adoptSet.get(el)!==texts[i]){el.textContent=texts[i];adoptSet.set(el,texts[i]);}}
 while(els.length>texts.length){
  el=els.pop();adoptSet.delete(el);
  if(el.parentNode)try{OWN_REMOVE.call(el.parentNode,el);}catch(e){}}}
function adoptedAccessor(){return {configurable:true,
 get:function(){return (adoptedOf.get(this)||[]).slice();},
 set:function(v){var self=this,list=Array.prototype.slice.call(v||[]);
  list.forEach(function(s){if(!(s instanceof CSSStyleSheet)||!s._constructed)
   throw new TypeError("Failed to set the 'adoptedStyleSheets' property: Can't adopt non-constructed stylesheets.");});
  (adoptedOf.get(self)||[]).forEach(function(s){var i=s._adopters.indexOf(self);if(i>=0)s._adopters.splice(i,1);});
  list.forEach(function(s){if(s._adopters.indexOf(self)<0)s._adopters.push(self);});
  adoptedOf.set(self,list);adoptWrite(self);}};}
Object.defineProperty(D,'adoptedStyleSheets',adoptedAccessor());

/* --- attributes as a NamedNodeMap --------------------------------------- */
/* Not an array: the map's own properties are the indices and the
   attribute names, and nothing else, which is what code that walks it
   with getOwnPropertyNames expects to see. */
var NNM_OWNER=NV.__vitaSlot('ownerElement'),NNM_LEN=NV.__vitaSlot('length');
function NamedNodeMap(el){
 /* under a symbol: getOwnPropertyNames must show the indices and the
    attribute names and nothing else */
 this[NNM_OWNER]=el;}
/* The count is kept when the map is filled: counting own properties on
   every read made a for-of or Array.from over the map quadratic, and
   Alpine does that for every element it starts. */
Object.defineProperty(NamedNodeMap.prototype,'length',{configurable:true,
 get:function(){nnmFresh(this);return this[NNM_LEN];}});
/* It is live, one for an element (VitaSurf): its count, which a loop over it
   asks for, sees to it that it is what the element has now, and so does
   taking an attribute away. React 19 keeps the list and removes its first
   until there is none, and had the one removed before given it again. */
function nnmFill(map,el){
 map[NNM_LEN]=NV.__vitaAttrsFill(map,el,attrMap(el),newAttr,domGen());}
/* an attribute as C finds it: a node, off which code reads nodeValue,
   ownerElement and localName */
function newAttr(el,name,value,ns,local,prefix,g){
 var a=new Attr(el,name,value);
 a._g=g;
 if(ns!==null){a.namespaceURI=ns;a.localName=local;a.prefix=prefix;}
 return a;}
/* One attribute gone, by its name: its own places alone (VitaSurf). The map
   had been filled again, for each that Polymer takes off a template's
   element, from the last to the first. */
function nnmDrop(map,name){
 var n=map[NNM_LEN],i=n-1,a,j,b;
 while(i>=0&&map[i].name!==name)i--;
 if(i<0)return;
 a=map[i];
 for(j=i;j<n-1;j++)Object.defineProperty(map,j,{value:map[j+1],enumerable:true,configurable:true});
 delete map[n-1];map[NNM_LEN]=n-1;
 if(HAS.call(map,name)&&map[name]===a){
  delete map[name];
  /* one of another namespace may go by the name now */
  for(j=0;j<n-1;j++){b=map[j];
   if(b.name===name){Object.defineProperty(map,name,{value:b,enumerable:false,configurable:true});break;}}}}
function nnmFresh(map){
 var el=map[NNM_OWNER],c=el&&el._attrMap,st;
 if(!el)throw new TypeError('Illegal invocation');
 if(!c||c.m!==map)return;
 st=NV.__vitaAttrStamp.call(el);
 if(c.s!==st){c.s=st;nnmFill(map,el);}}
NamedNodeMap.prototype.item=function(i){
 nnmFresh(this);
 i=i>>>0;return Object.prototype.hasOwnProperty.call(this,i)?this[i]:null;};
NamedNodeMap.prototype.getNamedItem=function(n){
 var el=this[NNM_OWNER];return el?el.getAttributeNode(n):null;};
NamedNodeMap.prototype.getNamedItemNS=function(ns,n){
 return this.getNamedItem(n);};
NamedNodeMap.prototype.setNamedItem=function(a){
 var el=this[NNM_OWNER];return el?el.setAttributeNode(a):null;};
NamedNodeMap.prototype.setNamedItemNS=function(a){
 var el=this[NNM_OWNER];return el?el.setAttributeNode(a):null;};
NamedNodeMap.prototype.removeNamedItem=function(n){
 var a=this.getNamedItem(n);
 if(!a)throw new DOMException('no such attribute','NotFoundError');
 return this[NNM_OWNER].removeAttributeNode(a);};
NamedNodeMap.prototype.removeNamedItemNS=function(ns,n){
 return this.removeNamedItem(n);};
/* An array-like's own iterator, which is what a browser gives the map,
   and native: Array.from(el.attributes) is how Alpine starts on every
   element, and the closure made two calls and an object per step. */
NamedNodeMap.prototype[Symbol.iterator]=Array.prototype.values;
W.NamedNodeMap=NamedNodeMap;
(function(){
 var d=Object.getOwnPropertyDescriptor(P,'attributes');
 if(!d||!d.get)return;
 rawAttrs=d.get;
 Object.defineProperty(P,'attributes',{configurable:true,get:function(){
  var el=this,c=el._attrMap,map,
      st=NV.__vitaAttrStamp?NV.__vitaAttrStamp.call(el):-1;
  /* The same map while nothing has written this element's attributes
     since (VitaSurf): el.attributes===el.attributes, as in a browser,
     and a page that reads it twice builds it once. It used to go stale
     on any change to the document, and Alpine, which writes attributes
     as it walks, had every element's map built again on each read. */
  if(c&&st>=0){
   if(c.s!==st){c.s=st;nnmFill(c.m,el);}
   return c.m;}
  map=new NamedNodeMap(el);
  nnmFill(map,el);
  if(st>=0)Object.defineProperty(el,'_attrMap',{value:{s:st,m:map},configurable:true});
  return map;}});
})();

/* --- the event interfaces, with the fields their handlers read ----------
 * A handler that reads e.deltaY, e.touches or e.data off an event that
 * has none of them throws inside the page's own listener.
 */
/* The fields an interface declares, and every one its parents declare:
   a FocusEvent has relatedTarget of its own and view and detail from
   UIEvent, and code that reads e.detail on one used to get undefined.
   The dictionary is flattened once, when the class is made. */
var EVENT_FIELDS={};
function eventClass(name,fields,base){
 var all={},k;
 var from=base&&FIELDS_OF.get(base);
 for(k in from)if(HAS.call(from,k))all[k]=from[k];
 for(k in fields)if(HAS.call(fields,k))all[k]=fields[k];
 var mouse='screenX' in all;
 var C=function(type,init){
  init=(init===undefined||init===null)?{}:init;
  ownTrust(this);
  this._type=String(type);
  this._bubbles=!!init.bubbles;this._cancelable=!!init.cancelable;
  this[COMPOSED]=!!init.composed;
  this._defaultPrevented=false;this._target=init.target||null;this._currentTarget=null;
  Object.keys(all).forEach(function(kk){
   this[kk]=init[kk]!==undefined?init[kk]:all[kk];},this);
  if(mouse){
   if(name!=='PointerEvent')MOUSE_AT.forEach(function(kk){this[kk]=Math.floor(this[kk]);},this);
   this.which=init.which===0?0:this.button+1;}
  else if('which' in all)this.which=0;};
 C.prototype=Object.create((base||Event).prototype);
 C.prototype.constructor=C;
 /* what Object.prototype.toString calls it, as a browser's are named */
 Object.defineProperty(C.prototype,Symbol.toStringTag,{configurable:true,value:name});
 FIELDS_OF.set(C,all);
 EVENT_FIELDS[name]=all;
 W[name]=C;
 if(EVENT_SLOTS)eventSlots(C.prototype,Object.keys(fields),true);
 return C;}
var EVENT_SLOTS=false;
var ERROR_EVENT=eventClass('ErrorEvent',{message:'',filename:'',lineno:0,colno:0,error:null});
eventClass('ProgressEvent',{lengthComputable:false,loaded:0,total:0});
eventClass('MessageEvent',{data:null,origin:'',lastEventId:'',source:null,ports:[]})
 .prototype.initMessageEvent=function(t,b,c,d,o,l,s,p){
  if(!evInit(this,arguments.length,'initMessageEvent','MessageEvent',t,b,c))return;
  this.data=d;this.origin=o||'';this.lastEventId=l||'';
  this.source=s||null;this.ports=p||[];};
eventClass('InputEvent',{data:null,inputType:'',isComposing:false},REAL.UIEvent);
eventClass('CompositionEvent',{data:''},REAL.UIEvent);
eventClass('ToggleEvent',{oldState:'closed',newState:'open',source:null});
eventClass('WheelEvent',{deltaX:0,deltaY:0,deltaZ:0,deltaMode:0,momentum:false},REAL.MouseEvent);
eventClass('DragEvent',{dataTransfer:null},REAL.MouseEvent);
eventClass('PopStateEvent',{state:null,hasUAVisualTransition:false});
eventClass('HashChangeEvent',{oldURL:'',newURL:''});
eventClass('PageTransitionEvent',{persisted:false});
eventClass('BeforeUnloadEvent',{});
var PAGE_HIDDEN=false;
(function(){var said=new WeakMap();
 Object.defineProperty(REAL.BeforeUnloadEvent.prototype,'returnValue',{configurable:true,enumerable:true,
  get:function(){return said.get(this)||'';},set:function(v){said.set(this,String(v));}});})();
/* The page is shown, or being left (js_page_leaving in qjs.c), told at the
   window with the document as the target. asking is beforeunload, which
   gives whether the page wants the user asked first; else it goes: pagehide,
   then the document is hidden. unload is not sent, as in Chrome, which has
   turned it off. */
NV.__vitaPageHidden=function(){return PAGE_HIDDEN;};
NV.__vitaPageShow=function(){tellWindow(new REAL.PageTransitionEvent('pageshow',{bubbles:true,cancelable:true}));};
function tellWindow(ev){
 Object.defineProperty(ev,'target',{configurable:true,enumerable:true,get:function(){return D;},set:function(){}});
 NV.__vitaDispatch(null,uaEvent(ev));return ev;}
NV.__vitaPageLeaving=function(asking){
 if(asking){
  var ev=tellWindow(new REAL.BeforeUnloadEvent('beforeunload',{cancelable:true}));
  return ev.defaultPrevented||String(ev.returnValue)!=='';}
 tellWindow(new REAL.PageTransitionEvent('pagehide',{bubbles:true,cancelable:true}));
 PAGE_HIDDEN=true;
 D.dispatchEvent(uaEvent(new Event('visibilitychange',{bubbles:true})));
 return false;};
eventClass('SubmitEvent',{submitter:null});
eventClass('FormDataEvent',{formData:null});
eventClass('CloseEvent',{wasClean:true,code:1000,reason:''});
eventClass('PromiseRejectionEvent',{promise:null,reason:undefined});
eventClass('ClipboardEvent',{clipboardData:null});
eventClass('SecurityPolicyViolationEvent',{documentURI:'',referrer:'',blockedURI:'',
 violatedDirective:'',effectiveDirective:'',originalPolicy:'',disposition:'enforce',
 sourceFile:'',statusCode:0,lineNumber:0,columnNumber:0,sample:''});
/* what the page's Content Security Policy refused (html/page_policy.c) */
NV.__vitaPolicyViolated=function(el,directive,policy,blocked,sample){
 var t=el&&el.isConnected?el:D,o=blocked;
 /* one that is not of the web is told by its scheme alone */
 try{var u=new URL(blocked);o=/^(https?|wss?):$/.test(u.protocol)?blocked.split('#')[0]:u.protocol.slice(0,-1);}catch(e){}
 t.dispatchEvent(uaEvent(new REAL.SecurityPolicyViolationEvent('securitypolicyviolation',{bubbles:true,composed:true,
  documentURI:location.href,referrer:D.referrer,blockedURI:o,violatedDirective:directive,
  effectiveDirective:directive,originalPolicy:policy,disposition:'enforce',statusCode:200,sample:sample})));};
eventClass('AnimationEvent',{animationName:'',elapsedTime:0,pseudoElement:''});
eventClass('AnimationPlaybackEvent',{currentTime:null,timelineTime:null});
/* createEvent names them, so they need interfaces of their own rather
   than sharing Event's. */
eventClass('DeviceMotionEvent',{acceleration:null,
 accelerationIncludingGravity:null,rotationRate:null,interval:0});
eventClass('DeviceOrientationEvent',{alpha:null,beta:null,gamma:null,
 absolute:false});
eventClass('TextEvent',{data:''},REAL.UIEvent);
eventClass('TransitionEvent',{propertyName:'',elapsedTime:0,pseudoElement:''});
eventClass('FocusEvent',{relatedTarget:null},REAL.UIEvent);
eventClass('StorageEvent',{key:null,oldValue:null,newValue:null,url:'',storageArea:null});
REAL.StorageEvent.prototype.initStorageEvent=function(t,b,c,k,o,n,u,s){
 if(!evInit(this,arguments.length,'initStorageEvent','StorageEvent',t,b,c))return;
 this.key=k===undefined?null:k;this.oldValue=o===undefined?null:o;
 this.newValue=n===undefined?null:n;this.url=u===undefined?'':String(u);this.storageArea=s===undefined?null:s;};
eventClass('TouchEvent',{touches:[],targetTouches:[],changedTouches:[],
 altKey:false,ctrlKey:false,shiftKey:false,metaKey:false},REAL.UIEvent)
 .prototype.getModifierState=function(k){return !!this[String(k).toLowerCase()+'Key'];};
eventClass('PointerEvent',{pointerId:1,width:1,height:1,pressure:0,tangentialPressure:0,
 tiltX:0,tiltY:0,twist:0,altitudeAngle:Math.PI/2,azimuthAngle:0,pointerType:'touch',
 isPrimary:true,persistentDeviceId:0},REAL.MouseEvent)
 .prototype.getCoalescedEvents=function(){return [this];};
REAL.PointerEvent.prototype.getPredictedEvents=function(){return [];};
/* An event's attributes are its interface's, on the prototype, as
 * WebIDL puts them, and its own properties are isTrusted alone
 * (VitaSurf). Each had been a data property of the event itself, so
 * Object.keys and JSON.stringify of an event found its target and its
 * view, the window, where a browser's find isTrusted. ESPN's handlers
 * for a socket message and a fetch, which search what they are given
 * a key at a time, ran 71 s and 160 s in build 762's log; an event
 * whose own keys lead to the window hands such a search the whole
 * page. The value is kept under a symbol of the attribute's, which
 * the constructors above and the C side reach through the setter.
 * The browser's own flags are kept the same way, out of sight. */
var SLOTTED=new Map();
/* an object's own fields made non-enumerable, for the prelude's internal
   state on objects whose methods read it at every call (a path, a
   stream, a token list), where a prototype accessor would cost each
   read a call */
function hideOwn(o){
 var k=Object.keys(o),i;
 for(i=0;i<k.length;i++)Object.defineProperty(o,k[i],{enumerable:false});
 return o;}
NV.__vitaHideOwn=hideOwn;
function eventSlots(proto,names,shown){
 names.forEach(function(n){
  var p,seen=SLOTTED.get(n);
  if(Object.prototype.hasOwnProperty.call(proto,n))return;
  /* one inherited from a parent's slot is the parent's */
  for(p=Object.getPrototypeOf(proto);p&&seen;p=Object.getPrototypeOf(p))
   if(seen.indexOf(p)>=0)return;
  if(!seen)SLOTTED.set(n,seen=[]);
  seen.push(proto);
  var k=NV.__vitaSlot(n);
  /* a page may write three of them; the rest have no setter it can find */
  Object.defineProperty(proto,n,{configurable:true,enumerable:shown,
   get:function(){return this[k];},
   set:n==='responseType'||n==='timeout'||n==='withCredentials'||/^on[a-z]/.test(n)?
    function(v){this[k]=v;}:NV.__vitaOwnSetter(function(v){this[k]=v;})});});}
Object.defineProperty(NV,'__vitaEventSlots',{value:eventSlots});
[['type',function(){return this._type;},function(v){this._type=v;}],
 ['bubbles',function(){return this._bubbles;},function(v){this._bubbles=v;}],
 ['cancelable',function(){return this._cancelable;},function(v){this._cancelable=v;}],
 ['defaultPrevented',function(){return this._defaultPrevented;},function(v){this._defaultPrevented=v;}],
 ['target',function(){return this._target;},function(v){this._target=v;}],
 ['currentTarget',function(){return this._currentTarget;},function(v){this._currentTarget=v;}]].forEach(function(a){
 SLOTTED.set(a[0],[Event.prototype]);
 Object.defineProperty(Event.prototype,a[0],{configurable:true,enumerable:true,
  get:a[1],set:NV.__vitaOwnSetter(a[2])});});
/* an event a constructor did not stamp is stamped when first read */
(function(){var TS=NV.__vitaSlot('timeStamp');
 Object.defineProperty(Event.prototype,'timeStamp',{configurable:true,enumerable:true,
  get:function(){var v=this[TS];if(v===undefined){v=evNow();try{this[TS]=v;}catch(e){}}return v;},
  set:NV.__vitaOwnSetter(function(v){this[TS]=v;})});})();
eventSlots(CustomEvent.prototype,['detail'],true);
[UIEventC,MouseEventC,KeyboardEventC].forEach(function(C){
 eventSlots(C.prototype,Object.keys(FIELDS_OF.get(C)),true);});
/* where else one is, worked out as it is read, for every kind of mouse event:
   a pointer event's and a wheel's had been undefined, the click of a tap
   among them, and offsetX the place in the view, not in the target */
[['X','left','clientLeft','scrollX'],['Y','top','clientTop','scrollY']].forEach(function(a){
 var K=NV.__vitaSlot('page'+a[0]),client='client'+a[0],page='page'+a[0];
 function attr(n,get,set){SLOTTED.set(n,[MouseEventC.prototype]);
  Object.defineProperty(MouseEventC.prototype,n,{configurable:true,enumerable:true,get:get,set:set});}
 attr(page,function(){
  var v=this[K];
  if(v===undefined&&this[client]!==undefined)this[K]=v=this[client]+(W[a[3]]||0);
  return v;},NV.__vitaOwnSetter(function(v){this[K]=v;}));
 attr('layer'+a[0],function(){return Math.floor(this[page]);});
 attr(a[0].toLowerCase(),function(){return this[client];});
 attr('offset'+a[0],function(){
  var t=this.target,r;
  if(!t||t.nodeType!==1)return this[page];
  r=P.getBoundingClientRect.call(t);
  return Math.round(this[client]-r[a[1]]-(P[a[2]]===undefined?0:t[a[2]]||0));});});
Object.keys(EVENT_FIELDS).forEach(function(n){
 var C=W[n];
 if(typeof C==='function'&&C.prototype)
  eventSlots(C.prototype,Object.keys(EVENT_FIELDS[n]),true);});
/* and one made from here on, as it is made (eventClass) */
EVENT_SLOTS=true;
eventClass('ContentVisibilityAutoStateChangeEvent',{skipped:false});
/* Touch itself gains the fields a handler reads off one. */
(function(){var T=REAL.Touch;if(!T)return;
 var old=T;W.Touch=function(init){old.call(this,init);init=init||{};
  this.radiusX=init.radiusX||1;this.radiusY=init.radiusY||1;
  this.rotationAngle=init.rotationAngle||0;this.force=init.force||1;
  this.altitudeAngle=init.altitudeAngle||Math.PI/2;this.azimuthAngle=init.azimuthAngle||0;
  this.touchType=init.touchType||'direct';};
 REAL.Touch.prototype=old.prototype;})();

/* The older names browsers still answer to, which pages written for
   them read (VitaSurf): IE's and WebKit's spellings of what the
   standards named otherwise, as Chrome gives them. */
(function(){
 function get(o,n,f){if(o&&!Object.prototype.hasOwnProperty.call(o,n))
  Object.defineProperty(o,n,{configurable:true,enumerable:true,get:f});}
 var ME=REAL.MouseEvent&&REAL.MouseEvent.prototype,WE=REAL.WheelEvent&&REAL.WheelEvent.prototype;
 /* where the pointer went and came from, as Blink answers them */
 function leaving(t){return t==='mouseout'||t==='mouseleave';}
 get(ME,'toElement',function(){
  return leaving(this.type)?this.relatedTarget||null:this.target||null;});
 get(ME,'fromElement',function(){
  return leaving(this.type)?this.target||null:this.relatedTarget||null;});
 /* a wheel's turn in whole units, as Chrome gives it for an event a
    page makes (the browser makes none here) */
 get(WE,'wheelDeltaX',function(){return (+this.deltaX||0)|0;});
 get(WE,'wheelDeltaY',function(){return (+this.deltaY||0)|0;});
 get(WE,'wheelDelta',function(){return this.wheelDeltaY||this.wheelDeltaX;});
 var SP=REAL.Selection&&REAL.Selection.prototype;
 [['baseNode','anchorNode'],['baseOffset','anchorOffset'],
  ['extentNode','focusNode'],['extentOffset','focusOffset']].forEach(function(a){
  get(SP,a[0],function(){return this[a[1]];});});
 var IP=REAL.InputEvent&&REAL.InputEvent.prototype;
 if(IP){
  get(IP,'dataTransfer',function(){return null;});
  if(!IP.getTargetRanges)IP.getTargetRanges=function(){return [];};}
 /* what a video that plays nothing has shown */
 if(!P.getVideoPlaybackQuality)P.getVideoPlaybackQuality=function(){
  return {creationTime:W.performance.now(),droppedVideoFrames:0,
   totalVideoFrames:0,corruptedVideoFrames:0};};
 ['webkitDecodedFrameCount','webkitDroppedFrameCount',
  'webkitAudioDecodedByteCount','webkitVideoDecodedByteCount'].forEach(function(n){
  get(P,n,function(){return /^(VIDEO|AUDIO)$/.test(this.tagName)?0:undefined;});});
 get(P,'webkitEntries',function(){return this.tagName==='INPUT'?[]:undefined;});
})();

/* --- XPath and the document odds and ends ------------------------------- */
W.TreeWalker=TreeWalker;W.NodeIterator=NodeIterator;
W.MutationRecord=function(){this.type='';this.target=null;this.addedNodes=[];
 this.removedNodes=[];this.previousSibling=null;this.nextSibling=null;
 this.attributeName=null;this.attributeNamespace=null;this.oldValue=null;};
/* XPath: what an expression gives, and the calls that ask for it. The
   expressions themselves are a unit of their own (xpath.js). */
var XPR=new WeakMap();
function XPathResult(){throw new TypeError('Illegal constructor');}
function xpState(r){
 var s=XPR.get(r);
 if(!s)throw new TypeError('Illegal invocation');
 return s;}
function xpAttr(name,what,get){
 Object.defineProperty(XPathResult.prototype,name,{configurable:true,enumerable:true,
  get:function(){
   var s=xpState(this),v=get(s);
   if(v===undefined)throw new TypeError("Failed to read the '"+name+
    "' property from 'XPathResult': The result type is not "+what+'.');
   return v;}});}
xpAttr('resultType','',function(s){return s.t;});
xpAttr('numberValue','a number',function(s){return s.t===1?s.v:undefined;});
xpAttr('stringValue','a string',function(s){return s.t===2?s.v:undefined;});
xpAttr('booleanValue','a boolean',function(s){return s.t===3?s.v:undefined;});
xpAttr('singleNodeValue','a single node',function(s){return s.t>7?s.v[0]||null:undefined;});
xpAttr('snapshotLength','a snapshot',function(s){return s.t===6||s.t===7?s.v.length:undefined;});
xpAttr('invalidIteratorState','',function(){return false;});
XPathResult.prototype.iterateNext=function(){
 var s=xpState(this);
 if(s.t!==4&&s.t!==5)throw new TypeError("Failed to execute 'iterateNext' on 'XPathResult': The result type is not an iterator.");
 return s.i<s.v.length?s.v[s.i++]:null;};
XPathResult.prototype.snapshotItem=function(i){
 var s=xpState(this);
 if(s.t!==6&&s.t!==7)throw new TypeError("Failed to execute 'snapshotItem' on 'XPathResult': The result type is not a snapshot.");
 return s.v[i>>>0]||null;};
['ANY_TYPE','NUMBER_TYPE','STRING_TYPE','BOOLEAN_TYPE','UNORDERED_NODE_ITERATOR_TYPE',
 'ORDERED_NODE_ITERATOR_TYPE','UNORDERED_NODE_SNAPSHOT_TYPE','ORDERED_NODE_SNAPSHOT_TYPE',
 'ANY_UNORDERED_NODE_TYPE','FIRST_ORDERED_NODE_TYPE'].forEach(function(k,i){XPathResult[k]=i;});
W.XPathResult=XPathResult;
function xpCompile(text,resolver,who){
 var X=NV.__vitaXPath;
 text=String(text);
 if(!X){NV.__vitaRunUnit('xpath','an XPath expression');X=NV.__vitaXPath;}
 try{
  return X.compile(text,function(p){
   var u=null;
   if(p==='xml')return 'http://www.w3.org/XML/1998/namespace';
   if(typeof resolver==='function')u=resolver(p);
   else if(resolver&&typeof resolver.lookupNamespaceURI==='function')
    u=resolver.lookupNamespaceURI(p);
   if(u===null||u===undefined||u==='')throw new DOMException(
    "Failed to execute '"+who+"': The string '"+text+
    "' contains unresolvable namespaces.",'NamespaceError');
   return String(u);});
 }catch(e){
  if(e!=='syntax')throw e;
  throw new DOMException("Failed to execute '"+who+"': The string '"+text+
   "' is not a valid XPath expression.",'SyntaxError');}}
function xpEvaluate(run,node,type,who){
 var v,r,t=Number(type)>>>0&0xffff,set,X=NV.__vitaXPath;
 if(!node||typeof node!=='object'||typeof node.nodeType!=='number')
  throw new TypeError("Failed to execute '"+who+"': parameter 2 is not of type 'Node'.");
 v=run(node);set=typeof v==='object';
 if(t===0)t=set?4:typeof v==='number'?1:typeof v==='string'?2:3;
 else if(t>9)throw new DOMException("Failed to execute '"+who+
  "': The result type provided is invalid.",'NotSupportedError');
 else if(t<4)v=t===1?X.num(v):t===2?X.str(v):X.bool(v);
 else if(!set)throw new TypeError("Failed to execute '"+who+
  "': The result is not a node set, and therefore cannot be converted to the desired type.");
 r=Object.create(XPathResult.prototype);
 XPR.set(r,{t:t,v:v,i:0});
 return r;}
function XPathExpression(){throw new TypeError('Illegal constructor');}
XPathExpression.prototype.evaluate=function(node,type){
 return xpEvaluate(XPR.get(this),node,type,"evaluate' on 'XPathExpression");};
W.XPathExpression=XPathExpression;
D.evaluate=function(expr,node){
 var resolver=arguments[2],type=arguments[3];
 return xpEvaluate(xpCompile(expr,resolver,"evaluate' on 'Document"),node,type,
  "evaluate' on 'Document");};
D.createExpression=function(expr,resolver){
 var e=Object.create(XPathExpression.prototype);
 XPR.set(e,xpCompile(expr,resolver,"createExpression' on 'Document"));
 return e;};
D.createNSResolver=function(n){return n;};
W.XPathEvaluator=function(){};
REAL.XPathEvaluator.prototype.evaluate=function(e,c,r,t){return D.evaluate(e,c,r,t);};
REAL.XPathEvaluator.prototype.createExpression=function(e,r){return D.createExpression(e,r);};
REAL.XPathEvaluator.prototype.createNSResolver=function(n){return n;};
D.createAttributeNS=function(ns,n){
 var a=new Attr(null,String(n),''),q=String(n),c=q.indexOf(':');
 a.namespaceURI=(ns===''||ns===null||ns===undefined)?null:String(ns);
 a.prefix=c>0?q.slice(0,c):null;
 a.localName=c>0?q.slice(c+1):q;
 return a;};
D.createCDATASection=function(t){throw noCData();};
D.createProcessingInstruction=function(t,d){
 return D.adoptNode(D.implementation.createDocument(null,null,null)
  .createProcessingInstruction(t,d));};
D.getElementsByTagNameNS=function(ns,t){return inNamespace(D,ns,t);};
D.moveBefore=function(n,ref){var e=D.documentElement;return e?OWN_INSERT.call(e,n,ref||null):n;};
D.getAnimations=function(){return webAnim().list(null,{subtree:true});};
['queryCommandEnabled','queryCommandIndeterm','queryCommandState','queryCommandSupported']
 .forEach(function(k){D[k]=function(){return false;};});
D.queryCommandValue=function(){return '';};
Object.defineProperty(D,'customElementRegistry',{configurable:true,get:function(){return W.customElements;}});
Object.defineProperty(P,'customElementRegistry',{configurable:true,get:function(){return W.customElements;}});
/* This used to hand the page's own document back for both of these,
   so anything a page built here was the page. The real ones are set up
   further down, once the parser global is known to exist; only the
   doctype maker belongs here. */
D.implementation.createDocumentType=function(n,p,s){
 return {name:n,publicId:p||'',systemId:s||'',nodeType:10};};
D.implementation.hasFeature=function(){return true;};
W.DOMImplementation=function(){};
/* --- documents of their own ---------------------------------------------
 * DOMParser handed back a div with the markup inside it, so
 * documentElement, head, body and every document method were missing
 * from something a page had every reason to treat as a document.
 * NV.__vitaParseDocument parses into a real libdom document with the same
 * parser the browser uses for a page; what is left is the part of the
 * Document interface that a node does not already answer to, added to
 * the shared prototype and guarded on being a document. */
function isDoc(n){return !!n&&n.nodeType===9;}
/* What a node's document is, where script made it (xmldoc.h): one of XML
   has its names as they were written, and its markup is XML's. */
var DOC_TYPES=['','text/html','text/xml','application/xml',
 'application/xhtml+xml','image/svg+xml'];
function docKind(n){return NV.__vitaDocKind(n)&7;}
function isXml(n){return docKind(n)>1;}
function docElement(d){
 var c=kidsOf(d),i;
 for(i=0;i<c.length;i++)if(c[i].nodeType===1)return c[i];
 return null;}
function docChild(d,tag){
 var de=docElement(d),c,i;
 if(!de)return null;
 if(isXml(d)){
  if(de.namespaceURI!==HTML_NS||de.localName!=='html')return null;
  tag=tag.toLowerCase();}
 c=kidsOf(de);
 for(i=0;i<c.length;i++)if(c[i].nodeType===1&&c[i].tagName===tag&&
  c[i].namespaceURI===HTML_NS)return c[i];
 return null;}
function docOverride(name,get,set){
 var d=Object.getOwnPropertyDescriptor(P,name);
 Object.defineProperty(P,name,{configurable:true,
  get:function(){
   if(isDoc(this))return get.call(this);
   return d&&d.get?d.get.call(this):(d?d.value:undefined);},
  set:function(v){
   if(isDoc(this)){if(set)set.call(this,v);return;}
   if(d&&d.set)d.set.call(this,v);
   else if(d&&!d.get)Object.defineProperty(this,name,
    {configurable:true,writable:true,enumerable:true,value:v});}});}
docOverride('documentElement',function(){return docElement(this);});
docOverride('head',function(){return docChild(this,'HEAD');});
function bodySet(b){
 var was=this.body,h=docElement(this);
 if(!b||!/^(BODY|FRAMESET)$/.test(b.tagName))throw new REAL.DOMException(
  "Failed to set the 'body' property on 'Document': The new body element is of type '"+(b&&b.tagName)+"'. It must be either a 'BODY' or 'FRAMESET' element.",'HierarchyRequestError');
 if(was===b||!h)return;
 if(was)h.replaceChild(b,was);else h.appendChild(b);}
docOverride('body',function(){
 return docChild(this,'BODY')||docChild(this,'FRAMESET');},bodySet);
/* and the page's own document, whose body is C's to give: one set there was
   dropped without a word */
(function(p){for(var d;p&&p!==P;p=Object.getPrototypeOf(p))
 if((d=Object.getOwnPropertyDescriptor(p,'body'))&&d.get)
  return Object.defineProperty(p,'body',{configurable:true,enumerable:true,
   get:d.get,set:function(b){bodySet.call(this,b);}});})(D);
/* document.title as the HTML standard has it (VitaSurf): the first HTML
   title element in the document, its text stripped and collapsed; set,
   that element's text, made in the head if there is none. The page's own
   document had libdom's, which kept the string apart from any element,
   so the window's title never changed: youtube.com sets each page's
   title so. */
function titleElement(d){
 var l=d.getElementsByTagName('title'),i,e,ns;
 for(i=0;i<l.length;i++){e=l[i];ns=e.namespaceURI;
  if(ns===HTML_NS)return e;}
 return null;}
function titleGet(){
 var t=titleElement(this);
 return t?String(t.textContent).replace(/[\t\n\f\r ]+/g,' ').replace(/^ | $/g,''):'';}
function titleSet(v){
 v=String(v);
 var t=titleElement(this);
 if(!t){var h=docChild(this,'HEAD');if(!h)return;
  t=this===D?OWN_MAKE.call(D,'title'):this.createElement('title');OWN_APPEND.call(h,t);}
 t.textContent=v;}
docOverride('title',titleGet,titleSet);
(function(){
 var o=D,dd;
 while(o&&!(dd=Object.getOwnPropertyDescriptor(o,'title')))o=Object.getPrototypeOf(o);
 if(o&&o!==P&&dd&&dd.configurable)
  Object.defineProperty(o,'title',{configurable:true,enumerable:dd.enumerable,
   get:function(){return titleGet.call(this);},
   set:function(v){titleSet.call(this,v);}});
})();
/* A document delegates the search methods to its element, which is what
   the document's own tree amounts to. */
['querySelector','querySelectorAll','getElementsByTagName',
 'getElementsByClassName'].forEach(function(m){
 var orig=P[m],mode=m==='querySelector'?1:m==='querySelectorAll'?2:-1;
 if(typeof orig!=='function')return;
 P[m]=function(){
  /* a bare tag on an element is answered in C before anything else;
     a document object is not a node wrapper, so it comes back here */
  if(mode>0){var f=tagFast(this,arguments[0],mode);if(f!==undefined)return f;}
  if(!isDoc(this))return orig.apply(this,arguments);
  var de=docElement(this);
  if(!de)return m==='querySelector'?null:mode===2?NV.__vitaStaticList([]):[];
  /* the document element is in the document's own search, but not in
     its own subtree search */
  if(m==='querySelector'&&de.matches&&arguments[0]){
   try{if(de.matches(arguments[0]))return de;}catch(e){throw docSelector(e,arguments[0],m);}}
  if(mode<0){
   /* by the whole name in XML, its prefix and its capitals */
   var a=arguments,t=String(a[0]),x=m==='getElementsByTagName'&&t!=='*'&&isXml(this),
    l=listOf(orig.apply(de,x?['*']:a)),hit=function(e){return e.tagName===t;};
   if(x)return (hit(de)?[de]:[]).concat(l.filter(hit));
   if(m==='getElementsByTagName'?t==='*'||de.localName===t.toLowerCase():
      t.trim()!==''&&t.trim().split(/[ \t\n\f\r]+/).every(function(c){
       return classSet(de).indexOf(c)>=0;}))l.unshift(de);
   return l;}
  try{return orig.apply(de,arguments);}catch(e){throw docSelector(e,arguments[0],m);}};});
/* a prefix in the name asked of an element of XML is part of it */
(function(){var by=P.getElementsByTagName;
 P.getElementsByTagName=function(t){
  t=String(t);
  if(this.nodeType===1&&t!=='*'&&isXml(this))
   return listOf(by.call(this,'*')).filter(function(e){return e.tagName===t;});
  return by.call(this,t);};})();
/* The four selector calls as native functions (VitaSurf): a selector of
   type, #id, .class and [attribute] tests is answered in C without a
   JavaScript frame, and anything else is handed to the function each
   replaces. GitHub made 400,000 of these calls in one load, and the
   frames around each, not the matching, filled a 20 s timer. */
if(typeof NV.__vitaSelectorNative==='function'){
 P.webkitMatchesSelector=NV.__vitaSelectorNative(0,P.matches);
 P.matches=NV.__vitaSelectorNative(0,P.matches);
 P.querySelector=NV.__vitaSelectorNative(1,P.querySelector);
 P.querySelectorAll=NV.__vitaSelectorNative(2,P.querySelectorAll);
 P.closest=NV.__vitaSelectorNative(3,P.closest);}
QS=P.querySelectorAll;DQS=D.querySelectorAll;
function docById(root,id){
 /* in C where it can be: a walk in script read childNodes at every
    element (VitaSurf) */
 if(typeof NV.__vitaFindById==='function')return NV.__vitaFindById(root,String(id));
 var want=String(id),found=null;
 (function walk(n){
  var c=kidsOf(n),i;
  for(i=0;i<c.length&&!found;i++){
   if(c[i].nodeType!==1)continue;
   if(OWN_GET.call(c[i],'id')===want){found=c[i];return;}
   walk(c[i]);}})(root);
 return found;}
P.getElementsByName=function(n){
 if(!isDoc(this))throw new TypeError('getElementsByName is not a function');
 return byName(this,n);};
P.createAttribute=function(n){
 if(!isDoc(this))throw new TypeError('createAttribute is not a function');
 n=String(n);checkAttrName(n);
 var a=new Attr(null,isXml(this)?String(n):String(n).toLowerCase(),'');
 Object.defineProperty(a,'_d',{value:this});
 return a;};
/* Creating a node for another document: libdom ties a node to the
   document it was made in, so make it there. */
var DOC_MAKE={createElement:1,createTextNode:3,createComment:8,
 createDocumentFragment:11};
Object.keys(DOC_MAKE).forEach(function(m){
 P[m]=function(a){
  if(!isDoc(this))throw new TypeError(m+' is not a function');
  var n=NV.__vitaCreateIn?NV.__vitaCreateIn(this,DOC_MAKE[m],
   a===undefined?'':String(a)):null;
  return n||D[m](a);};});
/* in a document of XML a name keeps its capitals, and an element is in no
   namespace unless the document is XHTML's */
(function(){
 var html=P.createElement;
 function made(d,kind,a,b){
  if(!isDoc(d))throw new TypeError('Illegal invocation');
  return NV.__vitaCreateIn(d,kind,String(a),b);}
 P.createElement=function(t){
  var k=isDoc(this)?docKind(this):0;
  if(k<2)return html.apply(this,arguments);
  checkLocalName(t);
  return made(this,1,t,k===4?HTML_NS:null);};
 P.createElementNS=function(ns,t){
  needArgs(arguments.length,2,'createElementNS');
  checkElementName(t);
  nsExtract(ns,t,'createElementNS');
  return made(this,1,t,ns===undefined||ns===''?null:ns);};
 P.createCDATASection=function(t){
  if(!isXml(this))throw noCData();
  if(String(t).indexOf(']]>')>=0)throw badName();
  return made(this,4,t);};
 P.createProcessingInstruction=function(t,d){
  if(!nameOk(String(t))||String(d).indexOf('?>')>=0)throw badName();
  return made(this,7,t,String(d));};})();
function noCData(){
 return new DOMException("Failed to execute 'createCDATASection' on "+
  "'Document': This operation is not supported for HTML documents.",
  'NotSupportedError');}
/* Adoption: a node inserted into a fragment of this document becomes this
   document's (libdom adopts it in place), and leaves it again with no
   parent. importNode is that, on a copy. They handed back the node as it
   was, still another document's, which nothing could then insert. */
function adoptInto(doc,n){
 if(!n||typeof n!=='object'||n.nodeType===9)return n;
 if(n.ownerDocument===doc)return n;
 var f=doc.createDocumentFragment&&doc.createDocumentFragment();
 if(!f||!f.appendChild)return n;
 try{OWN_APPEND.call(f,n);OWN_REMOVE.call(f,n);}catch(e){}
 return n;}
/* a copy made for the page's document is upgraded, from a template's
   content too */
var ceImporting=0;
function importCopy(n,deep,into){
 if(!n||!n.cloneNode)return null;
 if(into!==D){CEclone++;try{return n.cloneNode(!!deep);}finally{CEclone--;}}
 ceImporting++;
 try{return n.cloneNode(!!deep);}finally{ceImporting--;}}
P.importNode=function(n,deep){
 var c=importCopy(n,deep,this);
 return isDoc(this)?adoptInto(this,c):c;};
P.adoptNode=function(n){return isDoc(this)?adoptInto(this,n):n;};
D.importNode=function(n,deep){
 CEhold++;
 try{return adoptInto(D,n&&n.cloneNode?importCopy(n,deep,D):n);}
 finally{ceClose();}};
D.adoptNode=function(n){return adoptInto(D,n);};
/* A copy of a document: one of its kind, with copies of its children
   when deep. There was no cloneNode on the page's document, and a parsed
   document's gave null. */
function cloneDocument(src,deep){
 var html=src===D||!isXml(src);
 var d=html?D.implementation.createHTMLDocument(''):
  D.implementation.createDocument(null,null,null),kind=src===D?1:NV.__vitaDocKind(src);
 if(kind)NV.__vitaDocKind(d,kind&7,src===D||kind>7);
 /* guarded: a child that will not go must not loop forever */
 var guard=0,f;
 while((f=d.firstChild)&&guard++<64){OWN_REMOVE.call(d,f);if(d.firstChild===f)break;}
 if(deep){
  /* the page's document object carries no childNodes of its own */
  var k=kidsOf(src)||(src.documentElement?[src.documentElement]:[]),i;
  for(i=0;i<k.length;i++){
   if(k[i].nodeType===10&&html)continue;
   if(k[i].nodeType===10){
    try{OWN_APPEND.call(d,D.implementation.createDocumentType(k[i].name,
     k[i].publicId,k[i].systemId));}catch(e){}
    continue;}
   try{OWN_APPEND.call(d,d.importNode(k[i],true));}catch(e){}}}
 return d;}
D.cloneNode=function(deep){return cloneDocument(D,!!deep);};
(function(){var c=P.cloneNode;
 P.cloneNode=function(deep){
  if(isDoc(this))return cloneDocument(this,!!deep);
  if(this.nodeType===10)return (this.ownerDocument||D).implementation.createDocumentType(this.name,this.publicId,this.systemId);
  var k=c.apply(this,arguments);
  if(k&&this.nodeType===1)cloneShadows(this,k,!!deep);
  return k;};
 /* a shadow root made clonable goes with its host, and so do those of
    the hosts a deep clone copies */
 function cloneShadows(a,b,deep){
  var r=SH_ROOT(a),i,nr,x,y;
  if(r&&r.__vsInit&&r.__vsInit.clonable&&!SH_ROOT(b)){
   i=r.__vsInit;
   try{
    nr=b.attachShadow({mode:SH_HOST(r,true)?'closed':'open',
     delegatesFocus:i.delegatesFocus,slotAssignment:i.slotAssignment,
     clonable:true,serializable:i.serializable});
    for(x=r.firstChild;x;x=x.nextSibling)OWN_APPEND.call(nr,x.cloneNode(true));}
   catch(e){}}
  if(!deep)return;
  for(x=a.firstChild,y=b.firstChild;x&&y;x=x.nextSibling,y=y.nextSibling)
   if(x.nodeType===1)cloneShadows(x,y,true);}})();
/* Each document has its own implementation: what it creates belongs to
   it, and the tests check exactly that. */
var IMPLS=new WeakMap(),IMPL_OF=new WeakMap();
Object.defineProperty(P,'implementation',{configurable:true,
 get:function(){
  if(!isDoc(this))return D.implementation;
  var i=IMPLS.get(this);
  if(!i){
   i=Object.create(REAL.DOMImplementation.prototype);
   IMPLS.set(this,i);IMPL_OF.set(i,this);}
  return i;}});
Object.defineProperty(P,'defaultView',{configurable:true,
 get:function(){return isDoc(this)?null:undefined;}});
/* an XPath expression is evaluated the same whichever document is asked */
['evaluate','createExpression','createNSResolver'].forEach(function(k){
 P[k]=function(){
  if(!isDoc(this))throw new TypeError('Illegal invocation');
  return D[k].apply(D,arguments);};});
Object.defineProperty(P,'rootElement',{configurable:true,get:function(){
 var e=isDoc(this)?docElement(this):null;
 return e&&e.namespaceURI==='http://www.w3.org/2000/svg'&&e.localName==='svg'?e:isDoc(this)?null:undefined;}});
Object.defineProperty(P,'contentType',{configurable:true,
 get:function(){return isDoc(this)?DOC_TYPES[docKind(this)]||'text/html':
  undefined;}});
/* A document made here (createHTMLDocument, DOMParser) has the metadata a
   document has: it was all undefined, and code that reads a parsed
   document's URL or characterSet took it for something else. */
(function(){
 /* for a document only: an element keeps what it had (charset reflects
    an attribute on script and meta) */
 function docProp(k,val){
  var d=Object.getOwnPropertyDescriptor(P,k);
  Object.defineProperty(P,k,{configurable:true,
   get:function(){
    if(isDoc(this))return val(this);
    return d?(d.get?d.get.call(this):d.value):undefined;},
   set:function(v){
    if(isDoc(this))return;
    if(d&&d.set)d.set.call(this,v);
    else Object.defineProperty(this,k,{value:v,writable:true,configurable:true,enumerable:true});}});}
 /* one parsed from text has the page's address */
 function url(doc){return doc.__vitaURL||
  (NV.__vitaDocKind(doc)&8?D.URL:'about:blank');}
 docProp('URL',url);docProp('documentURI',url);
 ['characterSet','charset','inputEncoding'].forEach(function(k){
  docProp(k,function(){return 'UTF-8';});});
 docProp('compatMode',function(d){return NV.__vitaQuirks(d)?'BackCompat':'CSS1Compat';});
 docProp('location',function(){return null;});
})();
Object.defineProperty(P,'name',{configurable:true,
 get:function(){
  if(this.nodeType===10)return String(this.nodeName);
  var v=this.getAttribute?OWN_GET.call(this,'name'):null;
  return v===null||v===undefined?'':v;},
 set:function(v){if(this.setAttribute)OWN_SET.call(this,'name',String(v));}});
Object.defineProperty(P,'doctype',{configurable:true,
 get:function(){
  if(!isDoc(this))return undefined;
  var c=kidsOf(this),i;
  for(i=0;i<c.length;i++)if(c[i].nodeType===10)return c[i];
  return null;}});

W.DOMParser=REAL.DOMParser||function(){};
REAL.DOMParser.prototype.parseFromString=function(str,type){
 var k,d;
 needArgs(arguments.length,2,'parseFromString');
 OTHER_DOCS=true;
 str=String(str);k=DOC_TYPES.indexOf(type=String(type));
 if(k<1)throw new TypeError("Failed to execute 'parseFromString' on "+
  "'DOMParser': The provided value '"+type+
  "' is not a valid enum value of type SupportedType.");
 if(k>1)return NV.__vitaParseXML(str,k)||scratchDocument('');
 var before=ALL_TPL();
 d=NV.__vitaParseDocument(str);
 if(!d)return scratchDocument('');
 if(ALL_TPL()!==before)NV.__vitaTemplatesIn(d,before);
 NV.__vitaDocKind(d,1,true);
 return d;};
REAL.Document.parseHTMLUnsafe=function(str){
 return new REAL.DOMParser().parseFromString(String(str),'text/html');};

/* --- character data ----------------------------------------------------- */
/* text.data is the text; every other tag keeps the data attribute, which
 * object elements resolve as a URL. */
(function(){var d=Object.getOwnPropertyDescriptor(P,'data');
 Object.defineProperty(P,'data',{configurable:true,
  get:function(){var t=this.nodeType;
   return t===7?String(this.nodeValue||''):
    t===3||t===4||t===8?String(this.textContent||''):d.get.call(this);},
  set:function(v){var t=this.nodeType;
   if(t===7)this.nodeValue=String(v);
   else if(t===3||t===4||t===8)this.textContent=String(v);else d.set.call(this,v);}});})();
/* a processing instruction's target is its name */
(function(){var d=Object.getOwnPropertyDescriptor(P,'target');
 if(d&&d.get)Object.defineProperty(P,'target',{configurable:true,
  get:function(){return this.nodeType===7?this.nodeName:d.get.call(this);},
  set:function(v){if(this.nodeType!==7)d.set.call(this,v);}});})();
P.splitText=function(o){
 needArgs(arguments.length,1,'splitText');
 var t=cdText(this),n,p=this.parentNode,self=this,i;
 o=toULong(o);cdCheck(this,o);
 n=(this.ownerDocument||D).createTextNode(t.slice(o));
 if(p){
  OWN_INSERT.call(p,n,this.nextSibling);
  if(liveOn){
   i=indexOfNode(this);
   liveEach(function(s){
    if(s.sc===self&&s.so>o){s.sc=n;s.so-=o;}
    if(s.ec===self&&s.eo>o){s.ec=n;s.eo-=o;}
    if(s.sc===p&&s.so===i+1)s.so++;
    if(s.ec===p&&s.eo===i+1)s.eo++;});}}
 cdSet(this,t,o,t.length-o,'');
 return n;};
Object.defineProperty(P,'wholeText',{configurable:true,get:function(){
 var n=this,t='';
 while(n.previousSibling&&(n.previousSibling.nodeType===3||n.previousSibling.nodeType===4))n=n.previousSibling;
 for(;n&&(n.nodeType===3||n.nodeType===4);n=n.nextSibling)t+=cdText(n);
 return t;}});

/* --- tables, dialogs, slots and media ----------------------------------- */
/* The table API, as the HTML standard has it (VitaSurf): rows are a
   table's own, its head's first and its foot's last, and not those of a
   table inside it; each collection is one live object. */
var TABLE_LISTS=new WeakMap();
function tableList(el,k,items){
 var m=TABLE_LISTS.get(el);
 if(!m)TABLE_LISTS.set(el,m={});
 return m[k]||(m[k]=liveCollection(items,null,true));}
function childrenOf(el,tags){
 var out=[],n;
 for(n=el.firstElementChild;n;n=n.nextElementSibling)
  if(tags.indexOf(' '+n.tagName+' ')>=0)out.push(n);
 return out;}
function isSection(t){return t==='TBODY'||t==='THEAD'||t==='TFOOT';}
function rowArray(el){
 var head=[],body=[],foot=[],n,to;
 if(el.tagName!=='TABLE')return childrenOf(el,' TR ');
 for(n=el.firstElementChild;n;n=n.nextElementSibling){
  if(n.tagName==='TR')body.push(n);
  else if(isSection(n.tagName)){
   to=n.tagName==='THEAD'?head:n.tagName==='TFOOT'?foot:body;
   to.push.apply(to,childrenOf(n,' TR '));}}
 return head.concat(body,foot);}
function indexError(what){return new REAL.DOMException(what,'IndexSizeError');}
(function(){var d=Object.getOwnPropertyDescriptor(P,'rows');
 Object.defineProperty(P,'rows',{configurable:true,get:function(){
  var t=this.tagName,self=this;
  return t==='TABLE'||isSection(t)?
   tableList(this,'rows',function(){return rowArray(self);}):d.get.call(this);},
  set:function(v){var t=this.tagName;if(t!=='TABLE'&&!isSection(t))d.set.call(this,v);}});})();
Object.defineProperty(P,'cells',{configurable:true,get:function(){
 var self=this;
 return this.tagName!=='TR'?undefined:
  tableList(this,'cells',function(){return childrenOf(self,' TD TH ');});}});
Object.defineProperty(P,'tBodies',{configurable:true,get:function(){
 var self=this;
 return this.tagName!=='TABLE'?undefined:
  tableList(this,'tBodies',function(){return childrenOf(self,' TBODY ');});}});
Object.defineProperty(P,'cellIndex',{configurable:true,get:function(){
 var p=this.parentNode;
 if(this.tagName!=='TD'&&this.tagName!=='TH')return undefined;
 return p&&p.tagName==='TR'?childrenOf(p,' TD TH ').indexOf(this):-1;}});
Object.defineProperty(P,'rowIndex',{configurable:true,get:function(){
 if(this.tagName!=='TR')return -1;
 var t=this.parentNode;
 if(t&&isSection(t.tagName))t=t.parentNode;
 return t&&t.tagName==='TABLE'?rowArray(t).indexOf(this):-1;}});
Object.defineProperty(P,'sectionRowIndex',{configurable:true,get:function(){
 var s=this.parentNode;
 return this.tagName==='TR'&&s&&(s.tagName==='TABLE'||isSection(s.tagName))?
  rowArray(s).indexOf(this):-1;}});
function tableSection(el,tag){return childrenOf(el,' '+tag+' ')[0]||null;}
/* a caption goes first; a head after what are captions and column
   groups; a foot last */
function tablePlace(el,tag,e){
 var n=el.firstElementChild;
 if(tag==='TFOOT'){OWN_APPEND.call(el,e);return;}
 if(tag==='THEAD')
  while(n&&(n.tagName==='CAPTION'||n.tagName==='COLGROUP'))n=n.nextElementSibling;
 else n=el.firstChild;
 OWN_INSERT.call(el,e,n);}
[['caption','CAPTION','Caption'],['tHead','THEAD','THead'],['tFoot','TFOOT','TFoot']].forEach(function(r){
 var k=r[0],tag=r[1];
 Object.defineProperty(P,k,{configurable:true,
  get:function(){return this.tagName==='TABLE'?tableSection(this,tag):null;},
  set:function(v){
   var old;
   if(this.tagName!=='TABLE'){shadowProp(this,k,v);return;}
   if(v===undefined)v=null;
   if(v!==null&&!(v.nodeType===1&&(tag==='CAPTION'?v.tagName===tag:isSection(v.tagName))))
    throw new TypeError("Failed to set the '"+k+"' property on 'HTMLTableElement': "+
     "Failed to convert value to '"+(tag==='CAPTION'?'HTMLTableCaptionElement':
     'HTMLTableSectionElement')+"'.");
   if(v!==null&&v.tagName!==tag)
    throw new REAL.DOMException("Failed to set the '"+k+"' property on 'HTMLTableElement': "+
     "Not a "+tag.toLowerCase()+' element.','HierarchyRequestError');
   old=tableSection(this,tag);
   if(old===v)return;
   if(old)old.remove();
   if(v)tablePlace(this,tag,v);}});
 P['create'+r[2]]=function(){
  var e=tableSection(this,tag);
  if(!e){e=OWN_MAKE.call(D,tag.toLowerCase());tablePlace(this,tag,e);}
  return e;};
 P['delete'+r[2]]=function(){var e=tableSection(this,tag);if(e)e.remove();};});
P.createTBody=function(){
 var e=OWN_MAKE.call(D,'tbody'),b=childrenOf(this,' TBODY ');
 OWN_INSERT.call(this,e,b.length?b[b.length-1].nextSibling:null);
 return e;};
P.insertRow=function(i){
 var rows=rowArray(this),tr,b;
 i=i===undefined?-1:i|0;
 if(i< -1||i>rows.length)
  throw indexError("Failed to execute 'insertRow' on '"+ifaceOf(this)+"': The provided index ("+
   i+') is outside the range [-1, '+rows.length+'].');
 tr=OWN_MAKE.call(D,'tr');
 if(i===-1)i=rows.length;
 if(this.tagName!=='TABLE')OWN_INSERT.call(this,tr,rows[i]||null);
 else if(!rows.length){
  b=childrenOf(this,' TBODY ');
  OWN_APPEND.call((b.length?b[b.length-1]:this.createTBody()),tr);
 }else if(i===rows.length)OWN_APPEND.call(rows[i-1].parentNode,tr);
 else OWN_INSERT.call(rows[i].parentNode,tr,rows[i]);
 return tr;};
P.deleteRow=function(i){
 needArgs(arguments.length,1,'deleteRow');
 var rows=rowArray(this);
 i=i|0;
 if(i===-1&&!rows.length)return;
 if(i===-1)i=rows.length-1;
 if(i<0||i>=rows.length)
  throw indexError("Failed to execute 'deleteRow' on '"+ifaceOf(this)+"': The provided index ("+
   i+') is outside the range.');
 rows[i].remove();};
P.insertCell=function(i){
 var cells=childrenOf(this,' TD TH '),td;
 i=i===undefined?-1:i|0;
 if(i< -1||i>cells.length)
  throw indexError("Failed to execute 'insertCell' on 'HTMLTableRowElement': The value provided ("+
   i+') is outside the range [-1, '+cells.length+'].');
 td=OWN_MAKE.call(D,'td');
 OWN_INSERT.call(this,td,i===-1?null:cells[i]||null);
 return td;};
P.deleteCell=function(i){
 needArgs(arguments.length,1,'deleteCell');
 var cells=childrenOf(this,' TD TH ');
 i=i|0;
 if(i===-1&&!cells.length)return;
 if(i===-1)i=cells.length-1;
 if(i<0||i>=cells.length)
  throw indexError("Failed to execute 'deleteCell' on 'HTMLTableRowElement': The value provided ("+
   i+') is outside the range.');
 cells[i].remove();};
function ifaceOf(t){return t.tagName==='TABLE'?'HTMLTableElement':'HTMLTableSectionElement';}
/* Dialogs, by the HTML standard's steps (VitaSurf): shown and hidden by the
 * open attribute, which their default style goes by; a beforetoggle that
 * may refuse an opening; toggle and close each a task of its own; focus to
 * what is in the dialog, and back where it was. close() of one that was not
 * open had sent a close, and show() had sent nothing. */
var DIALOG_FROM=new WeakMap();
function dialogError(m,why){
 return new DOMException("Failed to execute '"+m+"' on 'HTMLDialogElement': "+why,
  'InvalidStateError');}
function dialogOpen(el,m,modal){
 if(OWN_HAS.call(el,'open')){
  if(el.matches(':modal')===modal)return;
  throw dialogError(m,modal?'The dialog is already open as a non-modal dialog, and therefore cannot be opened as a modal dialog.':
   'The dialog is already open as a modal dialog, and therefore cannot be opened as a non-modal dialog.');}
 if(modal&&!el.isConnected)throw dialogError(m,'The element is not in a Document.');
 if(popShown(el))throw dialogError(m,'The dialog is already open as a Popover, and therefore cannot be opened as '+
  (modal?'a modal dialog.':'a non-modal dialog.'));
 if(!el.dispatchEvent(uaEvent(new REAL.ToggleEvent('beforetoggle',
   {oldState:'closed',newState:'open',cancelable:true}))))return;
 /* a listener may have changed things */
 if(OWN_HAS.call(el,'open')||popShown(el)||modal&&!el.isConnected)return;
 popQueueToggle(el,'closed','open');
 if(modal)NV.__vitaTopLayer(el,2,true);
 OWN_SET.call(el,'open','');
 if(!el.isConnected)return;
 DIALOG_FROM.set(el,focused);
 var t=OWN_HAS.call(el,'autofocus')?el:null,l,i;
 if(!t){
  l=el.querySelectorAll('[autofocus]');
  for(i=0;i<l.length&&!t;i++)if(focusable(l[i]))t=l[i];}
 t=t||firstFocusable(el)||el;
 if(focused!==t)moveFocus(t,false);}
P.show=function(){dialogOpen(this,'show',false);};
P.showModal=function(){dialogOpen(this,'showModal',true);};
P.close=function(v){
 var el=this,was,modal;
 if(!OWN_HAS.call(el,'open'))return;
 el.dispatchEvent(uaEvent(new REAL.ToggleEvent('beforetoggle',
  {oldState:'open',newState:'closed'})));
 if(!OWN_HAS.call(el,'open'))return;
 popQueueToggle(el,'open','closed');
 modal=el.matches(':modal');
 NV.__vitaTopLayer(el,2,false);
 OWN_DROP.call(el,'open');
 if(v!==undefined)el.returnValue=String(v);
 was=DIALOG_FROM.get(el);DIALOG_FROM.delete(el);
 /* a modal's goes back; another's only from inside it */
 if(focused&&(modal||el.contains(focused))&&focused!==was)
  moveFocus(was&&ceInDoc(was)?was:null,false);
 NV.__vitaQueueTask(function(){el.dispatchEvent(uaEvent(new Event('close')));});};
P.requestClose=function(v){
 if(OWN_HAS.call(this,'open')&&
   this.dispatchEvent(uaEvent(new Event('cancel',{cancelable:true}))))this.close(v);};
Object.defineProperty(P,'returnValue',{configurable:true,
 get:function(){return this.__returnValue||'';},set:function(v){this.__returnValue=String(v);}});
Object.defineProperty(P,'closedBy',{configurable:true,
 get:function(){return OWN_GET.call(this,'closedby')||'auto';},
 set:function(v){OWN_SET.call(this,'closedby',String(v));}});
/* A slot with no shadow tree shows whatever was assigned to it in the
 * light DOM, which here is the host's children with a matching slot. */
function slotAssigned(slot){
 var name=OWN_GET.call(slot,'name')||'',root=slot.getRootNode(),
  host=shadowHost(root),first;
 if(!host)return [];
 if(NV.__vsManualRoot&&NV.__vsManualRoot(root))
  return (slot.__vsManual||[]).filter(function(n){
   return n.parentNode===host&&NV.__vsManualSlot(n,root)===slot;});
 /* only the first slot of a name takes what has that name */
 first=listOf(root.querySelectorAll('slot')).filter(function(s){
  return (OWN_GET.call(s,'name')||'')===name;})[0];
 if(first!==slot)return [];
 return kidsOf(host).filter(function(n){
  if(n.nodeType===3)return name==='';
  return n.nodeType===1&&(OWN_GET.call(n,'slot')||'')===name;});}
/* {flatten: true}: a slot with nothing assigned gives its own children,
   and a slot among what is given gives what it is given in turn */
function slotFlat(slot,out){
 var l=slotAssigned(slot),i,n;
 if(!l.length)l=kidsOf(slot).filter(function(c){return c.nodeType===1||c.nodeType===3;});
 for(i=0;i<l.length;i++){
  n=l[i];
  if(n.nodeType===1&&n.tagName==='SLOT'&&shadowHost(n.getRootNode()))slotFlat(n,out);
  else out.push(n);}
 return out;}
P.assignedNodes=function(o){
 if(this.tagName!=='SLOT')return [];
 return o&&o.flatten?slotFlat(this,[]):slotAssigned(this);};
P.assignedElements=function(o){return this.assignedNodes(o).filter(function(n){return n.nodeType===1;});};
/* Media elements (VitaSurf), as the HTML standard's media element has
 * them: the resource selection algorithm over src and <source>, the
 * network and ready states, the play promise and the events in the
 * order it gives them. A player in C (NV.__vitaMediaOpen) fetches,
 * demuxes and decodes; its tick tells this what happened
 * (NV.__vitaMediaEvent). Sound may start without the user only muted,
 * or within five seconds of their last key or tap, as Chrome's autoplay
 * policy has it. */
(function(){
 var MS=new WeakMap(),BYID=new Map();
 /* a MediaElementAudioSourceNode follows its element's player as it is
    made again (webaudio.js) */
 var ROUTE=new WeakMap();
 function routed(el,id){var f=ROUTE.get(el);if(f)try{f(id);}catch(e){}}
 NV.__vitaMediaRoute=function(el,f){
  ROUTE.set(el,f);var s=MS.get(el);if(s&&s.id)f(s.id);};
 var attachObjectURL=function(){return false;},detachHook=function(){},
  sourceRanges=function(){return [];};
 var EMPTY=0,IDLE=1,LOADING=2,NO_SOURCE=3;
 var NOTHING=0,METADATA=1,CURRENT=2,FUTURE=3,ENOUGH=4;
 function isMedia(el){var t=el&&el.tagName;return t==='VIDEO'||t==='AUDIO';}
 function st(el){
  var s=MS.get(el);
  if(!s){
   s={id:0,net:EMPTY,ready:NOTHING,paused:true,ended:false,seeking:false,
    time:0,dur:NaN,vw:0,vh:0,err:null,vol:1,muted:null,rate:1,drate:null,
    autoplaying:true,promises:[],cur:'',gen:0,buf:0,pitch:true,
    srcList:null,srcAt:0,obj:null,started:false,played:null,
    sentLoaded:false,sentCanplay:false,sentThrough:false,blocked:false};
   MS.set(el,s);}
  return s;}
 function fire(el,type){
  var e=new Event(type);
  /* its text tracks (captions.js) go by them too */
  if(NV.__vitaTracksHear)NV.__vitaTracksHear(el,type);
  else if(type==='loadstart'&&el.querySelector('track')&&NV.__vitaMediaCaption){
   NV.__vitaRunUnit('captions','a <track>');NV.__vitaTracksHear(el,type);}
  el.dispatchEvent(uaEvent(e));}
 function later(fn){setTimeout(fn,0);}
 function mutedOf(el,s){return s.muted===null?OWN_HAS.call(el,'muted'):s.muted;}
 function rateOf(s){return s.rate;}
 function MediaErr(code,msg){
  var e=Object.create(REAL.MediaError.prototype);
  e.code=code;e.message=msg||'';
  return e;}
 W.MediaError=function MediaError(){throw new TypeError('Illegal constructor');};
 eventSlots(REAL.MediaError.prototype,['code','message'],true);
 [['MEDIA_ERR_ABORTED',1],['MEDIA_ERR_NETWORK',2],['MEDIA_ERR_DECODE',3],
  ['MEDIA_ERR_SRC_NOT_SUPPORTED',4]].forEach(function(c){
  REAL.MediaError[c[0]]=c[1];REAL.MediaError.prototype[c[0]]=c[1];});
 /* TimeRanges: a list of start and end times, read through start(i)
    and end(i) */
 function Ranges(list){
  var r=Object.create(REAL.TimeRanges.prototype);
  r.__r=list;return r;}
 W.TimeRanges=function TimeRanges(){throw new TypeError('Illegal constructor');};
 Object.defineProperty(REAL.TimeRanges.prototype,'length',{configurable:true,
  get:function(){return this.__r.length;}});
 function rangeIdx(r,i,fn){
  i=Number(i);
  if(!(i>=0&&i<r.__r.length))throw new DOMException("Failed to execute '"+fn+
   "' on 'TimeRanges': The index provided ("+i+") is greater than or equal "+
   "to the maximum bound ("+r.__r.length+").",'IndexSizeError');
  return r.__r[i|0];}
 REAL.TimeRanges.prototype.start=function(i){return rangeIdx(this,i,'start')[0];};
 REAL.TimeRanges.prototype.end=function(i){return rangeIdx(this,i,'end')[1];};

 /* the pending play promises, settled together */
 function resolvePlay(s){
  var l=s.promises;s.promises=[];
  l.forEach(function(p){p.resolve();});}
 function rejectPlay(s,err){
  var l=s.promises;s.promises=[];
  l.forEach(function(p){p.reject(err);});}

 function closePlayer(s){
  if(s.id){NV.__vitaMediaClose(s.id);BYID.delete(s.id);s.id=0;}
  detachHook(s);}

 /* the load algorithm */
 function load(el){
  var s=st(el);
  s.gen++;
  s.autoplaying=true;
  if(s.promises.length)rejectPlay(s,new DOMException(
   'The play() request was interrupted by a new load request.','AbortError'));
  if(s.net===LOADING||s.net===IDLE){
   (function(g){later(function(){fire(el,'abort');});})(s.gen);}
  if(s.net!==EMPTY){
   closePlayer(s);
   later(function(){fire(el,'emptied');});
   s.ready=NOTHING;
   if(!s.paused)s.paused=true;
   if(s.seeking)s.seeking=false;
   s.time=0;
   if(s.dur===s.dur){s.dur=NaN;later(function(){fire(el,'durationchange');});}
   s.vw=s.vh=0;s.buf=0;
  }
  s.ended=false;s.started=false;
  /* those of the load before: one put in now is found by this one's
     selection, and had been taken here and by it too */
  s.srcList=null;
  s.sentLoaded=s.sentCanplay=s.sentThrough=false;
  s.rate=s.drate===null?1:s.drate;
  s.err=null;
  s.played=null;
  select(el);}

 /* the resource selection algorithm */
 function select(el){
  var s=st(el),g=s.gen;
  s.net=NO_SOURCE;
  later(function(){
   if(s.gen!==g)return;
   /* a <source> put in while this load was pending may already have
      attached a source (NV.__vitaMediaNew): take that one, not again */
   if(s.id||s.ms)return;
   if(s.obj){s.net=LOADING;fire(el,'loadstart');
    tryObject(el,s.obj);return;}
   if(OWN_HAS.call(el,'src')){
    var v=OWN_GET.call(el,'src');
    s.net=LOADING;fire(el,'loadstart');
    if(v===''){fail(el,4,'the src attribute is empty');return;}
    tryURL(el,el.src,null);
    return;}
   s.srcList=[];
   for(var c=el.firstElementChild;c;c=c.nextElementSibling)
    if(c.tagName==='SOURCE')s.srcList.push(c);
   /* a video the processor would decode is tried after one the hardware
      does (VitaSurf), whichever the page put first: the same pictures,
      and all of them shown */
   s.srcList=s.srcList.filter(function(c){return !softVideo(c);}).concat(
    s.srcList.filter(softVideo));
   s.srcAt=0;
   if(!s.srcList.length){s.net=EMPTY;return;}
   s.net=LOADING;fire(el,'loadstart');
   nextSource(el);});}
 function softVideo(c){
  var t=OWN_GET.call(c,'type')||'';
  return /^\s*video\/(webm|(x-)?matroska)\s*(;|$)/i.test(t)&&
   NV.__vitaMediaCanPlay(t,false)>0;}
 function nextSource(el){
  var s=st(el);
  while(s.srcAt<s.srcList.length){
   var c=s.srcList[s.srcAt++],src=OWN_GET.call(c,'src'),
    type=OWN_GET.call(c,'type'),media=OWN_GET.call(c,'media');
   if(src===null||src==='')continue;
   if(type&&NV.__vitaMediaCanPlay(type,false)===0){
    (function(c){later(function(){fire(c,'error');});})(c);continue;}
   if(media&&W.matchMedia&&!W.matchMedia(media).matches)continue;
   tryURL(el,c.src,c);
   return;}
  /* none would do: wait for another source */
  s.net=NO_SOURCE;
  s.cur='';}
 function tryURL(el,url,source){
  var s=st(el);
  s.cur=url;
  s.source=source;
  var preload=OWN_GET.call(el,'preload'),pre=preload==='none'?0:
   (preload==='auto'||preload===''?2:1);
  if(el.autoplay||!s.paused)pre=2;
  if(String(url).indexOf('blob:')===0&&attachObjectURL(el,String(url)))return;
  if(/^data:/i.test(String(url))){openDataURL(el,String(url));return;}
  var id=NV.__vitaMediaOpen(el,url,el.tagName==='VIDEO',pre);
  if(!id){failSource(el,'the resource could not be fetched');return;}
  s.id=id;BYID.set(id,el);routed(el,id);
  NV.__vitaMediaControl(id,4,s.vol,mutedOf(el,s));
  if(s.rate!==1)NV.__vitaMediaControl(id,5,s.rate);
  if(!s.paused)NV.__vitaMediaControl(id,1,0);
  if(pre===0)later(function(){if(st(el).id===id){s.net=IDLE;fire(el,'suspend');}});}
 /* a data: URL's bytes are played as they are, as a Blob's are
    (VitaSurf): the fetcher takes http and https alone, and the libraries
    that test whether a video may start, can-autoplay among them, play
    a tiny MP4 written into a data: URL, which had failed to load */
 function openDataURL(el,url){
  var s=st(el),c=url.indexOf(','),head,body,txt=null,u,i,id;
  if(c<0){failSource(el,'the data: URL has no data');return;}
  head=url.slice(5,c);body=url.slice(c+1);
  try{body=unescape(body);}catch(e){}
  if(/;[\t\n\f\r ]*base64[\t\n\f\r ]*$/i.test(head)){
   if(typeof ATOB==='function')txt=ATOB(body);}
  else txt=body;
  if(txt===null){failSource(el,'the data: URL could not be decoded');return;}
  u=new Uint8Array(txt.length);
  for(i=0;i<txt.length;i++)u[i]=txt.charCodeAt(i)&255;
  id=NV.__vitaMediaOpenBytes(el,u.buffer,el.tagName==='VIDEO');
  if(!id){failSource(el,'the data: URL could not be played');return;}
  s.id=id;BYID.set(id,el);routed(el,id);
  NV.__vitaMediaControl(id,4,s.vol,mutedOf(el,s));
  if(s.rate!==1)NV.__vitaMediaControl(id,5,s.rate);
  if(!s.paused)NV.__vitaMediaControl(id,1,0);}
 function tryObject(el,o){
  if(o instanceof REAL.MediaSource){st(el).cur='';attachSource(el,o);return;}
  fail(el,4,'this kind of srcObject is not played here');}
 /* a source failed: with <source> elements, the next is tried */
 function failSource(el,msg){
  var s=st(el);
  closePlayer(s);
  if(s.source){
   var c=s.source;s.source=null;
   later(function(){fire(c,'error');});
   nextSource(el);return;}
  fail(el,4,msg);}
 function fail(el,code,msg){
  var s=st(el);
  closePlayer(s);
  s.err=MediaErr(code,msg);
  s.net=code===4?NO_SOURCE:IDLE;
  if(code===4)rejectPlay(s,new DOMException(
   'Failed to load because no supported source was found.','NotSupportedError'));
  later(function(){fire(el,'error');});}

 function setReady(el,s,r){
  var was=s.ready;
  if(r===was)return;
  s.ready=r;
  if(was<METADATA&&r>=METADATA){}
  if(was<CURRENT&&r>=CURRENT&&!s.sentLoaded){
   s.sentLoaded=true;fire(el,'loadeddata');}
  if(r>=FUTURE&&was<FUTURE){
   if(!s.sentCanplay||true)fire(el,'canplay');
   s.sentCanplay=true;
   if(!s.paused){fire(el,'playing');resolvePlay(s);}}
  if(r===ENOUGH&&!s.sentThrough){
   s.sentThrough=true;fire(el,'canplaythrough');}
  if(r>=FUTURE&&s.paused&&s.autoplaying&&el.autoplay)autoplay(el,s);
  if(r<FUTURE&&was>=FUTURE&&!s.paused&&!s.ended)fire(el,'waiting');}
 function allowed(el,s){
  return mutedOf(el,s)||s.vol===0||NV.__vitaUserActive();}
 function autoplay(el,s){
  if(!allowed(el,s)){
   if(!s.blocked){s.blocked=true;
    if(W.console&&console.debug)console.debug(
     'Autoplay of a '+el.tagName.toLowerCase()+' with sound was not allowed');}
   return;}
  s.paused=false;
  s.autoplaying=false;
  s.started=true;
  fire(el,'play');
  if(s.id)NV.__vitaMediaControl(s.id,1,0);
  fire(el,'playing');}

 /* what the player's tick says happened */
 NV.__vitaMediaEvent=function(id,bits,ready,time,dur,vw,vh,ended,waiting,
                               err,msg,buffered){
  var el=BYID.get(id);
  if(!el)return;
  var s=st(el);
  if(bits&16){ /* error */
   if(!s.sentLoaded&&ready<METADATA&&err===4){failSource(el,msg);return;}
   s.err=MediaErr(err,msg);
   s.net=IDLE;
   fire(el,'error');
   return;}
  s.buf=buffered;
  if(bits&1){ /* metadata: the state first, as the standard has it */
   s.dur=dur;s.vw=vw;s.vh=vh;s.net=LOADING;
   s.ready=METADATA;
   fire(el,'durationchange');
   if(el.tagName==='VIDEO'&&vw)fire(el,'resize');
   fire(el,'loadedmetadata');}
  else if(bits&2){
   if(!(dur===s.dur)){s.dur=dur;fire(el,'durationchange');}}
  if(bits&4&&(vw!==s.vw||vh!==s.vh)){s.vw=vw;s.vh=vh;fire(el,'resize');}
  if(!s.seeking||bits&32)s.time=time;
  if(bits&32){ /* seeked */
   s.seeking=false;
   s.time=time;
   fire(el,'timeupdate');
   fire(el,'seeked');}
  if(bits&(1<<17))setReady(el,s,ready);
  if(bits&64&&!s.paused)fire(el,'waiting');
  if(bits&128&&!s.paused){fire(el,'playing');}
  if(bits&(1<<16))fire(el,'timeupdate');
  if(bits&(1<<18))fire(el,'progress');
  if(bits&(1<<19)){s.net=IDLE;fire(el,'suspend');}
  if(bits&(1<<20))fire(el,'waitingforkey');
  if(bits&8){ /* ended */
   s.time=time;
   if(el.loop){
    s.ended=false;seek(el,0,false);
    NV.__vitaMediaControl(id,1,0);
    return;}
   s.ended=true;
   fire(el,'timeupdate');
   if(!s.paused){s.paused=true;fire(el,'pause');}
   fire(el,'ended');}};

 /* elements put into a document: the parser's, and <source>s */
 NV.__vitaMediaNew=function(el){
  if(el.tagName==='SOURCE'){
   var m=el.parentNode;
   if(isMedia(m)){var s=st(m);
    if(s.net===EMPTY&&!OWN_HAS.call(m,'src'))load(m);
    else if(s.net===NO_SOURCE&&s.srcList&&s.srcList.indexOf(el)<0){
     s.srcList.push(el);s.net=LOADING;nextSource(m);}}
   return;}
  if(!isMedia(el))return;
  var s=st(el);
  if(s.net===EMPTY)load(el);};

 /* an element the parser has just put in, read before the task that
    begins its resource selection: it begins now, as the parser's
    insertion begins it synchronously */
 function ensure(el){
  var s=st(el);
  if(s.net===EMPTY&&el.isConnected&&
     (OWN_HAS.call(el,'src')||el.querySelector('source')))load(el);
  return s;}
 function seek(el,t,fast){
  var s=st(el);
  if(s.ready===NOTHING||!s.id){s.pendingSeek=t;return;}
  t=Number(t);
  if(!(t>=0))t=0;
  if(s.dur===s.dur&&t>s.dur)t=s.dur;
  s.seeking=true;s.ended=false;s.time=t;s.started=true;
  NV.__vitaMediaControl(s.id,3,t);
  fire(el,'seeking');}

 P.load=function(){if(isMedia(this))load(this);};
 P.canPlayType=function(type){
  if(!(NV.__vitaIsNode?NV.__vitaIsNode(this):isNode(this))||!isMedia(this))throw new TypeError('Illegal invocation');
  if(!arguments.length)throw new TypeError("Failed to execute 'canPlayType' on 'HTMLMediaElement': 1 argument required, but only 0 present.");
  var v=NV.__vitaMediaCanPlay(String(type),false);
  return v===2?'probably':(v===1?'maybe':'');};
 P.play=function(){
  var el=this,s=st(el);
  return new Promise(function(resolve,reject){
   if(!isMedia(el)){resolve();return;}
   if(s.err&&s.err.code===4){reject(new DOMException(
    'Failed to load because no supported source was found.','NotSupportedError'));return;}
   if(!allowed(el,s)){reject(new DOMException(
    "play() failed because the user didn't interact with the document first.",
    'NotAllowedError'));return;}
   if(s.net===EMPTY)load(el);
   if(s.ended){s.ended=false;seek(el,0,false);}
   s.promises.push({resolve:resolve,reject:reject});
   s.autoplaying=false;
   if(s.paused){
    s.paused=false;s.started=true;
    later(function(){fire(el,'play');
     if(s.ready<=CURRENT)fire(el,'waiting');
     else{fire(el,'playing');resolvePlay(s);}});
    if(s.id)NV.__vitaMediaControl(s.id,1,0);}
   else if(s.ready>=FUTURE)later(function(){resolvePlay(s);});});};
 P.pause=function(){
  var el=this,s=st(el);
  if(!isMedia(el))return;
  if(s.net===EMPTY)load(el);
  s.autoplaying=false;
  if(!s.paused){
   s.paused=true;
   if(s.id)NV.__vitaMediaControl(s.id,2,0);
   later(function(){fire(el,'timeupdate');fire(el,'pause');
    rejectPlay(s,new DOMException(
     'The play() request was interrupted by a call to pause().','AbortError'));});}};
 P.fastSeek=function(t){seek(this,t,true);};
 /* a member other elements have as well (an img's currentSrc, a
    script's crossOrigin) keeps what they had */
 function prop(n,get,set){
  var was=Object.getOwnPropertyDescriptor(P,n);
  if(was&&(was.get||was.set)){
   var g=get,st2=set;
   get=function(){return isMedia(this)||!was.get?g.call(this):was.get.call(this);};
   set=function(v){if(isMedia(this)||!was.set){if(st2)st2.call(this,v);}
    else was.set.call(this,v);};}
  Object.defineProperty(P,n,{configurable:true,enumerable:true,get:get,set:set});}
 prop('currentTime',function(){
  if(!isMedia(this))return undefined;
  var s=st(this);
  if(s.id&&!s.paused&&!s.seeking)s.time=NV.__vitaMediaTime(s.id);
  return s.time;},function(v){
  if(!isMedia(this))return;
  v=Number(v);
  if(v!==v)throw new TypeError("Failed to set the 'currentTime' property on "+
   "'HTMLMediaElement': The provided double value is non-finite.");
  var s=st(this);
  if(s.ready===NOTHING){s.pendingSeek=v;s.time=v;return;}
  seek(this,v,false);});
 prop('duration',function(){return isMedia(this)?st(this).dur:undefined;});
 prop('paused',function(){return isMedia(this)?st(this).paused:undefined;});
 prop('ended',function(){
  if(!isMedia(this))return undefined;
  var s=st(this);return s.ended&&!this.loop;});
 prop('seeking',function(){return isMedia(this)?st(this).seeking:undefined;});
 prop('readyState',function(){
  if(this.tagName==='TRACK')return NV.__vitaTrackState?NV.__vitaTrackState(this):0;
  return isMedia(this)?ensure(this).ready:undefined;});
 prop('networkState',function(){return isMedia(this)?ensure(this).net:undefined;});
 prop('error',function(){return isMedia(this)?st(this).err:undefined;});
 prop('currentSrc',function(){return isMedia(this)?st(this).cur:undefined;});
 prop('srcObject',function(){return isMedia(this)?st(this).obj:undefined;},
  function(v){if(!isMedia(this))return;st(this).obj=v||null;load(this);});
 /* Encrypted Media Extensions (vita/js/eme.js, a unit run the first time
    a page asks for a key system or appends an encrypted stream): the
    element's MediaKeys, which the unit's setMediaKeys sets, and what the
    unit needs of the element */
 var MKEYS=new WeakMap();
 function emeRun(why){if(NV.__vitaRunUnit)NV.__vitaRunUnit('eme',why);}
 NV.__vitaEmeEl={keys:MKEYS,isMedia:isMedia,
  typeOk:function(t){return MediaSource.isTypeSupported(t);},
  idOf:function(el){var s=MS.get(el);return s&&s.ms?s.id:0;}};
 prop('mediaKeys',function(){return isMedia(this)?(MKEYS.get(this)||null):undefined;});
 P.setMediaKeys=function setMediaKeys(mediaKeys){
  if(!isMedia(this))return Promise.reject(new TypeError('Illegal invocation'));
  if(arguments.length<1)return Promise.reject(new TypeError("Failed to execute "+
   "'setMediaKeys' on 'HTMLMediaElement': 1 argument required, but only 0 present."));
  if(mediaKeys===null&&!MKEYS.get(this))return Promise.resolve();
  emeRun('setMediaKeys');
  if(typeof NV.__vitaEmeSetKeys!=='function')return Promise.reject(new TypeError(
   "Failed to execute 'setMediaKeys' on 'HTMLMediaElement': parameter 1 is not of type 'MediaKeys'."));
  return NV.__vitaEmeSetKeys(this,mediaKeys);};
 defineHandlers(P,['encrypted','waitingforkey']);
 prop('volume',function(){return isMedia(this)?st(this).vol:undefined;},
  function(v){
  if(!isMedia(this))return;
  v=Number(v);
  if(!(v>=0&&v<=1))throw new DOMException("Failed to set the 'volume' "+
   "property on 'HTMLMediaElement': The volume provided ("+v+
   ") is outside the range [0, 1].",'IndexSizeError');
  var s=st(this),el=this;
  if(v===s.vol)return;
  s.vol=v;
  if(s.id)NV.__vitaMediaControl(s.id,4,v,mutedOf(el,s));
  later(function(){fire(el,'volumechange');});});
 prop('muted',function(){return isMedia(this)?mutedOf(this,st(this)):undefined;},
  function(v){
  if(!isMedia(this))return;
  var s=st(this),el=this;v=!!v;
  if(v===mutedOf(el,s)){s.muted=v;return;}
  s.muted=v;
  if(s.id)NV.__vitaMediaControl(s.id,4,s.vol,v);
  later(function(){fire(el,'volumechange');});
  /* unmuted with no activation: paused, as Chrome does */
  if(!v&&!s.paused&&!allowed(el,s)){el.pause();}});
 prop('defaultMuted',function(){return isMedia(this)?OWN_HAS.call(this,'muted'):undefined;},
  function(v){if(v)OWN_SET.call(this,'muted','');else OWN_DROP.call(this,'muted');});
 prop('playbackRate',function(){return isMedia(this)?st(this).rate:undefined;},
  function(v){
  if(!isMedia(this))return;
  v=Number(v);
  if(v!==0&&(v<0.0625||v>16))throw new DOMException("Failed to set the "+
   "'playbackRate' property on 'HTMLMediaElement': The provided playback "+
   "rate ("+v+") is not in the supported playback range.",'NotSupportedError');
  var s=st(this),el=this;
  if(v===s.rate)return;
  s.rate=v;
  if(s.id&&v>0)NV.__vitaMediaControl(s.id,5,v);
  later(function(){fire(el,'ratechange');});});
 prop('defaultPlaybackRate',function(){
  if(!isMedia(this))return undefined;
  var s=st(this);return s.drate===null?1:s.drate;},function(v){
  if(!isMedia(this))return;
  var s=st(this),el=this;s.drate=Number(v);
  later(function(){fire(el,'ratechange');});});
 prop('preservesPitch',function(){return isMedia(this)?st(this).pitch:undefined;},
  function(v){if(isMedia(this))st(this).pitch=!!v;});
 prop('buffered',function(){
  if(!isMedia(this))return undefined;
  var s=st(this);
  if(s.ms)return Ranges(sourceRanges(s));
  return Ranges(s.ready>=METADATA&&s.buf>0?[[0,s.buf]]:[]);});
 prop('seekable',function(){
  if(!isMedia(this))return undefined;
  var s=st(this);
  if(s.ms&&s.dur===Infinity){
   var live=s.ms.__m.live,b=sourceRanges(s);
   if(live)return Ranges([live]);
   return Ranges(b.length?[[b[0][0],b[b.length-1][1]]]:[]);}
  return Ranges(s.ready>=METADATA&&s.dur===s.dur?[[0,s.dur]]:[]);});
 prop('played',function(){
  if(!isMedia(this))return undefined;
  var s=st(this);
  return Ranges(s.started?[[0,s.time]]:[]);});
 ['autoplay','loop','controls','playsInline','disableRemotePlayback',
  'disablePictureInPicture'].forEach(function(k){
  var a=k==='playsInline'?'playsinline':k.toLowerCase();
  prop(k,function(){return OWN_HAS.call(this,a);},
   function(v){if(v)OWN_SET.call(this,a,'');else OWN_DROP.call(this,a);});});
 prop('preload',function(){
  if(!isMedia(this))return undefined;
  var v=(OWN_GET.call(this,'preload')||'').toLowerCase();
  if(v==='none'||v==='metadata'||v==='auto')return v;
  return v===''&&OWN_HAS.call(this,'preload')?'auto':'metadata';},
  function(v){OWN_SET.call(this,'preload',String(v));});
 prop('crossOrigin',function(){
  var v=OWN_GET.call(this,'crossorigin');
  if(v===null)return null;
  return v.toLowerCase()==='use-credentials'?'use-credentials':'anonymous';},
  function(v){if(v===null)OWN_DROP.call(this,'crossorigin');
   else OWN_SET.call(this,'crossorigin',String(v));});
 prop('videoWidth',function(){
  return this.tagName==='VIDEO'?(st(this).ready>=METADATA?st(this).vw:0):undefined;});
 prop('videoHeight',function(){
  return this.tagName==='VIDEO'?(st(this).ready>=METADATA?st(this).vh:0):undefined;});
 ['audioTracks','videoTracks'].forEach(function(k){
  prop(k,function(){
   if(!isMedia(this))return undefined;
   var s=st(this);
   if(!s[k]){
    var l=[];l.item=function(i){return this[i]||null;};
    l.getTrackById=function(){return null;};
    l.addEventListener=l.removeEventListener=function(){};
    l.onchange=l.onaddtrack=l.onremovetrack=null;
    s[k]=l;}
   return s[k];});});
 prop('textTracks',function(){
  if(!isMedia(this))return undefined;
  if(!NV.__vitaTracks)NV.__vitaRunUnit('captions','textTracks');
  return NV.__vitaTracks(this);});
 P.addTextTrack=function addTextTrack(kind,label,lang){
  if(!arguments.length)throw new TypeError("Failed to execute 'addTextTrack' on "+
   "'HTMLMediaElement': 1 argument required, but only 0 present.");
  if(!NV.__vitaTracks)NV.__vitaRunUnit('captions','addTextTrack');
  return NV.__vitaTrackAdd(this,kind,label,lang);};
 NV.__vitaMediaId=function(el){return st(el).id||0;};
 P.getStartDate=function(){return new Date(NaN);};
 P.getVideoPlaybackQuality=function(){
  return {creationTime:W.performance.now(),droppedVideoFrames:0,
   totalVideoFrames:0,corruptedVideoFrames:0};};
 /* requestVideoFrameCallback: called with the next picture shown */
 P.requestVideoFrameCallback=function(cb){
  var el=this,s=st(el),h=(s.rvfc=(s.rvfc||0)+1);
  W.requestAnimationFrame(function(now){
   cb(now,{presentationTime:now,expectedDisplayTime:now,width:s.vw,
    height:s.vh,mediaTime:s.time,presentedFrames:0});});
  return h;};
 P.cancelVideoFrameCallback=function(){};
 /* a new src, as the standard has it: the load algorithm again */
 (function(){
  var sa=P.setAttribute,ra=P.removeAttribute;
  P.setAttribute=function(n,v){
   if(arguments.length<2)return sa.apply(this,arguments);
   var r=sa.call(this,n,v);
   if(n.length===3&&String(n).toLowerCase()==='src'&&isMedia(this))load(this);
   return r;};
  P.removeAttribute=function(n){
   if(!arguments.length)return ra.call(this);
   var r=ra.call(this,n);
   if(n.length===3&&String(n).toLowerCase()==='src'&&isMedia(this)&&st(this).net!==EMPTY)
    load(this);
   return r;};})();
 /* a range's kept value follows min, max and step (above) */
 (function(){
  var sa=P.setAttribute,ra=P.removeAttribute;
  function watched(e,n){return typeof n==='string'&&n.length<6&&RANGE_ATTRS[asciiLower(n)]===1&&e.tagName==='INPUT';}
  P.setAttribute=function(n,v){
   if(arguments.length<2)return sa.apply(this,arguments);
   if(!watched(this,n))return sa.call(this,n,v);
   var was=rangeBefore(this),r=sa.apply(this,arguments);
   rangeAfter(this,asciiLower(n),was);return r;};
  P.removeAttribute=function(n){
   if(!arguments.length)return ra.call(this);
   if(!watched(this,n))return ra.call(this,n);
   var was=rangeBefore(this),r=ra.apply(this,arguments);
   rangeAfter(this,asciiLower(n),was);return r;};})();
 /* --- Media Source Extensions --------------------------------------
  * MediaSource, SourceBuffer and SourceBufferList as the W3C
  * specification has them, over the buffers in C (vita/media/mse.c):
  * an append is parsed as it is made, so a full buffer throws
  * QuotaExceededError from appendBuffer itself, as the prepare append
  * algorithm does, and updatestart, update and updateend follow as
  * tasks. ISO BMFF byte streams only, which isTypeSupported says. */
 var MSE_OPEN=new WeakSet();
 function evtFire(t,type){etFire(t,uaEvent(new Event(type)));}
 function handlers(proto,list){handlersOn(proto,list.join(' '));}
 function stateErr(msg){return new DOMException(msg,'InvalidStateError');}
 function SourceBufferList(){
  EventTarget.call(this);
  this.__l=[];}
 SourceBufferList.prototype=Object.create(EventTarget.prototype);
 SourceBufferList.prototype.constructor=SourceBufferList;
 Object.defineProperty(SourceBufferList.prototype,'length',{configurable:true,
  get:function(){return this.__l.length;}});
 handlers(SourceBufferList.prototype,['addsourcebuffer','removesourcebuffer']);
 SourceBufferList.prototype[Symbol.iterator]=AP.values;
 function listSync(l){
  var i;
  for(i=0;i<l.__l.length;i++)l[i]=l.__l[i];
  for(;l.hasOwnProperty(i);i++)delete l[i];}
 function listAdd(l,sb){l.__l.push(sb);listSync(l);
  later(function(){evtFire(l,'addsourcebuffer');});}
 function listRemove(l,sb){var i=l.__l.indexOf(sb);
  if(i<0)return;l.__l.splice(i,1);listSync(l);
  later(function(){evtFire(l,'removesourcebuffer');});}
 Object.defineProperty(SourceBufferList.prototype,Symbol.toStringTag,
  {configurable:true,value:'SourceBufferList'});

 function MediaSource(){
  if(!(this instanceof MediaSource))throw new TypeError(
   "Failed to construct 'MediaSource': Please use the 'new' operator, this "+
   "DOM object constructor cannot be called as a function.");
  EventTarget.call(this);
  this.__m={state:'closed',id:0,el:null,
   dur:NaN,live:null,sbs:new SourceBufferList(),active:new SourceBufferList()};}
 MediaSource.prototype=Object.create(EventTarget.prototype);
 MediaSource.prototype.constructor=MediaSource;
 handlers(MediaSource.prototype,['sourceopen','sourceended','sourceclose']);
 MediaSource.isTypeSupported=function(type){
  if(arguments.length<1)throw new TypeError("Failed to execute 'isTypeSupported' "+
   "on 'MediaSource': 1 argument required, but only 0 present.");
  return NV.__vitaMediaCanPlay(String(type),true)===2;};
 constants(MediaSource,{canConstructInDedicatedWorker:false});
 ['readyState','sourceBuffers','activeSourceBuffers'].forEach(function(k){
  Object.defineProperty(MediaSource.prototype,k,{configurable:true,enumerable:true,
   get:function(){var m=this.__m;
    return k==='readyState'?m.state:(k==='sourceBuffers'?m.sbs:m.active);}});});
 function anyUpdating(m){
  return m.sbs.__l.some(function(sb){return sb.__s.updating;});}
 Object.defineProperty(MediaSource.prototype,'duration',{configurable:true,
  enumerable:true,get:function(){
   var m=this.__m;
   if(m.state==='closed')return NaN;
   var d=NV.__vitaMseGet(m.id,0,5);
   return d===undefined?m.dur:d;},
  set:function(v){
   var m=this.__m;
   v=Number(v);
   if(v!==v||v<0)throw new TypeError("Failed to set the 'duration' property "+
    "on 'MediaSource': The value provided ("+v+") is outside the range [0, Infinity].");
   if(m.state!=='open')throw stateErr("Failed to set the 'duration' property "+
    "on 'MediaSource': The MediaSource's readyState is not 'open'.");
   if(anyUpdating(m))throw stateErr("Failed to set the 'duration' property on "+
    "'MediaSource': The 'updating' attribute is true on one or more of this "+
    "MediaSource's SourceBuffers.");
   durationChange(this,v);}});
 function durationChange(ms,v){
  var m=ms.__m;
  if(v===m.dur)return;
  var hi=NV.__vitaMseGet(m.id,0,3)||0;
  if(v<hi)throw stateErr("Failed to set the 'duration' property on "+
   "'MediaSource': Setting duration below highest presentation timestamp of "+
   "any buffered coded frames is disallowed.");
  m.dur=v;
  NV.__vitaMseOp(m.id,0,6,v);}
 MediaSource.prototype.addSourceBuffer=function(type){
  var m=this.__m;
  if(arguments.length<1)throw new TypeError("Failed to execute 'addSourceBuffer' "+
   "on 'MediaSource': 1 argument required, but only 0 present.");
  type=String(type);
  if(type==='')throw new TypeError("Failed to execute 'addSourceBuffer' on "+
   "'MediaSource': The type provided is empty.");
  if(!MediaSource.isTypeSupported(type))throw new DOMException(
   "Failed to execute 'addSourceBuffer' on 'MediaSource': The type provided ('"+
   type+"') is unsupported.",'NotSupportedError');
  if(m.state!=='open')throw stateErr("Failed to execute 'addSourceBuffer' on "+
   "'MediaSource': The MediaSource's readyState is not 'open'.");
  var h=NV.__vitaMseAddBuffer(m.id,type);
  if(!h)throw new DOMException("Failed to execute 'addSourceBuffer' on "+
   "'MediaSource': This MediaSource has reached the limit of SourceBuffer "+
   "objects it can handle. No additional SourceBuffer objects may be added.",
   'QuotaExceededError');
  var sb=new SourceBuffer(MSE_KEY,this,h,type);
  listAdd(m.sbs,sb);
  listAdd(m.active,sb);
  return sb;};
 MediaSource.prototype.removeSourceBuffer=function(sb){
  var m=this.__m;
  if(!(sb instanceof SourceBuffer))throw new TypeError("Failed to execute "+
   "'removeSourceBuffer' on 'MediaSource': parameter 1 is not of type 'SourceBuffer'.");
  if(m.sbs.__l.indexOf(sb)<0)throw new DOMException("Failed to execute "+
   "'removeSourceBuffer' on 'MediaSource': The SourceBuffer provided is not "+
   "contained in this MediaSource.",'NotFoundError');
  var st2=sb.__s;
  if(st2.updating){st2.updating=false;
   later(function(){evtFire(sb,'abort');evtFire(sb,'updateend');});}
  NV.__vitaMseRemoveBuffer(m.id,st2.h);
  st2.removed=true;
  listRemove(m.active,sb);
  listRemove(m.sbs,sb);};
 MediaSource.prototype.endOfStream=function(error){
  var m=this.__m,ms=this;
  if(m.state!=='open')throw stateErr("Failed to execute 'endOfStream' on "+
   "'MediaSource': The MediaSource's readyState is not 'open'.");
  if(anyUpdating(m))throw stateErr("Failed to execute 'endOfStream' on "+
   "'MediaSource': The 'updating' attribute is true on one or more of this "+
   "MediaSource's SourceBuffers.");
  if(error!==undefined&&error!=='network'&&error!=='decode')
   throw new TypeError("Failed to execute 'endOfStream' on 'MediaSource': "+
    "The provided value '"+error+"' is not a valid enum value of type EndOfStreamError.");
  m.state='ended';
  later(function(){evtFire(ms,'sourceended');});
  if(error===undefined){
   var hi=NV.__vitaMseGet(m.id,0,3)||0;
   if(hi>0&&(m.dur!==m.dur||hi!==m.dur)){m.dur=hi;NV.__vitaMseOp(m.id,0,6,hi);}
   NV.__vitaMseOp(m.id,0,7,1);}
  else if(m.el){
   var el=m.el;
   later(function(){fail(el,error==='network'?2:3,'endOfStream('+error+')');});}};
 MediaSource.prototype.setLiveSeekableRange=function(a,b){
  var m=this.__m;
  if(m.state!=='open')throw stateErr("Failed to execute 'setLiveSeekableRange' "+
   "on 'MediaSource': The MediaSource's readyState is not 'open'.");
  a=Number(a);b=Number(b);
  if(a<0||a>b)throw new TypeError("Failed to execute 'setLiveSeekableRange' "+
   "on 'MediaSource': The start provided ("+a+") is outside the range (0, "+b+").");
  m.live=[a,b];};
 MediaSource.prototype.clearLiveSeekableRange=function(){
  var m=this.__m;
  if(m.state!=='open')throw stateErr("Failed to execute 'clearLiveSeekableRange' "+
   "on 'MediaSource': The MediaSource's readyState is not 'open'.");
  m.live=null;};
 Object.defineProperty(MediaSource.prototype,Symbol.toStringTag,
  {configurable:true,value:'MediaSource'});
 /* an append to an ended source opens it again */
 function reopen(ms){
  var m=ms.__m;
  if(m.state==='ended'){
   m.state='open';
   NV.__vitaMseOp(m.id,0,7,0);
   later(function(){evtFire(ms,'sourceopen');});}}

 var MSE_KEY={};
 function SourceBuffer(key,ms,h,type){
  if(key!==MSE_KEY)throw new TypeError('Illegal constructor');
  EventTarget.call(this);
  this.__s={ms:ms,h:h,type:type,updating:false,
   removed:false,mode:'segments',ws:0,we:Infinity,
   at:{length:0},vt:{length:0},tt:{length:0}};}
 SourceBuffer.prototype=Object.create(EventTarget.prototype);
 SourceBuffer.prototype.constructor=SourceBuffer;
 handlers(SourceBuffer.prototype,['updatestart','update','updateend','error','abort']);
 function sbCheck(sb,fn){
  var s=sb.__s;
  if(s.removed)throw stateErr("Failed to execute '"+fn+"' on 'SourceBuffer': "+
   "This SourceBuffer has been removed from the parent media source.");
  return s;}
 function sbProp(n,get,set){
  Object.defineProperty(SourceBuffer.prototype,n,{configurable:true,
   enumerable:true,get:get,set:set});}
 sbProp('updating',function(){return this.__s.updating;});
 sbProp('mode',function(){return this.__s.mode;},function(v){
  var s=sbCheck(this,'mode');
  v=String(v);
  if(v!=='segments'&&v!=='sequence')return;
  if(s.updating)throw stateErr("Failed to set the 'mode' property on "+
   "'SourceBuffer': This SourceBuffer is still processing an 'appendBuffer' "+
   "or 'remove' operation.");
  reopen(s.ms);
  s.mode=v;
  NV.__vitaMseOp(s.ms.__m.id,s.h,4,v==='sequence'?1:0);});
 sbProp('timestampOffset',function(){
  var s=this.__s;
  return s.removed?0:NV.__vitaMseGet(s.ms.__m.id,s.h,1);},function(v){
  var s=sbCheck(this,'timestampOffset');
  v=Number(v);
  if(s.updating)throw stateErr("Failed to set the 'timestampOffset' property "+
   "on 'SourceBuffer': This SourceBuffer is still processing an "+
   "'appendBuffer' or 'remove' operation.");
  reopen(s.ms);
  NV.__vitaMseOp(s.ms.__m.id,s.h,3,v);});
 sbProp('appendWindowStart',function(){return this.__s.ws;},function(v){
  var s=sbCheck(this,'appendWindowStart');
  v=Number(v);
  if(s.updating)throw stateErr('This SourceBuffer is still processing.');
  if(v<0||v>=s.we)throw new TypeError("Failed to set the 'appendWindowStart' "+
   "property on 'SourceBuffer': The value provided ("+v+") is outside the "+
   "range [0, "+s.we+").");
  s.ws=v;NV.__vitaMseOp(s.ms.__m.id,s.h,5,s.ws,s.we);});
 sbProp('appendWindowEnd',function(){return this.__s.we;},function(v){
  var s=sbCheck(this,'appendWindowEnd');
  v=Number(v);
  if(s.updating)throw stateErr('This SourceBuffer is still processing.');
  if(v!==v)throw new TypeError("Failed to set the 'appendWindowEnd' property "+
   "on 'SourceBuffer': The value provided is NaN.");
  if(v<=s.ws)throw new TypeError("Failed to set the 'appendWindowEnd' "+
   "property on 'SourceBuffer': The value provided ("+v+") is less than or "+
   "equal to the minimum value ("+s.ws+").");
  s.we=v;NV.__vitaMseOp(s.ms.__m.id,s.h,5,s.ws,s.we);});
 sbProp('buffered',function(){
  var s=sbCheck(this,'buffered'),r=NV.__vitaMseGet(s.ms.__m.id,s.h,2)||[],
   l=[],i;
  for(i=0;i+1<r.length;i+=2)l.push([r[i],r[i+1]]);
  return Ranges(l);});
 sbProp('audioTracks',function(){return this.__s.at;});
 sbProp('videoTracks',function(){return this.__s.vt;});
 sbProp('textTracks',function(){return this.__s.tt;});
 SourceBuffer.prototype.appendBuffer=function(data){
  var s=sbCheck(this,'appendBuffer'),sb=this;
  if(arguments.length<1)throw new TypeError("Failed to execute 'appendBuffer' "+
   "on 'SourceBuffer': 1 argument required, but only 0 present.");
  if(!(data instanceof ArrayBuffer)&&!ArrayBuffer.isView(data))
   throw new TypeError("Failed to execute 'appendBuffer' on 'SourceBuffer': "+
    "The provided value is not of type '(ArrayBuffer or ArrayBufferView)'.");
  if(s.updating)throw stateErr("Failed to execute 'appendBuffer' on "+
   "'SourceBuffer': This SourceBuffer is still processing an 'appendBuffer' "+
   "or 'remove' operation.");
  if(s.ms.__m.state==='closed')throw stateErr("Failed to execute "+
   "'appendBuffer' on 'SourceBuffer': The MediaSource's readyState is closed.");
  reopen(s.ms);
  if(data instanceof DataView)
   data=new Uint8Array(data.buffer,data.byteOffset,data.byteLength);
  var r=NV.__vitaMseAppend(s.ms.__m.id,s.h,data)||[1,''];
  if(r[0]===2)throw new DOMException("Failed to execute 'appendBuffer' on "+
   "'SourceBuffer': The SourceBuffer is full, and cannot free space to "+
   "append additional buffers.",'QuotaExceededError');
  s.updating=true;
  later(function(){
   evtFire(sb,'updatestart');
   /* an initialization segment's protection system data: the element
      hears encrypted, once for each segment that had it */
   var init,el=s.ms.__m.el,id=s.ms.__m.id;
   while(id&&(init=NV.__vitaMseGet(id,0,6))){
    emeRun('an encrypted stream');
    if(el&&NV.__vitaEmeEncrypted)NV.__vitaEmeEncrypted(el,'cenc',init);}
   if(r[0]===1){
    /* the append error algorithm: the stream ends before the events */
    s.updating=false;
    try{if(s.ms.__m.state==='open')s.ms.endOfStream('decode');}catch(e){}
    evtFire(sb,'error');
    evtFire(sb,'updateend');
    return;}
   s.updating=false;
   evtFire(sb,'update');
   evtFire(sb,'updateend');});};
 SourceBuffer.prototype.abort=function(){
  var s=sbCheck(this,'abort'),sb=this;
  if(s.ms.__m.state!=='open')throw stateErr("Failed to execute 'abort' on "+
   "'SourceBuffer': The MediaSource's readyState is not 'open'.");
  if(s.updating){s.updating=false;
   later(function(){evtFire(sb,'abort');evtFire(sb,'updateend');});}
  NV.__vitaMseOp(s.ms.__m.id,s.h,1);
  s.ws=0;s.we=Infinity;NV.__vitaMseOp(s.ms.__m.id,s.h,5,0,Infinity);};
 SourceBuffer.prototype.remove=function(a,b){
  var s=sbCheck(this,'remove'),sb=this,m=s.ms.__m;
  a=Number(a);b=Number(b);
  if(s.updating)throw stateErr("Failed to execute 'remove' on 'SourceBuffer': "+
   "This SourceBuffer is still processing an 'appendBuffer' or 'remove' operation.");
  if(m.dur!==m.dur||a<0||a>m.dur)throw new TypeError("Failed to execute "+
   "'remove' on 'SourceBuffer': The start provided ("+a+") is outside the range (0, "+
   m.dur+").");
  if(!(b>a))throw new TypeError("Failed to execute 'remove' on 'SourceBuffer': "+
   "The end value provided ("+b+") must be greater than the start value provided ("+a+").");
  reopen(s.ms);
  s.updating=true;
  later(function(){
   evtFire(sb,'updatestart');
   NV.__vitaMseOp(m.id,s.h,2,a,b);
   s.updating=false;
   evtFire(sb,'update');
   evtFire(sb,'updateend');});};
 SourceBuffer.prototype.changeType=function(type){
  var s=sbCheck(this,'changeType');
  type=String(type);
  if(type==='')throw new TypeError("Failed to execute 'changeType' on "+
   "'SourceBuffer': The type provided is empty.");
  if(s.updating)throw stateErr("Failed to execute 'changeType' on 'SourceBuffer': "+
   "This SourceBuffer is still processing an 'appendBuffer' or 'remove' operation.");
  if(!MediaSource.isTypeSupported(type))throw new DOMException("Failed to "+
   "execute 'changeType' on 'SourceBuffer': Changing to the type provided ('"+
   type+"') is not supported.",'NotSupportedError');
  reopen(s.ms);
  NV.__vitaMseOp(s.ms.__m.id,s.h,1);
  s.type=type;};
 Object.defineProperty(SourceBuffer.prototype,Symbol.toStringTag,
  {configurable:true,value:'SourceBuffer'});
 W.MediaSource=MediaSource;
 W.SourceBuffer=SourceBuffer;
 W.SourceBufferList=SourceBufferList;
 /* Media Capabilities: what the hardware decoder takes is supported and
    power-efficient, what the processor decodes supported; up to 1280 by 720 at 30 frames a second is smooth,
    as the Vita draws what it decodes through the page */
 function MediaCapabilities(){}
 function mcType(c,what){
  if(!c||typeof c!=='object'||typeof c.contentType!=='string')
   throw new TypeError("Failed to execute 'decodingInfo' on 'MediaCapabilities': "+
    "The "+what+" configuration dictionary is invalid.");
  var t=c.contentType,m=/^\s*[^\/\s;]+\/[^\/\s;]+\s*(;|$)/.test(t);
  var codecs=/codecs\s*=\s*"?([^";]*)/i.exec(t);
  if(!m||(codecs&&codecs[1].split(',').length>1))
   throw new TypeError("Failed to execute 'decodingInfo' on 'MediaCapabilities': "+
    "The provided type ('"+t+"') is not a valid "+what+" MIME type.");
  return t;}
 MediaCapabilities.prototype.decodingInfo=function(cfg){
  return new Promise(function(resolve,reject){
   if(!cfg||typeof cfg!=='object'||(!cfg.video&&!cfg.audio)||
      ['file','media-source','webrtc'].indexOf(cfg.type)<0)
    throw new TypeError("Failed to execute 'decodingInfo' on 'MediaCapabilities': "+
     "The configuration dictionary has neither 'video' nor 'audio' specified.");
   var mse=cfg.type==='media-source',ok=true,smooth=true,power=true;
   if(cfg.type==='webrtc')ok=false;
   if(cfg.video){
    var v=cfg.video,t=mcType(v,'video');
    ok=ok&&NV.__vitaMediaCanPlay(t,mse)>=(mse?2:1)&&
     NV.__vitaMediaCanPlay(t,false)>0&&!/^audio\//i.test(t);
    if(v.width>1920||v.height>1088||v.framerate>60)ok=false;
    if(v.width*v.height>1280*720||v.framerate>30)smooth=false;
    /* decoded by the processor (vita/media/codec_soft.c) */
    if(/^\s*video\/(webm|(x-)?matroska)|\bvp0?[89]\b/i.test(t)){
     power=false;
     if(v.width*v.height>1280*720)ok=false;
     if(v.width*v.height>640*360)smooth=false;}}
   if(cfg.audio){
    var a=cfg.audio,ta=mcType(a,'audio');
    ok=ok&&NV.__vitaMediaCanPlay(ta,mse)>0&&!/^video\//i.test(ta);
    if(a.channels&&parseFloat(a.channels)>8)ok=false;}
   /* protected playback: Clear Key always, and Widevine where the
      user's module is on the card (eme.js). A keySystemConfiguration
      naming any other system is reported unsupported, so a player
      falls back rather than attempting DRM this browser cannot do. */
   var ksc=cfg.keySystemConfiguration;
   if(ksc&&typeof ksc==='object'){
    var kk=String(ksc.keySystem);
    if(kk!=='org.w3.clearkey'&&!(kk==='com.widevine.alpha'&&
       typeof NV.__vitaCdmAvailable==='function'&&
       NV.__vitaCdmAvailable()))ok=false;}
   function info(access){
    return {supported:ok,smooth:ok&&smooth,powerEfficient:ok&&power,
     keySystemAccess:access,configuration:cfg};}
   if(!ok||!ksc||typeof ksc!=='object'||!W.isSecureContext){
    resolve(info(null));return;}
   /* the access a player makes its MediaKeys from, or that the system
      does not take this configuration */
   var one={persistentState:ksc.persistentState,
    distinctiveIdentifier:ksc.distinctiveIdentifier,
    sessionTypes:ksc.sessionTypes};
   if(ksc.initDataType)one.initDataTypes=[ksc.initDataType];
   ['video','audio'].forEach(function(w){
    var o=ksc[w]||{};
    if(cfg[w])one[w+'Capabilities']=[{contentType:cfg[w].contentType,
     robustness:o.robustness,encryptionScheme:o.encryptionScheme}];});
   emeRun('requestMediaKeySystemAccess');
   if(typeof NV.__vitaEmeRequest!=='function'){ok=false;resolve(info(null));return;}
   NV.__vitaEmeRequest(kk,[one]).then(function(a){resolve(info(a));},
    function(e){
     if(e&&e.name==='NotSupportedError'){ok=false;resolve(info(null));}
     else reject(e);});});};
 MediaCapabilities.prototype.encodingInfo=function(cfg){
  return Promise.resolve({supported:false,smooth:false,powerEfficient:false,
   configuration:cfg});};
 Object.defineProperty(MediaCapabilities.prototype,Symbol.toStringTag,
  {configurable:true,value:'MediaCapabilities'});
 W.MediaCapabilities=MediaCapabilities;
 /* [SecureContext], as Chrome has it; the rest is the eme unit's */
 if(W.isSecureContext)try{Object.defineProperty(navigator,'requestMediaKeySystemAccess',
  {configurable:true,enumerable:true,writable:true,value:
  function requestMediaKeySystemAccess(keySystem,supportedConfigurations){
   emeRun('requestMediaKeySystemAccess');
   if(typeof NV.__vitaEmeRequest!=='function')return Promise.reject(new DOMException(
    'Unsupported keySystem or supportedConfigurations.','NotSupportedError'));
   return NV.__vitaEmeRequest.apply(this,arguments);}});}catch(e){}
 try{Object.defineProperty(navigator,'mediaCapabilities',{configurable:true,
  enumerable:true,value:new MediaCapabilities()});}catch(e){}
 /* attaching: the resource selection algorithm found a MediaSource */
 function attachSource(el,ms){
  var m=ms.__m,s=st(el);
  if(m.state!=='closed'){fail(el,4,'the MediaSource is already attached');return true;}
  var id=NV.__vitaMseOpen(el,el.tagName==='VIDEO');
  if(!id){fail(el,4,'the MediaSource could not be attached');return true;}
  s.id=id;s.ms=ms;BYID.set(id,el);routed(el,id);
  m.id=id;m.el=el;m.state='open';m.dur=NaN;
  if(MKEYS.get(el)&&NV.__vitaEmeAttached)NV.__vitaEmeAttached(el);
  NV.__vitaMediaControl(id,4,s.vol,mutedOf(el,s));
  if(!s.paused)NV.__vitaMediaControl(id,1,0);
  later(function(){evtFire(ms,'sourceopen');});
  return true;}
 function detachSource(s){
  var ms=s.ms;
  if(!ms)return;
  s.ms=null;
  var m=ms.__m;
  m.state='closed';m.dur=NaN;m.el=null;m.id=0;
  m.active.__l.slice().forEach(function(sb){listRemove(m.active,sb);});
  m.sbs.__l.slice().forEach(function(sb){sb.__s.removed=true;listRemove(m.sbs,sb);});
  later(function(){evtFire(ms,'sourceclose');});}
 /* the object an object URL stands for: a MediaSource is attached, a
    Blob's bytes are played as they are */
 attachObjectURL=function(el,url){
  var o;
  try{o=blobTable()[url];}catch(e){o=null;}
  if(!o)return false;
  if(o instanceof MediaSource)return attachSource(el,o);
  if(o._u instanceof Uint8Array){
   var s=st(el),u=o._u,
    id=NV.__vitaMediaOpenBytes(el,u.buffer.slice(u.byteOffset,u.byteOffset+u.length),
     el.tagName==='VIDEO');
   if(!id){fail(el,4,'the blob could not be played');return true;}
   s.id=id;BYID.set(id,el);routed(el,id);
   NV.__vitaMediaControl(id,4,s.vol,mutedOf(el,s));
   if(!s.paused)NV.__vitaMediaControl(id,1,0);
   return true;}
  return false;};
 detachHook=detachSource;
 sourceRanges=function(s){
  var r=NV.__vitaMseGet(s.id,0,2)||[],l=[],i;
  for(i=0;i+1<r.length;i+=2)l.push([r[i],r[i+1]]);
  return l;};
 /* taps on the controls: the button plays or pauses, the bar seeks, and
    elsewhere on a video toggles as Chrome's controls do */
 W.addEventListener('click',function(e){
  var el=e.target;
  if(!isMedia(el)||!el.controls||e.defaultPrevented)return;
  var r=el.getBoundingClientRect(),y=e.clientY-r.top,x=e.clientX-r.left,
   s=st(el),bar=32,film=el.tagName==='VIDEO';
  /* full screen, a tap brings back the controls that had gone */
  if(s.id&&NV.__vitaMediaControl(s.id,7,0)===false)return;
  if(y>=r.height-bar){
   var tx=bar/2+16+70,cc=film&&st(el).id?NV.__vitaMediaControl(s.id,8,0):0;
   if(cc&&x>r.width-2*bar&&x<=r.width-bar){NV.__vitaCaptionsNext(el);return;}
   if(x<bar&&x>=0){if(s.paused)el.play();else el.pause();}
   else if(film&&x>r.width-bar){
    if(D.fullscreenElement===el)D.exitFullscreen();
    else el.requestFullscreen().catch(function(){});}
   else if(x>tx&&s.dur===s.dur&&s.dur>0){
    var f=(x-tx)/Math.max(1,r.width-8-(film?bar:0)-(cc?bar:0)-tx);
    el.currentTime=Math.max(0,Math.min(1,f))*s.dur;}
   return;}
  if(s.paused)el.play();else el.pause();},false);
})();

/* --- the shadow root, the template and the observers -------------------- */
Object.defineProperty(P,'mode',{configurable:true,get:function(){
 if(!shadowHost(this))return undefined;
 return SH_HOST(this,true)?'closed':'open';}});
/* --- focus ---------------------------------------------------------------
 * focus() did nothing and activeElement was always the body. A login page
 * that focuses its first field, a component that focuses its input when
 * its frame is tapped, and code that asks what has focus all went without.
 * The element with focus is kept here; a text field gets the caret as
 * well, which on the Vita opens the keyboard when a tap led to it. */
var focused=null;
/* the DOM standard's retargeting: a, or the host of the shadow tree it
   is in, outwards until b is in the same tree or one inside it */
/* the top of a node's tree, climbed in C for a node (VitaSurf): the
   focused element's at every activeElement read */
function treeRoot(n){
 var r=n&&NV.__vitaTreeRoot(n);
 if(r!==undefined&&n)return r;
 while(n&&n.parentNode)n=n.parentNode;return n;}
function retarget(a,b){
 var r,x;
 for(;;){
  r=treeRoot(a);
  if(!r||r.nodeType!==11||!shadowHost(r))return a;
  for(x=b;x;x=x.parentNode||shadowHost(x))if(x===r)return a;
  a=shadowHost(r);}}
/* the first focusable element in a shadow tree, trees inside it too */
function firstFocusable(root){
 var w=[root],n,c,r;
 while(w.length){
  n=w.shift();
  for(c=n.firstElementChild;c;c=c.nextElementSibling){
   if(focusable(c))return c;
   r=SH_ROOT(c);
   if(r)w.push(r);
   w.push(c);}}
 return null;}
function delegates(el){
 var r=el&&el.nodeType===1&&SH_ROOT(el);
 return !!(r&&r.__vsInit&&r.__vsInit.delegatesFocus);}
function focusable(el){
 if(!el||el.nodeType!==1||el.disabled)return false;
 var t=el.tagName;
 if(t==='INPUT')return String(el.type||'').toLowerCase()!=='hidden';
 if(t==='TEXTAREA'||t==='SELECT'||t==='BUTTON'||t==='IFRAME'||t==='SUMMARY')return true;
 if((t==='A'||t==='AREA')&&OWN_HAS.call(el,'href'))return true;
 if(OWN_HAS.call(el,'tabindex'))return true;
 var ce=OWN_GET.call(el,'contenteditable');
 return ce!==null&&ce!=='false';}
function focusEvent(el,type,bubbles,related){
 var e=uaEvent(new REAL.FocusEvent(type,{bubbles:bubbles,composed:true,
  relatedTarget:related||null,view:W}));
 try{el.dispatchEvent(e);}catch(x){}}
function hasCaret(el){return !!el&&(el.tagName==='INPUT'||el.tagName==='TEXTAREA');}
/* the caret was moved by the user, or its field went (VitaSurf) */
NV.__vitaFocusMoved=function(was,now){
 if(now){if(focused!==now)moveFocus(now,false);}
 else if(was&&focused===was)moveFocus(null,false);};
/* Whether what has focus matches :focus-visible, as Chrome has it: a field
   that takes typing always, anything else unless the last the user did was
   to press on the page, whoever moved the focus; and as focus() is told. */
var focusSeen=false,pressedLast=false;
function takesTyping(el){
 return el.tagName==='TEXTAREA'||el.isContentEditable||(el.tagName==='INPUT'&&
  !/^(button|submit|reset|checkbox|radio|image|file|range|color)$/i.test(el.type||''));}
W.addEventListener('pointerdown',function(e){if(e.isTrusted)pressedLast=true;},true);
W.addEventListener('keydown',function(e){if(e.isTrusted)pressedLast=false;},true);
function moveFocus(el,caret,seen){
 var prev=focused;
 if(prev===el)return;
 focused=el;
 focusSeen=!!el&&(seen!==undefined?seen:!pressedLast||takesTyping(el));
 /* :focus, :focus-within and :focus-visible in the style sheets */
 if(NV.__vitaSetFocus)try{NV.__vitaSetFocus(el||null,focusSeen);}catch(x){}
 if(prev&&ceInDoc(prev)){
  focusEvent(prev,'blur',false,el);focusEvent(prev,'focusout',true,el);}
 /* a handler may have moved it on */
 if(focused!==el)return;
 if(NV.__vitaFocusControl&&(caret||!hasCaret(el)&&hasCaret(prev)))
  try{NV.__vitaFocusControl(hasCaret(el)?el:null);}catch(x){}
 if(el){
  if(prev&&!ceInDoc(prev))prev=null;
  focusEvent(el,'focus',false,prev);focusEvent(el,'focusin',true,prev);}}
P.focus=function(o){
 var el=this;
 /* a host whose tree takes focus for it */
 if(delegates(el)){
  if(focused&&ceInDoc(focused)&&retarget(focused,el)===el&&focused!==el)return;
  el=firstFocusable(SH_ROOT(el));
  if(!el)return;}
 if(focusable(el)&&ceInDoc(el)){
  var had=focused===el;
  moveFocus(el,true,o&&o.focusVisible!==undefined?!!o.focusVisible:undefined);
  /* and into view, unless it is there or it was asked not to be */
  if(!had&&focused===el&&!(o&&o.preventScroll))intoView(el,'nearest','nearest',ivPage());}};
P.blur=function(){if(focused===this)moveFocus(null,false);};
/* what has focus as the document sees it: the host of the shadow tree
   it is in, and that host's host, out to the document's own tree */
function activeEl(){return focused&&ceInDoc(focused)?retarget(focused,D):D.body;}
Object.defineProperty(D,'activeElement',{configurable:true,get:activeEl});
Object.defineProperty(P,'activeElement',{configurable:true,
 get:function(){
  if(isDoc(this))return activeEl();
  if(this.nodeType!==11||!shadowHost(this))return undefined;
  if(!focused||!ceInDoc(focused))return null;
  var c=retarget(focused,this);
  return treeRoot(c)===this?c:null;}});
/* a press on a control focuses it too, one inside a shadow tree as well: n is
   what was pressed, not its host. It is what mousedown does unless a page
   prevents it, as a toolbar's button does to leave the field its focus
   (js_press_focus, qjs.c); it had been the click's, which no page could */
NV.__vitaPressFocus=function(n){
 while(n&&!(n.nodeType===1&&(focusable(n)||delegates(n))))
  n=n.parentNode||shadowHost(n);
 if(n&&n.nodeType===1&&delegates(n)&&!focusable(n)){
  n.focus();return;}
 if(n&&n.nodeType===1){if(focused!==n)moveFocus(n,false);}
 /* and one on nothing that takes it leaves it with nothing */
 else if(focused)moveFocus(null,false);};
/* what the user types moves a field's selection */
W.addEventListener('input',function(e){
 var p,t;
 if(!e.isTrusted)return;
 p=pathOf(e);t=p.length?p[0]:e.target;
 if(t&&t.nodeType===1&&selectionApplies(t))selTell(t);},true);
/* --- editing (VitaSurf) ---------------------------------------------------
 * An editing host (contenteditable) takes text the user gives it, and
 * execCommand works in one, as the Input Events and execCommand
 * specifications have them. A tap in a host focuses it, puts the caret at
 * its end unless the selection is in it already, and asks the frontend for
 * text (__vitaEditStart): the Vita's keyboard, which comes back whole
 * (__vitaEditText), each line as insertText and each line break as
 * insertParagraph, with beforeinput, which may cancel it, and input after.
 * A host of plain text has its text offered to the keyboard and replaced
 * by what comes back, as the keyboard cannot move a caret. execCommand
 * sends input alone, as Chrome does. Editing had not been possible at all:
 * execCommand returned false and nothing took the keyboard's text.
 */
(function(){
 var RANGES_OF=new WeakMap();
 function ceState(el){
  var v=OWN_GET.call(el,'contenteditable');
  if(v===null)return null;
  v=asciiLower(String(v));
  if(v===''||v==='true')return 'true';
  if(v==='plaintext-only')return 'plaintext-only';
  if(v==='false')return 'false';
  return null;}
 /* the editing host a node is in, or null */
 function editHost(n){
  var h=null,s;
  for(;n;n=n.parentNode){
   if(n.nodeType!==1)continue;
   s=ceState(n);
   if(s==='true'||s==='plaintext-only')h=n;
   else if(s==='false')return h;}
  if(!h&&D.designMode==='on'&&D.body)return D.body;
  return h;}
 function within(h,n){return !!(h&&n&&(h===n||h.contains(n)));}
 /* the selection's range when it is in host, else null */
 function rangeIn(h){
  var r=selRange();
  return r&&within(h,r.startContainer)&&within(h,r.endContainer)?r:null;}
 function caretAt(node,off){
  var r=rangeOf(node,off,node,off,true);selPut(r);return r;}
 function hostOfSelection(){var r=selRange();return r?editHost(r.startContainer):null;}
 function inputEvent(type,inputType,data,cancelable,ranges){
  var e=uaEvent(new REAL.InputEvent(type,{bubbles:true,cancelable:!!cancelable,composed:true,
   inputType:inputType,data:data===undefined?null:data}));
  if(ranges)RANGES_OF.set(e,ranges);
  return e;}
 /* the user's change to a text field, about to be made or made; whether
    the page refused it */
 NV.__vitaFieldInput=function(a){
  return !NV.__vitaDispatch(a[0],inputEvent(a[3]?'beforeinput':'input',a[1],a[2],a[3]));};
 /* a lone <br> keeping an empty host open goes when text comes */
 function dropPlaceholder(c){
  if(c.nodeType===1&&kidsOf(c).length===1&&c.firstChild.nodeName==='BR')OWN_REMOVE.call(c,c.firstChild);}
 function insertText(r,text){
  if(!r.collapsed)r.deleteContents();
  var c=r.startContainer,o=r.startOffset,t;
  if(c.nodeType===3){c.insertData(o,text);return caretAt(c,o+text.length);}
  dropPlaceholder(c);
  if(o>kidsOf(c).length)o=kidsOf(c).length;
  var prev=kidsOf(c)[o-1];
  if(prev&&prev.nodeType===3){var l=prev.data.length;prev.appendData(text);return caretAt(prev,l+text.length);}
  t=OWN_TEXT.call(D,text);OWN_INSERT.call(c,t,kidsOf(c)[o]||null);
  return caretAt(t,text.length);}
 function insertNodeAt(r,node){
  if(!r.collapsed)r.deleteContents();
  var c=r.startContainer,o=r.startOffset,last;
  if(c.nodeType===3){
   var after=o<c.data.length?c.splitText(o):null;
   OWN_INSERT.call(c.parentNode,node,after||c.nextSibling);}
  else{dropPlaceholder(c);OWN_INSERT.call(c,node,kidsOf(c)[o]||null);}
  last=node.nodeType===11?null:node;
  return last;}
 function caretAfter(n){var p=n.parentNode,i=Array.prototype.indexOf.call(kidsOf(p),n);return caretAt(p,i+1);}
 /* the leaf before or after a place in host: a text node and an offset,
    or a <br> */
 function leafNext(h,n,back){
  for(;;){
   var s=back?n.previousSibling:n.nextSibling;
   while(!s){n=n.parentNode;if(!n||n===h)return null;s=back?n.previousSibling:n.nextSibling;}
   n=s;
   while(n.firstChild)n=back?n.lastChild:n.firstChild;
   if(n.nodeType===3&&n.data.length)return n;
   if(n.nodeName==='BR'||n.nodeName==='IMG')return n;}}
 function deleteOne(h,r,back){
  if(!r.collapsed){r.deleteContents();return caretAt(r.startContainer,r.startOffset);}
  var c=r.startContainer,o=r.startOffset,n;
  if(c.nodeType===3&&(back?o>0:o<c.data.length)){
   var k=1,ch=c.data.charCodeAt(back?o-1:o);
   if(back&&o>1&&(ch&0xfc00)===0xdc00)k=2;
   if(!back&&(ch&0xfc00)===0xd800&&o+1<c.data.length)k=2;
   c.deleteData(back?o-k:o,k);return caretAt(c,back?o-k:o);}
  /* across into the leaf before or after */
  if(c.nodeType===3)n=leafNext(h,c,back);
  else{var at=back?kidsOf(c)[o-1]:kidsOf(c)[o];
   if(at){n=at;while(n.firstChild)n=back?n.lastChild:n.firstChild;
    if(!(n.nodeType===3&&n.data.length)&&n.nodeName!=='BR'&&n.nodeName!=='IMG')n=leafNext(h,n,back);}
   else n=leafNext(h,c,back);}
  if(!n)return r;
  if(n.nodeType===3){var l=n.data.length;
   if(back){n.deleteData(l-1,1);return caretAt(n,l-1);}
   n.deleteData(0,1);return caretAt(n,0);}
  var p=n.parentNode,i=Array.prototype.indexOf.call(kidsOf(p),n);
  OWN_REMOVE.call(p,n);return caretAt(p,i);}
 var FORMAT={bold:['B','formatBold',/^(B|STRONG)$/],italic:['I','formatItalic',/^(I|EM)$/],
  underline:['U','formatUnderline',/^U$/],strikethrough:['STRIKE','formatStrikeThrough',/^(S|STRIKE|DEL)$/]};
 function formatAncestor(n,re,h){
  for(;n&&n!==h;n=n.parentNode)if(n.nodeType===1&&re.test(n.tagName))return n;return null;}
 function unwrap(el){var p=el.parentNode;while(el.firstChild)OWN_INSERT.call(p,el.firstChild,el);OWN_REMOVE.call(p,el);}
 function wrapRange(r,tag,attrs){
  var el=OWN_MAKE.call(D,tag),k;
  for(k in attrs)if(HAS.call(attrs,k))OWN_SET.call(el,k,attrs[k]);
  OWN_APPEND.call(el,r.extractContents());
  insertNodeAt(r,el);
  var nr=new Range();nr.selectNodeContents(el);selPut(nr);
  return el;}
 function selectionText(){
  var a=focused;
  if(a&&(a.tagName==='TEXTAREA'||(a.tagName==='INPUT'&&a.selectionStart!==null))){
   var v=String(a.value||'');return v.slice(a.selectionStart,a.selectionEnd);}
  return theSelection.toString();}
 function clipboardEvent(type,target){
  var store={},dt={types:[],getData:function(t){return store[String(t).toLowerCase()]||'';},
   setData:function(t,v){t=String(t).toLowerCase();store[t]=String(v);if(this.types.indexOf(t)<0)this.types.push(t);},
   clearData:function(){store={};this.types.length=0;},items:[],files:[]};
  var e=uaEvent(new REAL.ClipboardEvent(type,{bubbles:true,cancelable:true,composed:true}));
  try{Object.defineProperty(e,'clipboardData',{configurable:true,value:dt});}catch(x){}
  return {e:e,dt:dt,go:target.dispatchEvent(e)};}
 /* what is selected is copied by the user, unless the page has a say in it */
 NV.__vitaCopy=function(){
  var r=selRange(),t=focused&&ceInDoc(focused)?focused:r?r.commonAncestorContainer:null,ev,text;
  if(t&&t.nodeType!==1)t=t.parentElement;
  ev=clipboardEvent('copy',t||D.body||D.documentElement);
  text=ev.go?selectionText():ev.dt.getData('text/plain');
  return !!text&&!!NV.__vitaClipboardWrite(text);};
 var SUPPORTED={inserttext:1,'delete':1,forwarddelete:1,selectall:1,inserthtml:1,
  insertlinebreak:1,insertparagraph:1,bold:1,italic:1,underline:1,strikethrough:1,
  createlink:1,unlink:1,copy:1,cut:1,undo:1,redo:1};
 var NEEDS_HOST={inserttext:1,'delete':1,forwarddelete:1,inserthtml:1,insertlinebreak:1,
  insertparagraph:1,bold:1,italic:1,underline:1,strikethrough:1,createlink:1,unlink:1,cut:1};
 /* one command on the selection in host, the input event after */
 function run(h,cmd,value){
  var r=rangeIn(h),type=null,data=null;
  if(!r)r=caretAt(h,kidsOf(h).length);
  switch(cmd){
  case 'inserttext':value=value===undefined?'':String(value);
   insertText(r,value);type='insertText';data=value;break;
  case 'delete':deleteOne(h,r,true);type='deleteContentBackward';break;
  case 'forwarddelete':deleteOne(h,r,false);type='deleteContentForward';break;
  case 'inserthtml':{
   var tpl=OWN_MAKE.call(D,'template');tpl.innerHTML=String(value===undefined?'':value);
   var frag=tpl.content||tpl,last=frag.lastChild;
   insertNodeAt(r,frag);if(last&&last.parentNode)caretAfter(last);
   type='';break;}
  case 'insertlinebreak':case 'insertparagraph':{
   var br=OWN_MAKE.call(D,'br');insertNodeAt(r,br);caretAfter(br);
   type=cmd==='insertlinebreak'?'insertLineBreak':'insertParagraph';break;}
  case 'createlink':
   if(r.collapsed)return true;
   wrapRange(r,'A',{href:String(value)});type='insertLink';data=String(value);break;
  case 'unlink':{var a=formatAncestor(r.startContainer,/^A$/,h);if(a)unwrap(a);type='';break;}
  default:{var f=FORMAT[cmd];
   if(!f)return false;
   var on=formatAncestor(r.commonAncestorContainer,f[2],h);
   if(on)unwrap(on);else if(!r.collapsed)wrapRange(r,f[0]);else return true;
   type=f[1];}}
  if(type!==null)h.dispatchEvent(inputEvent('input',type,data,false));
  return true;}
 D.execCommand=function(cmd,ui,value){
  cmd=asciiLower(String(cmd));
  if(SUPPORTED[cmd]!==1)return false;
  if(cmd==='undo'||cmd==='redo')return true;
  if(cmd==='selectall'){
   var sh=hostOfSelection(),sr=new Range();
   sr.selectNodeContents(sh||D.body||D.documentElement);selPut(sr);return true;}
  if(cmd==='copy'||cmd==='cut'){
   if(!NV.__vitaUserActive('transient'))return false;
   var tgt=focused&&ceInDoc(focused)?focused:(D.body||D.documentElement);
   var ev=clipboardEvent(cmd,tgt),text=ev.go?selectionText():ev.dt.getData('text/plain');
   if(text&&NV.__vitaClipboardWrite)try{NV.__vitaClipboardWrite(text);}catch(x){}
   if(cmd==='cut'&&ev.go){var ch=hostOfSelection();if(ch)run(ch,'delete');}
   return true;}
  var h=hostOfSelection();
  if(!h||(NEEDS_HOST[cmd]===1&&!within(h,selRange().endContainer)))return false;
  return run(h,cmd,value);};
 D.queryCommandSupported=function(cmd){return SUPPORTED[asciiLower(String(cmd))]===1;};
 D.queryCommandEnabled=function(cmd){
  cmd=asciiLower(String(cmd));
  if(SUPPORTED[cmd]!==1)return false;
  if(cmd==='selectall'||cmd==='undo'||cmd==='redo')return true;
  if(cmd==='copy')return !theSelection.isCollapsed||!!(focused&&focused.selectionStart!==focused.selectionEnd);
  return !!hostOfSelection();};
 D.queryCommandState=function(cmd){
  var f=FORMAT[asciiLower(String(cmd))],r=selRange(),h=hostOfSelection();
  return !!(f&&r&&h&&formatAncestor(r.startContainer,f[2],h));};
 D.queryCommandIndeterm=function(){return false;};
 D.queryCommandValue=function(cmd){
  return asciiLower(String(cmd))==='defaultparagraphseparator'?'div':'';};

 /* the user's text: what the keyboard brought back for the host that
    asked, in its pieces */
 var EDIT={host:null,offered:false};
 function userStep(h,type,data,act){
  var r=rangeIn(h)||caretAt(h,kidsOf(h).length);
  var sr=new Range();sr.setStart(r.startContainer,r.startOffset);sr.setEnd(r.endContainer,r.endOffset);
  if(!h.dispatchEvent(inputEvent('beforeinput',type,data,true,[sr])))return;
  if(!within(h,(rangeIn(h)||r).startContainer))return;
  act(rangeIn(h)||caretAt(h,kidsOf(h).length));
  h.dispatchEvent(inputEvent('input',type,data,false));}
 /* a host's text as one string, when it holds nothing but text and line
    breaks; else null, and the keyboard is offered nothing */
 function plainText(h){
  var out='',w=[h],n,c;
  for(c=h.firstChild;c;c=c.nextSibling){
   if(c.nodeType===3)out+=c.data;
   else if(c.nodeName==='BR'){if(c.nextSibling)out+='\n';}
   else if(c.nodeType!==8)return null;}
  return out.length<=1000?out:null;}
 function startEdit(h){
  if(!h||!NV.__vitaEditStart)return;
  var t=plainText(h);
  EDIT.host=h;EDIT.offered=!!t;
  try{NV.__vitaEditStart(t||'',true);}catch(x){}}
 NV.__vitaEditText=function(text){
  var h=EDIT.host;
  if(!h||!ceInDoc(h)||!editHost(h))return false;
  text=String(text);
  if(EDIT.offered){
   if(text===plainText(h))return true;
   var all=new Range();all.selectNodeContents(h);selPut(all);}
  EDIT.offered=false;
  var lines=text.split(/\r\n|\r|\n/),i;
  if(text===''&&!theSelection.isCollapsed)
   userStep(h,'deleteContentBackward',null,function(r){deleteOne(h,r,true);});
  for(i=0;i<lines.length;i++){
   if(i>0)userStep(h,'insertParagraph',null,function(r){var br=OWN_MAKE.call(D,'br');insertNodeAt(r,br);caretAfter(br);});
   if(lines[i]!=='')(function(s){userStep(h,'insertText',s,function(r){insertText(r,s);});})(lines[i]);}
  return true;};
 /* a tap in a host focuses it and asks for the keyboard */
 W.addEventListener('click',function(e){
  if(!e||!e.isTrusted)return;
  var p=pathOf(e),n=p.length?p[0]:e.target,h=editHost(n);
  if(!h)return;
  if(focused!==h)moveFocus(h,false);
  if(!rangeIn(h))caretAt(h,kidsOf(h).length);
  startEdit(h);},true);
 /* focus() on a host puts the caret at its start, as Chrome does */
 var focusWas=P.focus;
 P.focus=function(){
  var r=focusWas.apply(this,arguments),h=this.nodeType===1?editHost(this):null;
  if(h===this&&focused===this){
   if(!rangeIn(h))caretAt(h,0);
   startEdit(h);}
  return r;};
 /* the target ranges of the user's beforeinput */
 var IP=REAL.InputEvent&&REAL.InputEvent.prototype;
 if(IP)IP.getTargetRanges=function(){return (RANGES_OF.get(this)||[]).slice();};
 /* contentEditable: an empty attribute is true, and a value that is no
    state is refused */
 Object.defineProperty(P,'contentEditable',{configurable:true,
  get:function(){if(this.nodeType!==1)return undefined;return ceState(this)||'inherit';},
  set:function(v){
   if(this.nodeType!==1)return shadowProp(this,'contentEditable',v);
   var l=asciiLower(String(v));
   if(l==='inherit'){OWN_DROP.call(this,'contenteditable');return;}
   if(l!=='true'&&l!=='false'&&l!=='plaintext-only')
    throw new DOMException("Failed to set the 'contentEditable' property on 'HTMLElement': The value provided ('"+String(v)+"') is not one of 'true', 'false', 'plaintext-only', or 'inherit'.",'SyntaxError');
   OWN_SET.call(this,'contenteditable',l);}});
 /* isContentEditable: "" is true too */
 Object.defineProperty(P,'isContentEditable',{configurable:true,get:function(){
  return this.nodeType===1&&!!editHost(this);}});
})();
/* --- CSS transitions' and animations' events (VitaSurf) --------------
 * The browser runs both on its own clock (html/motion.c) and says here
 * what each has come to, in a task of its own.
 */
(function(){
 var PSEUDO=['','::first-line','::first-letter','::before','::after','::marker','::placeholder'];
 NV.__vitaMotionEvent=function(el,pseudo,type,name,ms){
  if(!el||el.nodeType!==1)return;
  var tr=type.charAt(0)==='t',init={bubbles:true,cancelable:false,composed:false,
   elapsedTime:Math.round(ms)/1000,pseudoElement:PSEUDO[pseudo]||''};
  init[tr?'propertyName':'animationName']=name;
  /* a target with no listener for it is tried for the old name */
  if(tr||el.isConnected)
   NV.__vitaDispatch(el,uaEvent(new (tr?REAL.TransitionEvent:REAL.AnimationEvent)(type,init)),
    {animationstart:'webkitAnimationStart',animationend:'webkitAnimationEnd',
     animationiteration:'webkitAnimationIteration',transitionend:'webkitTransitionEnd'}[type]);
  if(NV.__vitaAnim)NV.__vitaAnim.told(el,pseudo,type,name);};
})();
/* what a shadow root was made with */
['delegatesFocus','slotAssignment','clonable','serializable'].forEach(function(k){
 Object.defineProperty(P,k,{configurable:true,get:function(){
  if(this.nodeType!==11||!shadowHost(this))return undefined;
  var i=this.__vsInit;
  return i?i[k]:(k==='slotAssignment'?'named':false);}});});
/* a shadow root's own sheets, or those of a document with no window: its <style> and stylesheet <link>
   elements, in tree order */
Object.defineProperty(P,'styleSheets',{configurable:true,get:function(){
 var root=this;
 return sheetList(root,function(){
  var l=[],e,i,sh;
  if(root.nodeType===9||root.nodeType===11&&shadowHost(root)){
   e=root.querySelectorAll('style:not([data-adopted]),link[rel~="stylesheet"]');
   for(i=0;i<e.length;i++){sh=e[i].sheet;if(sh)l.push(sh);}}
  return l;});}});
Object.defineProperty(P,'adoptedStyleSheets',adoptedAccessor());
reflectString([['shadowRootMode','shadowrootmode'],['shadowRootSlotAssignment','shadowrootslotassignment']]);
reflectBool([['shadowRootDelegatesFocus','shadowrootdelegatesfocus'],
 ['shadowRootClonable','shadowrootclonable'],['shadowRootSerializable','shadowrootserializable']]);
Object.defineProperty(P,'shadowRootCustomElementRegistry',{configurable:true,
 get:function(){return W.customElements;},set:function(v){}});
/* --- IntersectionObserver ------------------------------------------------
   A stub here meant a page built around "render it when it scrolls into
   view" rendered nothing: openmediavault's dashboard widgets and
   Audiobookshelf's shelves both wait on this, and both came up empty.
   It is answered from the same geometry the rest of the bindings use --
   the element's box against the viewport -- and re-checked when the
   page scrolls, when it is resized, and when its DOM changes, which
   between them cover every reason an element's visibility can change
   without a poll running all the time. */
(function(){
 var observers=[],timer=null,lastScroll='',lastGen=-1,lastLayout=-1;
 /* the observer reports after layout, as a browser does in its
    rendering update, and not from the layout before a change (VitaSurf).
    It reported a new target as zero sized and out of view, from before
    its first layout, and again once laid out. */
 /* how long a first report waits for layout: a page whose rebuild waits
    for its loading to finish still hears, from the layout it has */
 var FIRST_WAIT_MS=2000;

 function parseMargin(m){
  /* one to four lengths, as the CSS margin shorthand is written; a
     percentage is of the root's own size, which is the viewport */
  var t=m===undefined?'':String(m).replace(/\/\*[^]*?\*\//g,' ').trim(),
   parts=t===''?['0px']:t.split(/[ \t\n\r\f]+/),i,p;
  for(i=0;i<parts.length;i++){
   p=/^([-+]?(?:\d+\.?\d*|\.\d+)(?:e[-+]?\d+)?)(px|%)$/i.exec(parts[i]);
   if(!p||i>3||/\.(?:e|$)/i.test(p[1]))throw new REAL.DOMException("Failed to construct 'IntersectionObserver': "+
    'rootMargin must be specified in pixels or percent.','SyntaxError');
   parts[i]=(+(+p[1]).toPrecision(6)+0)+p[2].toLowerCase();}
  return [parts[0],parts[1]||parts[0],parts[2]||parts[0],parts[3]||parts[1]||parts[0]];}

 function marginPx(val,of){
  var n=parseFloat(val)||0;
  return /%/.test(val)?n*of/100:n;}

 function rootRect(o){
  if(o.root&&o.root.nodeType===1){
   var b=rectOf(o.root);
   if(b)return b;}
  var s=viewport();
  return {left:0,top:0,width:s[2],height:s[3]};}

 var AT=[0,0,0,0];
 function rectOf(el){
  /* the layout as it is: the observer is told after layout, never
     the cause of one */
  return NV.__vitaRect(el,AT,true)?
   {left:AT[0],top:AT[1],width:AT[2],height:AT[3]}:null;}

 function box(r){
  return new REAL.DOMRectReadOnly(r.left,r.top,r.width,r.height);}
 /* an entry's fields, read through its interface as in a browser */
 var ENTRY=new WeakMap();
 function IntersectionObserverEntry(){throw new TypeError('Illegal constructor');}
 ['time','rootBounds','boundingClientRect','intersectionRect','isIntersecting',
  'isVisible','intersectionRatio','target'].forEach(function(k){
  Object.defineProperty(IntersectionObserverEntry.prototype,k,{configurable:true,
   enumerable:true,get:function(){
    var e=ENTRY.get(this);if(!e)throw new TypeError('Illegal invocation');
    return e[k];}});});
 Object.defineProperty(IntersectionObserverEntry.prototype,Symbol.toStringTag,
  {configurable:true,value:'IntersectionObserverEntry'});
 W.IntersectionObserverEntry=IntersectionObserverEntry;
 function ioEntry(f){
  var e=Object.create(IntersectionObserverEntry.prototype);
  ENTRY.set(e,f);return e;}

 function check(o,force){
  var root=rootRect(o),m=o.__margin,i,records=[];
  var rl=root.left-marginPx(m[3],root.width);
  var rt=root.top-marginPx(m[0],root.height);
  var rr=root.left+root.width+marginPx(m[1],root.width);
  var rb=root.top+root.height+marginPx(m[2],root.height);
  var bounds={left:rl,top:rt,width:rr-rl,height:rb-rt};

  for(i=0;i<o.__targets.length;i++){
   var t=o.__targets[i],r=rectOf(t.el),rb_=bounds;
   /* one with no box is seen by nobody, as it was when last told */
   if(!r&&!force&&t.step===0&&t.hit===false)continue;
   /* not in the document: no root to be in, as in Chrome; not
      rendered: an empty one */
   var there=t.el.isConnected;
   if(!there)rb_=null;
   else if(!r)rb_={left:0,top:0,width:0,height:0};
   var shown=!!r&&there;
   if(!r){ r={left:0,top:0,width:0,height:0}; }
   var ix=Math.max(r.left,rl),iy=Math.max(r.top,rt);
   var ax=Math.min(r.left+r.width,rr),ay=Math.min(r.top+r.height,rb);
   /* edge-inclusive, as the specification has it: a target of no
      height or width that touches the root is in it, its ratio 1
      (VitaSurf; youtube.com's avatars, empty until they are seen,
      were never seen) */
   var hit=shown&&ax>=ix&&ay>=iy;
   var iw=hit?ax-ix:0,ih=hit?ay-iy:0;
   var area=r.width*r.height;
   var ratio=!hit?0:area>0?(iw*ih)/area:1;
   /* report only when a threshold has actually been crossed, so a
      scroll does not call the page back on every frame */
   var step=0,k;
   if(hit)for(k=0;k<o.thresholds.length;k++){
    if(ratio>=o.thresholds[k])step=k+1;}
   if(!force&&t.step===step&&t.hit===hit)continue;
   t.step=step;t.hit=hit;
   records.push(ioEntry({target:t.el,time:(W.performance&&performance.now)?
     performance.now():Date.now(),
    rootBounds:rb_&&box(rb_),boundingClientRect:box(r),
    intersectionRect:box({left:hit?ix:0,top:hit?iy:0,
     width:iw,height:ih}),
    intersectionRatio:ratio,isIntersecting:hit,isVisible:false}));}

  if(records.length===0)return;
  o.__queue=o.__queue.concat(records);
  try{o.__cb.call(o,records,o);}catch(e){
   if(W.console&&console.error)console.error('IntersectionObserver: '+e);}
  o.__queue=[];}

 function checkAll(force){
  for(var i=0;i<observers.length;i++){
   if(observers[i].__targets.length)check(observers[i],force);}}

 function tick(){
  var s=viewport(),key=s[0]+','+s[1]+','+s[2]+','+s[3];
  var g=domGen();
  var live=0,i;

  for(i=0;i<observers.length;i++)live+=observers[i].__targets.length;
  if(live===0){ if(timer!==null){clearInterval(timer);timer=null;} return; }
  /* a change still to be laid out is looked at once it has been */
  var ls=layoutState();
  if(ls[0])return;
  /* nothing that could move anything has happened */
  if(key===lastScroll&&g===lastGen&&ls[1]===lastLayout)return;
  lastScroll=key;lastGen=g;lastLayout=ls[1];
  checkAll(false);}

 function wake(){
  if(timer===null)timer=setInterval(tick,250);}

 function IntersectionObserver(cb,opts){
  if(typeof cb!=='function')
   throw new TypeError('IntersectionObserver needs a callback');
  if(opts==null)opts={};
  else if(typeof opts!=='object'&&typeof opts!=='function')
   throw new TypeError("Failed to construct 'IntersectionObserver': The provided value is not of type 'IntersectionObserverInit'.");
  var root=opts.root,margin=parseMargin(opts.rootMargin),th;
  if(root==null)root=null;
  else if(!isNode(root)||root.nodeType!==1&&root.nodeType!==9)
   throw new TypeError("Failed to construct 'IntersectionObserver': Failed to read the 'root' property from 'IntersectionObserverInit': The provided value is not of type '(Document or Element)'.");
  this.scrollMargin=parseMargin(opts.scrollMargin).join(' ');
  th=thresholds(opts.threshold);
  this.root=root;
  this.rootMargin=margin.join(' ');
  this.thresholds=th;
  this.delay=Number(opts.delay)||0;
  this.trackVisibility=!!opts.trackVisibility;
  this.__cb=cb;this.__targets=[];this.__queue=[];
  this.__margin=margin;
  this.__listed=false;}
 /* the observers that watch something, which the checks walk; one that
    watches nothing is not kept, so a page that makes one for every
    component and drops it does not leave them all to be walked and
    held for good (VitaSurf) */
 function list(o){if(!o.__listed){o.__listed=true;observers.push(o);}}
 function unlist(o){
  if(!o.__listed||o.__targets.length)return;
  var i=observers.indexOf(o);
  if(i>=0)observers.splice(i,1);
  o.__listed=false;}
 /* the thresholds, sorted and in range, as a frozen array; worked out
    once for each array a page passes, which a component library
    passes to every observer it makes (VitaSurf) */
 var TH=new WeakMap(),ZERO=Object.freeze([0]);
 function thresholds(th){
  var c,v;
  if(th===undefined)return ZERO;
  if(th!==null&&typeof th==='object'){
   c=TH.get(th);
   if(c&&c.n===th.length&&c.a===th[0]&&c.z===th[th.length-1])return c.v;}
  v=(th!==null&&typeof th==='object'&&th[Symbol.iterator]?Array.from(th):[th]).map(Number)
   .sort(function(a,b){return a-b;});
  v.forEach(function(n){
   if(!isFinite(n))throw new TypeError("Failed to construct 'IntersectionObserver': Failed to read the 'threshold' property from 'IntersectionObserverInit': The provided double value is non-finite.");
   if(n<0||n>1)throw new RangeError("Failed to construct 'IntersectionObserver': Threshold values must be numbers between 0 and 1");});
  v=v.length?Object.freeze(v):ZERO;
  if(th!==null&&typeof th==='object')TH.set(th,{n:th.length,a:th[0],z:th[th.length-1],v:v});
  return v;}

 function observed(how,el){
  if(!isNode(el)||el.nodeType!==1)
   throw new TypeError("Failed to execute '"+how+"' on 'IntersectionObserver': parameter 1 is not of type 'Element'.");}
 IntersectionObserver.prototype.observe=function(el){
  observed('observe',el);
  for(var i=0;i<this.__targets.length;i++)
   if(this.__targets[i].el===el)return;
  this.__targets.push({el:el,step:-1,hit:null});
  list(this);
  wake();
  /* the specification delivers a first record for a new target without
     waiting for anything to move, and a page that builds its list from
     that first call depends on it */
  var self=this,t0=Date.now();
  function first(){
   if(layoutState()[0]&&Date.now()-t0<FIRST_WAIT_MS){
    setTimeout(first,50);return;}
   check(self,false);}
  setTimeout(first,0);};

 IntersectionObserver.prototype.unobserve=function(el){
  observed('unobserve',el);
  for(var i=0;i<this.__targets.length;i++){
   if(this.__targets[i].el===el){this.__targets.splice(i,1);unlist(this);return;}}};

 IntersectionObserver.prototype.disconnect=function(){
  this.__targets.length=0;unlist(this);};

 IntersectionObserver.prototype.takeRecords=function(){
  var q=this.__queue;this.__queue=[];return q;};

 W.IntersectionObserver=IntersectionObserver;
 W.addEventListener('scroll',function(){tick();},true);
 W.addEventListener('resize',function(){lastScroll='';tick();});

 /* --- ResizeObserver ---------------------------------------------------
    The Resize Observer specification, against the same layout the
    IntersectionObserver reads (VitaSurf). It had been a stub whose
    observe() did nothing: Audiobookshelf measures a hidden card with one
    before it loads its shelf, and waited for good with 0 books. An
    observation starts with a last reported size of -1 so every target is
    reported once, as Chrome does (a hidden, inline or detached one as
    0x0); after that a target is reported when the box it observes
    (content-box, border-box or device-pixel-content-box) changes size.
    Sizes are looked at after each layout, the page's own changes, a
    scroll or a resize, and on a short poll while anything is observed,
    the callback called with the entries and the observer, the observer
    as this too, in the order
    the targets were observed, the shallowest depth first. */
 var RO_SLOT=new WeakMap(),RO_ENTRY=new WeakMap(),RO_SIZE=new WeakMap();
 var roList=[],roTimer=null,roKey='',roFresh=false;
 function roIllegal(){throw new TypeError('Illegal constructor');}
 function ResizeObserverSize(){roIllegal();}
 function ResizeObserverEntry(){roIllegal();}
 function roSize(i,b){
  var o=Object.create(ResizeObserverSize.prototype);
  RO_SIZE.set(o,[i,b]);return o;}
 function roGet(map,i){return function(){
  var v=map.get(this);
  if(v===undefined)throw new TypeError('Illegal invocation');
  return v[i];};}
 Object.defineProperties(ResizeObserverSize.prototype,{
  inlineSize:{configurable:true,enumerable:true,get:roGet(RO_SIZE,0)},
  blockSize:{configurable:true,enumerable:true,get:roGet(RO_SIZE,1)}});
 ['target','contentRect','borderBoxSize','contentBoxSize',
  'devicePixelContentBoxSize'].forEach(function(n,i){
  Object.defineProperty(ResizeObserverEntry.prototype,n,
   {configurable:true,enumerable:true,get:roGet(RO_ENTRY,i)});});
 /* the target's boxes as [content w, h, border w, h, padding left, top],
    from the layout as it is; nothing for one with no box */
 function roMeasure(el){
  var b=null;
  if(el.isConnected){
   try{
    if(el.namespaceURI==='http://www.w3.org/2000/svg'&&
       el.localName!=='svg'&&typeof el.getBBox==='function'){
     var bb=el.getBBox();
     return [bb.width,bb.height,bb.width,bb.height,0,0];}
    b=[0,0,0,0,0,0];if(!NV.__vitaContentBox(el,b))b=null;}catch(e){b=null;}}
  if(!b)return el.isConnected&&roRendered(el)?null:[0,0,0,0,0,0];
  return b;}
 /* whether an element should have a box: no ancestor, it included, has
    display none (read from the cascade without laying anything out) */
 function roRendered(el){
  for(var n=el;n&&n.nodeType===1;n=n.parentNode){
   try{if(getComputedStyle(n).display==='none')return false;}catch(e){return false;}}
  return true;}
 function roBoxSize(m,box){
  var d=W.devicePixelRatio||1;
  if(box==='border-box')return [m[2],m[3]];
  if(box==='device-pixel-content-box')
   return [Math.round(m[0]*d),Math.round(m[1]*d)];
  return [m[0],m[1]];}
 function roDepth(el){
  var d=0,n=el;
  while(n){n=n.parentNode||(n.host?n.host:null);d++;}
  return d;}
 function roCheck(){
  var i,j,o,ob,m,sz,active=[],shallow=Infinity;
  var pending=layoutState()[0],now=Date.now();
  for(i=0;i<roList.length;i++){
   o=roList[i];
   for(j=0;j<o.obs.length;j++){
    ob=o.obs[j];m=roMeasure(ob.el);
    /* a target with no box while its page is still being laid out
       has none yet, not none at all: the sizes wait for that layout,
       up to ten seconds, and are reported together as the rendering
       update after it would report them */
    if(m===null){
     if(pending&&now-ob.t0<10000)return;
     m=[0,0,0,0,0,0];}
    sz=roBoxSize(m,ob.box);
    if(sz[0]!==ob.last[0]||sz[1]!==ob.last[1]){
     active.push({o:o,ob:ob,m:m,sz:sz});}}}
  if(!active.length)return;
  /* the shallowest depth first, as the specification gathers them;
     the deeper ones are looked at again once the callbacks have run */
  var depth=active.map(function(a){return roDepth(a.ob.el);});
  for(i=0;i<depth.length;i++)if(depth[i]<shallow)shallow=depth[i];
  var by=new Map();
  for(i=0;i<active.length;i++){
   if(depth[i]>shallow&&active.length>1&&roFresh)continue;
   var a=active[i],d=W.devicePixelRatio||1,m2=a.m,e;
   e=Object.create(ResizeObserverEntry.prototype);
   RO_ENTRY.set(e,[a.ob.el,
    new REAL.DOMRectReadOnly(m2[4],m2[5],m2[0],m2[1]),
    Object.freeze([roSize(m2[2],m2[3])]),
    Object.freeze([roSize(m2[0],m2[1])]),
    Object.freeze([roSize(Math.round(m2[0]*d),Math.round(m2[1]*d))])]);
   a.ob.last=a.sz;
   if(!by.has(a.o))by.set(a.o,[]);
   by.get(a.o).push(e);}
  by.forEach(function(entries,o){
   try{o.cb.call(o.self,entries,o.self);}catch(err){
    try{reportError(err);}catch(e2){}}});}
 function roTick(){
  var live=0,i;
  for(i=0;i<roList.length;i++)live+=roList[i].obs.length;
  if(live===0){if(roTimer!==null){clearInterval(roTimer);roTimer=null;}return;}
  var ls=layoutState();
  /* a change still to be laid out is looked at once it has been, unless
     no layout is coming (a page with nothing laid out yet still hears) */
  if(ls[0]&&!roFresh)return;
  var s=viewport(),key=s[2]+','+s[3]+','+domGen()+','+ls[1];
  if(key===roKey&&!roFresh)return;
  roKey=key;roFresh=false;
  roCheck();}
 /* never from inside observe() (VitaSurf): with the layout made already the
    callback ran there, before its caller had noted what it observes, and
    Wix's scroll animations each stopped at an entry they did not know */
 var roSoon=false;
 function roWake(){
  roFresh=true;
  if(roTimer===null)roTimer=setInterval(roTick,100);
  if(roSoon)return;
  roSoon=true;
  var t0=Date.now();
  setTimeout(function first(){
   if(layoutState()[0]&&Date.now()-t0<FIRST_WAIT_MS){setTimeout(first,30);return;}
   roSoon=false;
   roTick();},0);}
 function ResizeObserver(cb){
  if(!new.target)
   throw new TypeError("Failed to construct 'ResizeObserver': Please use the 'new' operator, this DOM object constructor cannot be called as a function.");
  if(typeof cb!=='function')
   throw new TypeError("Failed to construct 'ResizeObserver': parameter 1 is not of type 'ResizeObserverCallback'.");
  RO_SLOT.set(this,{self:this,cb:cb,obs:[],listed:false});}
 function roState(o){
  var st=RO_SLOT.get(o);
  if(!st)throw new TypeError('Illegal invocation');
  return st;}
 ResizeObserver.prototype.observe=function(el,opts){
  var st=roState(this);
  if(!el||typeof el!=='object'||el.nodeType!==1)
   throw new TypeError("Failed to execute 'observe' on 'ResizeObserver': parameter 1 is not of type 'Element'.");
  var box=opts&&opts.box!==undefined?String(opts.box):'content-box';
  if(box!=='content-box'&&box!=='border-box'&&box!=='device-pixel-content-box')
   throw new TypeError("Failed to execute 'observe' on 'ResizeObserver': The provided value '"+box+"' is not a valid enum value of type ResizeObserverBoxOptions.");
  for(var i=0;i<st.obs.length;i++){
   if(st.obs[i].el===el){st.obs.splice(i,1);break;}}
  st.obs.push({el:el,box:box,last:[-1,-1],t0:Date.now()});
  if(!st.listed){st.listed=true;roList.push(st);}
  roWake();};
 ResizeObserver.prototype.unobserve=function(el){
  var st=roState(this);
  if(!el||typeof el!=='object'||el.nodeType!==1)
   throw new TypeError("Failed to execute 'unobserve' on 'ResizeObserver': parameter 1 is not of type 'Element'.");
  for(var i=0;i<st.obs.length;i++){
   if(st.obs[i].el===el){st.obs.splice(i,1);break;}}
  if(!st.obs.length)roUnlist(st);};
 ResizeObserver.prototype.disconnect=function(){
  var st=roState(this);st.obs.length=0;roUnlist(st);};
 function roUnlist(st){
  if(!st.listed)return;
  var i=roList.indexOf(st);
  if(i>=0)roList.splice(i,1);
  st.listed=false;}
 W.ResizeObserver=ResizeObserver;
 W.ResizeObserverEntry=ResizeObserverEntry;
 W.ResizeObserverSize=ResizeObserverSize;
 W.addEventListener('resize',function(){roKey='';roTick();});
})();

/* --- screen, fetch bodies and the rest ---------------------------------- */
(function(){var s=W.screen||{};W.screen=s;
 var v=viewport();
 if(s.width===undefined)s.width=v[2];
 if(s.height===undefined)s.height=v[3];
 if(s.availWidth===undefined)s.availWidth=s.width;
 if(s.availHeight===undefined)s.availHeight=s.height;
 s.colorDepth=24;s.pixelDepth=24;
 s.orientation=s.orientation||{type:'landscape-primary',angle:0,
  addEventListener:function(){},removeEventListener:function(){}};})();
/* XMLHttpRequestEventTarget holds the handlers XMLHttpRequest and its
   upload share, under EventTarget, as XHR has them (VitaSurf); it had been
   XMLHttpRequest's own prototype, and the upload a plain object */
(function(){var X=REAL.XMLHttpRequest;if(!X)return;
 function XMLHttpRequestEventTarget(){}
 function XMLHttpRequestUpload(){}
 XMLHttpRequestEventTarget.prototype=Object.create(EventTarget.prototype,
  {constructor:{value:XMLHttpRequestEventTarget,writable:true,configurable:true}});
 XMLHttpRequestUpload.prototype=Object.create(XMLHttpRequestEventTarget.prototype,
  {constructor:{value:XMLHttpRequestUpload,writable:true,configurable:true}});
 Object.setPrototypeOf(X.prototype,XMLHttpRequestEventTarget.prototype);
 handlersOn(XMLHttpRequestEventTarget.prototype,'loadstart progress abort error load timeout loadend');
 handlersOn(X.prototype,'readystatechange');
 W.XMLHttpRequestEventTarget=XMLHttpRequestEventTarget;
 W.XMLHttpRequestUpload=XMLHttpRequestUpload;
 XHR_UPLOAD=XMLHttpRequestUpload.prototype;})();

/* --- canvas -------------------------------------------------------------
 * The context, Path2D, ImageData, ImageBitmap and OffscreenCanvas are
 * canvas.js, a unit that runs when a page first uses one of them.
 */
/* a canvas element of the browser's own, for the unit, and an image */
Object.defineProperty(NV,'__vitaCanvasMake',{value:(function(){
 var create=D.createElement,I=REAL.Image,parse=NV.__vitaParseDocument,own;
 function make(w,h){
  var c=create.call(D,'canvas');
  if(!c){
   /* a worker has no document: one of the unit's own is the element's */
   if(!own)own=parse('');
   c=own.createElement('canvas');}
  OWN_SET.call(c,'width',String(w));OWN_SET.call(c,'height',String(h));
  return c;}
 make.image=function(){return new I();};
 return make;})()});
function canvasUnit(e,name,why){
 /* the unit's functions for an element, once this is known to be one */
 if(!e||e.tagName!=='CANVAS')throw new TypeError('Illegal invocation');
 if(!NV.__vitaCanvasEl&&NV.__vitaRunUnit)NV.__vitaRunUnit('canvas','canvas.'+name);
 return NV.__vitaCanvasEl;}
P.getContext=function(contextId){
 if(arguments.length<1)throw new TypeError("Failed to execute 'getContext' on 'HTMLCanvasElement': 1 argument required, but only 0 present.");
 var kind=String(contextId);
 /* No WebGL: a page that asks for it must take its fallback path, and a
    context that answers every call while drawing nothing would keep it
    from ever doing that. */
 if(/webgl|webgpu/.test(kind)){
  if(typeof NV.__vitaGap==='function')NV.__vitaGap('canvas.getContext('+kind+')');
  return null;}
 return canvasUnit(this,'getContext').context(this,kind,arguments[1]);};
P.toDataURL=function(){return canvasUnit(this,'toDataURL').url(this,arguments[0],arguments[1]);};
P.toBlob=function(callback){
 if(typeof callback!=='function')throw new TypeError("Failed to execute 'toBlob' on 'HTMLCanvasElement': "+
  (arguments.length?"parameter 1 is not of type 'Function'.":'1 argument required, but only 0 present.'));
 canvasUnit(this,'toBlob').blob(this,callback,arguments[1],arguments[2]);};
P.transferControlToOffscreen=function(){return canvasUnit(this,'transferControlToOffscreen').offscreen(this);};
P.getSVGDocument=function(){return null;};

/* --- files --------------------------------------------------------------
 * A blob holds its text, so FileReader reads it back and fetch resolves
 * an object URL from the table below rather than going to the network
 * with a blob: scheme it cannot handle.
 */
var blobURLs={},blobSeq=0;
/* Object URLs are one table for an origin's windows, as a browser keeps
 * them: one made in a frame of the page's origin -- a blank one among
 * them -- is fetched or started as a worker by the page, and the other
 * way round. Each window kept its own, so claude.ai's challenge, which
 * makes its worker's object URL with one window's URL and starts it with
 * another's Worker, was told "Failed to load the worker's script". The
 * table is the topmost same-origin window's. */
try{Object.defineProperty(NV,'__vitaBlobURLs',{value:blobURLs});}catch(e){}
function blobTable(){
 var w=W,p,t;
 try{
  for(;;){p=w.parent;if(!p||p===w||p.origin!==W.origin)break;w=p;}
  t=(NV.__vitaNativesOf(w)||{}).__vitaBlobURLs;}catch(e){}
 return t||blobURLs;}
/* A blob holds bytes. It used to hold a string, so a blob made from a
   buffer was decoded as text on the way in and re-encoded on the way
   out, which does not survive anything that is not text. */
function blobType(t){
 t=String(t);
 return /[^\x20-\x7e]/.test(t)?'':t.toLowerCase();}
function blobParts(parts,on,opts){
 var chunks=[],total=0,all,at=0,i,list,native;
 if(parts===undefined)return new Uint8Array(0);
 if(parts===null||typeof parts!=='object'||typeof parts[Symbol.iterator]!=='function')
  throw new TypeError("Failed to construct '"+on+"': The provided value cannot be converted to a sequence.");
 native=opts&&opts.endings!==undefined&&String(opts.endings)==='native';
 list=Array.isArray(parts)?parts:arrayFrom(parts);
 for(i=0;i<list.length;i++){
  var p=list[i],u;
  if(p&&p._u instanceof Uint8Array)u=p._u;
  else if(p instanceof ArrayBuffer)u=new Uint8Array(p);
  else if(ArrayBuffer.isView(p))u=new Uint8Array(p.buffer,p.byteOffset,p.byteLength);
  else{p=String(p);u=new REAL.TextEncoder().encode(native?p.replace(/\r\n?/g,'\n'):p);}
  chunks.push(u);total+=u.length;}
 all=new Uint8Array(total);
 for(i=0;i<chunks.length;i++){all.set(chunks[i],at);at+=chunks[i].length;}
 return all;}
function Blob(parts,opts){
 this._u=blobParts(parts,'Blob',opts);
 this.type=opts&&opts.type!==undefined?blobType(opts.type):'';}
Object.defineProperty(Blob.prototype,'size',{configurable:true,enumerable:true,
 get:function(){return this._u.length;}});
Object.defineProperty(Blob.prototype,'_t',{configurable:true,
 get:function(){return new REAL.TextDecoder().decode(this._u);}});
Blob.prototype.text=function(){return Promise.resolve(this._t);};
Blob.prototype.arrayBuffer=function(){
 var u=this._u;
 return Promise.resolve(u.buffer.slice(u.byteOffset,u.byteOffset+u.length));};
Blob.prototype.bytes=function(){return Promise.resolve(new Uint8Array(this._u));};
Blob.prototype.slice=function(a,b,type){
 /* bytes, not characters: slicing the decoded text cut multi-byte
    sequences in half and made nonsense of anything binary */
 var u=this._u,n=u.length;
 a=a===undefined?0:Math.trunc(+a)||0;b=b===undefined?n:Math.trunc(+b)||0;
 a=a<0?Math.max(n+a,0):Math.min(a,n);
 b=b<0?Math.max(n+b,0):Math.min(b,n);
 return new Blob([u.subarray(a,Math.max(a,b))],{type:type===undefined?'':type});};
/* Blob.prototype.stream is a real ReadableStream; see streams-use.js. */
Object.defineProperty(Blob.prototype,Symbol.toStringTag,{configurable:true,value:'Blob'});
W.Blob=Blob;
function File(parts,name,opts){
 if(arguments.length<2)throw new TypeError("Failed to construct 'File': 2 arguments required, but only "+arguments.length+' present.');
 this._u=blobParts(parts,'File',opts);
 this.type=opts&&opts.type!==undefined?blobType(opts.type):'';
 this.name=String(name);
 this.lastModified=opts&&opts.lastModified!==undefined?Math.trunc(+opts.lastModified)||0:Date.now();
 this.webkitRelativePath='';}
File.prototype=Object.create(Blob.prototype);File.prototype.constructor=File;
Object.defineProperty(File.prototype,Symbol.toStringTag,{configurable:true,value:'File'});
/* WebKit's name for it, which Chrome still answers */
Object.defineProperty(File.prototype,'lastModifiedDate',{configurable:true,enumerable:true,
 get:function(){return new Date(this.lastModified);}});
W.File=File;
/* an array of Files that a page can only read */
W.FileList=function(){Object.defineProperty(this,'length',{configurable:true,value:0});};
REAL.FileList.prototype.item=function(i){return this[Number(i)>>>0]||null;};
REAL.FileList.prototype[Symbol.iterator]=Array.prototype[Symbol.iterator];
Object.defineProperty(REAL.FileList.prototype,'length',{configurable:true,enumerable:true,
 get:function(){return NV.__vitaOwnLength(this);}});
function fileList(files){
 var l=new REAL.FileList();
 files.forEach(function(f,i){Object.defineProperty(l,i,{value:f,enumerable:true,configurable:true});});
 Object.defineProperty(l,'length',{configurable:true,value:files.length});
 return l;}
function textOf(u,label){
 /* what readAsText makes of bytes: in the encoding asked for, or UTF-8 as
    in Chrome, whatever the blob's type says */
 var d;
 try{d=new REAL.TextDecoder(label!==undefined?String(label):'utf-8');}
 catch(e){d=new REAL.TextDecoder();}
 return d.decode(u);}
function latinOf(u){
 var s='',i;
 for(i=0;i<u.length;i+=4096)s+=String.fromCharCode.apply(null,u.subarray(i,Math.min(i+4096,u.length)));
 return s;}
function base64Of(u){return u.toBase64?u.toBase64():W.btoa(latinOf(u));}
/* FileReader, an EventTarget whose events are ProgressEvents (VitaSurf):
   a library that asked an event how much was loaded, or had an error to
   see, got neither */
var READING=new WeakMap();	/* a reader's state */
function FileReader(){
 var o=Reflect.construct(EventTarget,[],new.target||FileReader);
 READING.set(o,{state:0,result:null,error:null,turn:0});
 return o;}
FileReader.prototype=Object.create(EventTarget.prototype,
 {constructor:{value:FileReader,writable:true,configurable:true}});
[['EMPTY',0],['LOADING',1],['DONE',2]].forEach(function(c){
 FileReader[c[0]]=c[1];FileReader.prototype[c[0]]=c[1];});
defineHandlers(FileReader.prototype,['loadstart','progress','load','abort','error','loadend']);
function readerOf(o){
 var s=READING.get(o);
 if(!s)throw new TypeError('Illegal invocation');
 return s;}
[['readyState','state'],['result','result'],['error','error']].forEach(function(k){
 Object.defineProperty(FileReader.prototype,k[0],{configurable:true,enumerable:true,
  get:function(){return readerOf(this)[k[1]];}});});
function readerFire(o,type,loaded,total){
 o.dispatchEvent(uaEvent(new REAL.ProgressEvent(type,{lengthComputable:total!==undefined,
  loaded:loaded||0,total:total||0})));}
function readerRead(o,name,blob,make){
 var s=readerOf(o),turn,n;
 if(!(blob instanceof Blob))throw new TypeError("Failed to execute '"+name+
  "' on 'FileReader': parameter 1 is not of type 'Blob'.");
 if(s.state===1)throw new DOMException("Failed to execute '"+name+
  "' on 'FileReader': The object is already busy reading Blobs.",'InvalidStateError');
 s.state=1;s.result=null;s.error=null;turn=++s.turn;n=blob._u.length;
 setTimeout(function(){
  if(s.turn!==turn)return;
  readerFire(o,'loadstart',0,n);
  if(s.turn!==turn)return;
  if(n)readerFire(o,'progress',n,n);
  if(s.turn!==turn)return;
  s.state=2;
  try{s.result=make(blob);}
  catch(e){s.error=new DOMException('The requested file could not be read.','NotReadableError');}
  readerFire(o,s.error?'error':'load',n,n);
  if(s.state!==1)readerFire(o,'loadend',n,n);},0);}
function readerData(b){return 'data:'+(b.type||'application/octet-stream')+';base64,'+base64Of(b._u);}
function readerBuffer(b){var u=b._u;return u.buffer.slice(u.byteOffset,u.byteOffset+u.length);}
FileReader.prototype.readAsText=function(blob){var label=arguments[1];
 readerRead(this,'readAsText',blob,function(b){return textOf(b._u,label);});};
FileReader.prototype.readAsDataURL=function(blob){readerRead(this,'readAsDataURL',blob,readerData);};
FileReader.prototype.readAsArrayBuffer=function(blob){readerRead(this,'readAsArrayBuffer',blob,readerBuffer);};
FileReader.prototype.readAsBinaryString=function(blob){
 readerRead(this,'readAsBinaryString',blob,function(b){return latinOf(b._u);});};
FileReader.prototype.abort=function(){
 var s=readerOf(this),busy=s.state===1;
 s.result=null;
 if(!busy)return;
 s.turn++;s.state=2;
 s.error=new DOMException('An ongoing operation was aborted.','AbortError');
 readerFire(this,'abort');
 if(s.state!==1)readerFire(this,'loadend');};
W.FileReader=FileReader;
W.FileReaderSync=function(){};
W.FileReaderSync.prototype={constructor:W.FileReaderSync,
 readAsText:function(b,label){return textOf(b._u,label);},
 readAsArrayBuffer:readerBuffer,
 readAsBinaryString:function(b){return latinOf(b._u);},
 readAsDataURL:readerData};
/* blob:, the origin and a UUID, as a browser makes it: the page's whole
   address with a counter was a URL whose origin read as null */
URL.createObjectURL=function(o){
 var c=W.crypto,id=c&&typeof c.randomUUID==='function'?c.randomUUID():
  String(++blobSeq);
 var u='blob:'+W.origin+'/'+id;
 blobTable()[u]=o;blobMine[u]=true;return u;};
/* A page taken back is still there for a frame given it before: a browser
   looks a frame's address up as it is set, where the fetch here is made a
   little later (VitaSurf). "f.src=u;URL.revokeObjectURL(u)" had loaded
   nothing. A picture's is gone at once, as in Chrome. Kept five seconds, up
   to 16 MB in all, and seen by the fetcher alone. */
var blobGone={},blobGoneSize=0,blobMine={};
/* whether an address was made here: what is loaded from it has this page's
   policy (js_blob_policy in qjs.c) */
Object.defineProperty(NV,'__vitaBlobMine',{value:function(u){
 u=String(u).split('#')[0];return blobMine[u]===true||blobGone[u]!==undefined;}});
URL.revokeObjectURL=function(u){
 var t=blobTable(),b,n;
 u=String(u).split('#')[0];b=t[u];delete t[u];delete blobMine[u];
 n=b&&ArrayBuffer.isView(b._u)?b._u.byteLength:0;
 if(!n||blobGoneSize+n>16777216||!/^text\/|xhtml/.test(b.type))return;
 blobGone[u]=b;blobGoneSize+=n;
 setTimeout(function(){delete blobGone[u];blobGoneSize-=n;},5000);};
/* the bytes a blob: address names, for the fetcher (blobfetch.c); a page's
   own table alone, as each page is asked */
Object.defineProperty(NV,'__vitaBlobBytes',{value:function(u){
 u=String(u).split('#')[0];
 var b=blobURLs[u]||blobGone[u];
 /* a Blob of a frame inside is in this table too, its bytes another
    realm's (VitaSurf) */
 return b&&ArrayBuffer.isView(b._u)?[b._u,b.type]:undefined;}});
/* A module imported from an object URL or a data: URL has nothing to
   fetch: qjs.c asks here for its text, or null if there is none. */
NV.__vitaLocalModule=function(u){
 u=String(u);
 if(u.indexOf('blob:')===0){
  var b=blobTable()[u];
  return b===undefined?null:(b._t!==undefined?b._t:String(b));}
 var m=/^data:([^,]*),/i.exec(u);
 if(!m)return null;
 try{
  var body=decodeURIComponent(u.slice(m[0].length));
  if(!/;base64$/i.test(m[1]))return body;
  var s=W.atob(body),a=new Uint8Array(s.length),i;
  for(i=0;i<s.length;i++)a[i]=s.charCodeAt(i);
  return new REAL.TextDecoder().decode(a);
 }catch(e){return null;}};
(function(){var F=REAL.FormData&&REAL.FormData.prototype;
 if(!F||F.append)return;
 F.append=function(k,v){this._p.push([String(k),v]);};
 F.set=function(k,v){this['delete'](k);this.append(k,v);};
 F.get=function(k){for(var i=0;i<this._p.length;i++)if(this._p[i][0]===k)return this._p[i][1];return null;};
 F.getAll=function(k){return this._p.filter(function(e){return e[0]===k;}).map(function(e){return e[1];});};
 F.has=function(k){return this.get(k)!==null;};
 F['delete']=function(k){this._p=this._p.filter(function(e){return e[0]!==k;});};
 F.forEach=function(f,t){this._p.forEach(function(e){f.call(t,e[1],e[0],this);},this);};
 F.keys=function(){return this._p.map(function(e){return e[0];})[Symbol.iterator]();};
 F.values=function(){return this._p.map(function(e){return e[1];})[Symbol.iterator]();};
 F.entries=function(){return this._p.map(function(e){return [e[0],e[1]];})[Symbol.iterator]();};
 F[Symbol.iterator]=F.entries;})();

/* --- the last of the element members ------------------------------------ */
reflectString([['vAlign','valign'],['cellPadding','cellpadding'],['cellSpacing','cellspacing'],
 ['dateTime','datetime'],['valueType','valuetype'],'version','clear','allow','srclang','kind',
 'behavior','direction',['scrollAmount','scrollamount'],
 ['scrollDelay','scrolldelay']]);
reflectBool([['trueSpeed','truespeed']]);
/* The numbers a control or element reflects, by property and tag, as the
 * standard's kinds of reflection have them (VitaSurf):
 *  L a long, U an unsigned long, P one that cannot be 0 and falls back, S
 *  one that throws for 0, N a long that throws for a negative, C one kept
 *  within limits; each with its default, C with its limits after it. */
var NUM_REFLECT={
 maxLength:{INPUT:['N',-1],TEXTAREA:['N',-1]},minLength:{INPUT:['N',-1],TEXTAREA:['N',-1]},
 size:{INPUT:['S',20],SELECT:['U',0]},cols:{TEXTAREA:['P',20]},rows:{TEXTAREA:['P',2]},
 colSpan:{TD:['C',1,1,1000],TH:['C',1,1,1000]},rowSpan:{TD:['C',1,0,65534],TH:['C',1,0,65534]},
 span:{COL:['C',1,1,1000],COLGROUP:['C',1,1,1000]},start:{OL:['L',1]},value:{LI:['L',0]},
 hspace:{IMG:['U',0],OBJECT:['U',0],MARQUEE:['U',0]},vspace:{IMG:['U',0],OBJECT:['U',0],MARQUEE:['U',0]},
 width:{CANVAS:['U',300],VIDEO:['U',0],PRE:['L',0],IMG:['U',0],INPUT:['U',0],SOURCE:['U',0]},
 height:{CANVAS:['U',150],VIDEO:['U',0],IMG:['U',0],INPUT:['U',0],SOURCE:['U',0]},
 scrollAmount:{MARQUEE:['U',6]},scrollDelay:{MARQUEE:['U',85]}};
function numGet(e,a,r){
 var v=OWN_GET.call(e,a),k=r[0];
 if(v===null)return r[1];
 v=parseInt(v,10);
 if(k==='C')return v>=0?Math.min(Math.max(v,r[2]),r[3]):r[1];
 return v<=2147483647&&v>=(k==='L'?-2147483648:k==='P'||k==='S'?1:0)?v:r[1];}
function numSet(e,p,a,r,v){
 var k=r[0];
 if(k==='L'||k==='N')v=Number(v)|0;
 else{v=Number(v)>>>0;if(v>2147483647||(k==='P'&&v===0))v=r[1];}
 if((k==='N'&&v<0)||(k==='S'&&v===0))
  throw new DOMException("Failed to set the '"+p+"' property on '"+(e.tagName==='INPUT'?'HTMLInputElement':'HTMLTextAreaElement')+
   "': The value provided "+(v?'('+v+') is not positive or 0.':'is 0, which is an invalid size.'),'IndexSizeError');
 if(k==='N'){
  var o=numGet(e,p==='maxLength'?'minlength':'maxlength',r);
  if(o>=0&&(p==='maxLength'?v<o:v>o))
   throw new DOMException("Failed to set the '"+p+"' property on '"+(e.tagName==='INPUT'?'HTMLInputElement':'HTMLTextAreaElement')+
    "': The "+p+' provided ('+v+') is '+(p==='maxLength'?'less than the minimum':'greater than the maximum')+' bound ('+o+').','IndexSizeError');}
 OWN_SET.call(e,a,String(v));}
/* an image drawn gives its box's size, a picture not laid out its own, and
   an image button likewise */
function imageSize(e,a,r){
 if(e.tagName==='INPUT'&&inputType(e)!=='image')return 0;
 var b=NV.__vitaBox(e),w=a==='width',v;
 if(b)return Math.max(0,b[w?4:5]-(w?(b[13]||0)+(b[15]||0):(b[14]||0)+(b[16]||0)));
 v=numGet(e,a,['U',-1]);
 if(v>=0||e.tagName==='INPUT')return Math.max(0,v);
 b=NV.__vitaImageState(e);return b?b[w?0:1]:0;}
Object.keys(NUM_REFLECT).forEach(function(p){
 var by=NUM_REFLECT[p],a=attrName(p),d=Object.getOwnPropertyDescriptor(P,p),
  image=p==='width'||p==='height';
 Object.defineProperty(P,p,{configurable:true,
  get:function(){var t=this.tagName,r=by[t];
   if(r===undefined)return d.get.call(this);
   return image&&(t==='IMG'||t==='INPUT')?imageSize(this,a,r):numGet(this,a,r);},
  set:function(v){var r=by[this.tagName];
   if(r===undefined)d.set.call(this,v);else numSet(this,p,a,r,v);}});});
/* a meter's and a progress bar's doubles, each kept within the others */
function numAttr(e,a,dflt){var v=parseFloat(OWN_GET.call(e,a));return isFinite(v)?v:dflt;}
function between(v,lo,hi){return Math.max(lo,Math.min(v,hi));}
function meterNum(e,k){
 var lo=numAttr(e,'min',0),hi,l;
 if(k==='min')return lo;
 hi=Math.max(lo,numAttr(e,'max',1));
 if(k==='max')return hi;
 if(k==='value')return between(numAttr(e,k,0),lo,hi);
 l=between(numAttr(e,'low',lo),lo,hi);
 if(k==='low')return l;
 if(k==='high')return between(numAttr(e,k,hi),l,hi);
 return between(numAttr(e,k,(lo+hi)/2),lo,hi);}
function progressNum(e,k){
 var m=numAttr(e,'max',1);if(!(m>0))m=1;
 return k==='max'?m:between(numAttr(e,'value',0),0,m);}
['value','min','max','low','high','optimum'].forEach(function(k){
 var d=Object.getOwnPropertyDescriptor(P,k);
 Object.defineProperty(P,k,{configurable:true,
  get:function(){var t=this.tagName;
   return t==='METER'?meterNum(this,k):t==='PROGRESS'?progressNum(this,k):d?d.get.call(this):undefined;},
  set:function(v){var t=this.tagName;
   if(t!=='METER'&&t!=='PROGRESS'){if(d)d.set.call(this,v);else shadowProp(this,k,v);return;}
   v=Number(v);
   if(!isFinite(v))throw new TypeError("Failed to set the '"+k+"' property on '"+(t==='METER'?'HTMLMeterElement':'HTMLProgressElement')+"': The provided double value is non-finite.");
   if(t==='PROGRESS'){if(k==='max'&&!(v>0))return;if(k==='value')v=Math.max(0,v);}
   OWN_SET.call(this,k,String(v));}});});
/* Attributes limited to known values (VitaSurf), by property and tag, * for
 * any: the attribute if not the property's name in lower case, the keywords,
 * the value with no attribute, and the value for one not known. A keyword
 * given as a>b reads as b. */
var REFERRER='no-referrer no-referrer-when-downgrade same-origin origin strict-origin '+
 'origin-when-cross-origin strict-origin-when-cross-origin unsafe-url',
 ENCTYPE='application/x-www-form-urlencoded',ENCTYPES=ENCTYPE+' multipart/form-data text/plain',
 KW_REFLECT={
 referrerPolicy:{tags:'A AREA IFRAME IMG LINK SCRIPT',k:REFERRER,none:'',bad:''},
 formEnctype:{tags:'BUTTON INPUT',k:ENCTYPES,none:'',bad:ENCTYPE},
 formMethod:{tags:'BUTTON INPUT',k:'get post dialog',none:'',bad:'get'},
 enctype:{tags:'FORM',k:ENCTYPES,none:ENCTYPE,bad:ENCTYPE},
 encoding:{tags:'FORM',a:'enctype',k:ENCTYPES,none:ENCTYPE,bad:ENCTYPE},
 method:{tags:'FORM',k:'get post dialog',none:'get',bad:'get'},
 popoverTargetAction:{tags:'BUTTON INPUT',k:'toggle show hide',none:'toggle',bad:'toggle'},
 command:{tags:'BUTTON',k:'toggle-popover show-popover hide-popover close request-close show-modal',none:'',bad:'',own:1},
 closedBy:{tags:'DIALOG',k:'any closerequest none',none:'none',bad:'none'},
 dir:{tags:'*',k:'ltr rtl auto',none:'',bad:''},
 autocapitalize:{tags:'*',k:'none off>none on>sentences sentences words characters >',none:'',bad:'sentences'},
 enterKeyHint:{tags:'*',k:'enter done go next previous search send',none:'',bad:''},
 inputMode:{tags:'*',k:'none text tel url email numeric decimal search',none:'',bad:''},
 popover:{tags:'*',k:'auto manual hint >auto',none:null,bad:'manual',nul:1},
 writingSuggestions:{tags:'*',k:'true false',none:'true',bad:'true'},
 as:{tags:'LINK',k:'fetch font image script style track',none:'',bad:''},
 scope:{tags:'TD TH',k:'row col rowgroup colgroup',none:'',bad:''},
 kind:{tags:'TRACK',k:'subtitles captions descriptions chapters metadata',none:'subtitles',bad:'metadata'},
 shadowRootMode:{tags:'TEMPLATE',k:'open closed',none:'',bad:''}};
Object.keys(KW_REFLECT).forEach(function(p){
 var r=KW_REFLECT[p],a=r.a||attrName(p),d=Object.getOwnPropertyDescriptor(P,p),
  tags=r.tags==='*'?null:' '+r.tags+' ',words=null;
 Object.defineProperty(P,p,{configurable:true,
  get:function(){
   var v;
   if(tags!==null&&tags.indexOf(' '+this.tagName+' ')<0)return d?d.get.call(this):undefined;
   v=OWN_GET.call(this,a);
   if(v===null)return r.none;
   if(words===null){words=Object.create(null);
    r.k.split(' ').forEach(function(w){var i=w.indexOf('>');
     if(i<0)words[w]=w;else words[w.slice(0,i)]=w.slice(i+1);});}
   if(r.own&&v.slice(0,2)==='--')return v;
   v=words[asciiLower(v)];
   return v===undefined?r.bad:v;},
  set:function(v){
   if(tags!==null&&tags.indexOf(' '+this.tagName+' ')<0){
    if(d)d.set.call(this,v);else shadowProp(this,p,v);return;}
   if(r.nul&&v===null)OWN_DROP.call(this,a);else OWN_SET.call(this,a,String(v));}});});
/* autocomplete as the standard's autofill processing gives it back: the
   tokens, spaced once, or nothing for a list that says nothing known */
var AF_NAME=(' name honorific-prefix given-name additional-name family-name '+
 'honorific-suffix nickname username new-password current-password one-time-code '+
 'organization-title organization street-address address-line1 address-line2 address-line3 '+
 'address-level4 address-level3 address-level2 address-level1 country country-name '+
 'postal-code cc-name cc-given-name cc-additional-name cc-family-name cc-number cc-exp '+
 'cc-exp-month cc-exp-year cc-csc cc-type transaction-currency transaction-amount '+
 'language bday bday-day bday-month bday-year sex url photo '),
 AF_CONTACT=' tel tel-country-code tel-national tel-area-code tel-local tel-local-prefix '+
 'tel-local-suffix tel-extension email impp ';
function autofillOf(v){
 var t=splitWS(asciiLower(v)).filter(function(x){return x!=='';}),i=0,n=t.length,w;
 if(n===1&&(t[0]==='on'||t[0]==='off'))return t[0];
 function has(list){return i<n&&list.indexOf(' '+t[i]+' ')>=0;}
 if(i<n&&t[i].slice(0,8)==='section-')i++;
 if(has(' shipping billing '))i++;
 w=i;
 if(has(' home work mobile fax pager '))i++;
 if(has(AF_CONTACT)||(w===i&&has(AF_NAME)))i++;
 else if(!(w===i&&i<n&&t[i]==='webauthn'))return '';
 if(i<n&&t[i]==='webauthn')i++;
 return i===n?t.join(' '):'';}
Object.defineProperty(P,'autocomplete',{configurable:true,
 get:function(){
  var v=OWN_GET.call(this,'autocomplete');
  if(this.tagName==='FORM')return v!==null&&asciiLower(v)==='off'?'off':'on';
  return v===null?'':autofillOf(v);},
 set:function(v){OWN_SET.call(this,'autocomplete',String(v));}});
/* what is a string on one element and a number on another, and the
   attributes where null is no value */
[['size','size','FONT HR'],['cols','cols','FRAMESET'],['rows','rows','FRAMESET'],
 ['border','border','TABLE IMG OBJECT','IMG OBJECT'],['ch','char','COL COLGROUP TBODY THEAD TFOOT TR TD TH'],
 ['chOff','charoff','COL COLGROUP TBODY THEAD TFOOT TR TD TH'],
 ['text','text','BODY','BODY'],['link','link','BODY','BODY'],['vLink','vlink','BODY','BODY'],
 ['aLink','alink','BODY','BODY'],['background','background','BODY'],
 ['bgColor','bgcolor','BODY TABLE TR TD TH','BODY TABLE TR TD TH'],['color','color','FONT','FONT'],
 ['marginHeight','marginheight','FRAME IFRAME','FRAME IFRAME'],
 ['marginWidth','marginwidth','FRAME IFRAME','FRAME IFRAME'],
 ['cellPadding','cellpadding','TABLE','TABLE'],['cellSpacing','cellspacing','TABLE','TABLE']]
.forEach(function(e){
 var p=e[0],a=e[1],tags=' '+e[2]+' ',nul=' '+(e[3]||'')+' ',d=Object.getOwnPropertyDescriptor(P,p);
 Object.defineProperty(P,p,{configurable:true,
  get:function(){
   if(tags.indexOf(' '+this.tagName+' ')<0)return d?d.get.call(this):undefined;
   var v=OWN_GET.call(this,a);return v===null?'':v;},
  set:function(v){
   var t=' '+this.tagName+' ';
   if(tags.indexOf(t)<0){if(d)d.set.call(this,v);else shadowProp(this,p,v);return;}
   OWN_SET.call(this,a,v===null&&nul.indexOf(t)>=0?'':String(v));}});});
[['noResize','noresize'],['declare','declare']].forEach(function(e){
 Object.defineProperty(P,e[0],{configurable:true,
  get:function(){return OWN_HAS.call(this,e[1]);},
  set:function(v){if(v)OWN_SET.call(this,e[1],'');else OWN_DROP.call(this,e[1]);}});});
function attrIs(e,a,v){var w=OWN_GET.call(e,a);return w!==null&&asciiLower(w)===v;}
Object.defineProperty(P,'autocorrect',{configurable:true,
 get:function(){return !attrIs(this,'autocorrect','off');},
 set:function(v){OWN_SET.call(this,'autocorrect',v?'on':'off');}});
Object.defineProperty(P,'spellcheck',{configurable:true,
 get:function(){return !attrIs(this,'spellcheck','false');},
 set:function(v){OWN_SET.call(this,'spellcheck',v?'true':'false');}});
Object.defineProperty(P,'translate',{configurable:true,
 get:function(){return !attrIs(this,'translate','no');},
 set:function(v){OWN_SET.call(this,'translate',v?'yes':'no');}});
/* an image and a link can be dragged unless they say not */
Object.defineProperty(P,'draggable',{configurable:true,
 get:function(){
  if(attrIs(this,'draggable','true'))return true;
  if(attrIs(this,'draggable','false'))return false;
  return this.tagName==='IMG'||(this.tagName==='A'&&OWN_HAS.call(this,'href'));},
 set:function(v){OWN_SET.call(this,'draggable',v?'true':'false');}});
Object.defineProperty(P,'hidden',{configurable:true,
 get:function(){return attrIs(this,'hidden','until-found')?'until-found':OWN_HAS.call(this,'hidden');},
 set:function(v){
  if(typeof v==='string'&&asciiLower(v)==='until-found')OWN_SET.call(this,'hidden','until-found');
  else if(v)OWN_SET.call(this,'hidden','');else OWN_DROP.call(this,'hidden');}});
/* a nonce set by a script stays off the attribute */
var NONCE=new WeakMap();
Object.defineProperty(P,'nonce',{configurable:true,
 get:function(){
  var v=OWN_GET.call(this,'nonce'),n=NONCE.get(this);
  if(n!==undefined&&n.a===v)return n.v;
  /* one under a policy is taken off the attribute as it goes in */
  return v===null?'':v===''&&NV.__vitaGetNonce?NV.__vitaGetNonce(this):v;},
 set:function(v){NONCE.set(this,{v:String(v),a:OWN_GET.call(this,'nonce')});
  if(NV.__vitaSetNonce)NV.__vitaSetNonce(this,String(v));}});
/* the sizes of a link are a list of tokens */
(function(){
 var d=Object.getOwnPropertyDescriptor(P,'sizes');
 Object.defineProperty(P,'sizes',{configurable:true,
  get:function(){return this.tagName==='LINK'?tokenList(this,'sizes'):d.get.call(this);},
  set:function(v){if(this.tagName==='LINK')OWN_SET.call(this,'sizes',String(v));else d.set.call(this,v);}});})();
Object.defineProperty(P,'position',{configurable:true,get:function(){
 if(this.tagName!=='PROGRESS')return undefined;
 return OWN_HAS.call(this,'value')?this.value/this.max:-1;}});
Object.defineProperty(P,'control',{configurable:true,get:function(){
 if(this.tagName!=='LABEL')return null;
 var f=OWN_GET.call(this,'for'),l,i,e;
 if(f!==null){
  e=treeTop(this);
  e=f===''||typeof e.getElementById!=='function'?null:e.getElementById(f);
  return e&&labelable(e)?e:null;}
 l=this.querySelectorAll('button,input,meter,output,progress,select,textarea');
 for(i=0;i<l.length;i++)if(labelable(l[i]))return l[i];
 return null;}});
Object.defineProperty(P,'areas',{configurable:true,get:function(){
 return this.tagName==='MAP'?this.getElementsByTagName('area'):undefined;}});
Object.defineProperty(P,'track',{configurable:true,get:function(){
 if(this.tagName!=='TRACK')return undefined;
 if(!NV.__vitaTrackOf)NV.__vitaRunUnit('captions','a track');
 return NV.__vitaTrackOf(this);}});
P.stop=function(){};
/* DocumentFragment.getElementById, and a document of its own, which
 * has to walk its tree rather than ask the page's index. An element
 * has no getElementById at all: code tells a document from an element
 * by asking whether it has one. */
P.getElementById=function(id){
 if(this.nodeType===9||this.nodeType===11)return docById(this,id);
 return null;};

/* attributes that are always the same here, as the accessors with no setter
   WebIDL has them be */
function constants(o,vals){
 Object.keys(vals).forEach(function(k){
  Object.defineProperty(o,k,{configurable:true,enumerable:true,
   get:function(){return vals[k];}});});}
/* --- the interfaces a feature-patching loop reads ----------------------- */
W.XMLSerializer=function(){};
REAL.XMLSerializer.prototype.serializeToString=function(n){
 return n&&n.outerHTML!==undefined?(n.outerHTML||n.innerHTML||''):String(n);};
/* nobody has let one be shown: it says so with an error event */
W.Notification=function Notification(title,opts){
 if(!new.target)throw new TypeError("Failed to construct 'Notification': Please use the 'new' operator, this DOM object constructor cannot be called as a function.");
 needArgs(arguments.length,1,'Notification');
 var self=this;opts=opts||{};this.title=String(title);
 this.body=String(opts.body||'');this.icon=String(opts.icon||'');this.tag=String(opts.tag||'');this.data=opts.data===undefined?null:opts.data;
 setTimeout(function(){etFire(self,uaEvent(new Event('error')));},0);};
REAL.Notification.prototype=Object.create(EventTarget.prototype,
 {constructor:{value:REAL.Notification,writable:true,configurable:true}});
REAL.Notification.prototype.close=function(){};
handlersOn(REAL.Notification.prototype,'click show error close');
eventSlots(REAL.Notification.prototype,['title','body','icon','tag','data'],true);
constants(REAL.Notification,{permission:'denied',maxActions:0});
REAL.Notification.requestPermission=function(cb){
 if(typeof cb==='function')cb('denied');
 return Promise.resolve('denied');};
W.External=function(){};
W.VisualViewport=function(){};
W.MediaQueryList=MediaQueryList;
W.MediaQueryListEvent=eventClass('MediaQueryListEvent',{media:'',matches:false});
W.StyleSheetList=function(){};
Object.defineProperty(REAL.StyleSheetList.prototype,'length',{configurable:true,
 get:NV.__vitaListLength});
W.DOMStringList=function(){};
/* how many each of these has is its interface's to say, as every list's is;
   the array one is made of still has its own */
function listCount(p,has){Object.defineProperty(p,'length',{configurable:true,enumerable:true,
 get:function(){
  if(this===p||!has(this))throw new TypeError('Illegal invocation');
  return NV.__vitaOwnLength(this);}});}
REAL.DOMStringList.prototype.contains=function(s){return AP.indexOf.call(this,String(s))>=0;};
W.CSSRuleList=function(){};
W.TouchList=function(){};
['StyleSheetList','DOMStringList','CSSRuleList','TouchList'].forEach(function(n){
 var p=W[n].prototype;
 if(n==='DOMStringList'||n==='CSSRuleList')listCount(p,function(o){return o instanceof REAL[n];});
 p.item=function(i){i=i>>>0;return i<this.length?this[i]:null;};
 p[Symbol.iterator]=AP.values;
 Object.defineProperty(p,Symbol.toStringTag,{configurable:true,value:n});});
constants(REAL.CSSStyleRule.prototype,{styleMap:null});
['MimeType','MimeTypeArray','Plugin','PluginArray','AudioTrack','AudioTrackList','VideoTrack','VideoTrackList',
 'ElementInternals','CustomElementRegistry', 'IntersectionObserverEntry','ResizeObserverEntry','ResizeObserverSize','CaretPosition',
 'CSSGroupingRule','CSSImportRule','CSSPageRule','CSSNamespaceRule','StylePropertyMap',
 'StylePropertyMapReadOnly','XPathExpression',
 'XPathNSResolver','DataTransferItem','DataTransferItemList','NavigationHistoryEntry']
 .forEach(function(n){if(W[n]===undefined)W[n]=function(){};});
[['CommandEvent',{command:'',source:null}],['PageRevealEvent',{viewTransition:null}],
 ['PageSwapEvent',{viewTransition:null,activation:null}],['TextEvent',{data:''}]].forEach(function(n){
 if(W[n[0]]===undefined)eventClass(n[0],n[1]);});
if(REAL.TrackEvent===undefined)eventClass('TrackEvent',{track:null});
REAL.CompositionEvent.prototype.initCompositionEvent=function(t,b,c,v,d){
 if(!evInit(this,arguments.length,'initCompositionEvent','CompositionEvent',t,b,c))return;
 this.view=v;this.data=d||'';};
if(REAL.AbortSignal&&!REAL.AbortSignal.abort)REAL.AbortSignal.abort=function(reason){
 var c=new AbortController();c.abort(reason);return c.signal;};
/* as many whole characters as fit, and how many UTF-16 units they were */
REAL.TextEncoder.prototype.encodeInto=function(s,dest){
 s=String(s);
 var a=this.encode(s),i,read=0,w=0,c;
 if(a.length<=dest.length){dest.set(a);return {read:s.length,written:a.length};}
 for(i=0;i<s.length;i++){
  c=s.charCodeAt(i);
  var u=c<0x80?1:c<0x800?2:(c>=0xd800&&c<0xdc00&&i+1<s.length&&
   (s.charCodeAt(i+1)&0xfc00)===0xdc00)?4:3;
  if(w+u>dest.length)break;
  w+=u;read+=u===4?2:1;if(u===4)i++;}
 dest.set(a.subarray(0,w));
 return {read:read,written:w};};

Object.defineProperty(REAL.XMLHttpRequest.prototype,'responseXML',{configurable:true,
 get:function(){
  var t=this.responseType;
  if(t!==''&&t!=='document')throw new DOMException("Failed to read the 'responseXML' property from 'XMLHttpRequest': The value is only accessible if the object's 'responseType' is '' or 'document' (was '"+t+"').",'InvalidStateError');
  if(this.readyState!==4)return null;
  if(this._rv===undefined)this._rv=xhrDocument(this);
  return this._rv;}});
Object.defineProperty(RADIO_LIST,'name',{value:'RadioNodeList',configurable:true});
Object.setPrototypeOf(RADIO_LIST.prototype,NodeList.prototype);
Object.defineProperty(RADIO_LIST.prototype,Symbol.toStringTag,
 {configurable:true,value:'RadioNodeList'});
W.RadioNodeList=RADIO_LIST;
Object.defineProperty(REAL.RadioNodeList.prototype,'value',{configurable:true,
 get:function(){
  var e=radioOf(this,function(r){return r.checked;});
  if(!e)return '';
  return OWN_HAS.call(e,'value')?OWN_GET.call(e,'value'):'on';},
 set:function(v){
  v=String(v);
  var e=radioOf(this,function(r){
   return OWN_HAS.call(r,'value')?OWN_GET.call(r,'value')===v:v==='on';});
  if(e)e.checked=true;}});
if(!W.CSS)W.CSS={};
Object.defineProperty(W,'CSS',{enumerable:false});
Object.defineProperty(W.CSS,Symbol.toStringTag,{configurable:true,value:'CSS'});
W.CSS.escape=W.CSS.escape||function(s){return String(s).replace(/([^\w-])/g,'\\$1');};
/* CSS.supports(property, value) and CSS.supports(condition), answered
   by the same parser that judges @supports in a style sheet (VitaSurf).
   A condition that does not parse is tried again in brackets, as the
   spec says, so "display: grid" works as well as "(display: grid)". */
W.CSS.supports=function(a,b){
 if(arguments.length===0)throw new TypeError("CSS.supports: at least 1 argument required");
 if(typeof NV.__vitaCSSSupports!=='function')return false;
 if(arguments.length>=2){
  var p=String(a),v=String(b);
  /* a custom property takes any value, but '' is not one */
  if(/^--/.test(p))return v!==''&&closeValue(v)!==null;
  return NV.__vitaCSSSupports('('+p+':'+v+')');}
 var c=String(a);
 return NV.__vitaCSSSupports(c)||NV.__vitaCSSSupports('('+c+')');};
if(D)W.CSS.registerProperty=function registerProperty(definition){
 if(!arguments.length)throw new TypeError("Failed to execute 'registerProperty' on 'CSS': 1 argument required, but only 0 present.");
 cssProps().register(definition);};
NV.__vitaMembers(W.CSS,{supports:1});
/* sendBeacon: a POST nobody waits for, of 64 KB at the most */
var beaconFetch=W.fetch;
function beacon(url,data){
 var u,n=0;
 try{u=new URL(url,D.baseURI);}catch(e){u=null;}
 if(!u||!/^https?:$/.test(u.protocol))throw new TypeError(
  "Failed to execute 'sendBeacon' on 'Navigator': "+(u?'Beacons are only supported over HTTP(S).':
  'The URL argument is ill-formed or unsupported.'));
 if(data===undefined||data===null)data=null;
 else if(typeof data!=='object')data=String(data);
 if(data!==null)n=typeof data==='string'?data.length:data.size||data.byteLength||0;
 if(n>65536)return false;
 beaconFetch.call(W,u.href,{method:'POST',body:data,mode:'no-cors',credentials:'include',
  keepalive:true}).then(null,function(){});
 return true;}

/* --- the last of the specification surface ------------------------------
 * Interfaces a page never constructs but does read members off, once it
 * has one from a callback or a collection. They carry the members the
 * specification lists and the values this port can honestly give.
 */
(function(t){defineHandlers(P,t);defineHandlers(D,t);defineHandlers(W,t);})(
 ['webkitAnimationStart','webkitAnimationEnd','webkitAnimationIteration','webkitTransitionEnd']);
reflectLong([['headingReset','headingreset',0]]);
function iface(name,proto){
 var C=W[name];
 if(typeof C!=='function')C=W[name]=function(){};
 Object.keys(proto).forEach(function(k){
  if(k in C.prototype)return;
  var one={};one[k]=proto[k];
  if(typeof proto[k]==='function')C.prototype[k]=proto[k];
  else constants(C.prototype,one);});
 return C;}
function trackList(){return {onaddtrack:null,onchange:null,onremovetrack:null,
 getTrackById:function(){return null;},item:function(i){return this[i]||null;}};}
iface('AudioTrack',{id:'',kind:'',label:'',language:'',enabled:false});
iface('VideoTrack',{id:'',kind:'',label:'',language:'',selected:false});
iface('AudioTrackList',trackList());
iface('VideoTrackList',(function(){var t=trackList();t.selectedIndex=-1;return t;})());
iface('MimeType',{type:'',description:'',suffixes:'',enabledPlugin:null});
iface('MimeTypeArray',{length:0,item:function(i){return this[i]||null;},
 namedItem:function(){return null;}});
iface('Plugin',{name:'',description:'',filename:'',length:0,
 item:function(i){return this[i]||null;},namedItem:function(){return null;}});
iface('PluginArray',{length:0,item:function(i){return this[i]||null;},
 namedItem:function(){return null;},refresh:function(){}});
['MimeTypeArray','PluginArray'].forEach(function(n){
 Object.defineProperty(W[n].prototype,Symbol.iterator,{configurable:true,writable:true,value:AP.values});});
navigator.mimeTypes=Object.create(REAL.MimeTypeArray.prototype);
navigator.plugins=Object.create(REAL.PluginArray.prototype);
iface('ElementInternals',{form:null,labels:[],shadowRoot:null,states:null,
 validity:null,validationMessage:'',willValidate:false,
 checkValidity:function(){return true;},reportValidity:function(){return true;},
 setFormValue:function(){},setValidity:function(){}});
iface('DataTransferItem',{kind:'',type:'',getAsFile:function(){return null;},
 getAsString:function(cb){if(typeof cb==='function')setTimeout(function(){cb('');},0);}});
iface('DataTransferItemList',{length:0,add:function(){return null;},
 remove:function(){},clear:function(){}});
iface('StylePropertyMapReadOnly',{get:function get(k){
  var t=recordGet(STYLE_MAPS,this).getPropertyValue(styleMapName(k,'get'));
  return t===''?undefined:styleMapValue(t);},
 getAll:function getAll(k){var v=this.get(k);return v===undefined?[]:[v];},
 has:function has(k){return recordGet(STYLE_MAPS,this).getPropertyValue(styleMapName(k,'has'))!=='';},
 forEach:function forEach(f,t){styleMapList(this).forEach(function(e){f.call(t,e[1],e[0],this);},this);},
 entries:function entries(){return styleMapPairs(this,0);},
 keys:function keys(){return styleMapPairs(this,1);},
 values:function values(){return styleMapPairs(this,2);}});
Object.defineProperty(REAL.StylePropertyMapReadOnly.prototype,'size',{configurable:true,enumerable:true,
 get:function(){return csNames(recordGet(STYLE_MAPS,this)).length;}});
Object.defineProperty(REAL.StylePropertyMapReadOnly.prototype,Symbol.iterator,{configurable:true,writable:true,
 value:REAL.StylePropertyMapReadOnly.prototype.entries});
function styleMapName(k,how){
 k=String(k);
 if(k.slice(0,2)!=='--'&&!(k.toLowerCase() in CSSStyleDeclaration.prototype))
  throw new TypeError("Failed to execute '"+how+"' on 'StylePropertyMapReadOnly': Invalid propertyName: "+k);
 return k;}
function styleMapList(m){
 var cs=recordGet(STYLE_MAPS,m);
 return csNames(cs).map(function(k){return [k,[styleMapValue(cs.getPropertyValue(k))]];});}
function styleMapPairs(m,kind){
 var l=null;recordGet(STYLE_MAPS,m);
 return pairIterator('StylePropertyMapReadOnly',function(){return l||(l=styleMapList(m));},kind);}
iface('StylePropertyMap',{set:function(){},append:function(){},clear:function(){},
 'delete':function(){}});
iface('XPathExpression',{evaluate:function(ctx,type){return new XPathResult([],type);}});
iface('XPathNSResolver',{lookupNamespaceURI:function(){return null;}});
iface('TextEvent',{initTextEvent:function(t,b,c,v,d){this.type=t;this.bubbles=!!b;
 this.cancelable=!!c;this.view=v;this.data=d||'';}});
iface('NavigationHistoryEntry',{url:null,key:'',id:'',index:-1,sameDocument:true,
 ondispose:null,getState:function(){return undefined;}});
/* customElements is the one instance of its interface, so name it. */
W.CustomElementRegistry=function(){};
if(W.customElements&&!W.customElements.initialize)W.customElements.initialize=function(){};
if(W.customElements)Object.setPrototypeOf(W.customElements,REAL.CustomElementRegistry.prototype);
/* The navigation object gains the rest of its surface. */
(function(){var n=W.navigation;if(!n)return;
 n.activation=null;n.transition=null;
 n.oncurrententrychange=n.onnavigate=n.onnavigateerror=n.onnavigatesuccess=null;
 n.reload=function(){location.reload();return {committed:Promise.resolve(),finished:Promise.resolve()};};
 n.traverseTo=function(){return {committed:Promise.resolve(),finished:Promise.resolve()};};
 n.updateCurrentEntry=function(){};})();
(function(){var d=Object.getOwnPropertyDescriptor(W,'visualViewport');
 if(!d||!d.get)return;
 Object.defineProperty(W,'visualViewport',{configurable:true,get:function(){
  var v=d.get.call(this);v.onresize=v.onscroll=v.onscrollend=null;return v;}});})();
/* Blob.prototype.textStream is a real ReadableStream; see streams-use.js. */
/* The rest of the console. Only log, warn, error, info and debug came
 * from the bindings, and a page that calls one of the others got
 * "not a function" -- claude.ai opens its entry chunk with
 * console.assert("__process_polyfill__"), so the whole application threw
 * on its first statement and mounted nothing. None of these needs to do
 * anything clever; they need to exist and to print what they are given. */
(function(){
 var C=W.console;
 if(!C)return;
 /* log, info, debug, warn, error, assert, trace, group, dir and table
    are native (qjs.c): a browser with its developer tools closed never
    looks at what is logged, and a page that logs an object with a
    toString, a getter or a proxy of its own and sees it called takes
    the tools to be open. These kept a description in JavaScript that
    called String(), Object.keys, v.message and v.stack for every
    argument. What is left here touches nothing of the page's but the
    label, which the console standard converts as a browser does. */
 var log=C.log,now=Date.now;
 function def(n,f){if(typeof C[n]!=='function')C[n]=f;}
 /* a namespace object, under a prototype of its own */
 Object.setPrototypeOf(C,{});
 Object.defineProperty(C,Symbol.toStringTag,{configurable:true,value:'console'});
 def('groupEnd',function(){});
 var timers=Object.create(null),counts=Object.create(null);
 function key(label){return label===undefined?'default':`${label}`;}
 def('time',function(label){timers[key(label)]=now();});
 def('timeLog',function(label){
  var k=key(label);
  if(!(k in timers))return;
  log(k+': '+(now()-timers[k])+'ms');});
 def('timeEnd',function(label){
  var k=key(label);
  if(!(k in timers))return;
  log(k+': '+(now()-timers[k])+'ms');
  delete timers[k];});
 def('count',function(label){
  var k=key(label);
  counts[k]=(counts[k]||0)+1;
  log(k+': '+counts[k]);});
 def('countReset',function(label){delete counts[key(label)];});
 def('clear',function(){});
 def('timeStamp',function(){});
 def('profile',function(){});
 def('profileEnd',function(){});
 NV.__vitaMembers(C,{time:0,timeLog:0,timeEnd:0,count:0,countReset:0});
})();
/* --- font loading, fullscreen, storage (VitaSurf) ------------------------
 * The first batch of what the spec surface list says is missing. None of
 * these can do what a browser does here -- there is no font loader to
 * wait for and no database to write to -- but
 * each has to exist and settle, because a page that awaits
 * document.fonts.ready or opens a database and waits for a callback
 * stops where it stands if the object is not there at all.
 */
/* the browser's own fetch, for units */
NV.__vitaPageFetch=W.fetch;

(function(){
 /* Fullscreen: the element is put in the top layer, which :fullscreen's
    default style fills the view with, and the browser gives the page the
    whole screen. A page in a frame may not, for now. Circle leaves it
    (NV.__vitaLeaveFullscreen, from vita_input.c). */
 var stack=[];
 function top(){
  var el;
  while((el=stack[stack.length-1])&&!el.isConnected){stack.pop();NV.__vitaTopLayer(el,4,false);
   if(!stack.length)NV.__vitaFullscreen(false);}
  return el||null;}
 function tell(el,type,prefixed){
  W.requestAnimationFrame(function(){
   (el.isConnected?el:D).dispatchEvent(uaEvent(new Event((prefixed?'webkit':'')+type,
    {bubbles:true,composed:true})));});}
 function refuse(el,why,prefixed){
  tell(el,'fullscreenerror',prefixed);
  return Promise.reject(new TypeError(why));}
 /* own: the video the browser's menu put full screen, and what to put back */
 var own=null;
 function restore(el){
  if(!own||own.el!==el)return;
  if(!own.controls)OWN_DROP.call(el,'controls');
  if(own.style===null)OWN_DROP.call(el,'style');
  else OWN_SET.call(el,'style',own.style);
  own=null;}
 function enter(el,prefixed,asked){
  if(!el.isConnected)return refuse(el,'Element is not connected',prefixed);
  if(!NV.__vitaFullscreen()||el.tagName==='DIALOG'||el.matches(':popover-open'))
   return refuse(el,'fullscreen error',prefixed);
  if(!asked&&!NV.__vitaUserActive('transient')&&!NV.__vitaUserActive(true))
   return refuse(el,'Permissions check failed',prefixed);
  if(top()!==el){
   var i=stack.indexOf(el);
   if(i>=0)stack.splice(i,1);
   stack.push(el);
   NV.__vitaTopLayer(el,4,true);
   if(stack.length===1)NV.__vitaFullscreen(true);
   tell(el,'fullscreenchange',prefixed);}
  return new Promise(function(done){W.requestAnimationFrame(function(){done();});});}
 function leave(prefixed){
  var el=top();
  if(!el)return Promise.reject(new TypeError('Document not active'));
  stack.pop();
  NV.__vitaTopLayer(el,4,false);
  restore(el);
  if(!stack.length)NV.__vitaFullscreen(false);
  tell(el,'fullscreenchange',prefixed);
  return new Promise(function(done){W.requestAnimationFrame(function(){done();});});}
 NV.__vitaLeaveFullscreen=function(){
  while(stack.length>1){var el=stack.shift();NV.__vitaTopLayer(el,4,false);restore(el);}
  leave(false).catch(function(){});};
 function enabled(){return NV.__vitaFullscreen()===true;}
 /* The Start menu's "Video full screen" (VitaSurf): the video itself, not
    the page's player around it, so it fits the screen both ways whatever
    the page's styles say. The one playing, else the one most in view.
    With go false, whether there is one. */
 NV.__vitaVideoFullscreen=function(go){
  var all=D.querySelectorAll('video'),best=null,most=0,i,v,r,w,h,n;
  for(i=0;i<all.length;i++){v=all[i];
   if(!v.currentSrc)continue;
   r=v.getBoundingClientRect();
   w=Math.min(r.right,W.innerWidth)-Math.max(r.left,0);
   h=Math.min(r.bottom,W.innerHeight)-Math.max(r.top,0);
   n=(w>0&&h>0?w*h:0)+(v.paused?0:1e9);
   if(n>most){most=n;best=v;}}
  if(!best||top()===best||!NV.__vitaFullscreen())return false;
  if(go){
   own={el:best,controls:OWN_HAS.call(best,'controls'),style:OWN_GET.call(best,'style')};
   OWN_SET.call(best,'controls','');
   best.style.setProperty('pointer-events','auto','important');
   enter(best,false,true).catch(function(){});}
  return true;};
 P.requestFullscreen=function(){return enter(this,false);};
 D.exitFullscreen=function(){return leave(false);};
 /* each takes an assignment and does nothing with it, as in a browser, for
    the pages that make them where they are not */
 function kept(v){}
 Object.defineProperty(D,'fullscreenEnabled',{configurable:true,get:enabled,set:kept});
 Object.defineProperty(D,'fullscreenElement',{configurable:true,get:top,set:kept});
 Object.defineProperty(D,'fullscreen',{configurable:true,
  get:function(){return !!top();},set:kept});
 D.onfullscreenchange=null;D.onfullscreenerror=null;
 if(!('onfullscreenchange' in P))P.onfullscreenchange=null;
 if(!('onfullscreenerror' in P))P.onfullscreenerror=null;
 /* WebKit's spellings, which pages written for Safari still use: the
    request answers nothing, as WebKit's did */
 P.webkitRequestFullscreen=function(){enter(this,true).catch(function(){});};
 P.webkitRequestFullScreen=function(){enter(this,true).catch(function(){});};
 [['webkitFullscreenElement',top],['webkitCurrentFullScreenElement',top],
  ['webkitIsFullScreen',function(){return !!top();}],['webkitFullscreenEnabled',enabled]].forEach(function(k){
  Object.defineProperty(D,k[0],{configurable:true,get:k[1]});});
 ['webkitExitFullscreen','webkitCancelFullScreen'].forEach(function(k){
  D[k]=function(){leave(true).catch(function(){});};});
 D.onwebkitfullscreenchange=null;D.onwebkitfullscreenerror=null;
 if(!('onwebkitfullscreenchange' in P))P.onwebkitfullscreenchange=null;
 if(!('onwebkitfullscreenerror' in P))P.onwebkitfullscreenerror=null;
 if(REAL.ShadowRoot&&REAL.ShadowRoot.prototype&&
    !('fullscreenElement' in REAL.ShadowRoot.prototype)){
  try{Object.defineProperty(REAL.ShadowRoot.prototype,'fullscreenElement',
   {configurable:true,get:function(){
    var el=top();return el&&el.getRootNode()===this?el:null;},set:kept});}catch(e){}}
})();

(function(){
 var n=W.navigator;
 if(!n)return;
 /* StorageManager: an estimate a page can read, and no persistence. */
 if(n.storage||W.isSecureContext===false)return;
 W.StorageManager=function(){};
 Object.assign(W.StorageManager.prototype,{
  estimate:function(){if(NV.__vitaOpaque)return Promise.reject(new TypeError("Failed to execute "+
   "'estimate' on 'StorageManager': The operation is not supported in this context."));
   return Promise.resolve({quota:0,usage:0,
   usageDetails:{}});},
  persist:function(){return Promise.resolve(false);},
  persisted:function(){return Promise.resolve(false);},
  getDirectory:function(){return Promise.reject(new DOMException(
   'No origin private file system here.','SecurityError'));}});
 n.storage=Object.create(W.StorageManager.prototype);
})();
/* --- the clipboard and permissions (VitaSurf) ---------------------------
 * The Async Clipboard API over the browser's clipboard, which copying a
 * selection uses and the console's own clipboard mirrors (vita/platform/
 * vita_clipboard.c): a page may write text to it, as a focused page may
 * in Chrome, and a ClipboardItem's text/plain, or the text of its
 * text/html, is what goes. Reading it is asked of the user in a browser,
 * and there is no asking here, so a read is refused, and the permission
 * says so. The Permissions API answers from what this browser has:
 * clipboard-write is granted, notifications are what Notification says,
 * and what it cannot do at all is denied. */
(function(){
 var n=W.navigator,WRITE=NV.__vitaClipboardWrite,ETP=EventTarget.prototype;
 if(!n)return;
 function illegal(){throw new TypeError('Illegal constructor');}
 function rejectWith(e){return Promise.reject(e);}
 function failed(op,iface,msg,name){
  var text="Failed to execute '"+op+"' on '"+iface+"': "+msg;
  return name?new DOMException(text,name):new TypeError(text);}
 function handlerProp(proto,ST,k){
  Object.defineProperty(proto,k,{configurable:true,enumerable:true,
   get:function(){var s=ST.get(this);if(!s)throw new TypeError('Illegal invocation');return s[k];},
   set:function(f){var s=ST.get(this);if(!s)throw new TypeError('Illegal invocation');
    s[k]=typeof f==='function'||(f&&typeof f==='object')?f:null;}});}

 /* Permissions */
 var NAMES=('accelerometer ambient-light-sensor background-fetch background-sync '+
  'camera captured-surface-control clipboard-read clipboard-write display-capture '+
  'fullscreen geolocation gyroscope idle-detection keyboard-lock local-fonts '+
  'magnetometer microphone midi nfc notifications payment-handler '+
  'periodic-background-sync persistent-storage pointer-lock push screen-wake-lock '+
  'speaker-selection storage-access system-wake-lock top-level-storage-access '+
  'window-management').split(' ');
 function stateOf(name){
  switch(name){
  case 'clipboard-write':return typeof WRITE==='function'?'granted':'denied';
  case 'notifications':case 'push':
   var p=REAL.Notification&&REAL.Notification.permission;
   return p==='granted'?'granted':p==='default'?'prompt':'denied';
  case 'screen-wake-lock':return W.isSecureContext?'granted':'denied';
  default:return 'denied';}}
 var PS=new WeakMap();
 function PermissionStatus(){illegal();}
 PermissionStatus.prototype=Object.create(ETP);
 PermissionStatus.prototype.constructor=PermissionStatus;
 ['state','name'].forEach(function(k){
  Object.defineProperty(PermissionStatus.prototype,k,{configurable:true,enumerable:true,
   get:function(){var s=PS.get(this);if(!s)throw new TypeError('Illegal invocation');return s[k];}});});
 handlerProp(PermissionStatus.prototype,PS,'onchange');
 var PERMS;
 function Permissions(){illegal();}
 Permissions.prototype.query=function(desc){
  if(this!==PERMS)return rejectWith(new TypeError('Illegal invocation'));
  if(arguments.length<1)return rejectWith(failed('query','Permissions',
   '1 argument required, but only 0 present.'));
  if(desc===null||(typeof desc!=='object'&&typeof desc!=='function'))
   return rejectWith(failed('query','Permissions',
    "The provided value is not of type 'PermissionDescriptor'."));
  var name=desc.name;
  if(name===undefined)return rejectWith(failed('query','Permissions',
   "Failed to read the 'name' property from 'PermissionDescriptor': Required "+
   'member is undefined.'));
  name=String(name);
  if(NAMES.indexOf(name)<0)return rejectWith(failed('query','Permissions',
   "Failed to read the 'name' property from 'PermissionDescriptor': The "+
   "provided value '"+name+"' is not a valid enum value of type PermissionName."));
  if(name==='push'&&!desc.userVisibleOnly)return rejectWith(failed('query',
   'Permissions',"Push Permission without userVisibleOnly:true isn't supported yet.",
   'NotSupportedError'));
  var st=Object.create(PermissionStatus.prototype);
  PS.set(st,{name:name,state:stateOf(name),onchange:null});
  return Promise.resolve(st);};
 PERMS=Object.create(Permissions.prototype);
 W.Permissions=Permissions;W.PermissionStatus=PermissionStatus;
 n.permissions=PERMS;

 /* ClipboardItem */
 var CI=new WeakMap(),STYLES=['unspecified','inline','attachment'];
 function ClipboardItem(items,options){
  if(!(this instanceof ClipboardItem))throw new TypeError(
   "Failed to construct 'ClipboardItem': Please use the 'new' operator, this "+
   'DOM object constructor cannot be called as a function.');
  if(arguments.length<1)throw new TypeError("Failed to construct "+
   "'ClipboardItem': 1 argument required, but only 0 present.");
  if(items===null||(typeof items!=='object'&&typeof items!=='function'))
   throw new TypeError("Failed to construct 'ClipboardItem': The provided "+
    "value is not of type 'record<DOMString, (Blob or DOMString or "+
    "Promise<(Blob or DOMString)>)>'.");
  var types=Object.keys(items),data={},style='unspecified';
  if(!types.length)throw new TypeError("Failed to construct 'ClipboardItem': "+
   'Empty dictionary argument');
  types.forEach(function(t){data[t]=items[t];});
  if(options!==undefined&&options!==null&&options.presentationStyle!==undefined){
   style=String(options.presentationStyle);
   if(STYLES.indexOf(style)<0)throw new TypeError("Failed to construct "+
    "'ClipboardItem': Failed to read the 'presentationStyle' property from "+
    "'ClipboardItemOptions': The provided value '"+style+"' is not a valid "+
    "enum value of type PresentationStyle.");}
  CI.set(this,{types:Object.freeze(types.slice()),data:data,style:style});}
 function ci(o){var s=CI.get(o);if(!s)throw new TypeError('Illegal invocation');return s;}
 Object.defineProperties(ClipboardItem.prototype,{
  types:{configurable:true,enumerable:true,get:function(){return ci(this).types;}},
  presentationStyle:{configurable:true,enumerable:true,get:function(){return ci(this).style;}}});
 ClipboardItem.prototype.getType=function(type){
  var s;
  try{s=ci(this);}catch(e){return rejectWith(e);}
  type=String(type);
  if(s.types.indexOf(type)<0)return rejectWith(failed('getType','ClipboardItem',
   'The type was not found','NotFoundError'));
  return Promise.resolve(s.data[type]).then(function(v){
   return v instanceof REAL.Blob?v:new REAL.Blob([String(v)],{type:type});});};
 /* what can be written: this clipboard holds text */
 ClipboardItem.supports=function(type){
  if(arguments.length<1)throw new TypeError("Failed to execute 'supports' on "+
   "'ClipboardItem': 1 argument required, but only 0 present.");
  type=String(type);
  return type==='text/plain'||type==='text/html';};
 W.ClipboardItem=ClipboardItem;

 /* Clipboard */
 var CLIP;
 function Clipboard(){illegal();}
 Clipboard.prototype=Object.create(ETP);
 Clipboard.prototype.constructor=Clipboard;
 function mine(o,op){
  if(o!==CLIP)throw new TypeError('Illegal invocation');
  if(typeof WRITE!=='function')throw failed(op,'Clipboard',
   'Write permission denied.','NotAllowedError');}
 function put(text){
  if(!WRITE(String(text)))throw new DOMException('Write permission denied.',
   'NotAllowedError');}
 Clipboard.prototype.readText=function(){
  if(this!==CLIP)return rejectWith(new TypeError('Illegal invocation'));
  return rejectWith(failed('readText','Clipboard','Read permission denied.',
   'NotAllowedError'));};
 Clipboard.prototype.read=function(){
  if(this!==CLIP)return rejectWith(new TypeError('Illegal invocation'));
  return rejectWith(failed('read','Clipboard','Read permission denied.',
   'NotAllowedError'));};
 Clipboard.prototype.writeText=function(data){
  try{
   mine(this,'writeText');
   if(arguments.length<1)throw failed('writeText','Clipboard',
    '1 argument required, but only 0 present.');
   put(String(data));
  }catch(e){return rejectWith(e);}
  return Promise.resolve();};
 function textOfHTML(html){
  var t=OWN_MAKE.call(D,'template');
  t.innerHTML=html;
  return t.content?t.content.textContent:t.textContent;}
 Clipboard.prototype.write=function(items){
  var list,item,s,i;
  try{
   mine(this,'write');
   if(arguments.length<1)throw failed('write','Clipboard',
    '1 argument required, but only 0 present.');
   if(items===null||typeof items!=='object'||typeof items[Symbol.iterator]!=='function')
    throw failed('write','Clipboard',
     'The provided value cannot be converted to a sequence.');
   list=arrayFrom(items);
   for(i=0;i<list.length;i++)if(!CI.get(list[i]))throw failed('write','Clipboard',
    "Failed to convert value to 'ClipboardItem'.");
   if(list.length>1)throw failed('write','Clipboard',
    'Support for multiple ClipboardItems is not implemented.','NotAllowedError');
   if(!list.length){put('');return Promise.resolve();}
   item=list[0];s=CI.get(item);
   for(i=0;i<s.types.length;i++)if(!ClipboardItem.supports(s.types[i]))
    throw failed('write','Clipboard','Type '+s.types[i]+' not supported on write.',
     'NotAllowedError');
  }catch(e){return rejectWith(e);}
  var plain=s.types.indexOf('text/plain')>=0;
  return item.getType(plain?'text/plain':'text/html').then(function(b){
   return b.text();}).then(function(text){
   put(plain?text:textOfHTML(text));});};
 CLIP=Object.create(Clipboard.prototype);
 W.Clipboard=Clipboard;
 n.clipboard=CLIP;
})();
/* --- gamepads, battery, vibration, entry types (VitaSurf) ---------------
 * The buttons drive the browser itself (see vita/input), and are a
 * gamepad once the user gives them to the page in the menu; until then
 * nothing is connected. The console does not vibrate, and its battery is
 * not wired to the web platform, so those say what the specification has
 * them say when there is nothing to report.
 */
(function(){
 var n=W.navigator;
 var pads=new WeakMap(),NAMES='connected id index mapping timestamp axes buttons vibrationActuator';
 function illegal(){throw new TypeError('Illegal constructor');}
 function made(name,C,fields){
  C.prototype[Symbol.toStringTag];
  Object.defineProperty(C.prototype,Symbol.toStringTag,{configurable:true,value:name});
  fields.split(' ').forEach(function(k){
   Object.defineProperty(C.prototype,k,{configurable:true,enumerable:true,get:function(){
    var v=pads.get(this);if(!v)throw new TypeError('Illegal invocation');return v[k];}});});
  Object.defineProperty(W,name,{configurable:true,writable:true,value:C});}
 made('Gamepad',function Gamepad(){illegal();},NAMES);
 made('GamepadButton',function GamepadButton(){illegal();},'pressed touched value');
 function pad(there){
  var p=NV.__vitaPad&&NV.__vitaPad(),g,b=[],i,o;
  if(!p&&there)return null;
  p=p||[0,0,0,0,0];
  for(i=0;i<17;i++){
   o=Object.create(REAL.GamepadButton.prototype);b.push(o);
   g=(p[0]>>i&1)===1;pads.set(o,{pressed:g,touched:g,value:g?1:0});}
  g=Object.create(REAL.Gamepad.prototype);
  pads.set(g,{connected:!!there,id:'PlayStation Vita (STANDARD GAMEPAD)',index:0,mapping:'standard',
   timestamp:performance.now(),buttons:Object.freeze(b),vibrationActuator:null,
   axes:Object.freeze(p.slice(1).map(function(v){return v/127;}))});
  return g;}
 if(n)n.getGamepads=function(){return [pad(true),null,null,null];};
 /* told by the browser when the buttons change hands, and of a page that
    loads with them its own */
 var had=false;
 NV.__vitaPadChanged=function(el,on){
  on=!!on;
  if(on===had)return;
  had=on;
  W.dispatchEvent(NV.__vitaUaEvent(new REAL.GamepadEvent(on?'gamepadconnected':'gamepaddisconnected',
   {gamepad:pad(on)})));};
 eventClass('GamepadEvent',{gamepad:null});
 if(n&&typeof n.vibrate!=='function')
  n.vibrate=function(){return false;};
 if(n&&typeof n.getBattery!=='function'){
  n.getBattery=function(){return Promise.resolve({
   charging:true,chargingTime:0,dischargingTime:Infinity,level:1,
   onchargingchange:null,onchargingtimechange:null,
   ondischargingtimechange:null,onlevelchange:null,
   addEventListener:function(){},removeEventListener:function(){},
   dispatchEvent:function(){return true;}});};}
 defineHandlers(W,['gamepadconnected','gamepaddisconnected']);defineHandlers(P,['gamepadconnected','gamepaddisconnected']);
 if(REAL.PerformanceObserver&&
    !('supportedEntryTypes' in REAL.PerformanceObserver)){
  try{Object.defineProperty(REAL.PerformanceObserver,'supportedEntryTypes',
   {configurable:true,
    get:function(){return ['mark','measure','navigation','resource'];}});}
  catch(e){}}
})();
(function(){var N=REAL.Notification;if(!N)return;var p=N.prototype;
 constants(p,{actions:Object.freeze([]),badge:'',dir:'auto',image:'',lang:'',
  renotify:false,requireInteraction:false,silent:null,timestamp:0,vibrate:Object.freeze([])});})();

/* --- serialising the tree ------------------------------------------------
 * innerHTML read back as an empty string and outerHTML always did, so
 * anything that reads its own markup -- a sanitiser, a template that
 * caches what it built, a test for a marker in the page -- got nothing.
 * Serialise from the tree here; the setters still go through libdom's
 * parser, which is the half that was working.
 */
(function(){
 var d=Object.getOwnPropertyDescriptor(P,'innerHTML');
 var VOID=' area base basefont bgsound br col embed frame hr img input keygen link meta param source track wbr ';
 /* the standard's list: a textarea's or title's text is escaped */
 var RAW=' style script xmp iframe noembed noframes plaintext noscript ';
 function esc(t){return String(t).replace(/&/g,'&amp;').replace(/\u00a0/g,'&nbsp;').replace(/</g,'&lt;').replace(/>/g,'&gt;');}
 function escAttr(t){return String(t).replace(/&/g,'&amp;').replace(/\u00a0/g,'&nbsp;').replace(/"/g,'&quot;').replace(/</g,'&lt;').replace(/>/g,'&gt;');}
 function inner(n){
  if(n.nodeType===1){
   var tag=String(n.tagName||'').toLowerCase();
   if(RAW.indexOf(' '+tag+' ')>=0)return String(n.textContent||'');
  }
  var c=kidsOf(n)||[],s='';
  for(var i=0;i<c.length;i++)s+=ser(c[i]);
  return s;}
 function ser(n){
  var t=n.nodeType;
  if(t===3)return esc(n.textContent);
  if(t===8)return '<!--'+String(n.textContent||'')+'-->';
  if(t!==1)return inner(n);
  var tag=String(n.tagName||'').toLowerCase(),s='<'+tag;
  attrList(n).forEach(function(a){s+=' '+a.name+'="'+escAttr(a.value)+'"';});
  s+='>';
  if(VOID.indexOf(' '+tag+' ')>=0)return s;
  return s+shadowPart(n)+inner(n)+'</'+tag+'>';}
 /* getHTML's options: a shadow root it may write out, as the
    declarative <template> that would make it again */
 var shOpt=null;
 function shadowPart(n){
  var r=shOpt&&SH_ROOT(n),i,s;
  if(!r)return '';
  i=r.__vsInit||{};
  if(!((shOpt.serializableShadowRoots&&i.serializable)||
     (shOpt.shadowRoots&&[].indexOf.call(shOpt.shadowRoots,r)>=0)))return '';
  s='<template shadowrootmode="'+(SH_HOST(r,true)?'closed':'open')+'"';
  if(i.delegatesFocus)s+=' shadowrootdelegatesfocus=""';
  if(i.serializable)s+=' shadowrootserializable=""';
  if(i.clonable)s+=' shadowrootclonable=""';
  return s+'>'+inner(r)+'</template>';}
 /* A template's innerHTML is its content's, not its own: the children
  * were moved into the content fragment, so serialising the element
  * gave the empty string and assigning to it left the content alone. */
 function isTemplate(n){return n&&n.tagName==='TEMPLATE';}
 /* written out in C (__vitaSerialize, qjs.c), which gives undefined
    only where it cannot, a tree too deep or no memory */
 var SER=NV.__vitaSerialize;
 Object.defineProperty(P,'innerHTML',{configurable:true,
  get:function(){
   var n=isTemplate(this)?this.content:this,v=SER(n,false);
   return v!==undefined?v:inner(n);},
  set:function(v){
   if(isTemplate(this)){
    var f=this.content,g;
    while(f.firstChild)OWN_REMOVE.call(f,f.firstChild);
    g=parseInContext(this,v===null?'':String(v));
    while(g.firstChild)OWN_APPEND.call(f,g.firstChild);
    return;}
   if(isXml(this)){
    var x=parseXmlIn(this,v===null?'':String(v));
    while(this.firstChild)OWN_REMOVE.call(this,this.firstChild);
    while(x.firstChild)OWN_APPEND.call(this,x.firstChild);
    return;}
   if(d&&d.set)d.set.call(this,v);}});
 /* markup for a place in an XML document, its prefixes those in scope
    there: the element with it in, whose children are to be taken */
 function parseXmlIn(el,v){
  var e,i,a,seen={},s='<x',r;
  for(e=el;e&&e.nodeType===1;e=e.parentNode){
   a=e.attributes;
   for(i=0;i<a.length;i++)
    if(/^xmlns(:|$)/.test(a[i].name)&&!seen[a[i].name]){
     seen[a[i].name]=1;
     s+=' '+a[i].name+'="'+escAttr(a[i].value).replace(/</g,'&lt;')+'"';}}
  if(!seen.xmlns&&el.namespaceURI&&!el.prefix)
   s+=' xmlns="'+escAttr(el.namespaceURI)+'"';
  r=NV.__vitaParseXML(s+'>'+v+'</x>',docKind(el),true);
  if(!r||kidsOf(r).length!==1)
   throw new DOMException("Failed to set the 'innerHTML' property on "+
    "'Element': The provided markup is invalid XML, and therefore cannot "+
    'be inserted into an XML document.','SyntaxError');
  return r.documentElement;}
 Object.defineProperty(P,'outerHTML',{configurable:true,
  get:function(){var v=SER(this,true);return v!==undefined?v:ser(this);},
  set:held(function(h){
   var p=this.parentNode;
   if(p===null||p===undefined)throw new DOMException(
    'The element has no parent.','NoModificationAllowedError');
   if(p.nodeType===9)throw hierarchy(
    'The element is the document element.');
   /* null means the empty string here, not the word */
   var f,x;
   if(isXml(p)){
    x=parseXmlIn(p.nodeType===1?p:this,h===null?'':String(h));
    while(x.firstChild)OWN_INSERT.call(p,x.firstChild,this);
    OWN_REMOVE.call(p,this);
    return;}
   f=parseInContext(p,h===null?'':String(h));
   OWN_INSERT.call(p,f,this);
   OWN_REMOVE.call(p,this);})});
 P.getHTML=function(o){
  if(!o||(!o.serializableShadowRoots&&!(o.shadowRoots&&o.shadowRoots.length)))
   return this.innerHTML;
  var prev=shOpt;shOpt=o;
  try{return (this.nodeType===1?shadowPart(this):'')+inner(isTemplate(this)?this.content:this);}
  finally{shOpt=prev;}};
 REAL.XMLSerializer.prototype.serializeToString=function(n){
  var v;
  if(!n||typeof n!=='object'||typeof n.nodeType!=='number')
   throw new TypeError("Failed to execute 'serializeToString' on "+
    "'XMLSerializer': parameter 1 is not of type 'Node'.");
  if(n===D){
   v='';
   if(D.doctype)v=this.serializeToString(D.doctype);
   return v+this.serializeToString(D.documentElement);}
  if(n.nodeType===2)return escAttr(n.value);
  v=NV.__vitaSerialize(n,true,true);
  return v===undefined?ser(n):v;};
})();

/* --- assignment to a read-only property --------------------------------
 * The same problem from the other side. A getter with no setter drops
 * what it is given without a word, so a component that keeps state in
 * form, list, index, mode, position, label or error finds its own value
 * gone the next time it looks. Give every one of them a setter that
 * shadows the accessor on that node, which is what assigning to a plain
 * object does. The few the custom element machinery and the tree walk
 * depend on keep their own meaning.
 */
NV.__vitaShadowSet=function(k,v){shadowProp(this,k,v);};

/* --- what the browser comparison found ---------------------------------
 * tests/dom, run against Chromium by scripts/dom-compare.sh.
 */
/* dataset was an empty object that never saw an attribute, so every
 * el.dataset.foo read undefined and every write went nowhere. It is a
 * live view of the data-* attributes. */
/* each name's attribute is worked out once (VitaSurf): every read of
   el.dataset.x ran a replace with a function per capital, a fifth of
   cnn.com's profile */
var DATA_ATTR=Object.create(null),DATA_ATTR_N=0;
function dataAttr(k){
 k=String(k);
 var a=DATA_ATTR[k];
 if(a!==undefined)return a;
 a=/[A-Z]/.test(k)?'data-'+k.replace(/[A-Z]/g,function(c){return '-'+c.toLowerCase();}):'data-'+k;
 if(DATA_ATTR_N>=2000){DATA_ATTR=Object.create(null);DATA_ATTR_N=0;}
 DATA_ATTR[k]=a;DATA_ATTR_N++;
 return a;}
/* a DOMStringMap made in C (__vitaDatasetGet in qjs.c), which reads, tests
   and lists the attributes itself and writes and removes them through
   these, the prelude's own setAttribute and removeAttribute; the proxy
   it replaced ran a trap in script for every read (VitaSurf) */
/* the last of the layers around it: most names go past them all in C */
P.setAttribute=NV.__vitaAttrGate(P.setAttribute);
P.removeAttribute=NV.__vitaAttrGate(P.removeAttribute,true);delete NV.__vitaAttrGate;
var DS_SET=P.setAttribute,DS_REMOVE=P.removeAttribute;
NV.__vitaDatasetWrite=function(el,k,v){
 if(/-[a-z]/.test(k))throw new DOMException("Failed to set a named property '"+
  k+"' on 'DOMStringMap': '"+k+"' is not a valid property name.",'SyntaxError');
 DS_SET.call(el,dataAttr(k),String(v));};
NV.__vitaDatasetRemove=function(el,k){DS_REMOVE.call(el,dataAttr(k));};
Object.defineProperty(P,'dataset',{configurable:true,
 get:NV.__vitaDatasetGet});
/* tabIndex answered 0 for everything, so every element looked focusable
 * to code that tests it. Without the attribute it is 0 only for what the
 * specification makes focusable by default, and -1 otherwise. */
var TAB_DEFAULT_0=' BUTTON INPUT SELECT TEXTAREA IFRAME SUMMARY ';
Object.defineProperty(P,'tabIndex',{configurable:true,
 get:function(){
  var v=OWN_GET.call(this,'tabindex');
  if(v!==null&&v!==''){v=parseInt(v,10);if(!isNaN(v))return v;}
  var t=this.tagName;
  if(TAB_DEFAULT_0.indexOf(' '+t+' ')>=0)return 0;
  if((t==='A'||t==='AREA')&&OWN_HAS.call(this,'href'))return 0;
  if(this.isContentEditable)return 0;
  return -1;},
 set:function(v){
  if(ownStateFor('tabIndex',v))return shadowProp(this,'tabIndex',v);
  OWN_SET.call(this,'tabindex',String(Number(v)|0));}});

/* --- the defaults a control reports ------------------------------------
 * type was the attribute or nothing, and an input with no type attribute
 * is a text input; code switches on it.
 */
var TYPE_SAID={TEXTAREA:'textarea',OUTPUT:'output',FIELDSET:'fieldset'};
(function(){
 var d=Object.getOwnPropertyDescriptor(P,'type');
 Object.defineProperty(P,'type',{configurable:true,
  get:function(){
   var v=OWN_GET.call(this,'type');
   if(this.tagName==='INPUT')return inputType(this);
   var t=this.tagName;
   if(t==='BUTTON'){v=v===null?'':asciiLower(v);return v==='reset'||v==='button'?v:'submit';}
   if(t==='SELECT')return OWN_HAS.call(this,'multiple')?'select-multiple':'select-one';
   if(TYPE_SAID[t]!==undefined)return TYPE_SAID[t];
   return v===null?'':v;},
  set:function(v){
   var t=this.tagName;
   if(t!=='SELECT'&&TYPE_SAID[t]===undefined)d.set.call(this,v);}});
})();
/* --- reporting an error to the page -------------------------------------
 * qjs.c calls this for every uncaught exception. window.onerror and the
 * error event never fired, so a script that installs a handler to fall
 * back when something throws heard nothing at all.
 */
/* A diagnostic, not a shim, for one specific fault: a JSON body that
 * arrived with its bytes mangled. It says where the first byte that
 * cannot be in JSON is, with the bytes around it. Costs nothing until a
 * parse fails.
 *
 * Only mangled text is reported. A failed parse on its own is not a
 * fault: Polymer decides whether an attribute holds JSON by parsing it
 * and catching, so every "[[binding]]" in a template fails by design.
 * YouTube produced forty of those in a load, each one a line flushed to
 * the memory card, and none of them a problem. */
(function(){
 var real=JSON.parse,said=0;
 JSON.parse={parse(text,reviver){
  try{return real(text,reviver);}
  catch(e){
   try{
    var s=String(text),i,bad=-1;
    for(i=0;i<s.length;i++)if(s.charCodeAt(i)>127){bad=i;break;}
    if(bad>=0&&said<3){
     var at=Math.max(0,bad-8),hex='',c;
     for(i=at;i<Math.min(s.length,at+24);i++){
      c=(s.charCodeAt(i)&0xffff).toString(16);
      hex+=(c.length<2?'0':'')+c+' ';}
     said++;
     console.log('json parse failed on text with a byte over 127: '+
      String(e).slice(0,60)+'; length '+s.length+', byte at '+bad+
      ', bytes '+hex+', text '+JSON.stringify(s.slice(at,at+40))+
      (said===3?' (further ones not logged)':''));}
   }catch(x){}
   throw e;}}}.parse;})();
/* What was thrown, in one line: a message and the first stack frame.
   String(err) on a plain object is "[object Object]", which says
   nothing, so the name and message are pulled out by hand. */
function describeThrown(v){
 var out;
 try{
  if(v===null||v===undefined)return String(v);
  if(typeof v==='object'){
   var name=v.name?String(v.name):'',msg=v.message?String(v.message):'';
   out=(name&&msg)?name+': '+msg:(name||msg);
   if(!out){try{out=JSON.stringify(v).slice(0,200);}catch(e){out=String(v);}}
   if(v.stack){
    /* the first frames: one alone often names only a helper. Ahead of them
       is the name and message, of as many lines as it has. */
    var fr=String(v.stack).split('\n');
    fr=fr.filter(function(f){return /^\s*at /.test(f);});
    /* and past the prelude's own frames to the page's: a DOM call that
       threw is three frames of the prelude before the code that made it */
    var shown=fr.slice(0,3),page=0,i;
    for(i=3;i<fr.length&&page<4;i++)
     if(!/<prelude>|\(native\)/.test(fr[i])){shown.push(fr[i]);page++;}
    if(shown.length)out+=' | '+shown.map(function(f){return f.replace(/^\s+/,'').slice(0,160);}).join(' | ');}
   return out;}
  return String(v);
 }catch(e2){return '(unprintable)';}
}
/* kept here and not left on window, where no browser has it */
var SRC_EXCERPT=null;
try{SRC_EXCERPT=NV.__vitaSourceExcerpt||null;delete NV.__vitaSourceExcerpt;}catch(e){}
/* The properties a page read on window, navigator, document, screen,
   location, history and performance that are not here (VitaSurf): an
   uncaught error's report lists the last of them, which is how a log
   says what a page wanted that this browser lacks. */
var MISSES=null;
try{
 MISSES=NV.__vitaMisses||null;
 (function(watch){
  if(!watch)return;
  try{watch(W,'window');}catch(e){}
  try{watch(W.navigator,'navigator');}catch(e){}
  try{watch(W.document,'document');}catch(e){}
  try{watch(W.screen,'screen');}catch(e){}
  try{watch(W.location,'location');}catch(e){}
  try{watch(W.history,'history');}catch(e){}
  /* performance is made later, in performance.js */
  NV.__vitaWatchPerformance=function(o){try{watch(o,'performance');}catch(e){}};
 })(NV.__vitaWatchMisses);
 delete NV.__vitaMisses;delete NV.__vitaWatchMisses;
}catch(e){}
/* a stack frame's place, "(url:line:col)" or "at url:line:col" */
var STACK_AT=/(?:\(|\bat )([^()\s]*):(\d+):(\d+)/;
/* the same of eval's code, "(eval at f (url:line:col), <anonymous>:line:col)" */
var STACK_EVAL=/^\(eval at [^\n]*, <anonymous>:(\d+):(\d+)\)(?:\n|$)/;
/* [file, line, column] of an exception's first frame that has them, the file
   "" for code in none, as Chrome has it; null of one that has no stack */
function stackAt(err){
 var s=String(err&&err.stack||''),i=s.indexOf('(eval at '),m=STACK_AT.exec(s),e;
 if(i>=0&&m&&m.index>i&&(e=STACK_EVAL.exec(s.slice(i))))return ['',Number(e[1])||0,Number(e[2])||0];
 return m&&[m[1]==='<anonymous>'?'':m[1],Number(m[2])||0,Number(m[3])||0];}
/* what an exception is: an Error's name and message, as its toString gives
   them, a DOMException's too, and any other value as a string */
function describeError(e){
 if(e!==null&&typeof e==='object'&&!(e instanceof Error)&&
   !(REAL.DOMException&&e instanceof REAL.DOMException))
  try{if(e.toString===Object.prototype.toString)
   return Object.prototype.toString.call(e).replace('[object Object]','#<Object>');}catch(x){}
 return String(e);}
NV.__vitaReportError=function(err,where){
 var msg='';
 /* "Uncaught TypeError: ...", as Chrome words it */
 try{msg='Uncaught '+describeError(err);}catch(e){msg='Script error.';}
 var file=where&&where!=='?inline script?'?String(where):String(location.href),line=0,col=0;
 /* QuickJS puts "  at f (url:line:col)" in the stack, and for a
    syntax error, which has no function, "  at url:line:col"; the first
    frame with a position is the one the page wants */
 try{
  var m=stackAt(err);
  if(m){file=m[0];line=m[1];col=m[2];}
 }catch(e2){}
 var ev;
 try{ev=new REAL.ErrorEvent('error',{message:msg,filename:file,lineno:line,
  colno:col,error:err,bubbles:false,cancelable:true});}
 catch(e3){ev={type:'error',message:msg,filename:file,lineno:line,colno:col,
  error:err,__vsFive:true,defaultPrevented:false,
  preventDefault:function(){this.defaultPrevented=true;}};}
 uaEvent(ev);
 var handled=false;
 /* window.onerror hears it from the event, with the pieces, not the
    event, and returning true means the page has dealt with it
    (handlerSet); it had been called here as well, so a page heard each
    error twice, the second time with the event where the message is */
 try{NV.__vitaDispatch(null,ev);}catch(e5){}
 if(!handled&&!ev.defaultPrevented){
  /* Where the caller said it came from, when that is a description
     rather than a URL. The stack frame below overwrites `file', so a
     caller that named a subsystem -- a database event handler, say --
     had its label thrown away and the error looked like any other. */
  var from='';
  try{var w=where?String(where):'';
   if(w&&w.indexOf('://')<0&&w.charAt(0)!=='/'&&w!==String(location.href))from=w;
  }catch(e7){}
  /* the code the position points into (VitaSurf), for an error from a
     timer or a handler, whose stack alone names only minified frames */
  var near='';
  try{if(line&&SRC_EXCERPT)near=SRC_EXCERPT(file,line,col);}catch(e8){}
  try{console.error('uncaught'+(from?' in '+from:'')+': '+describeThrown(err)+
   (file?' ('+file+':'+line+':'+col+')':''));}catch(e6){}
  /* a line of its own: a log line holds 512 characters, and a long
     stack of long URLs had already filled the one above */
  if(near)try{console.error('uncaught, the code at column '+col+': '+near);}catch(e9){}
  /* and what it looked for before, that was not here */
  try{var missed=MISSES?String(MISSES()):'';
   while(missed){
    console.error('uncaught, read before it and not here: '+missed.slice(0,400));
    missed=missed.slice(400);}}catch(e10){}}
 return handled;};
/* An unhandled promise rejection, reported the same way. QuickJS hands
 * these to the tracker qjs.c installs.
 *
 * Reported one turn later, not at once: a rejection with no handler yet
 * is not an unhandled rejection, it is a promise whose .catch() has not
 * been attached. Frameworks reject first and attach in the same tick all
 * the time, and reporting on the spot called every one of them an error.
 * qjs.c calls NV.__vitaRejectionHandled() when a handler does turn up,
 * which takes it off the list before the list is read. */
var vitaPendingRejections=[],REJECTED=new WeakMap();
/* sends one to the window, or, in a worker's realm, to its global */
var sendWindow=function(e){return NV.__vitaDispatch(null,e);};
function flushRejections(){
 var list=vitaPendingRejections;
 vitaPendingRejections=[];
 list.forEach(function(entry){
  var ev;
  try{ev=new REAL.PromiseRejectionEvent('unhandledrejection',
   {reason:entry.r,promise:entry.p,cancelable:true});}
  catch(e){ev={type:'unhandledrejection',reason:entry.r,promise:entry.p,
   defaultPrevented:false,preventDefault:function(){this.defaultPrevented=true;}};}
  uaEvent(ev);
  try{sendWindow(ev);}catch(e3){}
  /* one handled later is told of */
  REJECTED.set(entry.p,entry.r);
  /* Say so, as a browser does. A page whose async work fails and whose
     framework swallows the rejection into an error boundary showed
     nothing at all in the log: the screen said something went wrong and
     the device had no idea what. */
  if(!ev.defaultPrevented){
   try{console.error('unhandled rejection: '+describeThrown(entry.r));}catch(e4){}}
 });
}
NV.__vitaReportRejection=function(reason,promise){
 vitaPendingRejections.push({p:promise,r:reason});
 if(vitaPendingRejections.length===1)setTimeout(flushRejections,0);
 return false;};
NV.__vitaRejectionHandled=function(promise){
 for(var i=0;i<vitaPendingRejections.length;i++){
  if(vitaPendingRejections[i].p===promise){
   vitaPendingRejections.splice(i,1);
   return;}}
 if(!REJECTED.has(promise))return;
 var reason=REJECTED.get(promise);
 REJECTED['delete'](promise);
 setTimeout(function(){
  sendWindow(uaEvent(new REAL.PromiseRejectionEvent('rejectionhandled',
   {reason:reason,promise:promise})));},0);};

/* --- MutationObserver ---------------------------------------------------
 * It was a constructor whose observe() did nothing, so every framework
 * that waits to be told the DOM changed -- Polymer and ShadyDOM for slot
 * and light-DOM changes, React and lit for their own trees -- waited for
 * ever. qjs.c reports each mutation here, and only once a page has asked
 * for one: a page that never uses an observer pays nothing.
 *
 * What it sees is the mutations made through the bindings, which is every
 * mutation a script makes. It does not see the parser building the page,
 * so an observer set up to wait for markup still streaming in will not
 * fire for it. That is written down rather than papered over.
 */
function MutationRecord(type,target){
 this.type=type;this.target=target;
 this.addedNodes=[];this.removedNodes=[];
 this.previousSibling=null;this.nextSibling=null;
 this.attributeName=null;this.attributeNamespace=null;this.oldValue=null;}
W.MutationRecord=MutationRecord;

var MOlist=[],MOqueued=false,MOid=0;
/* watch id -> [observer, watch], for the ids qjs.c hands NV.__vitaMutation */
var MOby=new Map();
function MutationObserver(cb){
 if(typeof cb!=='function')throw new TypeError(
  'The callback provided as parameter 1 is not a function.');
 this._cb=cb;this._records=[];this._watch=[];}
/* Does this observer want to hear about a change to target? */
/* Takes the target's ancestor chain rather than walking it: every
   parentNode step crosses into C, and this used to walk the whole way
   to the root once for each watch entry of each observer, on every
   mutation. A GitHub load makes 2198 setAttribute calls at a depth of
   about thirty, which cost 1.13 ms each against Wikipedia's 0.093 ms
   for the same call on the same machine. NV.__vitaMutation now walks it
   once and hands it here, so the chain is a plain array and finding a
   watched node in it is an array scan.

   chain[0] is the target, so its index is the depth the walk used to
   count, and the nearest match is still the one found. */
MutationObserver.prototype._wants=function(kind,target,name,chain){
 var i,w,depth;
 for(i=0;i<this._watch.length;i++){
  w=this._watch[i];
  depth=chain.indexOf(w.target);
  if(depth<0)continue;
  if(depth>0&&!w.subtree)continue;
  if(kind==='childList'&&!w.childList)continue;
  if(kind==='attributes'){
   if(!w.attributes)continue;
   if(w.filter&&w.filter.indexOf(String(name).toLowerCase())<0)continue;}
  if(kind==='characterData'&&!w.characterData)continue;
  return w;}
 return null;};
MutationObserver.prototype.observe=function(target,options){
 options=options||{};
 if(!target||target.nodeType===undefined)throw new TypeError(
  'parameter 1 is not of type Node.');
 /* The specification's own order: asking for old values or a filter
    turns the category on when it was not mentioned, and contradicts it
    when it was turned off explicitly. */
 var attrs=options.attributes,cdata=options.characterData;
 if(attrs===undefined&&
    (options.attributeOldValue!==undefined||options.attributeFilter!==undefined))
  attrs=true;
 if(cdata===undefined&&options.characterDataOldValue!==undefined)
  cdata=true;
 if(!options.childList&&!attrs&&!cdata)
  throw new TypeError(
   "The options object must set at least one of 'attributes', "+
   "'characterData', or 'childList' to true.");
 if(options.attributeOldValue&&!attrs)
  throw new TypeError(
   "The options object may only set 'attributeOldValue' to true when "+
   "'attributes' is true or not present.");
 if(options.attributeFilter!==undefined&&!attrs)
  throw new TypeError(
   "The options object may only set 'attributeFilter' when 'attributes' "+
   "is true or not present.");
 if(options.characterDataOldValue&&!cdata)
  throw new TypeError(
   "The options object may only set 'characterDataOldValue' to true when "+
   "'characterData' is true or not present.");
 var w={target:target,subtree:!!options.subtree,
  childList:!!options.childList,
  attributes:!!attrs,
  characterData:!!cdata,
  attributeOldValue:!!options.attributeOldValue,
  characterDataOldValue:!!options.characterDataOldValue,
  filter:options.attributeFilter?
   [].map.call(options.attributeFilter,function(x){return String(x).toLowerCase();}):null};
 /* observing the same node twice replaces the first */
 this._watch=this._watch.filter(function(o){
  if(o.target!==target)return true;
  if(typeof NV.__vitaMOUnwatch==='function')NV.__vitaMOUnwatch(o.id);
  MOby.delete(o.id);
  return false;});
 /* and C keeps a copy, so a change no observer wants never reaches
    this file (VitaSurf); see mo_wanted in qjs.c */
 w.id=++MOid;
 if(typeof NV.__vitaMOWatch==='function')
  NV.__vitaMOWatch(w.id,target,(w.subtree?1:0)|(w.attributes?2:0)|
   (w.childList?4:0)|(w.characterData?8:0),w.filter);
 this._watch.push(w);
 MOby.set(w.id,[this,w]);
 if(MOlist.indexOf(this)<0)MOlist.push(this);
 if(typeof NV.__vitaWatchMutations==='function')NV.__vitaWatchMutations(true);};
MutationObserver.prototype.disconnect=function(){
 for(var i=0;i<this._watch.length;i++){
  if(typeof NV.__vitaMOUnwatch==='function')NV.__vitaMOUnwatch(this._watch[i].id);
  MOby.delete(this._watch[i].id);}
 this._watch=[];this._records=[];
 MOlist=MOlist.filter(function(o){return o!==this;},this);
 if(!MOlist.length&&typeof NV.__vitaWatchMutations==='function')
  NV.__vitaWatchMutations(false);};
MutationObserver.prototype.takeRecords=function(){
 var r=this._records;this._records=[];return r;};
W.MutationObserver=MutationObserver;
W.WebKitMutationObserver=MutationObserver;

/* Deliver every observer's queue, once, after the current task. */
function MOdeliver(){
 MOqueued=false;
 var list=MOlist.slice(),i,o,recs;
 for(i=0;i<list.length;i++){
  o=list[i];
  if(!o._records.length)continue;
  recs=o._records;o._records=[];
  try{o._cb(recs,o);}catch(e){
   if(typeof NV.__vitaReportError==='function')NV.__vitaReportError(e);}}}
function MOqueue(o,rec){
 o._records.push(rec);
 if(!MOqueued){MOqueued=true;
  if(typeof queueMicrotask==='function')queueMicrotask(MOdeliver);
  else Promise.resolve().then(MOdeliver);}}

/* Called from qjs.c for each mutation. a and b carry different things
   per kind: the added and removed node for childList, the attribute name
   and its old value for attributes. */
/* previousSibling and nextSibling on a childList record are the nodes
   that bracket the change, taken from whichever list still holds it:
   the new children for an addition, the old ones for a removal. */
function edgeOf(list,nodes,rec){
 var first=nodes[0],last=nodes[nodes.length-1],i,at=-1,end=-1;
 for(i=0;i<list.length;i++){
  if(list[i]===first&&at<0)at=i;
  if(list[i]===last)end=i;}
 if(at<0)return false;
 if(end<at)end=at;
 rec.previousSibling=at>0?list[at-1]:null;
 rec.nextSibling=end+1<list.length?list[end+1]:null;
 return true;}
/* A node about to be removed still knows its siblings; once it is out
   they are gone, and the before-and-after snapshots do not always carry
   them, so note them on the way past. */
var MOedges=null;
function noteEdges(n){
 MOedges=n&&n.parentNode?
  {node:n,prev:n.previousSibling||null,next:n.nextSibling||null}:null;}
/* The siblings either side of a run of nodes still under target, from
   the nodes' own links (VitaSurf). This copied target's whole child
   list for every record of every observer, and GitHub moves rows
   within a parent of hundreds: one appendChild wrapped every child four
   times over. A node reported leaving before it has left still knows
   its siblings, which the old way never gave it. */
function edgeOfRun(nodes,target,rec){
 var first=nodes[0],last=nodes[nodes.length-1];
 if(!first||first.parentNode!==target)return false;
 rec.previousSibling=first.previousSibling||null;
 rec.nextSibling=(last.parentNode===target?last:first).nextSibling||null;
 return true;}
function siblingsOf(rec,target,after,before){
 if(rec.addedNodes.length&&edgeOfRun(rec.addedNodes,target,rec))return;
 if(!rec.removedNodes.length)return;
 if(edgeOfRun(rec.removedNodes,target,rec))return;
 if(before&&before.length!==undefined&&
    edgeOf([].slice.call(before),rec.removedNodes,rec))return;
 if(MOedges&&rec.removedNodes.indexOf(MOedges.node)>=0){
  rec.previousSibling=MOedges.prev;
  rec.nextSibling=MOedges.next;}}
/* The observers that want a change, each once, with whether any of its
   watches that want it asks for the old value, as the specification's
   interested observers are. */
function MOinterested(kind,target,a,matches){
 var out=[],i,j,e,o,w,old,chain;
 if(matches){
  /* C has already found the watches that want it, nearest first
     (VitaSurf): with an observer on every card of a Home Assistant
     dashboard, asking each observer in turn was 43% of script time */
  for(i=0;i<matches.length;i++){
   e=MOby.get(matches[i]);
   if(!e)continue;
   o=e[0];w=e[1];
   old=kind==='attributes'?w.attributeOldValue:
    kind==='characterData'?w.characterDataOldValue:false;
   for(j=0;j<out.length;j+=2)if(out[j]===o)break;
   if(j<out.length){if(old)out[j+1]=true;}
   else out.push(o,old);}
  return out;}
 chain=[];
 for(e=target;e;e=e.parentNode)chain.push(e);
 for(i=0;i<MOlist.length;i++){
  o=MOlist[i];
  w=o._wants(kind,target,kind==='attributes'?a:null,chain);
  if(!w)continue;
  out.push(o,kind==='attributes'?w.attributeOldValue:
   kind==='characterData'?w.characterDataOldValue:false);}
 return out;}
NV.__vitaMutation=function(kind,target,a,b,ns,matches){
 if(!MOlist.length||!target)return;
 var i,o,old,rec,list=MOinterested(kind,target,a,matches);
 for(i=0;i<list.length;i+=2){
  o=list[i];old=list[i+1];
  rec=new MutationRecord(kind,target);
  if(kind==='attributes'){
   rec.attributeName=String(a);
   rec.attributeNamespace=(ns===undefined||ns===null)?null:String(ns);
   if(old)rec.oldValue=b===null?null:String(b);
  }else if(kind==='characterData'){
   if(old)rec.oldValue=b===null?null:String(b);
  }else{
   /* a and b are either single nodes or before-and-after child arrays */
   if(a&&a.nodeType!==undefined)rec.addedNodes=[a];
   else if(a&&a.length!==undefined)rec.addedNodes=[].slice.call(a);
   if(b&&b.nodeType!==undefined)rec.removedNodes=[b];
   else if(b&&b.length!==undefined)rec.removedNodes=[].slice.call(b);
   /* a replaced set is reported as what went and what came, not both */
   if(rec.addedNodes.length&&rec.removedNodes.length){
    var gone=rec.removedNodes,came=rec.addedNodes;
    rec.removedNodes=gone.filter(function(n){return came.indexOf(n)<0;});
    rec.addedNodes=came.filter(function(n){return gone.indexOf(n)<0;});
    if(!rec.addedNodes.length&&!rec.removedNodes.length)continue;}
   /* the siblings the change sat between, which is how an observer
      works out where in the list something happened */
   siblingsOf(rec,target,a,b);
  }
  rec.addedNodes=NV.__vitaStaticList(rec.addedNodes);
  rec.removedNodes=NV.__vitaStaticList(rec.removedNodes);
  MOqueue(o,rec);}};

/* --- what the web platform tests found ---------------------------------- */
/* A class attribute is split on ASCII whitespace, not on the space
 * character: a tab or a newline between two class names is a separator
 * too, and getElementsByClassName found nothing for either. */
function byClassName(root,names){
 var want=String(names).split(CLASS_WS).filter(function(x){return x!=='';});
 if(!want.length)return [];
 /* matched in C: the walk in JavaScript over a live '*' collection was
    two whole-document walks per element */
 return NV.__vitaFind(root,[{classes:want}]);}
P.getElementsByClassName=function(n){return byClassName(this,n);};
D.getElementsByClassName=function(n){
 var r=D.documentElement;return r?byClassName(r,n):[];};

/* --- character data, by the specification's index rules ------------------
 * The methods took whatever number they were given and let String do the
 * rest, so a negative offset counted from the end instead of throwing and
 * a count past the end came back short.
 */
function toULong(v){
 v=Number(v);
 if(!isFinite(v))v=0;
 v=v<0?Math.ceil(v):Math.floor(v);
 v=v%4294967296;
 if(v<0)v+=4294967296;
 return v;}
function cdText(n){return String(n.textContent===null||n.textContent===undefined?'':n.textContent);}
function cdCheck(n,o){
 if(o>cdText(n).length)throw new DOMException(
  'The index is not in the allowed range.','IndexSizeError');}
function needArgs(got,want,name,on){
 /* A real TypeError: code catches these by constructor, and a
    DOMException that merely calls itself TypeError is not one. */
 if(got<want)throw new TypeError(
  "Failed to execute '"+name+"'"+(on?" on '"+on+"'":'')+': '+want+
  (want===1?' argument':' arguments')+' required, but only '+
  got+' present.');}
P.substringData=function(offset,count){
 needArgs(arguments.length,2,'substringData');
 var t=cdText(this),o=toULong(offset),c=toULong(count);
 cdCheck(this,o);
 return t.slice(o,(o+c>t.length)?t.length:o+c);};
/* the change and, for the ranges in it, which part of the text it is */
function cdSet(n,t,o,c,data){
 textPart=[o,c,data.length];
 try{n.textContent=t.slice(0,o)+data+t.slice(o+c);}finally{textPart=null;}}
P.appendData=function(data){
 needArgs(arguments.length,1,'appendData');
 var t=cdText(this);
 cdSet(this,t,t.length,0,String(data));};
P.insertData=function(offset,data){
 needArgs(arguments.length,2,'insertData');
 var t=cdText(this),o=toULong(offset);
 cdCheck(this,o);
 cdSet(this,t,o,0,String(data));};
P.deleteData=function(offset,count){
 needArgs(arguments.length,2,'deleteData');
 var t=cdText(this),o=toULong(offset),c=toULong(count);
 cdCheck(this,o);
 if(o+c>t.length)c=t.length-o;
 cdSet(this,t,o,c,'');};
P.replaceData=function(offset,count,data){
 needArgs(arguments.length,3,'replaceData');
 var t=cdText(this),o=toULong(offset),c=toULong(count);
 cdCheck(this,o);
 if(o+c>t.length)c=t.length-o;
 cdSet(this,t,o,c,String(data));};

/* textContent is null on a document and on a doctype, and setting it to
 * null or leaving it out means the empty string, not the word "null". */
(function(){
 var d=Object.getOwnPropertyDescriptor(P,'textContent');
 if(!d||!d.get)return;
 Object.defineProperty(P,'textContent',{configurable:true,
  get:function(){
   var t=this.nodeType;
   if(t===9||t===10)return null;
   return d.get.call(this);},
  set:function(v){d.set.call(this,(v===null||v===undefined)?'':v);}});})();
D.textContent=null;

/* --- a doctype that is a node -------------------------------------------
 * createDocumentType handed back a plain object with a name on it, so
 * everything a doctype is asked for -- nodeName, nodeType, its owner --
 * was undefined.
 */
/* The parser's doctypes are node wrappers, and DocumentType.prototype is
 * theirs (vita/js/nodes.js puts Node under it): one made here, when the
 * bindings cannot make a node, has what it answers as its own, which
 * the node accessors it inherits would refuse. */
function DocumentType(name,publicId,systemId){
 var self=this;
 name=String(name);
 [['name',name],
  ['publicId',publicId===undefined?'':String(publicId)],
  ['systemId',systemId===undefined?'':String(systemId)],
  ['nodeName',name],['nodeType',10],['nodeValue',null],['textContent',null],
  ['childNodes',[]],['parentNode',null],['ownerDocument',D],
  ['before',noop],['after',noop],['replaceWith',noop],['remove',noop],
  ['cloneNode',function(){
   return new DocumentType(self.name,self.publicId,self.systemId);}],
  ['isEqualNode',function(o){
   return !!o&&o.nodeType===10&&o.name===self.name&&
    o.publicId===self.publicId&&o.systemId===self.systemId;}]
 ].forEach(function(p){shadowProp(self,p[0],p[1]);});}
function noop(){}
W.DocumentType=DocumentType;
/* a doctype the parser made is a node wrapper, not one of these */
try{Object.defineProperty(DocumentType,Symbol.hasInstance,{configurable:true,
 value:function(o){return !!o&&typeof o==='object'&&o.nodeType===10;}});}catch(e){}
/* the document's doctype node, or null when it has none, as a browser
   answers: it was always a made-up html doctype */
Object.defineProperty(D,'doctype',{configurable:true,
 get:function(){
  for(var n=D.firstChild;n;n=n.nextSibling)if(n.nodeType===10)return n;
  return null;}});
/* What the name may contain. Browsers are far looser here than the XML
   Name production reads: 1foo, @foo, ~ and } are all accepted, and only
   a character that could never appear in markup -- a space, an angle
   bracket, a quote -- is refused. The tests are the authority for this,
   not my reading of the grammar. */
var BAD_NAME=/[\s<>&"'\/=\u0000]/;
D.implementation.createDocumentType=function(qualifiedName,publicId,systemId){
 needArgs(arguments.length,3,'createDocumentType');
 var n=String(qualifiedName);
 if(n===''||BAD_NAME.test(n))throw new DOMException(
  'The string contains invalid characters.','InvalidCharacterError');
 var parts=n.split(':');
 if(parts.length>2||(parts.length===2&&(parts[0]===''||parts[1]==='')))
  throw new DOMException(
   'The qualified name provided has an invalid prefix.','NamespaceError');
 /* a real node, so a document can hold it and the tree methods work */
 var d=NV.__vitaCreateDoctype?NV.__vitaCreateDoctype.call(D,n,publicId,systemId):null;
 if(!d)return new DocumentType(n,publicId,systemId);
 /* it belongs to the document whose implementation made it; libdom's
    maker takes no document, so say so on the node itself */
 var owner=IMPL_OF.get(this)||(isDoc(this)?this:D);
 Object.defineProperty(d,'ownerDocument',{configurable:true,
  get:function(){return owner;}});
 return d;};

/* --- where before(), after() and replaceWith() put things ---------------
 * The reference point is the first sibling that is not itself one of the
 * nodes being inserted. Using the immediate sibling put an element that
 * was already there in the wrong place, because it was the reference and
 * the reference was about to move.
 */
function viableNext(node,nodes){
 var n=node.nextSibling;
 while(n&&nodes.indexOf(n)>=0)n=n.nextSibling;
 return n;}
function viablePrev(node,nodes){
 var n=node.previousSibling;
 while(n&&nodes.indexOf(n)>=0)n=n.previousSibling;
 return n;}
P.before=held(function(){
 var p=this.parentNode;
 if(!p)return;
 var n=toNodes(arguments),prev=viablePrev(this,n),f=D.createDocumentFragment(),i;
 /* into a fragment first: moving them out is what makes the reference
    point settle, and inserting one at a time against a reference that is
    itself moving put them in the wrong order. */
 for(i=0;i<n.length;i++)OWN_APPEND.call(f,n[i]);
 var ref=prev?prev.nextSibling:p.firstChild;
 if(ref)OWN_INSERT.call(p,f,ref);else OWN_APPEND.call(p,f);});
P.after=held(function(){
 var p=this.parentNode;
 if(!p)return;
 var n=toNodes(arguments),ref=viableNext(this,n),f=D.createDocumentFragment(),i;
 for(i=0;i<n.length;i++)OWN_APPEND.call(f,n[i]);
 if(ref)OWN_INSERT.call(p,f,ref);else OWN_APPEND.call(p,f);});
P.replaceWith=held(function(){
 var p=this.parentNode;
 if(!p)return;
 var n=toNodes(arguments),ref=viableNext(this,n),f=D.createDocumentFragment(),i;
 for(i=0;i<n.length;i++)OWN_APPEND.call(f,n[i]);
 if(this.parentNode===p)OWN_REMOVE.call(p,this);
 if(ref)OWN_INSERT.call(p,f,ref);else OWN_APPEND.call(p,f);});

/* --- what may go where ---------------------------------------------------
 * appendChild, insertBefore and replaceChild took anything they were
 * given. Inserting a node into its own descendant built a cycle the tree
 * walk then ran round for ever, and passing something that is not a node
 * at all did nothing quietly where a browser throws. The checks are the
 * specification's pre-insertion validity steps.
 */
function hierarchy(msg){return new DOMException(msg,'HierarchyRequestError');}
function isNode(v){return !!v&&typeof v==='object'&&typeof v.nodeType==='number';}
/* The message says what was passed as well as what was wanted: the
   value that reaches this from a minified bundle is the whole question,
   and a log that only says "not a Node" cannot answer it. */
function describe(v){
 var d;
 try{
  if(v===null)return 'null';
  if(v===undefined)return 'undefined';
  d=typeof v;
  if(d!=='object'&&d!=='function')return d+' '+String(v).slice(0,20);
  d='object';
  try{if(v.constructor&&v.constructor.name)d=String(v.constructor.name);}catch(e){}
  d+=' nodeType='+(typeof v.nodeType)+':'+v.nodeType;
  if(v.tagName!==undefined)d+=' tag='+v.tagName;
  if(v.nodeName!==undefined)d+=' name='+v.nodeName;
 }catch(e2){d='<unreadable>';}
 return d;}
function needNode(v,fn,which){
 if(!isNode(v))throw new TypeError(
  "Failed to execute '"+fn+"': parameter "+which+
  " is not of type 'Node'. Got "+describe(v)+".");}
/* A node cannot contain itself or anything it is inside. The climb is
   made in C where it can be (NV.__vitaIsAncestor): in JavaScript it took a
   wrapper per ancestor on every insertion. */
var nativeAncestor=null;
function isAncestor(a,n){
 if(nativeAncestor===null)nativeAncestor=
  typeof NV.__vitaIsAncestor==='function'?NV.__vitaIsAncestor:false;
 if(nativeAncestor){var r=nativeAncestor(a,n);if(r!==undefined)return r;}
 for(;n;n=n.parentNode)if(n===a)return true;
 return false;}
function containsNode(parent,node){return isAncestor(node,parent);}
var CAN_INSERT=NV.__vitaCanInsert;
var CAN_HAVE_CHILDREN={1:true,9:true,11:true};
/* What an insertBefore that threw NotFoundError was given, for the log
   (VitaSurf): which page code makes the call is in the stack, and what
   the nodes were tells whether it is the page's own mistake or a place
   where a shadow root being its host here put a node somewhere a
   browser would not. Tag names and node kinds only. */
var insertMisses=0;
function missName(n){
 if(!n)return 'nothing';
 var t=n.nodeType===1?'<'+n.tagName+'>':n.nodeType===3?'text':
  n.nodeType===8?'comment':n.nodeType===11?'fragment':'node '+n.nodeType;
 if(n.nodeType===1&&SH_ROOT(n))t+=' (a shadow host)';
 if(n.nodeType===11&&shadowHost(n))t='a shadow root';
 return t;}
function insertMiss(parent,node,child){
 if(++insertMisses>8)return;
 try{
  var p=child.parentNode,o=parent.renderOptions,why=[];
  if(o&&typeof o==='object'&&o.renderBefore===child)why.push('it is the renderBefore of the parent\'s Lit render');
  console.warn('insertBefore missed: putting '+missName(node)+' into '+
   missName(parent)+' before '+missName(child)+', which is '+
   (p?'in '+missName(p):'in nothing')+
   (child.isConnected===false?' and not in the page':'')+
   (why.length?'; '+why.join(', '):''));
 }catch(e){}}
function preInsert(parent,node,child,fn,replacing){
 needNode(node,fn,1);
 /* each type read once, a call into the bindings each (VitaSurf) */
 var pt=parent.nodeType,nt=node.nodeType;
 if(!CAN_HAVE_CHILDREN[pt])
  throw hierarchy('This node type does not support this method.');
 if(containsNode(parent,node))
  throw hierarchy('The new child element contains the parent.');
 if(child!==null&&child!==undefined&&child.parentNode!==parent){
  insertMiss(parent,node,child);
  throw new DOMException(
   'The node before which the new node is to be inserted is not a child '+
   'of this node.','NotFoundError');}
 if(nt===3&&pt===9)
  throw hierarchy('Nodes of type Text may not be inserted inside a Document.');
 if(nt===9||nt===2)
  throw hierarchy(nt===2?'Nodes of type Attr may not be inserted.':
                  'Nodes of type Document may not be inserted.');
 if(nt===10&&pt!==9)
  throw hierarchy('Nodes of type DocumentType may only be inserted inside '+
                  'a Document.');
 if(pt===9)documentRules(parent,node,child,replacing);}
/* What a document will hold: one element and one doctype, the doctype
   first. A fragment counts as the children it is about to contribute,
   and a node being replaced does not count against its own replacement. */
function countKids(parent,type,skip){
 var c=kidsOf(parent),n=0,i;
 for(i=0;i<c.length;i++)if(c[i]!==skip&&c[i].nodeType===type)n++;
 return n;}
function firstKid(parent,type,skip){
 var c=kidsOf(parent),i;
 for(i=0;i<c.length;i++)if(c[i]!==skip&&c[i].nodeType===type)return c[i];
 return null;}
function indexOfKid(parent,node){
 var c=kidsOf(parent),i;
 for(i=0;i<c.length;i++)if(c[i]===node)return i;
 return -1;}
function documentRules(parent,node,child,replacing){
 var skip=replacing||null,ref=replacing||child||null,
     elements=countKids(parent,1,skip),doctype=countKids(parent,10,skip),
     kids,i,e=0,t=0,at,de;
 if(node.nodeType===11){
  kids=kidsOf(node);
  for(i=0;i<kids.length;i++){
   if(kids[i].nodeType===1)e++;
   else if(kids[i].nodeType===3)t++;}
  if(t>0||e>1)
   throw hierarchy('A document may hold one element and no text.');
  if(e===0)return;}
 else if(node.nodeType!==1&&node.nodeType!==10)return;
 if(node.nodeType===10){
  if(doctype>0)
   throw hierarchy('A document may hold only one doctype.');
  /* the doctype must come before the document element */
  at=ref?indexOfKid(parent,ref):kidsOf(parent).length;
  de=firstKid(parent,1,skip);
  if(de&&(at<0||indexOfKid(parent,de)<at))
   throw hierarchy('A doctype may not follow the document element.');
  return;}
 /* an element, or a fragment holding exactly one */
 if(elements>0)
  throw hierarchy('A document may hold only one element.');
 if(child!==null&&child!==undefined&&child.nodeType===10)
  throw hierarchy('An element may not be inserted before the doctype.');
 if(ref){
  at=indexOfKid(parent,ref);
  de=firstKid(parent,10,skip);
  if(de&&at>=0&&indexOfKid(parent,de)>at)
   throw hierarchy('An element may not be inserted before the doctype.');}}
(function(){
 var append=P.appendChild,insert=P.insertBefore,replace=P.replaceChild,
     removeC=P.removeChild;
 P.appendChild=function(node){
  if(CAN_INSERT(this,node)!==true)preInsert(this,node,null,'appendChild');
  return append.call(this,node);};
 P.insertBefore=function(node,child){
  if(CAN_INSERT(this,node,child)!==true)
   preInsert(this,node,child===undefined?null:child,'insertBefore');
  return insert.call(this,node,child);};
 P.replaceChild=function(node,child){
  needNode(node,'replaceChild',1);
  needNode(child,'replaceChild',2);
  if(child.parentNode!==this)throw new DOMException(
   'The node to be replaced is not a child of this node.','NotFoundError');
  preInsert(this,node,null,'replaceChild',child);
  return replace.call(this,node,child);};
 P.removeChild=function(child){
  needNode(child,'removeChild',1);
  if(child.parentNode!==this)throw new DOMException(
   'The node to be removed is not a child of this node.','NotFoundError');
  return removeC.call(this,child);};
})();

/* --- instanceof, told apart ----------------------------------------------
 * Every interface name was the same constructor, so an anchor was an
 * HTMLInputElement and a DocumentFragment at the same time and nothing
 * that branches on instanceof could get the right answer. YouTube's
 * custom element polyfill takes a different path for a fragment than for
 * an element, and took the fragment one for everything.
 *
 * Each name gets its own function, still with Node.prototype as its
 * prototype -- a polyfill that patches HTMLAnchorElement.prototype is
 * still patching the one shared prototype, which is what the rest of
 * this file depends on -- and a hasInstance that asks what the node
 * actually is. HTMLElement itself stays CEBase, because a custom
 * element class extends it and would inherit any test put there.
 */
/* The node type and document position constants, which were missing
   from Node and from every node. Tests and pages alike write
   Node.TEXT_NODE rather than 3. */
var NODE_CONSTS={
 ELEMENT_NODE:1,ATTRIBUTE_NODE:2,TEXT_NODE:3,CDATA_SECTION_NODE:4,
 ENTITY_REFERENCE_NODE:5,ENTITY_NODE:6,PROCESSING_INSTRUCTION_NODE:7,
 COMMENT_NODE:8,DOCUMENT_NODE:9,DOCUMENT_TYPE_NODE:10,
 DOCUMENT_FRAGMENT_NODE:11,NOTATION_NODE:12,
 DOCUMENT_POSITION_DISCONNECTED:1,DOCUMENT_POSITION_PRECEDING:2,
 DOCUMENT_POSITION_FOLLOWING:4,DOCUMENT_POSITION_CONTAINS:8,
 DOCUMENT_POSITION_CONTAINED_BY:16,
 DOCUMENT_POSITION_IMPLEMENTATION_SPECIFIC:32};
function stampConsts(o){
 if(!o)return o;
 Object.keys(NODE_CONSTS).forEach(function(k){
  try{Object.defineProperty(o,k,{configurable:true,enumerable:true,
   value:NODE_CONSTS[k]});}catch(e){}});
 return o;}
stampConsts(P);
(function(){
 var NODE_TYPES=[1,2,3,4,7,8,9,10,11];
 /* Element is a global, and this loop replaces it, so hold the original
    to compare against or every name after the first is skipped. */
 var WAS=REAL.Element;
 /* The ones a page can construct directly. Everything else falls back
    to the custom element base, which refuses. */
 var MAKE={
  Text:function(d){return OWN_TEXT.call(D,d===undefined?'':String(d));},
  Comment:function(d){return D.createComment(d===undefined?'':String(d));},
  DocumentFragment:function(){return D.createDocumentFragment();},
  Document:function(){
   var d=NV.__vitaParseDocument?NV.__vitaParseDocument(''):null;
   if(d){var de=d.documentElement;if(de)OWN_REMOVE.call(d,de);return d;}
   return D.createDocumentFragment();}};
 /* What every interface built from one old constructor carries: its
    own properties, as one set of descriptors made once (VitaSurf); the
    node type constants are Node's, which each inherits from. Seventy interfaces copied them
    one call at a time, a few thousand calls on every page. */
 var CARRIED=[];
 function carried(from){
  var i,d,names,k;
  for(i=0;i<CARRIED.length;i++)if(CARRIED[i][0]===from)return CARRIED[i][1];
  d={};
  names=from?Object.getOwnPropertyNames(from):[];
  for(i=0;i<names.length;i++){k=names[i];
   if(k==='prototype'||k==='length'||k==='name'||k==='caller'||
      k==='arguments'||HAS.call(NODE_CONSTS,k))continue;
   d[k]=Object.getOwnPropertyDescriptor(from,k);}
  /* as an object that has them, which C copies onto each interface
     (__vitaCopyProps, vita/js/ifaces.c) without reading a descriptor
     object for each */
  d=Object.defineProperties({},d);
  CARRIED.push([from,d]);
  return d;}
 function iface(name,test,from,make){
  var F=make?function(a){needsNew(new.target,name);return make(a);}
            :function(){return ceConstruct(new.target,F,name);};
  /* the interface's own name: code reads constructor.name, and an
     anonymous function reports the empty string */
  try{Object.defineProperty(F,'name',{configurable:true,value:name});}catch(e){}
  F.prototype=P;
  /* keep whatever the old constructor carried */
  try{NV.__vitaCopyProps(F,carried(from));}
  catch(e){
   if(from)Object.getOwnPropertyNames(from).forEach(function(k){
    if(k==='prototype'||k==='length'||k==='name'||k==='caller'||
       k==='arguments')return;
    try{Object.defineProperty(F,k,
     Object.getOwnPropertyDescriptor(from,k));}catch(e2){}});}
  try{Object.defineProperty(F,Symbol.hasInstance,
   {configurable:true,value:test});}catch(e){}
  return F;}
 function ofType(types){
  /* in C when the bindings have it (VitaSurf) */
  if(typeof NV.__vitaNodeTypeTest==='function'){
   var mask=0;types.forEach(function(t){mask|=1<<t;});
   return NV.__vitaNodeTypeTest(mask);}
  return function(v){
   return !!v&&typeof v==='object'&&types.indexOf(v.nodeType)>=0;};}
 function ofTag(tags){
  tags=' '+tags+' ';
  return function(v){
   return !!v&&typeof v==='object'&&v.nodeType===1&&
    tags.indexOf(' '+v.tagName+' ')>=0;};}
 var byType={
  Node:NODE_TYPES,Element:[1],
  CharacterData:[3,4,7,8],Text:[3],Comment:[8],CDATASection:[4],
  ProcessingInstruction:[7],DocumentFragment:[11]};
 var byTag={
  SVGElement:' SVG CIRCLE CLIPPATH DEFS ELLIPSE FOREIGNOBJECT G IMAGE LINE '+
   'LINEARGRADIENT MARKER MASK PATH PATTERN POLYGON POLYLINE RADIALGRADIENT '+
   'RECT STOP SYMBOL TEXTPATH TSPAN USE ',
  SVGSVGElement:'SVG',
  HTMLAnchorElement:'A',HTMLAreaElement:'AREA',HTMLAudioElement:'AUDIO',
  HTMLBaseElement:'BASE',HTMLBodyElement:'BODY',HTMLBRElement:'BR',
  HTMLButtonElement:'BUTTON',HTMLCanvasElement:'CANVAS',HTMLDataElement:'DATA',
  HTMLDataListElement:'DATALIST',HTMLDetailsElement:'DETAILS',
  HTMLDialogElement:'DIALOG',HTMLDirectoryElement:'DIR',HTMLDivElement:'DIV',
  HTMLDListElement:'DL',
  HTMLEmbedElement:'EMBED',HTMLFieldSetElement:'FIELDSET',
  HTMLFontElement:'FONT',HTMLFormElement:'FORM',HTMLFrameElement:'FRAME',
  HTMLFrameSetElement:'FRAMESET',HTMLHeadElement:'HEAD',
  HTMLHeadingElement:'H1 H2 H3 H4 H5 H6',HTMLHRElement:'HR',
  HTMLHtmlElement:'HTML',HTMLIFrameElement:'IFRAME',HTMLImageElement:'IMG',
  HTMLInputElement:'INPUT',HTMLLabelElement:'LABEL',HTMLLegendElement:'LEGEND',
  HTMLLIElement:'LI',HTMLLinkElement:'LINK',HTMLMapElement:'MAP',
  HTMLMarqueeElement:'MARQUEE',HTMLMediaElement:'AUDIO VIDEO',
  HTMLMenuElement:'MENU',HTMLMetaElement:'META',HTMLMeterElement:'METER',
  HTMLModElement:'DEL INS',HTMLObjectElement:'OBJECT',HTMLOListElement:'OL',
  HTMLOptGroupElement:'OPTGROUP',HTMLOptionElement:'OPTION',
  HTMLOutputElement:'OUTPUT',HTMLParagraphElement:'P',HTMLParamElement:'PARAM',
  HTMLPictureElement:'PICTURE',HTMLPreElement:'PRE LISTING XMP',
  HTMLProgressElement:'PROGRESS',HTMLQuoteElement:'BLOCKQUOTE Q',
  HTMLScriptElement:'SCRIPT',HTMLSelectElement:'SELECT',HTMLSlotElement:'SLOT',
  HTMLSourceElement:'SOURCE',HTMLSpanElement:'SPAN',HTMLStyleElement:'STYLE',
  HTMLTableCaptionElement:'CAPTION',HTMLTableCellElement:'TD TH',
  HTMLTableColElement:'COL COLGROUP',HTMLTableElement:'TABLE',
  HTMLTableRowElement:'TR',HTMLTableSectionElement:'TBODY TFOOT THEAD',
  HTMLTemplateElement:'TEMPLATE',HTMLTextAreaElement:'TEXTAREA',
  HTMLTimeElement:'TIME',HTMLTitleElement:'TITLE',HTMLTrackElement:'TRACK',
  HTMLUListElement:'UL',HTMLVideoElement:'VIDEO'};
 /* for nodes.js, which gives each of these its own prototype */
 NV.__vitaByTag=byTag;NV.__vitaHtmlTags=HTML_TAGS;
 var k;
 for(k in byType)if(HAS.call(byType,k))if(W[k]===WAS||W[k]===CEBase)
  W[k]=iface(k,ofType(byType[k]),W[k],MAKE[k]);
 for(k in byTag)if(HAS.call(byTag,k))if(W[k]===WAS||W[k]===CEBase)
  W[k]=iface(k,ofTag(byTag[k]),W[k]);
 /* Which interface a node reports as its constructor. Every element
    shares one prototype here, so constructor came back the same for all
    of them -- code that reads el.constructor.name to tell a div from an
    input got one answer for both. Build the tag-to-interface map from
    the same table the instanceof tests use. */
 var BY_TAG={};
 for(k in byTag)if(HAS.call(byTag,k)){
  if(k==='SVGElement'||k==='SVGSVGElement')continue;
  /* the table's names are one space apart; the empty ones are skipped */
  byTag[k].split(' ').forEach(function(tag){
   if(tag&&!BY_TAG[tag])BY_TAG[tag]=k;});}
 var BY_TYPE={2:'Attr',3:'Text',4:'CDATASection',7:'ProcessingInstruction',
  8:'Comment',9:'HTMLDocument',10:'DocumentType',11:'DocumentFragment'};
 function nodeKind(n,t){
  return t!==1?t===11&&shadowHost(n)?'ShadowRoot':BY_TYPE[t]:
   BY_TAG[n.tagName]||(HTML_TAGS.indexOf(' '+n.tagName+' ')>=0?'HTMLElement'
                                                    :'HTMLUnknownElement');}
 Object.defineProperty(P,'constructor',{configurable:true,
  get:function(){
   var t,n;
   /* the prototype object itself is not a node, and reading its
      constructor must answer rather than throw (VitaSurf) */
   try{t=this.nodeType;}catch(e){return REAL.HTMLElement||REAL.Node;}
   if(t===undefined)return REAL.HTMLElement||REAL.Node;
   n=nodeKind(this,t);
   return (n&&W[n])||REAL.Node;},
  set:function(v){shadowProp(this,'constructor',v);}});
 /* What Object.prototype.toString says a node is (VitaSurf). It said
    [object Object] for every element, and code that tells a DOM node
    from a plain object, or an element from a window, by that string --
    React's and Sentry's among them -- took the wrong branch. The name
    is the constructor's; an SVG element gets its own interface's. */
 Object.defineProperty(P,Symbol.toStringTag,{configurable:true,
  get:function(){
   var t,ln,c;
   try{t=this.nodeType;}catch(e){return 'HTMLElement';}
   if(t===undefined)return 'HTMLElement';
   if(t===1&&this.namespaceURI===SVG_NS){
    ln=String(this.localName||'');
    return ln==='svg'?'SVGSVGElement':
     'SVG'+ln.charAt(0).toUpperCase()+ln.slice(1)+'Element';}
   /* a document with no window, a fragment: not by a name on the window */
   if(t!==1)return nodeKind(this,t)||'Node';
   try{c=this.constructor;}catch(e){c=null;}
   return (c&&c.name)||'Node';}});
 try{if(REAL.Document&&REAL.Document.prototype&&REAL.Document.prototype!==P)
  Object.defineProperty(REAL.Document.prototype,Symbol.toStringTag,
   {configurable:true,value:'HTMLDocument'});}catch(e){}
 /* An unknown element is one whose tag is not in the HTML vocabulary at
    all -- <section> and <strong> are plain HTMLElements, not unknown. */
 if(REAL.HTMLUnknownElement===WAS||REAL.HTMLUnknownElement===CEBase){
  W.HTMLUnknownElement=iface('HTMLUnknownElement',function(v){
   return !!v&&typeof v==='object'&&v.nodeType===1&&
    HTML_TAGS.indexOf(' '+v.tagName+' ')<0&&
    byTag.SVGElement.indexOf(' '+v.tagName+' ')<0;},REAL.HTMLUnknownElement);}
})();

W.HTMLCollection=HTMLCollection;W.NodeList=NodeList;

/* getElementsByTagName and friends, made live. The C side does the tree
   walk; the collection calls it again whenever it is read. */
(function(){
 /* The same collection for the same root and arguments, as browsers
    give (VitaSurf): document.getElementsByTagName('a') twice is one
    object in Chrome. Each call had made a new one, so its answer, kept
    until the tree changes, was walked for again at every call. */
 var COLL=typeof WeakMap==='function'&&typeof Map==='function'?new WeakMap():null,
     COLL_MAX=64;
 function collKey(m,args){
  var k=m,i;
  for(i=0;i<args.length;i++)k+='\u0001'+(args[i]===null?'\u0002':String(args[i]));
  return k;}
 function live(get,shapeOnly,m){
  return function(){
   var self=this,args=[].slice.call(arguments),byRoot=null,key,c;
   if(COLL!==null&&self!==null&&typeof self==='object'){
    try{key=collKey(m,args);}catch(e){key=null;}
    if(key!==null){
     byRoot=COLL.get(self);
     if(byRoot!==undefined&&(c=byRoot.get(key))!==undefined)return c;}}
   c=liveCollection(function(){
    return listOf(get.apply(self,args));},
    m==='getElementsByName'?NodeList.prototype:null,shapeOnly);
   if(key!=null&&byRoot!==null){
    if(byRoot===undefined){byRoot=new Map();COLL.set(self,byRoot);}
    else if(byRoot.size>=COLL_MAX)byRoot.clear();
    byRoot.set(key,c);}
   return c;};}
 /* a tag name never changes, so a tag's collection only moves with the
    tree; a class or a name moves with attribute writes too */
 ['getElementsByTagName','getElementsByClassName','getElementsByName',
  'getElementsByTagNameNS'].forEach(function(m){
  var shapeOnly=m.indexOf('TagName')>0;
  if(typeof P[m]==='function')P[m]=live(P[m],shapeOnly,m);
  if(typeof D[m]==='function')D[m]=live(D[m],shapeOnly,m);});
 /*
 * A DOM prototype chain with the shapes a framework looks for
 * (VitaSurf).
 *
 * Every interface here shares one prototype, so an element's immediate
 * prototype was Element.prototype itself. Svelte reads which properties
 * an element has a setter for by walking from the element up to
 * Element.prototype, and that walk ended before it saw anything: with
 * no setter found for disabled it fell back to setAttribute('disabled',
 * false), and a boolean attribute is true whatever its value, so every
 * field on an Immich login form was disabled and refused to be typed
 * into. The shared prototype is now the HTMLElement level, with an
 * Element, a Node and an EventTarget prototype above it, as a browser
 * has. The upper ones carry copies of the methods that belong to them,
 * so code that tests for a method on Element.prototype still finds it;
 * the copies are shadowed by the originals and nothing calls them.
 */
(function(){
 var ELEMENT_LEVEL=('setAttribute getAttribute removeAttribute hasAttribute '+
  'setAttributeNS getAttributeNS removeAttributeNS hasAttributeNS '+
  'getAttributeNames toggleAttribute matches closest querySelector '+
  'querySelectorAll getElementsByTagName getElementsByClassName '+
  'getBoundingClientRect getClientRects scrollIntoView attachShadow '+
  'insertAdjacentHTML insertAdjacentElement insertAdjacentText '+
  'requestFullscreen animate replaceChildren append prepend before '+
  'after remove '+
  'id className classList tagName attributes innerHTML outerHTML '+
  'children firstElementChild lastElementChild nextElementSibling '+
  'previousElementSibling childElementCount clientWidth clientHeight '+
  'clientTop clientLeft scrollTop scrollLeft scrollWidth scrollHeight '+
  'slot part shadowRoot namespaceURI localName prefix').split(' ');
 var NODE_LEVEL=('appendChild removeChild insertBefore replaceChild '+
  'cloneNode contains compareDocumentPosition hasChildNodes '+
  'normalize isEqualNode isSameNode lookupPrefix lookupNamespaceURI '+
  'getRootNode isDefaultNamespace '+
  /* the properties too: Svelte reads the firstChild and nextSibling
     getters off Node.prototype and calls them on every node it walks */
  'firstChild lastChild nextSibling previousSibling parentNode '+
  'parentElement childNodes nodeType nodeName nodeValue textContent '+
  'ownerDocument isConnected baseURI').split(' ');
 var EVENT_LEVEL='addEventListener removeEventListener dispatchEvent'.split(' ');
 function level(names){
  var o=Object.create(null);
  o=Object.create(Object.prototype);
  names.forEach(function(k){
   var d=Object.getOwnPropertyDescriptor(P,k);
   if(d)try{Object.defineProperty(o,k,d);}catch(e){}});
  return o;}
 try{
  var T=level(EVENT_LEVEL);
  var N=level(NODE_LEVEL);
  var E=level(ELEMENT_LEVEL);
  Object.setPrototypeOf(N,T);
  Object.setPrototypeOf(E,N);
  Object.setPrototypeOf(P,E);
  if(REAL.EventTarget)REAL.EventTarget.prototype=T;
  if(REAL.Node)REAL.Node.prototype=N;
  if(REAL.Element)REAL.Element.prototype=E;
  /* each interface's prototype names it, as a browser's does; a node
     still answers its own through P's constructor getter */
  [[T,REAL.EventTarget],[N,REAL.Node],[E,REAL.Element]].forEach(function(p){
   if(p[1])Object.defineProperty(p[0],'constructor',{configurable:true,
    writable:true,value:p[1]});});
  if(REAL.CharacterData)REAL.CharacterData.prototype=N;
 }catch(e){}
})();
/* The document as a node (VitaSurf). The page's document is a plain
 * object with its own methods, and it had none of the node ones:
 * childNodes, firstChild, appendChild, getRootNode. Home Assistant's
 * custom element registry polyfill calls getRootNode on it for every
 * element it upgrades, and every one of them failed. The node bindings
 * take the document object as the document node now, so it borrows
 * them; what a document answers differently is set here. */
(function(){
 ['appendChild','removeChild','insertBefore','replaceChild',
  'compareDocumentPosition','hasChildNodes','normalize','isEqualNode',
  'isSameNode','lookupPrefix','lookupNamespaceURI','isDefaultNamespace',
  'firstChild','lastChild','childNodes','getRootNode'].forEach(function(k){
  if(Object.prototype.hasOwnProperty.call(D,k))return;
  var d=Object.getOwnPropertyDescriptor(P,k);
  if(d)try{Object.defineProperty(D,k,d);}catch(e){}});
 [['parentNode',null],['parentElement',null],['nextSibling',null],
  ['previousSibling',null],['nodeValue',null],['ownerDocument',null],
  ['isConnected',true]].forEach(function(p){
  if(Object.prototype.hasOwnProperty.call(D,p[0]))return;
  try{Object.defineProperty(D,p[0],{configurable:true,
   get:function(){return p[1];}});}catch(e){}});
})();

 /* one collection a node, as [SameObject] has it (VitaSurf): each read
    of el.children made a new one, which walked the children again, and
    a loop reading root.children[i] walked them at every step */
 var KIDS=typeof WeakMap==='function'?new WeakMap():null;
 var kids=Object.getOwnPropertyDescriptor(P,'children');
 if(kids&&kids.get)Object.defineProperty(P,'children',{configurable:true,
  get:function(){
   var self=this,c=KIDS!==null&&self!==null&&typeof self==='object'?
    KIDS.get(self):undefined;
   if(c!==undefined)return c;
   c=liveCollection(function(){return listOf(kids.get.call(self));},
    null,true);
   if(KIDS!==null&&self!==null&&typeof self==='object')KIDS.set(self,c);
   return c;}});
 var dkids=Object.getOwnPropertyDescriptor(D,'children'),dkidsColl=null;
 if(dkids&&dkids.get)Object.defineProperty(D,'children',{configurable:true,
  get:function(){
   return dkidsColl||(dkidsColl=liveCollection(function(){
    return listOf(dkids.get.call(D));},null,true));}});
})();

/* The document's interfaces in a browser's order (VitaSurf). The page's
 * document carried every one of its methods and accessors itself, over
 * an empty HTMLDocument.prototype that Document.prototype was the same
 * object as, with no Node or EventTarget in the chain. So
 * Document.prototype.querySelector was undefined where a browser has a
 * function, and claude.ai's Cloudflare check, which reads it and hands
 * it to new Proxy, stopped on "Cannot create proxy with a non-object as
 * target". The chain is now document > HTMLDocument.prototype >
 * Document.prototype > Node.prototype > EventTarget.prototype, and what
 * the document had of its own is on Document.prototype, except location,
 * which a browser keeps on the document. State the prelude keeps on the
 * document, which cannot be reconfigured, stays where it is. */
(function(){
 var HD=Object.getPrototypeOf(D),N=REAL.Node&&REAL.Node.prototype;
 if(!N||!REAL.Document||HD===Object.prototype)return;
 var DP=Object.create(N);
 Object.defineProperty(DP,'constructor',{configurable:true,writable:true,
  value:REAL.Document});
 Object.defineProperty(DP,Symbol.toStringTag,{configurable:true,
  value:'Document'});
 Object.defineProperty(HD,Symbol.toStringTag,{configurable:true,
  value:'HTMLDocument'});
 /* what one with no window does of what the page's does with its own */
 var NOWIN={hasFocus(){return false;},execCommand(){return false;},
  queryCommandEnabled(){return false;},queryCommandIndeterm(){return false;},
  queryCommandState(){return false;},queryCommandSupported(){return false;},
  queryCommandValue(){return '';},caretPositionFromPoint(){return null;},
  caretRangeFromPoint(){return null;},elementFromPoint(){return null;},
  elementsFromPoint(){return [];},getSelection(){return null;},
  exitPointerLock(){},exitFullscreen(){
   return Promise.reject(new TypeError('Document not active'));},
  hasStorageAccess(){return Promise.resolve(false);},
  requestStorageAccess(){return Promise.reject(new DOMException(
   'requestStorageAccess: Cannot be used unless the document is fully active.','InvalidStateError'));}};
 /* an element's method of the name, whose open and clear are accessors that
    want an element */
 function methodOf(o,k){
  var d;
  if(Object.prototype.hasOwnProperty.call(NOWIN,k))return NOWIN[k];
  for(;o&&!d;o=Object.getPrototypeOf(o))d=Object.getOwnPropertyDescriptor(o,k);
  return d&&typeof d.value==='function'?d.value:undefined;}
 Reflect.ownKeys(D).forEach(function(k){
  if(k==='location')return;
  var d=Object.getOwnPropertyDescriptor(D,k);
  if(!d||!d.configurable)return;
  /* each acts on the document it is called on */
  if(typeof d.value==='function'&&typeof k==='string'&&k!=='constructor'&&NV.__vitaDocMethod)
   d.value=NV.__vitaDocMethod(D,d.value,methodOf(P,k),k);
  try{Object.defineProperty(DP,k,d);delete D[k];}catch(e){}});
 delete NV.__vitaDocMethod;
 /* Node.prototype's do for the document what these did */
 DOC_BASE=(Object.getOwnPropertyDescriptor(DP,'baseURI')||{}).get||null;
 Object.getOwnPropertyNames(N).forEach(function(k){
  if(k!=='constructor'&&Object.prototype.hasOwnProperty.call(DP,k))delete DP[k];});
 Object.setPrototypeOf(HD,DP);
 REAL.Document.prototype=DP;
})();

/* --- dedicated workers (VitaSurf) --------------------------------------
 * A worker is a realm of its own on the page's runtime, run by the same
 * scheduler as the page: messages cross between the two as clones, and
 * the worker has no document. The page's side is Worker below; the
 * worker's side is made by NV.__vitaBecomeWorker, which the page calls in
 * the new realm's own copy of this prelude, so everything it defines is
 * the worker's. qjs.c makes the realm (NV.__vitaWorkerNew), ends it
 * (NV.__vitaWorkerClose) and fetches for importScripts (NV.__vitaFetchSync).
 */
(function(){
 var NW=NV.__vitaWorkerNew,NC=NV.__vitaWorkerClose,FS=NV.__vitaFetchSync;
 ['__vitaWorkerNew','__vitaWorkerClose','__vitaFetchSync'].forEach(
  function(k){delete NV[k];});
 var geval=eval;
 function errorFields(err,where){
  var msg,file=where||'',line=0,col=0,m;
  try{msg=(err&&err.message!==undefined)?String(err.message):String(err);}
  catch(e){msg='Script error.';}
  if(err&&err.name&&msg.indexOf(err.name)!==0)msg=err.name+': '+msg;
  try{m=stackAt(err);
   if(m){file=m[0];line=m[1];col=m[2];}}catch(e){}
  return {message:'Uncaught '+msg,filename:file,lineno:line,colno:col};}

 /* the page's side */
 function Worker(url,options){
  if(!(this instanceof Worker))throw new TypeError(
   "Failed to construct 'Worker': Please use the 'new' operator, this DOM "+
   "object constructor cannot be called as a function.");
  if(arguments.length<1)throw new TypeError("Failed to construct 'Worker': "+
   '1 argument required, but only 0 present.');
  options=options||{};
  var me=this,type=options.type==='module'?'module':'classic',
   name=options.name===undefined?'':String(options.name),abs=scriptAt('Worker',url),st;
  st={dead:false,port:null,g:null};
  this.__vsWorker=st;
  /* a worker that could not start has no realm to keep */
  function fail(message){
   setTimeout(function(){
    if(st.dead)return;
    var ev=uaEvent(new REAL.ErrorEvent('error',{message:message,filename:abs,cancelable:true}));
    if(etFire(me,ev))console.error('Worker '+abs+': '+message);},0);}
  start(st,abs,name,type,false,{
   /* copied as it is sent, as what cannot be throws at the sender */
   message:function(data,transfer){
    if(st.dead)return;
    var d=NV.__vitaCloneFor(data,transfer);
    setTimeout(function(){if(!st.dead)
     etFire(me,uaEvent(new REAL.MessageEvent('message',d)));},0);},
   error:function(f){
    setTimeout(function(){
     if(st.dead)return;
     var ev=uaEvent(new REAL.ErrorEvent('error',{message:f.message,filename:f.filename,
      lineno:f.lineno,colno:f.colno,cancelable:true}));
     if(etFire(me,ev))console.error(f.message+' ('+f.filename+':'+
      f.lineno+')');},0);},
   close:function(){me.terminate();}},fail);}
 /* the address of a worker's script, which must be the page's own */
 function scriptAt(what,url){
  var abs;
  try{abs=new URL(String(url),D.baseURI).href;}
  catch(e){throw new DOMException("Failed to construct '"+what+"': The URL '"+
   url+"' is invalid.",'SyntaxError');}
  /* a worker's script is the page's own, or a blob or data: URL */
  if(!/^(blob|data):/i.test(abs)){
   var mine=new URL(D.baseURI),theirs=new URL(abs);
   if(theirs.protocol!==mine.protocol||
      (theirs.protocol!=='file:'&&theirs.origin!==mine.origin))
    throw new DOMException("Failed to construct '"+what+"': Script at '"+abs+
     "' cannot be accessed from origin '"+location.origin+"'.",'SecurityError');}
  return abs;}
 /* make a worker's realm and run its script there; failed is told of one
    that would not start */
 function start(st,abs,name,type,shared,owner,failed){
  var g=null,r0;
  function fail(message){
   if(st.g&&NC)NC(st.g);
   st.g=null;st.port=null;failed(message);}
  owner.blobText=function(u){
   var b=blobTable()[u];
   return b===undefined?null:(b._t!==undefined?b._t:String(b));};
  try{g=NW?NW():null;}catch(e){g=null;}
  /* the worker realm's own natives, which its page cannot see */
  var gn=g?NV.__vitaNativesOf(g):null;
  if(!gn||typeof gn.__vitaBecomeWorker!=='function'){
   fail('The worker could not be started');return;}
  st.g=g;
  st.port=gn.__vitaBecomeWorker(abs,name,type,owner,shared);
  if(type==='module'){st.port.runModule();return;}
  /* fetch does not read files; the fetch importScripts uses does */
  if(abs.indexOf('file:')===0){
   setTimeout(function(){
    var r=FS?FS(abs):null;
    if(st.dead)return;
    if(r&&r[0]>=200&&r[0]<300)st.port.run(r[1]);
    else fail("Failed to load the worker's script");},0);
   return;}
  /* the policy's say on it is a worker's, not a fetch's */
  if(!NV.__vitaPolicy('worker',abs,null)){setTimeout(function(){fail("Failed to load the worker's script");},0);return;}
  NV.__vitaOwnCode(true);
  try{r0=W.fetch(abs);}finally{NV.__vitaOwnCode(false);}
  r0.then(function(r){
   if(!r.ok)throw new Error('status '+r.status);
   return r.text();}).then(function(src){
   if(!st.dead)st.port.run(src);},function(){
   fail("Failed to load the worker's script");});}
 /* to another realm, whose refusal is made this one's own */
 function sendTo(on,f,message,transfer){
  try{f(message,transfer);}
  catch(e){throw e&&e.name==='DataCloneError'?new DOMException("Failed to execute 'postMessage' on '"+on+"': "+
   String(e.message).replace(/^Failed to execute [^:]*: /,''),'DataCloneError'):e;}}
 Worker.prototype=Object.create(EventTarget.prototype,
  {constructor:{value:Worker,writable:true,configurable:true}});
 handlersOn(Worker.prototype,'message messageerror error');
 Worker.prototype.postMessage=function(message,transfer){
  var st=this.__vsWorker;
  if(arguments.length<1)throw new TypeError("Failed to execute 'postMessage' on "+
   "'Worker': 1 argument required, but only 0 present.");
  if(st&&!st.dead&&st.port)sendTo('Worker',st.port.receive,message,transfer);};
 Worker.prototype.terminate=function(){
  var st=this.__vsWorker;
  if(!st||st.dead)return;
  st.dead=true;
  if(st.g&&NC)NC(st.g);
  st.g=null;st.port=null;};
 Object.defineProperty(Worker.prototype,Symbol.toStringTag,
  {configurable:true,value:'Worker'});
 W.Worker=Worker;

 /*
  * A worker of a name and an address that an origin's pages have between
  * them. It belongs to the page that started it, and goes with that page;
  * the others of its origin in this runtime find it there (__vitaPeers).
  */
 var sharedOnes=NV.__vitaSharedWorkers={};
 function SharedWorker(url,options){
  if(!(this instanceof SharedWorker))throw new TypeError(
   "Failed to construct 'SharedWorker': Please use the 'new' operator, this "+
   'DOM object constructor cannot be called as a function.');
  if(arguments.length<1)throw new TypeError("Failed to construct "+
   "'SharedWorker': 1 argument required, but only 0 present.");
  if(options===null||options===undefined||typeof options!=='object')
   options={name:options===undefined?'':String(options)};
  var me=this,type=options.type==='module'?'module':'classic',
   name=options.name===undefined?'':String(options.name),
   abs=scriptAt('SharedWorker',url),key=type+' '+abs+' '+name,ch=new REAL.MessageChannel(),
   st=sharedOnes[key];
  this.__vsWorkerPort=ch.port1;
  if(!st&&NV.__vitaPeers)NV.__vitaPeers().forEach(function(p){
   var o=!st&&p.__vitaSharedWorkers&&p.__vitaSharedWorkers[key];
   if(o&&!o.dead)st=o;});
  if(!st||st.dead){
   st=sharedOnes[key]={dead:false,port:null,g:null,failed:null,tell:[]};
   start(st,abs,name,type,true,{
    message:function(){},
    error:function(f){console.error(f.message+' ('+f.filename+':'+f.lineno+')');},
    close:function(){
     if(st.dead)return;
     st.dead=true;delete sharedOnes[key];
     if(st.g&&NC)NC(st.g);
     st.g=null;st.port=null;}},
    function(message){
     st.failed=message;st.dead=true;delete sharedOnes[key];
     st.tell.splice(0).forEach(function(f){f();});});}
  function told(){setTimeout(function(){etFire(me,uaEvent(new Event('error')));},0);}
  if(st.failed!==null)told();
  else{st.tell.push(told);if(st.port)st.port.connect(ch.port2);}}
 SharedWorker.prototype=Object.create(EventTarget.prototype,
  {constructor:{value:SharedWorker,writable:true,configurable:true},
   port:{get:function(){return this.__vsWorkerPort;},enumerable:true,configurable:true}});
 handlersOn(SharedWorker.prototype,'error');
 Object.defineProperty(SharedWorker.prototype,Symbol.toStringTag,
  {configurable:true,value:'SharedWorker'});
 W.SharedWorker=SharedWorker;

 /* the worker's side, called by the page in this realm */
 NV.__vitaBecomeWorker=function(url,name,type,owner,shared){
  delete NV.__vitaBecomeWorker;
  /* the page's object URLs are in the page's table, not this realm's */
  var ownLocal=NV.__vitaLocalModule;
  NV.__vitaLocalModule=function(m){
   var t=ownLocal(m);
   if(t===null&&String(m).indexOf('blob:')===0)t=owner.blobText(String(m));
   return t===undefined?null:t;};
  var started=false,queue=[],closing=false,reporting=false,u=new URL(url);
  /* what a worker's global does not have */
  ['document','window','parent','top','frames','frameElement','opener',
   'localStorage','sessionStorage','alert','confirm','prompt','print','open',
   'history','customElements','SharedWorker','external','screen',
   'visualViewport','scrollX','scrollY','innerWidth','innerHeight',
   'outerWidth','outerHeight','pageXOffset','pageYOffset'
  ].forEach(function(k){
   try{delete W[k];}catch(e){}
   if(k in W)try{Object.defineProperty(W,k,{value:undefined,
    configurable:true,writable:true});}catch(e){}});
  /* where it is */
  function WorkerLocation(){throw new TypeError('Illegal constructor');}
  var loc=Object.create(WorkerLocation.prototype);
  ['href','origin','protocol','host','hostname','port','pathname','search',
   'hash'].forEach(function(k){
   var v=u[k],d=Object.getOwnPropertyDescriptor({get [k](){
    if(this!==loc)throw new TypeError('Illegal invocation');
    return v;}},k);
   Object.defineProperty(WorkerLocation.prototype,k,d);});
  WorkerLocation.prototype.toString={toString(){return this.href;}}.toString;
  Object.defineProperty(WorkerLocation.prototype,Symbol.toStringTag,{configurable:true,value:'WorkerLocation'});
  Object.defineProperty(WorkerLocation.prototype,'constructor',{enumerable:false});
  Object.defineProperty(W,'WorkerLocation',{value:WorkerLocation,writable:true,configurable:true});
  /* a worker's own, which a window does not have (interfaces.js) */
  if(NV.__vitaOrig&&NV.__vitaOrig.FileReaderSync)
   Object.defineProperty(W,'FileReaderSync',{value:NV.__vitaOrig.FileReaderSync,
    writable:true,enumerable:false,configurable:true});
  /* window.location cannot be redefined; what its getter hands back can */
  NV.__vitaSetLocation(loc);
  Object.defineProperty(D,'baseURI',{configurable:true,
   get:function(){return url;}});
  /* not the window's, which the browser keeps; a script can replace it */
  Object.defineProperty(W,'name',{value:name,writable:true,enumerable:true,
   configurable:true});
  /* its scope's interfaces */
  /* its navigator is of an interface of its own */
  (function(){
   var NP=Object.getPrototypeOf(W.navigator);
   function WorkerNavigator(){throw new TypeError('Illegal constructor');}
   WorkerNavigator.prototype=NP;
   Object.defineProperty(NP,'constructor',{value:WorkerNavigator,writable:true,configurable:true});
   Object.defineProperty(NP,Symbol.toStringTag,{value:'WorkerNavigator',configurable:true});
   Object.defineProperty(W,'WorkerNavigator',{value:WorkerNavigator,writable:true,configurable:true});
   try{delete W.Navigator;}catch(e){}})();
  var scopeName=shared?'SharedWorkerGlobalScope':'DedicatedWorkerGlobalScope';
  function WorkerGlobalScope(){throw new TypeError('Illegal constructor');}
  var Scope={[scopeName]:function(){throw new TypeError('Illegal constructor');}}[scopeName];
  WorkerGlobalScope.prototype=Object.create(REAL.EventTarget.prototype);
  WorkerGlobalScope.prototype.constructor=WorkerGlobalScope;
  Scope.prototype=Object.create(WorkerGlobalScope.prototype);
  Scope.prototype.constructor=Scope;
  Object.defineProperty(Scope.prototype,Symbol.toStringTag,
   {configurable:true,value:scopeName});
  Object.defineProperty(WorkerGlobalScope.prototype,Symbol.toStringTag,
   {configurable:true,value:'WorkerGlobalScope'});
  [[WorkerGlobalScope,'WorkerGlobalScope'],[Scope,scopeName]].forEach(function(c){
   Object.defineProperty(c[0].prototype,'constructor',{enumerable:false});
   Object.defineProperty(W,c[1],{value:c[0],writable:true,configurable:true});});
  Object.setPrototypeOf(WorkerGlobalScope,REAL.EventTarget);
  Object.setPrototypeOf(Scope,WorkerGlobalScope);
  /* the global's prototype cannot be changed here, so the global
     answers instanceof and toString for both itself */
  try{Object.setPrototypeOf(W,Scope.prototype);}catch(e){}
  if(Object.getPrototypeOf(W)!==Scope.prototype){
   [WorkerGlobalScope,Scope].forEach(function(C){
    Object.defineProperty(C,Symbol.hasInstance,{configurable:true,
     value:function(v){return v===W||Object.prototype.isPrototypeOf.call(
      C.prototype,v);}});});
   Object.defineProperty(W,Symbol.toStringTag,{configurable:true,
    value:scopeName});}
  /* its events: an error it does not handle goes to its Worker */
  NV.__vitaReportError=function(err,where){
   var f=errorFields(err,where||url),ev;
   if(reporting){console.error(f.message);return;}
   reporting=true;
   try{
    ev=uaEvent(new REAL.ErrorEvent('error',{message:f.message,filename:f.filename,
     lineno:f.lineno,colno:f.colno,error:err,cancelable:true}));
    if(etFire(W,ev))owner.error(f);}
   finally{reporting=false;}};
  /* and what is sent to the window is sent to it: a rejection's */
  sendWindow=function(e){return etFire(W,e);};
  /* the global's listeners are the prelude's own, where a window's are
     the bindings'; the methods are EventTarget.prototype's */
  ['addEventListener','removeEventListener','dispatchEvent'].forEach(function(k){
   delete W[k];
   if(NV.__vitaWindowTarget)NV.__vitaWindowTarget[k]=ET_OWN[k];});
  if(shared){
   try{delete W.postMessage;}catch(e){}
   if('postMessage' in W)Object.defineProperty(W,'postMessage',{value:undefined,
    configurable:true,writable:true});
   handlersOn(W,'connect');}
  else W.postMessage={postMessage(message){
   if(arguments.length<1)throw new TypeError("Failed to execute 'postMessage'"+
    " on 'DedicatedWorkerGlobalScope': 1 argument required, but only 0 present.");
   if(!closing)sendTo('DedicatedWorkerGlobalScope',owner.message,message,arguments[1]);}}.postMessage;
  W.close={close(){if(closing)return;closing=true;owner.close();}}.close;
  W.importScripts={importScripts(){
   var i,abs,src,r;
   for(i=0;i<arguments.length;i++){
    try{abs=new URL(String(arguments[i]),url).href;}
    catch(e){throw new DOMException("Failed to execute 'importScripts' on "+
     "'WorkerGlobalScope': The URL '"+arguments[i]+"' is invalid.",'SyntaxError');}
    if(abs.indexOf('blob:')===0)src=owner.blobText(abs);
    else if(abs.indexOf('data:')===0){
     var c=abs.indexOf(','),head=abs.slice(5,c),body=abs.slice(c+1);
     src=/;base64$/i.test(head)?atob(decodeURIComponent(body)):
      decodeURIComponent(body);}
    else if(typeof pre[abs]==='string'){src=pre[abs];delete pre[abs];}
    else{r=FS?FS(abs):null;src=r&&r[0]>=200&&r[0]<300?r[1]:null;}
    if(src===null||src===undefined)throw new DOMException(
     "Failed to execute 'importScripts' on 'WorkerGlobalScope': The script at '"+
     abs+"' failed to load.",'NetworkError');
    (NV.__vitaOwnCode('text'),geval(src));}}}.importScripts;
  /*
   * importScripts waits for its scripts, and here a worker runs on the
   * page's own thread, so its fetch held the whole browser for a round
   * trip: Twitch's worker 966 ms and Pinterest's 2202 ms in build 765's
   * log. The scripts a worker's code names in a string are fetched
   * before it starts, as are those they name in turn, and the worker
   * runs once they are in; the call finds them waiting. One named any
   * other way is still fetched when it is called.
   */
  var pre={};
  function named(src){
   var out=[],m,a,re=/\bimportScripts\s*\(([^)]*)\)/g,
    lit=/(['"])((?:\\.|(?!\1)[^\\\r\n])*)\1/g;
   while((m=re.exec(src))!==null){
    lit.lastIndex=0;
    while((a=lit.exec(m[1]))!==null){
     try{out.push(new URL(a[2].replace(/\\(.)/g,'$1'),url).href);}catch(e){}}}
   return out;}
  function prefetch(src,depth,done){
   var list=depth>3?[]:named(src).filter(function(u,i,l){
    return /^https?:/i.test(u)&&!(u in pre)&&l.indexOf(u)===i;}),left=list.length;
   function fin(){if(--left===0)done();}
   if(!left){done();return;}
   list.forEach(function(u){
    pre[u]=null;
    /* a worker's scripts are not what connect-src is about */
    NV.__vitaOwnCode(true);
    var id=NV.__vitaFetch(u,'GET',[],null,0,function(status,h,bytes,err){
     var t=null;
     if(!err&&status>=200&&status<300)
      try{t=new REAL.TextDecoder().decode(bytes);}catch(e){t=null;}
     if(t===null){delete pre[u];fin();return;}
     pre[u]=t;prefetch(t,depth+1,fin);});
    NV.__vitaOwnCode(false);
    if(!id){delete pre[u];fin();}});}
  function deliver(d){
   setTimeout(function(){
    if(!closing)etFire(W,uaEvent(new REAL.MessageEvent(shared?'connect':'message',d)));},0);}
  /*
   * What a worker has of what a window has (VitaSurf): the interfaces
   * browsers have in one, and no others, and of the rest what is WORKER_OWN's
   * on the global and WORKER_SCOPE's on WorkerGlobalScope.prototype. All of a
   * window's 700 had been there, HTMLElement, Image and getComputedStyle with
   * them, by which a script tells where it is.
   */
  function shape(SP){
   var KEEP=Object.create(null),WEB=('AbortController AbortSignal Blob BroadcastChannel ByteLengthQueuingStrategy '+
    'Cache CacheStorage CanvasGradient CanvasPattern CloseEvent CompressionStream '+
    'CountQueuingStrategy Crypto CryptoKey CustomEvent DOMException DOMMatrix '+
    'DOMMatrixReadOnly DOMPoint DOMPointReadOnly DOMQuad DOMRect DOMRectReadOnly '+
    'DOMStringList DecompressionStream DedicatedWorkerGlobalScope ErrorEvent '+
    'Event EventSource EventTarget File FileList FileReader FileReaderSync '+
    'FontFace FontFaceSet FontFaceSetLoadEvent FormData Headers IDBCursor '+
    'IDBCursorWithValue IDBDatabase IDBFactory IDBIndex IDBKeyRange '+
    'IDBObjectStore IDBOpenDBRequest IDBRequest IDBTransaction '+
    'IDBVersionChangeEvent ImageBitmap ImageBitmapRenderingContext ImageData Lock '+
    'LockManager MediaCapabilities MessageChannel MessageEvent '+
    'MessagePort NetworkInformation Notification OffscreenCanvas '+
    'OffscreenCanvasRenderingContext2D Path2D Performance PerformanceEntry '+
    'PerformanceMark PerformanceMeasure PerformanceObserver '+
    'PerformanceObserverEntryList PerformanceResourceTiming PermissionStatus '+
    'Permissions ProgressEvent PromiseRejectionEvent QuotaExceededError '+
    'ReadableByteStreamController ReadableStream ReadableStreamBYOBReader '+
    'ReadableStreamBYOBRequest ReadableStreamDefaultController '+
    'ReadableStreamDefaultReader Request Response Scheduler '+
    'SecurityPolicyViolationEvent SharedWorkerGlobalScope StorageManager '+
    'StylePropertyMapReadOnly SubtleCrypto TaskController TaskPriorityChangeEvent '+
    'TaskSignal TextDecoder TextDecoderStream TextEncoder TextEncoderStream '+
    'TextMetrics TransformStream TransformStreamDefaultController TrustedHTML '+
    'TrustedScript TrustedScriptURL TrustedTypePolicy TrustedTypePolicyFactory '+
    'URL URLSearchParams UserActivation WebSocket Worker WorkerGlobalScope '+
    'WorkerLocation WorkerNavigator WritableStream '+
    'WritableStreamDefaultController WritableStreamDefaultWriter XMLHttpRequest '+
    'XMLHttpRequestEventTarget XMLHttpRequestUpload '+
    /* the language's own */
    'AggregateError Array ArrayBuffer AsyncDisposableStack Atomics BigInt '+
    'BigInt64Array BigUint64Array Boolean DataView Date DisposableStack Error '+
    'EvalError FinalizationRegistry Float16Array Float32Array Float64Array '+
    'Function Infinity Int16Array Int32Array Int8Array Intl Iterator JSON Map '+
    'Math NaN Number Object Promise Proxy RangeError ReferenceError Reflect '+
    'RegExp Set SharedArrayBuffer String SuppressedError Symbol SyntaxError '+
    'TypeError URIError Uint16Array Uint32Array Uint8Array Uint8ClampedArray '+
    'WeakMap WeakRef WeakSet WebAssembly decodeURI decodeURIComponent encodeURI '+
    'encodeURIComponent escape eval globalThis isFinite isNaN parseFloat parseInt '+
    'undefined unescape'),
    OWN=shared?'close console name onconnect':
     'cancelAnimationFrame close console name onmessage onmessageerror postMessage requestAnimationFrame',
    SCOPE='atob btoa caches clearInterval clearTimeout createImageBitmap crossOriginIsolated '+
     'crypto fetch importScripts indexedDB isSecureContext location navigator onerror '+
     'onlanguagechange onoffline ononline onrejectionhandled onunhandledrejection origin '+
     'performance queueMicrotask reportError scheduler self setInterval setTimeout '+
     'structuredClone trustedTypes',
    PAGE=Object.create(null),NP=Object.getPrototypeOf(W.navigator),
    PP=W.performance&&Object.getPrototypeOf(W.performance);
   function drop(){Object.getOwnPropertyNames(W).forEach(function(k){
    if(PAGE[k])try{delete W[k];}catch(e){}});}
   (WEB+' '+OWN).split(' ').forEach(function(k){KEEP[k]=1;});
   SCOPE.split(' ').forEach(function(k){KEEP[k]=2;});
   Object.getOwnPropertyNames(W).forEach(function(k){
    var d=KEEP[k];
    if(d===1)return;
    if(d===undefined){PAGE[k]=true;try{delete W[k];}catch(e){}return;}
    /* one whose unit has not run stays where that will look for it */
    if(NV.__vitaIsLazy&&NV.__vitaIsLazy(W,k))return;
    d=Object.getOwnPropertyDescriptor(W,k);
    if(!d||!d.configurable)return;
    d.enumerable=true;if('value' in d)d.writable=true;
    Object.defineProperty(SP,k,d);delete W[k];});
   /* an attribute is an accessor to a script that asks */
   NV.__vitaDescribe(SP,function(d,k){
    if(typeof k!=='string'||!('value' in d)||typeof d.value==='function')return undefined;
    var v=d.value,a=Object.getOwnPropertyDescriptor({get [k](){return this===W||this===undefined?W[k]:v;}},k);
    return {get:a.get,set:undefined,enumerable:true,configurable:true};});
   Object.getOwnPropertyNames(NP).forEach(function(k){
    if((' appCodeName appName appVersion connection constructor deviceMemory gpu hardwareConcurrency '+
      'language languages locks mediaCapabilities onLine permissions platform product storage '+
      'userAgent userAgentData globalPrivacyControl ').indexOf(' '+k+' ')<0)delete NP[k];});
   /* what a unit that runs later puts back */
   NV.__vitaUnitRun=drop;
   if(PP)['timing','navigation','eventCounts','interactionCount'].forEach(function(k){delete PP[k];});}
  function begin(){started=true;queue.splice(0).forEach(deliver);}
  shape(WorkerGlobalScope.prototype);
  return {
   receive:function(message,transfer){
    if(closing)return;
    message=NV.__vitaCloneFor(message,transfer);
    if(started)deliver(message);else queue.push(message);},
   /* a page's end of a new channel to a shared worker */
   connect:function(port){
    if(closing)return;
    var d=NV.__vitaCloneFor(null,[port]);
    d.source=d.ports[0];
    if(started)deliver(d);else queue.push(d);},
   run:function(src){
    prefetch(src,0,function(){
     setTimeout(function(){
      try{(NV.__vitaOwnCode('text'),geval(src));}catch(e){NV.__vitaReportError(e,url);}
      begin();},0);});},
   runModule:function(){
    setTimeout(function(){
     /* through the helper that waits for a module to arrive, as a
        page's own import() does */
     NV.__vitaImport(url,url).then(begin,function(e){
      NV.__vitaReportError(e,url);begin();});},0);}};};
})();
/* The platform's other objects keep what they hold the same way
 * (VitaSurf): their attributes are their interface's, on the prototype,
 * and the prelude's own fields are out of sight, as a browser's
 * internal slots are, so Object.keys, for-in and JSON.stringify of
 * one find what they find in Chrome. */
(function(){
 function slots(C,shown){
  if(typeof C==='function'&&C.prototype)eventSlots(C.prototype,shown,true);}
 NV.__vitaHideSlots=slots;
 /* a singleton the prelude made as a plain object, its members moved to
    its interface's prototype: methods and accessors as they are, values
    as accessors over its own hidden ones */
 function protoize(o,C){
  if(!o||typeof C!=='function'||!C.prototype)return;
  var p=C.prototype,vals=[];
  Reflect.ownKeys(o).forEach(function(k){
   var d=Object.getOwnPropertyDescriptor(o,k);
   if(!d||!d.configurable||Object.prototype.hasOwnProperty.call(p,k))return;
   delete o[k];
   if('value' in d&&typeof d.value!=='function'){
    if(typeof k==='string')eventSlots(p,[k],true);
    vals.push([k,d.value]);return;}
   d.enumerable=typeof k==='string';
   Object.defineProperty(p,k,d);});
  Object.setPrototypeOf(o,p);
  vals.forEach(function(kv){o[kv[0]]=kv[1];});}
 /* an object made before its interface's slots were, its fields moved
    into them */
 function reslot(o,names){
  if(o)names.forEach(function(k){
   if(!Object.prototype.hasOwnProperty.call(o,k))return;
   var v=o[k];delete o[k];o[k]=v;});}
 protoize(W.customElements,REAL.CustomElementRegistry);
 protoize(D.implementation,REAL.DOMImplementation);
 slots(REAL.XPathResult,['resultType','numberValue','stringValue','booleanValue',
  'singleNodeValue','invalidIteratorState','snapshotLength']);
 slots(REAL.IntersectionObserver,['root','rootMargin','scrollMargin','thresholds',
  'delay','trackVisibility']);
 slots(REAL.AbortSignal,['aborted','reason']);
 slots(REAL.AbortController,['signal']);
 slots(REAL.TextDecoder,['encoding','fatal','ignoreBOM']);
 slots(REAL.Touch,['identifier','target','screenX','screenY','clientX','clientY',
  'pageX','pageY','radiusX','radiusY','rotationAngle','force','altitudeAngle',
  'azimuthAngle','touchType']);
 slots(REAL.MessageChannel,['port1','port2']);
 slots(REAL.Blob,['type']);
 slots(REAL.File,['name','lastModified','webkitRelativePath']);
 slots(REAL.XMLHttpRequest,['readyState','status','statusText','responseType',
  'responseURL','timeout','withCredentials','upload']);
 /* a type there is, and none once the answer comes */
 (function(P){
  var d=Object.getOwnPropertyDescriptor(P,'responseType'),set=d&&d.set;
  if(!set)return;
  d.set=function(v){
   v=String(v);
   if(['','arraybuffer','blob','document','json','text'].indexOf(v)<0)return;
   if(this.readyState>=3)throw new DOMException("Failed to set the 'responseType' property on 'XMLHttpRequest': The response type cannot be set if the object's state is LOADING or DONE.",'InvalidStateError');
   set.call(this,v);};
  Object.defineProperty(P,'responseType',d);})(REAL.XMLHttpRequest.prototype);
 slots(REAL.Attr,['name','localName','prefix','namespaceURI','specified']);
 /* an Attr is a Node, as the DOM has it, with no parent, siblings or
    children, its own root, and its element's namespaces (VitaSurf):
    YouTube's web components polyfill walks the document with
    createTreeWalker, whose check for a node had refused it */
 (function(){
  var AP=REAL.Attr&&REAL.Attr.prototype,NP=REAL.Node&&REAL.Node.prototype,KIDS=new WeakMap();
  if(!AP||!NP)return;
  Object.setPrototypeOf(AP,NP);
  function get(k,f){Object.defineProperty(AP,k,{configurable:true,enumerable:true,get:f});}
  function val(k,f){Object.defineProperty(AP,k,{configurable:true,enumerable:true,writable:true,value:f});}
  function none(){return null;}
  get('nodeType',function(){return 2;});
  get('nodeName',function(){return this.name;});
  ['parentNode','parentElement','firstChild','lastChild','previousSibling',
   'nextSibling'].forEach(function(k){get(k,none);});
  get('childNodes',function(){
   var l=KIDS.get(this);
   if(!l){l=liveNodeList(function(){return [];});KIDS.set(this,l);}
   return l;});
  get('isConnected',function(){return false;});
  get('baseURI',function(){return D.baseURI;});
  val('hasChildNodes',function(){return false;});
  val('getRootNode',function(){return this;});
  val('contains',function(o){return o===this;});
  val('isSameNode',function(o){return o===this;});
  val('normalize',function(){});
  val('cloneNode',function(){
   var a=new Attr(null,this.name,this.value);
   a.namespaceURI=this.namespaceURI;a.localName=this.localName;
   a.prefix=this.prefix;
   return a;});
  function refuse(){
   throw new DOMException("Failed to execute 'appendChild' on 'Node': "+
    "This node type does not support this method.",'HierarchyRequestError');}
  val('appendChild',refuse);
  val('insertBefore',function(){refuse();});
  val('replaceChild',function(){refuse();});
  val('removeChild',function(){
   throw new DOMException("Failed to execute 'removeChild' on 'Node': The "+
    "node to be removed is not a child of this node.",'NotFoundError');});
  val('lookupNamespaceURI',function(p){
   var e=this.ownerElement;return e?e.lookupNamespaceURI(p):null;});
  val('lookupPrefix',function(ns){
   var e=this.ownerElement;return e?e.lookupPrefix(ns):null;});
  val('isDefaultNamespace',function(ns){
   if(ns==='')ns=null;
   return this.lookupNamespaceURI(null)===(ns===undefined?null:ns);});
  Object.defineProperty(AP,Symbol.toStringTag,{configurable:true,value:'Attr'});
  /* what is Node's is Node.prototype's alone, as in a browser, and each of
     them asks here when it is called on what is not a node of the document's
     (of_attr, qjs.c) */
  var OF=Object.create(null),has=Object.prototype.hasOwnProperty;
  Object.getOwnPropertyNames(NP).forEach(function(k){
   var d=Object.getOwnPropertyDescriptor(AP,k);
   if(!d||k==='constructor')return;
   OF[k]=d;delete AP[k];});
  NV.__vitaAttrNode=function(k,how,v){
   var d=OF[k];
   if(!d||!has.call(this,'_v'))throw new TypeError('Illegal invocation');
   return how===0?d.get.call(this):how===1?d.set&&d.set.call(this,v):
    d.value.call(this,v);};
 })();
 slots(REAL.CSSRule,['parentRule','parentStyleSheet']);
 slots(REAL.CSSStyleSheet,['ownerNode','ownerRule','parentStyleSheet',
  'type','href','title']);
 slots(REAL.MutationRecord,['type','target','addedNodes','removedNodes',
  'previousSibling','nextSibling','attributeName','attributeNamespace',
  'oldValue']);
 slots(REAL.Blob,['type']);
})();
})();
