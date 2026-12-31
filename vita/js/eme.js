/* --- Encrypted Media Extensions (VitaSurf) --------------------------------
 *
 * The W3C Encrypted Media Extensions with the one key system every
 * implementation has, Clear Key (org.w3.clearkey), a unit of the prelude
 * run the first time a page asks for a key system, sets a MediaKeys or
 * appends an encrypted stream (lazy.js). A session's licence request is
 * the key IDs of the init data, and its licence a JSON Web Key set, as
 * the specification's Clear Key section has them; the keys go to the
 * Media Source attached to each element that holds the MediaKeys
 * (__vitaMseKey), which decrypts ISO Common Encryption's cenc and cbcs
 * samples as they are appended or once the key comes (vita/media/cenc.c).
 * A key goes nowhere else. Sessions are temporary: nothing is kept.
 */
(function(){
var W=window;
var EL=NV.__vitaEmeEl,mseKey=NV.__vitaMseKey;
if(!EL||typeof mseKey!=='function')return;
var ua=NV.__vitaUaEvent||function(e){return e;};
var defH=NV.__vitaDefineHandlers||function(){};
var task=NV.__vitaQueueTask||function(f){Promise.resolve().then(f);};
var ET=REAL.EventTarget,EV=REAL.Event;
var S=new WeakMap();		/* each object's own state */
var CLEARKEY='org.w3.clearkey';
var WIDEVINE='com.widevine.alpha';
var INIT_TYPES=['cenc','keyids'];
/* a CDM instance's key statuses, as cdm::KeyStatus has them */
var KEYSTATUS=['usable','internal-error','expired','output-restricted',
 'output-downscaled','status-pending','released'];
/* MediaKeysPolicy's versions in cdm::HdcpVersion's order, none first */
var HDCP=['','1.0','1.1','1.2','1.3','1.4','2.0','2.1','2.2','2.3'];
function widevineOn(){
 return typeof NV.__vitaCdmAvailable==='function'&&NV.__vitaCdmAvailable();}
function cdmFail(r){
 var names=['TypeError','NotSupportedError','InvalidStateError',
  'QuotaExceededError'];
 var n=r&&typeof r.exception==='number'?(names[r.exception]||'InvalidStateError'):
  'InvalidStateError';
 return ex(n,(r&&r.error)||'Widevine failed');
}
var SCHEMES=['cenc','cbcs','cbcs-1-9'];
/* the Common PSSH box's system ID (ISO/IEC 23001-7), whose version 1
   lists the key IDs */
var COMMON=[0x10,0x77,0xef,0xec,0xc0,0xb2,0x4d,0x02,0xac,0xe3,0x3c,0x1e,
 0x52,0xe2,0xfb,0x4b];

/* ---- WebIDL ---- */
function ex(name,msg){return new REAL.DOMException(msg,name);}
function fail(iface,op,msg){
 return new TypeError("Failed to execute '"+op+"' on '"+iface+"': "+msg);}
function self(o,iface){
 var s=S.get(o);
 if(!s||!s.is[iface])throw new TypeError('Illegal invocation');
 return s;}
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
/* a promise that runs its body as WebIDL's operation does: a throw is
   its rejection */
function attempt(f){
 try{return Promise.resolve(f());}catch(e){return Promise.reject(e);}}
/* a BufferSource's bytes, copied */
function bytesOf(v){
 if(v instanceof ArrayBuffer)return new Uint8Array(v.slice(0));
 if(ArrayBuffer.isView(v))
  return new Uint8Array(v.buffer.slice(v.byteOffset,v.byteOffset+v.byteLength));
 return null;}
function isBuffer(v){return v instanceof ArrayBuffer||ArrayBuffer.isView(v);}
function seq(v,iface,op,what){
 if(v===undefined)return undefined;
 if(v===null||typeof v!=='object'||typeof v[Symbol.iterator]!=='function')
  throw fail(iface,op,"Failed to read the '"+what+"' property: The provided value "+
   "cannot be converted to a sequence.");
 return arrayFrom(v);}

/* ---- base64url, which Clear Key's JSON writes key IDs and keys in ---- */
var B64='ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789-_';
function b64url(u){
 var out='',i,n;
 for(i=0;i+2<u.length;i+=3){
  n=u[i]<<16|u[i+1]<<8|u[i+2];
  out+=B64[n>>18&63]+B64[n>>12&63]+B64[n>>6&63]+B64[n&63];}
 if(u.length-i===1){n=u[i]<<16;out+=B64[n>>18&63]+B64[n>>12&63];}
 else if(u.length-i===2){n=u[i]<<16|u[i+1]<<8;
  out+=B64[n>>18&63]+B64[n>>12&63]+B64[n>>6&63];}
 return out;}
/* base64url without padding, as RFC 7515 writes it; null for anything
   else, as Chrome's Clear Key refuses it */
function unb64url(t){
 if(typeof t!=='string'||/[^A-Za-z0-9_-]/.test(t)||t.length%4===1)return null;
 var out=[],bits=0,acc=0,i;
 for(i=0;i<t.length;i++){
  acc=acc<<6|B64.indexOf(t[i]);bits+=6;
  if(bits>=8){bits-=8;out.push(acc>>bits&255);}}
 return new Uint8Array(out);}
function utf8(text){return new REAL.TextEncoder().encode(text);}
function hex(u){
 var s='',i;
 for(i=0;i<u.length;i++)s+=(u[i]<16?'0':'')+u[i].toString(16);
 return s;}
function sameBytes(a,b){
 if(a.length!==b.length)return false;
 for(var i=0;i<a.length;i++)if(a[i]!==b[i])return false;
 return true;}

/* ---- init data: the key IDs a licence request asks for ---- */
/* cenc: one or more pssh boxes; the key IDs of each version 1 box of
   the common system, in order and without repeats */
function kidsOfCenc(u){
 var kids=[],at=0,seen={};
 while(at+8<=u.length){
  var size=(u[at]<<24|u[at+1]<<16|u[at+2]<<8|u[at+3])>>>0;
  if(size<32||at+size>u.length)return null;
  if(u[at+4]!==0x70||u[at+5]!==0x73||u[at+6]!==0x73||u[at+7]!==0x68)return null;
  var ver=u[at+8],common=true,i;
  for(i=0;i<16;i++)if(u[at+12+i]!==COMMON[i]){common=false;break;}
  if(common&&ver>0){
   if(size<32)return null;
   var n=(u[at+28]<<24|u[at+29]<<16|u[at+30]<<8|u[at+31])>>>0;
   if(32+16*n>size)return null;
   for(i=0;i<n;i++){
    var kid=u.slice(at+32+16*i,at+48+16*i),k=hex(kid);
    if(!seen[k]){seen[k]=1;kids.push(kid);}}}
  at+=size;}
 if(at!==u.length)return null;
 return kids;}
/* keyids: {"kids":[...]} in UTF-8 */
function kidsOfKeyids(u){
 var o;
 try{o=JSON.parse(new REAL.TextDecoder('utf-8',{fatal:true}).decode(u));}catch(e){return null;}
 if(!o||!Array.isArray(o.kids)||!o.kids.length)return null;
 var kids=[],i;
 for(i=0;i<o.kids.length;i++){
  var k=unb64url(o.kids[i]);
  if(!k||k.length<1||k.length>512)return null;
  kids.push(k);}
 return kids;}

/* ---- navigator.requestMediaKeySystemAccess ---- */
function enumIn(v,list,type){
 var s=String(v);
 if(list.indexOf(s)<0)throw new TypeError("Failed to execute "+
  "'requestMediaKeySystemAccess' on 'Navigator': Failed to read the '"+type[1]+
  "' property from 'MediaKeySystemConfiguration': The provided value '"+s+
  "' is not a valid enum value of type "+type[0]+".");
 return s;}
var REQ=['required','optional','not-allowed'];
/* a MediaKeySystemConfiguration dictionary, read in WebIDL's order */
function readConfig(c){
 if(c===undefined||c===null)c={};
 if(typeof c!=='object'&&typeof c!=='function')throw fail('Navigator',
  'requestMediaKeySystemAccess',"The provided value is not of type 'MediaKeySystemConfiguration'.");
 var r={};
 r.audioCapabilities=readCaps(c.audioCapabilities,'audioCapabilities');
 r.distinctiveIdentifier=c.distinctiveIdentifier===undefined?'optional':
  enumIn(c.distinctiveIdentifier,REQ,['MediaKeysRequirement','distinctiveIdentifier']);
 var it=seq(c.initDataTypes,'Navigator','requestMediaKeySystemAccess','initDataTypes');
 r.initDataTypes=it?it.map(String):[];
 r.label=c.label===undefined?'':String(c.label);
 r.persistentState=c.persistentState===undefined?'optional':
  enumIn(c.persistentState,REQ,['MediaKeysRequirement','persistentState']);
 var st=seq(c.sessionTypes,'Navigator','requestMediaKeySystemAccess','sessionTypes');
 r.sessionTypes=st?st.map(String):undefined;
 r.videoCapabilities=readCaps(c.videoCapabilities,'videoCapabilities');
 return r;}
function readCaps(v,what){
 var l=seq(v,'Navigator','requestMediaKeySystemAccess',what);
 if(!l)return [];
 return l.map(function(c){
  if(c===undefined||c===null)c={};
  var e=c.encryptionScheme;
  return {contentType:c.contentType===undefined?'':String(c.contentType),
   encryptionScheme:e===undefined||e===null?null:String(e),
   robustness:c.robustness===undefined?'':String(c.robustness)};});}
/* the MIME type's own part and whether Media Source would take it,
   which is what Clear Key plays here */
function typeOk(t,kind){
 var m=/^\s*([a-z]+)\/([a-z0-9.+-]+)/i.exec(t);
 if(!m||m[1].toLowerCase()!==kind)return false;
 try{return !!EL.typeOk(t);}catch(e){return false;}}
/* The robustness levels there are: Widevine's module decrypts in software,
   and the frame is decoded outside it, so accept both software levels and
   no hardware one */
function robustOk(ks,level){
 return level===''||ks===WIDEVINE&&
  (level==='SW_SECURE_CRYPTO'||level==='SW_SECURE_DECODE');}
/* Get Supported Capabilities for Audio/Video Type */
function supportedCaps(list,kind,ks){
 var out=[];
 for(var i=0;i<list.length;i++){
  var c=list[i];
  if(c.contentType==='')return null;
  if(!robustOk(ks,c.robustness))continue;
  if(c.encryptionScheme!==null&&SCHEMES.indexOf(c.encryptionScheme)<0)continue;
  if(!typeOk(c.contentType,kind))continue;
  out.push({contentType:c.contentType,encryptionScheme:c.encryptionScheme,
   robustness:c.robustness});}
 return out;}
/* Get Supported Configuration: what the system grants, or null */
function supportedConfig(c,ks){
 var acc={label:c.label,initDataTypes:[],audioCapabilities:[],videoCapabilities:[],
  distinctiveIdentifier:'not-allowed',persistentState:'not-allowed',
  sessionTypes:['temporary']};
 if(c.initDataTypes.length){
  acc.initDataTypes=c.initDataTypes.filter(function(t){
   return INIT_TYPES.indexOf(t)>=0;});
  if(!acc.initDataTypes.length)return null;}
 /* Clear Key has no distinctive identifier, and keeps nothing */
 if(c.distinctiveIdentifier==='required')return null;
 if(ks!==WIDEVINE&&c.persistentState==='required')return null;
 /* Widevine keeps its own state unless the page refuses it, and what is
    granted says so: 'optional' is no answer the specification has */
 if(ks===WIDEVINE&&c.persistentState!=='not-allowed')
  acc.persistentState='required';
 /* every session type asked for, or the configuration is not supported */
 var types=c.sessionTypes||['temporary'];
 for(var i=0;i<types.length;i++)
  if(types[i]!=='temporary'&&!(types[i]==='persistent-license'&&
     acc.persistentState==='required'))return null;
 acc.sessionTypes=types.slice();
 if(!c.videoCapabilities.length&&!c.audioCapabilities.length)return null;
 if(c.videoCapabilities.length){
  acc.videoCapabilities=supportedCaps(c.videoCapabilities,'video',ks);
  if(!acc.videoCapabilities||!acc.videoCapabilities.length)return null;}
 if(c.audioCapabilities.length){
  acc.audioCapabilities=supportedCaps(c.audioCapabilities,'audio',ks);
  if(!acc.audioCapabilities||!acc.audioCapabilities.length)return null;}
 return acc;}
function request(keySystem,supportedConfigurations){
 if(arguments.length<2)return Promise.reject(fail('Navigator','requestMediaKeySystemAccess',
  '2 arguments required, but only '+arguments.length+' present.'));
 var ks,configs;
 try{
  ks=String(keySystem);
  configs=seq(supportedConfigurations,'Navigator','requestMediaKeySystemAccess',
   'supportedConfigurations');
  if(configs===undefined)throw fail('Navigator','requestMediaKeySystemAccess',
   'The provided value cannot be converted to a sequence.');
  configs=configs.map(readConfig);
 }catch(e){return Promise.reject(e);}
 if(ks==='')return Promise.reject(fail('Navigator','requestMediaKeySystemAccess',
  'The keySystem parameter is empty.'));
 if(!configs.length)return Promise.reject(fail('Navigator','requestMediaKeySystemAccess',
  'The supportedConfigurations parameter is empty.'));
 return new Promise(function(resolve,reject){
  task(function(){
   if(ks!==CLEARKEY&&!(ks===WIDEVINE&&widevineOn())){
    reject(ex('NotSupportedError',
     'Unsupported keySystem or supportedConfigurations.'));return;}
   for(var i=0;i<configs.length;i++){
    var got=supportedConfig(configs[i],ks);
    if(got){
     var a=Object.create(MediaKeySystemAccess.prototype);
     S.set(a,{is:{MediaKeySystemAccess:1},ks:ks,config:got});
     resolve(a);return;}}
   reject(ex('NotSupportedError','Unsupported keySystem or supportedConfigurations.'));});});}

/* ---- MediaKeySystemAccess ---- */
var MediaKeySystemAccess=iface('MediaKeySystemAccess',Object.prototype);
function copyConfig(c){
 function caps(l){return l.map(function(x){
  return {contentType:x.contentType,encryptionScheme:x.encryptionScheme,
   robustness:x.robustness};});}
 return {audioCapabilities:caps(c.audioCapabilities),
  distinctiveIdentifier:c.distinctiveIdentifier,initDataTypes:c.initDataTypes.slice(),
  label:c.label,persistentState:c.persistentState,sessionTypes:c.sessionTypes.slice(),
  videoCapabilities:caps(c.videoCapabilities)};}
members(MediaKeySystemAccess.prototype,{
 get keySystem(){return self(this,'MediaKeySystemAccess').ks;},
 getConfiguration:function(){
  return copyConfig(self(this,'MediaKeySystemAccess').config);},
 createMediaKeys:function(){
  var me=this;
  return attempt(function(){
   var a=self(me,'MediaKeySystemAccess');
   var k=Object.create(MediaKeys.prototype),st={is:{MediaKeys:1},ks:a.ks,
    config:a.config,keys:new Map(),els:new Set(),sessions:new Set(),
    poll:0,ops:{}};
   S.set(k,st);
   if(a.ks!==WIDEVINE)return k;
   /* the module is loaded and its instance made on its own thread; the
      instance goes when `hold` is collected, with these MediaKeys */
   var made=typeof NV.__vitaCdmCreate==='function'?
    NV.__vitaCdmCreate(a.config.persistentState!=='not-allowed'):null;
   if(!made)throw ex('NotSupportedError','Widevine could not be initialised.');
   st.hold=made;
   st.cdm=made.id;
   return new Promise(function(resolve,reject){
    st.ops[made.op]={kind:'create',mk:k,resolve:resolve,reject:reject};
    ensurePoll(st);});});}});

/* ---- MediaKeys ---- */
var MediaKeys=iface('MediaKeys',Object.prototype);
var nextSession=1;
members(MediaKeys.prototype,{
 createSession:function(sessionType){
  var k=self(this,'MediaKeys');
  var t=sessionType===undefined?'temporary':String(sessionType);
  if(t!=='temporary'&&t!=='persistent-license')throw new TypeError(
   "Failed to execute 'createSession' on 'MediaKeys': The provided value '"+t+
   "' is not a valid enum value of type MediaKeySessionType.");
  if(k.config.sessionTypes.indexOf(t)<0)throw ex('NotSupportedError',
   "Failed to execute 'createSession' on 'MediaKeys': Unsupported session type.");
  var s=Reflect.construct(ET,[],MediaKeySession);
  var resolveClosed,closed=new Promise(function(r){resolveClosed=r;});
  var map=Object.create(MediaKeyStatusMap.prototype);
  S.set(map,{is:{MediaKeyStatusMap:1},list:[]});
  S.set(s,{is:{MediaKeySession:1},mk:this,type:t,id:'',callable:false,
   closing:false,closed:false,closedP:closed,resolveClosed:resolveClosed,
   statuses:map,kids:[],expiration:NaN});
  k.sessions.add(s);
  if(k.ks===WIDEVINE){ensurePoll(k);}
  return s;},
 getStatusForPolicy:function(policy){
  var me=this;
  return attempt(function(){
   var k=self(me,'MediaKeys');
   if(policy!==undefined&&policy!==null&&typeof policy!=='object'&&
      typeof policy!=='function')throw fail('MediaKeys','getStatusForPolicy',
    "The provided value is not of type 'MediaKeysPolicy'.");
   var v=policy===undefined||policy===null?undefined:policy.minHdcpVersion;
   if(k.ks===WIDEVINE){
    /* the module answers, of the console's own screen */
    var n=HDCP.indexOf(v===undefined?'':String(v));
    if(n<0)throw fail('MediaKeys','getStatusForPolicy','Invalid HDCP version.');
    return new Promise(function(resolve,reject){
     var op=NV.__vitaCdmPolicy(k.cdm,n);
     if(!op){reject(ex('NotSupportedError',
      'Widevine did not accept the policy request.'));return;}
     k.ops[op]={kind:'policy',resolve:resolve,reject:reject};
     ensurePoll(k);});}
   throw ex('NotSupportedError','Policy checks are not supported by this key system.');});},
 setServerCertificate:function(serverCertificate){
  var me=this,args=arguments.length;
  return new Promise(function(resolve,reject){
   try{
    var k=self(me,'MediaKeys');
    if(args<1)throw fail('MediaKeys','setServerCertificate',
     '1 argument required, but only 0 present.');
    if(!isBuffer(serverCertificate))throw fail('MediaKeys',
     'setServerCertificate',"The provided value is not of type "+
     "'(ArrayBuffer or ArrayBufferView)'.");
    var data=bytesOf(serverCertificate);
    if(!data.length)throw fail('MediaKeys','setServerCertificate',
     'The serverCertificate parameter is empty.');
    if(k.ks===WIDEVINE&&typeof NV.__vitaCdmSetServerCertificate==='function'){
     var op=NV.__vitaCdmSetServerCertificate(k.cdm,data.buffer);
     if(!op)throw ex('NotSupportedError',
      'Widevine did not accept the server certificate request.');
     k.ops[op]={kind:'cert',resolve:resolve,reject:reject};
     ensurePoll(k);
     return;}
    /* Clear Key has no use for one */
    resolve(false);
   }catch(e){reject(e);}
  });}});
/* ---- Widevine's asynchronous CDM events ------------------------------- */
function cdmKeyList(keys){
 var list=[], kids=[];
 (keys||[]).forEach(function(k){
  var kid=new Uint8Array(k[0]);
  list.push([kid,KEYSTATUS[k[1]]||'internal-error']);
  kids.push(hex(kid));});
 return {list:list,kids:kids};}
function setCdmExpiration(st,r){
 if(r&&r.hasExpiration&&r.expiration>0)st.expiration=r.expiration*1000;
 else st.expiration=NaN;}
function sessionById(k,id){
 var found=null;
 k.sessions.forEach(function(s){
  var st=S.get(s);
  if(st&&st.id===id)found=s;});
 return found;}
function handleCdmEvent(k,r){
 if(r.event===5){
  var op=k.ops[r.opId];
  if(!op)return;
  delete k.ops[r.opId];
  if(op.kind==='close'){
   var cs=op.s,cst=cs?S.get(cs):null;
   if(cst&&!cst.closed)sessionClose(cs,cst,'closed-by-application');
   op.resolve(undefined);
   return;}
  if(!r.opOk){
   if(op.kind==='cert'&&r.exception===1){op.resolve(false);return;}
   if(op.kind==='generate'&&op.s){S.get(op.s).requested=false;}
   op.reject(cdmFail(r));return;}
  if(op.kind==='cert'){
   op.resolve(true);
   return;}
  if(op.kind==='create'){
   op.resolve(op.mk);
   return;}
  if(op.kind==='policy'){
   op.resolve(KEYSTATUS[r.status]||'internal-error');
   return;}
  if(op.kind==='generate'){
   var gs=op.s,gst=gs?S.get(gs):null;
   if(!gst||gst.closed){op.reject(ex('InvalidStateError','The session is closed.'));return;}
   gst.requested=true;gst.id=r.sessionId;gst.callable=true;
   setCdmExpiration(gst,r);
   (r.messages||[]).forEach(function(m){
    var names=['license-request','license-renewal','license-release',
     'individualization-request'];
    fireOn(gs,new MediaKeyMessageEvent('message',{
     messageType:names[m[0]]||'license-request',message:m[1]}));});
   op.resolve(undefined);
   return;}
  if(op.kind==='update'){
   var us=op.s,ust=us?S.get(us):null;
   if(ust){
    var uq=cdmKeyList(r.keys);
    ust.kids=uq.kids;
    setCdmExpiration(ust,r);
    setStatuses(us,ust,uq.list);}
   pollWidevine(k);
   op.resolve(undefined);
   return;}
  if(op.kind==='remove'){
   var rs=op.s,rst=rs?S.get(rs):null;
   if(rst&&!rst.closed){
    var rl=S.get(rst.statuses).list.map(function(e){
     return [e[0].slice(),'released'];});
    rst.kids=[];
    setStatuses(rs,rst,rl);}
   op.resolve(undefined);
   return;}
  if(op.kind==='load'){
   var ls=op.s,lst=ls?S.get(ls):null;
   if(!lst||lst.closed){op.resolve(false);return;}
   if(r.notFound){op.resolve(false);return;}
   lst.requested=true;lst.id=r.sessionId;lst.callable=true;
   var q=cdmKeyList(r.keys);
   lst.kids=q.kids;
   setCdmExpiration(lst,r);
   S.get(lst.statuses).list=q.list;
   if(q.list.length)fireOn(ls,new EV('keystatuseschange'));
   op.resolve(true);
   return;}
  return;}
 var id=r.sessionId||'', s=sessionById(k,id);
 if(!s)return;
 var st=S.get(s);
 if(r.event===1){
  if(st.closing||st.closed)return;
  (r.messages||[]).forEach(function(m){
   var names=['license-request','license-renewal','license-release',
    'individualization-request'];
   fireOn(s,new MediaKeyMessageEvent('message',{
    messageType:names[m[0]]||'license-request',message:m[1]}));});
 }else if(r.event===2){
  if(st.closing||st.closed)return;
  var q=cdmKeyList(r.keys);
  st.kids=q.kids;
  setStatuses(s,st,q.list);
 }else if(r.event===3){
  if(st.closing||st.closed)return;
  setCdmExpiration(st,r);
 }else if(r.event===4){
  /* as Chrome says of a module that closes one itself */
  if(!st.closed)sessionClose(s,st,'closed-by-application');
 }}
function pollWidevine(k){
 if(k.ks!==WIDEVINE||typeof NV.__vitaCdmPoll!=='function')return;
 for(var i=0;i<64;i++){
  var r=NV.__vitaCdmPoll(k.cdm);
  if(!r||!r.ok)break;
  handleCdmEvent(k,r);}}
function hasOps(k){
 for(var x in k.ops)
  if(Object.prototype.hasOwnProperty.call(k.ops,x))return true;
 return false;}
function stopPollIfIdle(k){
 if(k.ks===WIDEVINE&&k.poll&&!k.sessions.size&&!hasOps(k)){
  clearInterval(k.poll);k.poll=0;}}
/* what the module has to say, asked every 20 ms while an operation waits
   for its answer and every 250 ms while there is only a session open */
function ensurePoll(k){
 if(typeof NV.__vitaCdmPoll!=='function')return;
 if(k.poll){
  if(k.quick||!hasOps(k))return;
  clearInterval(k.poll);k.poll=0;}
 k.quick=hasOps(k);
 k.poll=setInterval(function(){
  if(!k.sessions.size&&!hasOps(k)){
   clearInterval(k.poll);k.poll=0;return;}
  pollWidevine(k);
  if(k.poll&&hasOps(k)!==k.quick){
   clearInterval(k.poll);k.poll=0;ensurePoll(k);}},k.quick?20:250);}

/* every usable key, to each element that holds these MediaKeys */
function pushKeys(k,only){
 if(k.ks===WIDEVINE)return;
 k.els.forEach(function(el){
  var id=EL.idOf(el);
  if(!id)return;
  k.keys.forEach(function(v){
   if(only&&only.indexOf(v)<0)return;
   mseKey(id,v.kid.buffer,v.key.buffer);});});}

/* ---- MediaKeyStatusMap ---- */
var MediaKeyStatusMap=iface('MediaKeyStatusMap',Object.prototype);
function statusFind(m,keyId){
 var u=bytesOf(keyId);
 if(!u)throw new TypeError("Failed to execute 'get' on 'MediaKeyStatusMap': "+
  "The provided value is not of type '(ArrayBuffer or ArrayBufferView)'.");
 for(var i=0;i<m.list.length;i++)if(sameBytes(m.list[i][0],u))return m.list[i];
 return null;}
function statusIter(m,kind){
 var i=0,list=m.list.slice();
 var it={next:function(){
  if(i>=list.length)return {value:undefined,done:true};
  var e=list[i++],k=e[0].slice().buffer;
  return {value:kind===0?k:kind===1?e[1]:[k,e[1]],done:false};}};
 it[Symbol.iterator]=function(){return this;};
 return it;}
members(MediaKeyStatusMap.prototype,{
 get size(){return self(this,'MediaKeyStatusMap').list.length;},
 has:function(keyId){
  var m=self(this,'MediaKeyStatusMap');
  if(arguments.length<1)throw fail('MediaKeyStatusMap','has','1 argument required, but only 0 present.');
  return !!statusFind(m,keyId);},
 get:function(keyId){
  var m=self(this,'MediaKeyStatusMap');
  if(arguments.length<1)throw fail('MediaKeyStatusMap','get','1 argument required, but only 0 present.');
  var e=statusFind(m,keyId);
  return e?e[1]:undefined;},
 forEach:function(callback,thisArg){
  var m=self(this,'MediaKeyStatusMap');
  if(typeof callback!=='function')throw fail('MediaKeyStatusMap','forEach',
   "The callback provided as parameter 1 is not a function.");
  var list=m.list.slice();
  for(var i=0;i<list.length;i++)callback.call(thisArg,list[i][1],list[i][0].slice().buffer,this);},
 keys:function(){return statusIter(self(this,'MediaKeyStatusMap'),0);},
 values:function(){return statusIter(self(this,'MediaKeyStatusMap'),1);},
 entries:function(){return statusIter(self(this,'MediaKeyStatusMap'),2);}});
Object.defineProperty(MediaKeyStatusMap.prototype,Symbol.iterator,{writable:true,
 configurable:true,value:MediaKeyStatusMap.prototype.entries});

/* ---- MediaKeySession ---- */
var MediaKeySession=iface('MediaKeySession',ET.prototype);
function sessionOf(o){return self(o,'MediaKeySession');}
function fireOn(t,e){task(function(){try{t.dispatchEvent(ua(e));}catch(x){}});}
/* Update Key Statuses: the session's map, and keystatuseschange */
function setStatuses(target,s,list){
 S.get(s.statuses).list=list;
 fireOn(target,new EV('keystatuseschange'));}
function sessionClose(target,s,reason){
 if(s.closed)return;
 s.closed=true;s.callable=false;
 var k=S.get(s.mk);
 s.kids.forEach(function(h){k.keys.delete(h);});
 s.kids=[];
 k.sessions.delete(target);
 stopPollIfIdle(k);
 setStatuses(target,s,[]);
 s.resolveClosed(reason);}
members(MediaKeySession.prototype,{
 get sessionId(){return sessionOf(this).id;},
 get expiration(){return sessionOf(this).expiration;},
 get closed(){return sessionOf(this).closedP;},
 get keyStatuses(){return sessionOf(this).statuses;},
 generateRequest:function(initDataType,initData){
  var me=this,args=arguments.length;
  return attempt(function(){
   var s=sessionOf(me);
   if(args<2)throw fail('MediaKeySession','generateRequest',
    '2 arguments required, but only '+args+' present.');
   var type=String(initDataType);
   if(!isBuffer(initData))throw fail('MediaKeySession','generateRequest',
    "parameter 2 is not of type '(ArrayBuffer or ArrayBufferView)'.");
   if(s.closing||s.closed)throw ex('InvalidStateError',"Failed to execute 'generateRequest' "+
    "on 'MediaKeySession': The session is already closed.");
   if(s.id!==''||s.requested)throw ex('InvalidStateError',"Failed to execute 'generateRequest' "+
    "on 'MediaKeySession': The session is already initialized.");
   if(type==='')throw fail('MediaKeySession','generateRequest','The initDataType parameter is empty.');
   var data=bytesOf(initData);
   if(!data.length)throw fail('MediaKeySession','generateRequest','The initData parameter is empty.');
   if(INIT_TYPES.indexOf(type)<0||S.get(s.mk).config.initDataTypes.length&&
      S.get(s.mk).config.initDataTypes.indexOf(type)<0)
    throw ex('NotSupportedError',"Failed to execute 'generateRequest' on 'MediaKeySession': "+
     "The initialization data type '"+type+"' is not supported.");
   if(S.get(s.mk).ks===WIDEVINE){
    if(INIT_TYPES.indexOf(type)<0||
       S.get(s.mk).config.initDataTypes.length&&
       S.get(s.mk).config.initDataTypes.indexOf(type)<0)
     throw ex('NotSupportedError',"Failed to execute 'generateRequest' on "+
      "'MediaKeySession': The initialization data type '"+type+"' is not supported.");
    var k=S.get(s.mk);
    return new Promise(function(resolve,reject){
     var op=NV.__vitaCdmGenerate(k.cdm,s.type,type,data.buffer);
     if(!op){reject(ex('NotSupportedError',
      'Widevine did not accept the session request.'));return;}
     s.requested=true;
     k.ops[op]={kind:'generate',s:me,resolve:resolve,reject:reject};
     ensurePoll(k);
    });}
   var kids=type==='cenc'?kidsOfCenc(data):kidsOfKeyids(data);
   if(!kids||!kids.length)throw ex('NotSupportedError',"Failed to execute 'generateRequest' "+
    "on 'MediaKeySession': "+(type==='cenc'?'No supported PSSH box found.':
    'The initialization data is not a valid key ID list.'));
   s.requested=true;
   s.id=String(nextSession++);
   s.callable=true;
   var req=utf8(JSON.stringify({kids:kids.map(b64url),type:s.type}));
   fireOn(me,new MediaKeyMessageEvent('message',{messageType:'license-request',
    message:req.buffer}));
   return undefined;});},
 load:function(sessionId){
  var me=this,args=arguments.length;
  return new Promise(function(resolve,reject){
   try{
    var s=sessionOf(me);
    if(args<1)throw fail('MediaKeySession','load','1 argument required, but only 0 present.');
    if(s.closing||s.closed)throw ex('InvalidStateError',"Failed to execute 'load' on "+
     "'MediaKeySession': The session is already closed.");
    if(s.id!==''||s.requested)throw ex('InvalidStateError',"Failed to execute 'load' on "+
     "'MediaKeySession': The session is already initialized.");
    if(String(sessionId)==='')throw fail('MediaKeySession','load','The sessionId parameter is empty.');
    if(s.type!=='persistent-license')
     throw fail('MediaKeySession','load','The session type is not persistent.');
    var k=S.get(s.mk);
    if(k.ks===WIDEVINE){
     if(typeof NV.__vitaCdmLoad!=='function')
      throw ex('NotSupportedError','Loading a saved session is not supported here.');
     var op=NV.__vitaCdmLoad(k.cdm,String(sessionId));
     if(!op)throw ex('NotSupportedError','Loading a saved session failed to start.');
     k.ops[op]={kind:'load',s:me,resolve:resolve,reject:reject};
     ensurePoll(k);
     return;}
    throw fail('MediaKeySession','load','The session type is not persistent.');
   }catch(e){reject(e);}
  });},
 update:function(response){
  var me=this,args=arguments.length;
  return attempt(function(){
   var s=sessionOf(me);
   if(args<1)throw fail('MediaKeySession','update','1 argument required, but only 0 present.');
   if(!isBuffer(response))throw fail('MediaKeySession','update',
    "parameter 1 is not of type '(ArrayBuffer or ArrayBufferView)'.");
   if(s.closing||s.closed)throw ex('InvalidStateError',"Failed to execute 'update' on "+
    "'MediaKeySession': The session is already closed.");
   if(!s.callable)throw ex('InvalidStateError',"Failed to execute 'update' on "+
    "'MediaKeySession': The session is not yet initialized.");
   var u=bytesOf(response);
   if(!u.length)throw fail('MediaKeySession','update','The response parameter is empty.');
   if(S.get(s.mk).ks===WIDEVINE){
    var k=S.get(s.mk);
    return new Promise(function(resolve,reject){
     var op=NV.__vitaCdmUpdate(k.cdm,s.id,u.buffer);
     if(!op){reject(ex('NotSupportedError',
      'Widevine did not accept the licence response.'));return;}
     k.ops[op]={kind:'update',s:me,resolve:resolve,reject:reject};
     ensurePoll(k);
    });}
   var set=null;
   try{set=JSON.parse(new REAL.TextDecoder('utf-8',{fatal:true}).decode(u));}catch(e){}
   var keys=set&&Array.isArray(set.keys)?set.keys:null,got=[];
   if(keys&&keys.length)keys.every(function(j){
    if(!j||j.kty!=='oct'){got=null;return false;}
    var kid=unb64url(j.kid),key=unb64url(j.k);
    if(!kid||!key||key.length!==16||!kid.length||kid.length>512){got=null;return false;}
    got.push({kid:kid,key:key});return true;});
   if(!keys||!keys.length||!got)throw fail('MediaKeySession','update',
    'Response is not a valid JSON Web Key Set.');
   var k=S.get(s.mk),added=[];
   got.forEach(function(g){
    var h=hex(g.kid),old=k.keys.get(h);
    if(old&&sameBytes(old.key,g.key)&&s.kids.indexOf(h)>=0)return;
    var v={kid:g.kid,key:g.key};
    k.keys.set(h,v);added.push(v);
    if(s.kids.indexOf(h)<0)s.kids.push(h);});
   /* a key ID of other than 16 bytes is a key no stream here asks for */
   pushKeys(k,added.filter(function(v){return v.kid.length===16;}));
   setStatuses(me,s,s.kids.map(function(h){
    return [k.keys.get(h).kid.slice(),'usable'];}));
   return undefined;});},
 close:function(){
  var me=this;
  return attempt(function(){
   var s=sessionOf(me);
   if(s.closing||s.closed)return undefined;
   if(!s.callable){
    /* a session never given a request closes as it is */
    var k0=S.get(s.mk);
    s.closed=true;k0.sessions.delete(me);
    stopPollIfIdle(k0);
    s.resolveClosed('closed-by-application');
    return undefined;}
   if(S.get(s.mk).ks===WIDEVINE){
    s.closing=true;
    var k=S.get(s.mk);
    return new Promise(function(resolve){
     var op=(typeof NV.__vitaCdmClose==='function')?
      NV.__vitaCdmClose(k.cdm,s.id):0;
     if(!op){
      sessionClose(me,s,'closed-by-application');
      resolve(undefined);
      return;}
     k.ops[op]={kind:'close',s:me,resolve:resolve,reject:function(){
      sessionClose(me,s,'closed-by-application');
      resolve(undefined);}};
     ensurePoll(k);
    });}
   s.closing=true;
   return new Promise(function(resolve){
    task(function(){sessionClose(me,s,'closed-by-application');resolve();});});});},
 remove:function(){
  var me=this;
  return new Promise(function(resolve,reject){
   try{
    var s=sessionOf(me);
    if(s.closing||s.closed)throw ex('InvalidStateError',"Failed to execute 'remove' on "+
     "'MediaKeySession': The session is already closed.");
    if(!s.callable)throw ex('InvalidStateError',"Failed to execute 'remove' on "+
     "'MediaKeySession': The session is not yet initialized.");
    /* a temporary session's keys are released, and it stays open */
    var k=S.get(s.mk);
    if(k.ks===WIDEVINE){
     if(typeof NV.__vitaCdmRemove!=='function')
      throw ex('NotSupportedError',"Failed to execute 'remove' on "+
       "'MediaKeySession': Not supported for this key system.");
     var op=NV.__vitaCdmRemove(k.cdm,s.id);
     if(!op)throw ex('NotSupportedError',"Failed to execute 'remove' on "+
      "'MediaKeySession': Not supported for this key system.");
     k.ops[op]={kind:'remove',s:me,resolve:resolve,reject:reject};
     ensurePoll(k);
     return;}
    var list=s.kids.map(function(h){
     return [k.keys.get(h).kid.slice(),'released'];});
    s.kids.forEach(function(h){k.keys.delete(h);});
    s.kids=[];
    setStatuses(me,s,list);
    resolve(undefined);
   }catch(e){reject(e);}
  });}});
defH(MediaKeySession.prototype,['keystatuseschange','message']);

/* ---- the events ---- */
function MediaKeyMessageEvent(type,eventInitDict){
 if(!new.target)throw new TypeError("Failed to construct 'MediaKeyMessageEvent': "+
  "Please use the 'new' operator, this DOM object constructor cannot be called as a function.");
 if(arguments.length<2)throw new TypeError("Failed to construct 'MediaKeyMessageEvent': "+
  "2 arguments required, but only "+arguments.length+" present.");
 var init=eventInitDict;
 if(init===null||typeof init!=='object')throw new TypeError("Failed to construct "+
  "'MediaKeyMessageEvent': The provided value is not of type 'MediaKeyMessageEventInit'.");
 if(init.message===undefined)throw new TypeError("Failed to construct 'MediaKeyMessageEvent': "+
  "Failed to read the 'message' property from 'MediaKeyMessageEventInit': Required member is undefined.");
 if(!(init.message instanceof ArrayBuffer))throw new TypeError("Failed to construct "+
  "'MediaKeyMessageEvent': Failed to read the 'message' property from 'MediaKeyMessageEventInit': "+
  "The provided value is not of type 'ArrayBuffer'.");
 if(init.messageType===undefined)throw new TypeError("Failed to construct 'MediaKeyMessageEvent': "+
  "Failed to read the 'messageType' property from 'MediaKeyMessageEventInit': Required member is undefined.");
 var mt=String(init.messageType);
 if(['license-request','license-renewal','license-release','individualization-request']
    .indexOf(mt)<0)throw new TypeError("Failed to construct 'MediaKeyMessageEvent': "+
  "Failed to read the 'messageType' property from 'MediaKeyMessageEventInit': The provided value '"+
  mt+"' is not a valid enum value of type MediaKeyMessageType.");
 var e=Reflect.construct(EV,[type,init],new.target);
 S.set(e,{is:{MediaKeyMessageEvent:1},mt:mt,msg:init.message});
 return e;}
MediaKeyMessageEvent.prototype=Object.create(EV.prototype,{constructor:{value:MediaKeyMessageEvent,
 writable:true,configurable:true}});
members(MediaKeyMessageEvent.prototype,{
 get messageType(){return self(this,'MediaKeyMessageEvent').mt;},
 get message(){return self(this,'MediaKeyMessageEvent').msg;}});
function MediaEncryptedEvent(type,eventInitDict){
 if(!new.target)throw new TypeError("Failed to construct 'MediaEncryptedEvent': "+
  "Please use the 'new' operator, this DOM object constructor cannot be called as a function.");
 if(arguments.length<1)throw new TypeError("Failed to construct 'MediaEncryptedEvent': "+
  "1 argument required, but only 0 present.");
 var init=eventInitDict===undefined||eventInitDict===null?{}:eventInitDict;
 if(typeof init!=='object'&&typeof init!=='function')throw new TypeError("Failed to construct "+
  "'MediaEncryptedEvent': The provided value is not of type 'MediaEncryptedEventInit'.");
 var d=init.initData;
 if(d!==undefined&&d!==null&&!(d instanceof ArrayBuffer))throw new TypeError("Failed to construct "+
  "'MediaEncryptedEvent': Failed to read the 'initData' property from 'MediaEncryptedEventInit': "+
  "The provided value is not of type 'ArrayBuffer'.");
 var e=Reflect.construct(EV,[type,init],new.target);
 S.set(e,{is:{MediaEncryptedEvent:1},
  t:init.initDataType===undefined?'':String(init.initDataType),
  d:d===undefined?null:d});
 return e;}
MediaEncryptedEvent.prototype=Object.create(EV.prototype,{constructor:{value:MediaEncryptedEvent,
 writable:true,configurable:true}});
members(MediaEncryptedEvent.prototype,{
 get initDataType(){return self(this,'MediaEncryptedEvent').t;},
 get initData(){return self(this,'MediaEncryptedEvent').d;}});

/* ---- what the element's side asks of the unit ---- */
function wantsCdmDecode(k){
 if(!k||k.ks!==WIDEVINE)return false;
 var v=k.config.videoCapabilities||[];
 for(var i=0;i<v.length;i++)
  if(v[i].robustness==='SW_SECURE_DECODE')return true;
 return false;}
function setCdm(el,handle,decode){
 var id=EL.idOf(el);
 if(id&&typeof NV.__vitaMseCdm==='function')
  NV.__vitaMseCdm(id,handle||0,!!decode);
}
/* HTMLMediaElement's setMediaKeys */
Object.defineProperty(NV,'__vitaEmeSetKeys',{configurable:true,value:function(el,mk){
 if(mk!==null&&!(S.get(mk)&&S.get(mk).is.MediaKeys))
  return Promise.reject(new TypeError("Failed to execute 'setMediaKeys' on "+
   "'HTMLMediaElement': parameter 1 is not of type 'MediaKeys'."));
 var cur=EL.keys.get(el)||null;
 if(cur===mk)return Promise.resolve();
 if(mk&&S.get(mk).els.size&&!S.get(mk).els.has(el))
  return Promise.reject(ex('QuotaExceededError',"Failed to execute 'setMediaKeys' on "+
   "'HTMLMediaElement': The MediaKeys object is already in use by another media element."));
 return new Promise(function(resolve){
  task(function(){
   if(cur){S.get(cur).els.delete(el);
    if(S.get(cur).ks===WIDEVINE)setCdm(el,0,false);}
   if(mk){EL.keys.set(el,mk);S.get(mk).els.add(el);
    if(S.get(mk).ks===WIDEVINE){
     setCdm(el,S.get(mk).cdm,wantsCdmDecode(S.get(mk)));}
    else pushKeys(S.get(mk));}
   else EL.keys.delete(el);
   resolve();});});}});
/* a Media Source attached to an element that holds MediaKeys */
Object.defineProperty(NV,'__vitaEmeAttached',{configurable:true,value:function(el){
 var mk=EL.keys.get(el);
 if(!mk)return;
 if(S.get(mk).ks===WIDEVINE){
  setCdm(el,S.get(mk).cdm,wantsCdmDecode(S.get(mk)));}
 else pushKeys(S.get(mk));}});
/* initialization data an appended segment had */
Object.defineProperty(NV,'__vitaEmeEncrypted',{configurable:true,value:function(el,type,data){
 var e=new MediaEncryptedEvent('encrypted',{initDataType:type,initData:data});
 ua(e);
 try{el.dispatchEvent(e);}catch(x){}}});
Object.defineProperty(NV,'__vitaEmeRequest',{configurable:true,value:request});

/* ---- the interface objects, which interfaces.js shapes ---- */
var ALL={MediaKeySystemAccess:MediaKeySystemAccess,MediaKeys:MediaKeys,
 MediaKeySession:MediaKeySession,MediaKeyStatusMap:MediaKeyStatusMap,
 MediaKeyMessageEvent:MediaKeyMessageEvent,MediaEncryptedEvent:MediaEncryptedEvent};
Object.keys(ALL).forEach(function(k){
 Object.defineProperty(W,k,{value:ALL[k],writable:true,configurable:true,enumerable:false});});
})();
