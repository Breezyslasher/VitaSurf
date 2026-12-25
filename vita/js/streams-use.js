/*
 * What the rest of the platform builds on streams, part of the VitaSurf
 * prelude: Blob.stream() and textStream(), and the body of a Request
 * and a Response.
 *
 * Streams themselves (streams.js) are a unit that runs the first time a
 * page uses them (see lazy.js); these stay with the prelude, so that
 * they are where a page looks for them, and run the unit when called.
 */
(function(){
'use strict';
var W = window;
function impl(){
 if (!NV.__vitaStreamsImpl && typeof NV.__vitaRunUnit === 'function')
  NV.__vitaRunUnit('streams', 'a body stream');
 return NV.__vitaStreamsImpl;
}
function newReadable(source){ return new (impl().ReadableStream)(source); }
NV.__vitaNewStream = newReadable;
function newTextDecoder(){ return new (impl().TextDecoderStream)(); }

/*
 * Blob.stream(). The bytes are already in hand, so this is one chunk and
 * a close -- a real stream that a reader loop consumes correctly.
 */
if (typeof REAL.Blob === 'function') {
 REAL.Blob.prototype.stream = function(){
  var blob = this;
  return newReadable({
   type: 'bytes',
   pull: function(c){
    return Promise.resolve(blob.arrayBuffer ? blob.arrayBuffer() : null)
     .then(function(ab){
      if (ab && ab.byteLength) c.enqueue(new Uint8Array(ab));
      c.close();
     });
   }
  });
 };
}

/*
 * textStream(): the byte stream decoded to text. Blob, Request and
 * Response all have it in the current WebIDL, and it is exactly stream()
 * piped through a TextDecoderStream, which is how a caller would build
 * it by hand.
 */
function textStreamFor(getStream){
 return function(){
  var s = getStream.call(this);
  if (s === null) {
   return newReadable({ start: function(c){ c.close(); } });
  }
  return s.pipeThrough(newTextDecoder());
 };
}
if (typeof REAL.Blob === 'function') {
 REAL.Blob.prototype.textStream = textStreamFor(function(){ return this.stream(); });
}

if (typeof REAL.Response === 'function') {
 REAL.Response.prototype.textStream = textStreamFor(
   Object.getOwnPropertyDescriptor(REAL.Response.prototype, 'body').get);
 REAL.Request.prototype.textStream = textStreamFor(
   Object.getOwnPropertyDescriptor(REAL.Request.prototype, 'body').get);
}
})();
