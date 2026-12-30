/*
 * Copyright 2026 VitaSurf contributors
 *
 * This file is part of VitaSurf, a PS Vita port of NetSurf.
 * Licensed under the GNU General Public License version 2.
 */

/*
 * MathMLElement (VitaSurf), a unit run the first time a page has an
 * element of MathML in hand or names the interface (lazy.js). It has what
 * an SVGElement has, but for what is only SVG's: Chrome's have the same
 * members. nodes.js says where the SVG one's are.
 */
(function(){
'use strict';
var from = NV.__vitaMathFrom, proto = Object.create(from.element);

Object.getOwnPropertyNames(from.svg).forEach(function(n){
 if (/^(className|ownerSVGElement|viewportElement|constructor)$/.test(n)) return;
 Object.defineProperty(proto, n, Object.getOwnPropertyDescriptor(from.svg, n));
});
function MathMLElement(){ throw new TypeError("Failed to construct 'MathMLElement': Illegal constructor"); }
Object.defineProperty(proto, Symbol.toStringTag, { value: 'MathMLElement', configurable: true });
MathMLElement.prototype = proto;
Object.defineProperty(proto, 'constructor', { value: MathMLElement, writable: true, configurable: true });
window.MathMLElement = MathMLElement;
NV.__vitaMathProto = proto;
})();
