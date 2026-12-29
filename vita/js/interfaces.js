/*
 * The interfaces as WebIDL makes them, part of the VitaSurf prelude, run
 * last of it.
 *
 * Much of what the prelude defines began as a stand-in: a plain function
 * that could be called and constructed, sometimes one function under
 * several names, a prototype with no constructor and no Symbol.toStringTag,
 * a global that was enumerable. Code that looks at an interface rather
 * than through it -- "is this a native constructor", "what does
 * Object.prototype.toString say", "does new X() throw", "what does X
 * inherit from" -- got answers no browser gives, and those answers are
 * exactly what a page checks when it asks what it is running in.
 *
 * TABLE holds, for every interface this prelude exposes and WebIDL
 * defines, what the specification makes of it, as Chromium reports it:
 * its parent interface, whether it constructs (c), only with arguments
 * (r) or never (i, "Illegal constructor"), its length (the arguments it
 * requires), its toStringTag (1 for its own name) and its constants.
 * Each one here then gets a public interface object of its own:
 *
 *  - it throws "Illegal constructor", or requires new and its arguments
 *    and then constructs through the implementation, so internal code
 *    that holds the implementation is unaffected;
 *  - its name and length are WebIDL's, and its [[Prototype]] is its
 *    parent interface object, as Object.getPrototypeOf(HTMLElement) is
 *    Element;
 *  - its prototype says constructor and toStringTag, inherits from the
 *    parent's prototype where it inherited from nothing, and has the
 *    constants;
 *  - the global is writable, configurable and not enumerable.
 *
 * Interfaces that are nodes keep their constructors, which tell nodes
 * apart (see "instanceof, told apart"): their prototype is one shared
 * object, and only what lies outside it is set here. Interfaces this
 * browser has no implementation of and no browser shows are removed.
 */
(function(){
var W=window;
/* 339 interfaces, parents first */
var TABLE=`AbortController|Object|c|0|1|
EventTarget|Object|c|0|1|
AbortSignal|EventTarget|i|0|1|
EventSource|EventTarget|r|1|1|CONNECTING=0,OPEN=1,CLOSED=2
AbstractRange|Object|i|0|1|
Animation|EventTarget|c|0|1|
CSSAnimation|Animation|i|0|1|
CSSTransition|Animation|i|0|1|
AnimationEffect|Object|i|0|1|
AnimationTimeline|Object|i|0|1|
Event|Object|r|1|1|NONE=0,CAPTURING_PHASE=1,AT_TARGET=2,BUBBLING_PHASE=3
AnimationEvent|Event|r|1|1|
AnimationPlaybackEvent|Event|r|1|1|
Node|EventTarget|i|0|1|ELEMENT_NODE=1,ATTRIBUTE_NODE=2,TEXT_NODE=3,CDATA_SECTION_NODE=4,ENTITY_REFERENCE_NODE=5,ENTITY_NODE=6,PROCESSING_INSTRUCTION_NODE=7,COMMENT_NODE=8,DOCUMENT_NODE=9,DOCUMENT_TYPE_NODE=10,DOCUMENT_FRAGMENT_NODE=11,NOTATION_NODE=12,DOCUMENT_POSITION_DISCONNECTED=1,DOCUMENT_POSITION_PRECEDING=2,DOCUMENT_POSITION_FOLLOWING=4,DOCUMENT_POSITION_CONTAINS=8,DOCUMENT_POSITION_CONTAINED_BY=16,DOCUMENT_POSITION_IMPLEMENTATION_SPECIFIC=32
Attr|Node|i|0|1|
Element|Node|i|0|1|
HTMLElement|Element|i|0|1|
HTMLMediaElement|HTMLElement|i|0|1|NETWORK_EMPTY=0,NETWORK_IDLE=1,NETWORK_LOADING=2,NETWORK_NO_SOURCE=3,HAVE_NOTHING=0,HAVE_METADATA=1,HAVE_CURRENT_DATA=2,HAVE_FUTURE_DATA=3,HAVE_ENOUGH_DATA=4
Audio|HTMLMediaElement|c|0|HTMLAudioElement|
BarProp|Object|i|0|1|
BeforeUnloadEvent|Event|i|0|1|
Blob|Object|c|0|1|
BroadcastChannel|EventTarget|r|1|1|
ByteLengthQueuingStrategy|Object|r|1|1|
CharacterData|Node|i|0|1|
Text|CharacterData|c|0|1|
CDATASection|Text|i|0|1|
CSSRule|Object|i|0|1|STYLE_RULE=1,CHARSET_RULE=2,IMPORT_RULE=3,MEDIA_RULE=4,FONT_FACE_RULE=5,PAGE_RULE=6,MARGIN_RULE=9,NAMESPACE_RULE=10,KEYFRAMES_RULE=7,KEYFRAME_RULE=8,COUNTER_STYLE_RULE=11,FONT_FEATURE_VALUES_RULE=14,SUPPORTS_RULE=12
CSSFontFaceRule|CSSRule|i|0|1|
CSSGroupingRule|CSSRule|i|0|1|
CSSConditionRule|CSSGroupingRule|i|0|1|
CSSImportRule|CSSRule|i|0|1|
CSSKeyframesRule|CSSRule|i|0|1|
CSSKeyframeRule|CSSRule|i|0|1|
CSSNestedDeclarations|CSSRule|i|0|1|
CSSPropertyRule|CSSRule|i|0|1|
CSSCounterStyleRule|CSSRule|i|0|1|
CSSViewTransitionRule|CSSRule|i|0|1|
CSSFontFeatureValuesRule|CSSRule|i|0|1|
CSSFontPaletteValuesRule|CSSRule|i|0|1|
CSSPositionTryRule|CSSRule|i|0|1|
CSSMarginRule|CSSRule|i|0|1|
CSSLayerStatementRule|CSSRule|i|0|1|
CSSLayerBlockRule|CSSGroupingRule|i|0|1|
CSSScopeRule|CSSGroupingRule|i|0|1|
CSSStartingStyleRule|CSSGroupingRule|i|0|1|
CSSContainerRule|CSSConditionRule|i|0|1|
CSSMediaRule|CSSConditionRule|i|0|1|
CSSNamespaceRule|CSSRule|i|0|1|
CSSPageRule|CSSGroupingRule|i|0|1|
CSSRuleList|Object|i|0|1|
CSSStyleDeclaration|Object|i|0|1|
CSSStyleRule|CSSRule|i|0|1|
StyleSheet|Object|i|0|1|
CSSStyleSheet|StyleSheet|c|0|1|
CSSSupportsRule|CSSConditionRule|i|0|1|
Cache|Object|i|0|1|
CacheStorage|Object|i|0|1|
CanvasGradient|Object|i|0|1|
CanvasPattern|Object|i|0|1|
CanvasRenderingContext2D|Object|i|0|1|
CaretPosition|Object|i|0|1|
ClipboardEvent|Event|r|1|1|
CloseEvent|Event|r|1|1|
CommandEvent|Event|r|1|1|
Comment|CharacterData|c|0|1|
UIEvent|Event|r|1|1|
CompositionEvent|UIEvent|r|1|1|
ContentVisibilityAutoStateChangeEvent|Event|r|1|1|
CountQueuingStrategy|Object|r|1|1|
CompressionStream|Object|r|1|1|
DecompressionStream|Object|r|1|1|
CustomElementRegistry|Object|i|0|1|
CustomEvent|Event|r|1|1|
CustomStateSet|Object|i|0|1|
DOMException|Error|c|0|1|INDEX_SIZE_ERR=1,DOMSTRING_SIZE_ERR=2,HIERARCHY_REQUEST_ERR=3,WRONG_DOCUMENT_ERR=4,INVALID_CHARACTER_ERR=5,NO_DATA_ALLOWED_ERR=6,NO_MODIFICATION_ALLOWED_ERR=7,NOT_FOUND_ERR=8,NOT_SUPPORTED_ERR=9,INUSE_ATTRIBUTE_ERR=10,INVALID_STATE_ERR=11,SYNTAX_ERR=12,INVALID_MODIFICATION_ERR=13,NAMESPACE_ERR=14,INVALID_ACCESS_ERR=15,VALIDATION_ERR=16,TYPE_MISMATCH_ERR=17,SECURITY_ERR=18,NETWORK_ERR=19,ABORT_ERR=20,URL_MISMATCH_ERR=21,QUOTA_EXCEEDED_ERR=22,TIMEOUT_ERR=23,INVALID_NODE_TYPE_ERR=24,DATA_CLONE_ERR=25
DOMImplementation|Object|i|0|1|
DOMMatrixReadOnly|Object|c|0|1|
DOMMatrix|DOMMatrixReadOnly|c|0|1|
DOMParser|Object|c|0|1|
DOMPointReadOnly|Object|c|0|1|
DOMPoint|DOMPointReadOnly|c|0|1|
DOMQuad|Object|c|0|1|
DOMRectReadOnly|Object|c|0|1|
DOMRect|DOMRectReadOnly|c|0|1|
DOMRectList|Object|i|0|1|
DOMStringList|Object|i|0|1|
DOMStringMap|Object|i|0|1|
DOMTokenList|Object|i|0|1|
DataTransfer|Object|c|0|1|
DataTransferItem|Object|i|0|1|
DataTransferItemList|Object|i|0|1|
DeviceMotionEvent|Event|r|1|1|
DeviceOrientationEvent|Event|r|1|1|
Document|Node|c|0|1|
DocumentFragment|Node|c|0|1|
DocumentTimeline|AnimationTimeline|c|0|1|
DocumentType|Node|i|0|1|
MouseEvent|UIEvent|r|1|1|
DragEvent|MouseEvent|r|1|1|
ElementInternals|Object|i|0|1|
ErrorEvent|Event|r|1|1|
External|Object|i|0|1|
File|Blob|r|2|1|
FileList|Object|i|0|1|
FileReader|EventTarget|c|0|1|EMPTY=0,LOADING=1,DONE=2
FocusEvent|UIEvent|r|1|1|
FontFace|Object|r|2|1|
FormData|Object|c|0|1|
FormDataEvent|Event|r|2|1|
GamepadEvent|Event|r|1|1|
HTMLAllCollection|Object|i|0|1|
HTMLAnchorElement|HTMLElement|i|0|1|
HTMLAreaElement|HTMLElement|i|0|1|
HTMLAudioElement|HTMLMediaElement|i|0|1|
HTMLBRElement|HTMLElement|i|0|1|
HTMLBaseElement|HTMLElement|i|0|1|
HTMLBodyElement|HTMLElement|i|0|1|
HTMLButtonElement|HTMLElement|i|0|1|
HTMLCanvasElement|HTMLElement|i|0|1|
HTMLCollection|Object|i|0|1|
HTMLDListElement|HTMLElement|i|0|1|
HTMLDataElement|HTMLElement|i|0|1|
HTMLDataListElement|HTMLElement|i|0|1|
HTMLDetailsElement|HTMLElement|i|0|1|
HTMLDialogElement|HTMLElement|i|0|1|
HTMLDirectoryElement|HTMLElement|i|0|1|
HTMLDivElement|HTMLElement|i|0|1|
HTMLDocument|Document|i|0|1|
HTMLEmbedElement|HTMLElement|i|0|1|
HTMLFieldSetElement|HTMLElement|i|0|1|
HTMLFontElement|HTMLElement|i|0|1|
HTMLFormControlsCollection|HTMLCollection|i|0|1|
HTMLFormElement|HTMLElement|i|0|1|
HTMLFrameElement|HTMLElement|i|0|1|
HTMLFrameSetElement|HTMLElement|i|0|1|
HTMLHRElement|HTMLElement|i|0|1|
HTMLHeadElement|HTMLElement|i|0|1|
HTMLHeadingElement|HTMLElement|i|0|1|
HTMLHtmlElement|HTMLElement|i|0|1|
HTMLIFrameElement|HTMLElement|i|0|1|
HTMLImageElement|HTMLElement|i|0|1|
HTMLInputElement|HTMLElement|i|0|1|
HTMLLIElement|HTMLElement|i|0|1|
HTMLLabelElement|HTMLElement|i|0|1|
HTMLLegendElement|HTMLElement|i|0|1|
HTMLLinkElement|HTMLElement|i|0|1|
HTMLMapElement|HTMLElement|i|0|1|
HTMLMarqueeElement|HTMLElement|i|0|1|
HTMLMenuElement|HTMLElement|i|0|1|
HTMLMetaElement|HTMLElement|i|0|1|
HTMLMeterElement|HTMLElement|i|0|1|
HTMLModElement|HTMLElement|i|0|1|
HTMLOListElement|HTMLElement|i|0|1|
HTMLObjectElement|HTMLElement|i|0|1|
HTMLOptGroupElement|HTMLElement|i|0|1|
HTMLOptionElement|HTMLElement|i|0|1|
HTMLOptionsCollection|HTMLCollection|i|0|1|
HTMLOutputElement|HTMLElement|i|0|1|
HTMLParagraphElement|HTMLElement|i|0|1|
HTMLParamElement|HTMLElement|i|0|1|
HTMLPictureElement|HTMLElement|i|0|1|
HTMLPreElement|HTMLElement|i|0|1|
HTMLProgressElement|HTMLElement|i|0|1|
HTMLQuoteElement|HTMLElement|i|0|1|
HTMLScriptElement|HTMLElement|i|0|1|
HTMLSelectElement|HTMLElement|i|0|1|
HTMLSlotElement|HTMLElement|i|0|1|
HTMLSourceElement|HTMLElement|i|0|1|
HTMLSpanElement|HTMLElement|i|0|1|
HTMLStyleElement|HTMLElement|i|0|1|
HTMLTableCaptionElement|HTMLElement|i|0|1|
HTMLTableCellElement|HTMLElement|i|0|1|
HTMLTableColElement|HTMLElement|i|0|1|
HTMLTableElement|HTMLElement|i|0|1|
HTMLTableRowElement|HTMLElement|i|0|1|
HTMLTableSectionElement|HTMLElement|i|0|1|
HTMLTemplateElement|HTMLElement|i|0|1|
HTMLTextAreaElement|HTMLElement|i|0|1|
HTMLTimeElement|HTMLElement|i|0|1|
HTMLTitleElement|HTMLElement|i|0|1|
HTMLTrackElement|HTMLElement|i|0|1|NONE=0,LOADING=1,LOADED=2,ERROR=3
HTMLUListElement|HTMLElement|i|0|1|
HTMLUnknownElement|HTMLElement|i|0|1|
HTMLVideoElement|HTMLMediaElement|i|0|1|
HashChangeEvent|Event|r|1|1|
Headers|Object|c|0|1|
History|Object|i|0|1|
Crypto|Object|i|0|1|
CryptoKey|Object|i|0|1|
SubtleCrypto|Object|i|0|1|
IDBCursor|Object|i|0|1|
IDBCursorWithValue|IDBCursor|i|0|1|
IDBDatabase|EventTarget|i|0|1|
IDBFactory|Object|i|0|1|
IDBIndex|Object|i|0|1|
IDBKeyRange|Object|i|0|1|
IDBObjectStore|Object|i|0|1|
IDBRequest|EventTarget|i|0|1|
IDBOpenDBRequest|IDBRequest|i|0|1|
IDBTransaction|EventTarget|i|0|1|
IDBVersionChangeEvent|Event|r|1|1|
Image|HTMLElement|c|0|HTMLImageElement|
ImageBitmap|Object|i|0|1|
ImageBitmapRenderingContext|Object|i|0|1|
ImageData|Object|r|2|1|
InputEvent|UIEvent|r|1|1|
IntersectionObserver|Object|r|1|1|
IntersectionObserverEntry|Object|i|0|1|
KeyboardEvent|UIEvent|r|1|1|DOM_KEY_LOCATION_STANDARD=0,DOM_KEY_LOCATION_LEFT=1,DOM_KEY_LOCATION_RIGHT=2,DOM_KEY_LOCATION_NUMPAD=3
KeyframeEffect|AnimationEffect|r|1|1|
Location|Object|i|0|1|
Geolocation|Object|i|0|1|
GeolocationPosition|Object|i|0|1|
GeolocationCoordinates|Object|i|0|1|
GeolocationPositionError|Object|i|0|1|PERMISSION_DENIED=1,POSITION_UNAVAILABLE=2,TIMEOUT=3
CredentialsContainer|Object|i|0|1|
Credential|Object|i|0|1|
MediaDevices|EventTarget|i|0|1|
MediaDeviceInfo|Object|i|0|1|
InputDeviceInfo|MediaDeviceInfo|i|0|1|
WakeLock|Object|i|0|1|
WakeLockSentinel|EventTarget|i|0|1|
CookieStore|EventTarget|i|0|1|
CookieChangeEvent|Event|r|1|1|
NetworkInformation|EventTarget|i|0|1|
SpeechSynthesis|EventTarget|i|0|1|
SpeechSynthesisUtterance|EventTarget|c|0|1|
SpeechSynthesisVoice|Object|i|0|1|
SpeechSynthesisEvent|Event|r|2|1|
SpeechSynthesisErrorEvent|SpeechSynthesisEvent|r|2|1|
MathMLElement|Element|i|0|1|
MediaError|Object|i|0|1|MEDIA_ERR_ABORTED=1,MEDIA_ERR_NETWORK=2,MEDIA_ERR_DECODE=3,MEDIA_ERR_SRC_NOT_SUPPORTED=4
MediaList|Object|i|0|1|
MediaQueryList|EventTarget|i|0|1|
MediaQueryListEvent|Event|r|1|1|
MessageChannel|Object|c|0|1|
MessageEvent|Event|r|1|1|
MessagePort|EventTarget|i|0|1|
MimeType|Object|i|0|1|
MimeTypeArray|Object|i|0|1|
MutationObserver|Object|r|1|1|
MutationRecord|Object|i|0|1|
NamedNodeMap|Object|i|0|1|
NavigationHistoryEntry|EventTarget|i|0|1|
Navigator|Object|i|0|1|
Navigation|EventTarget|i|0|1|
NodeIterator|Object|i|0|1|
NodeList|Object|i|0|1|
Notification|EventTarget|r|1|1|
OffscreenCanvas|EventTarget|r|2|1|
OffscreenCanvasRenderingContext2D|Object|i|0|1|
Option|HTMLElement|c|0|HTMLOptionElement|
PageRevealEvent|Event|r|1|1|
PageSwapEvent|Event|r|1|1|
PageTransitionEvent|Event|r|1|1|
Path2D|Object|c|0|1|
Performance|EventTarget|i|0|1|
PerformanceEntry|Object|i|0|1|
PerformanceMark|PerformanceEntry|r|1|1|
PerformanceMeasure|PerformanceEntry|i|0|1|
PerformanceNavigation|Object|i|0|1|TYPE_NAVIGATE=0,TYPE_RELOAD=1,TYPE_BACK_FORWARD=2,TYPE_RESERVED=255
PerformanceResourceTiming|PerformanceEntry|i|0|1|
PerformanceNavigationTiming|PerformanceResourceTiming|i|0|1|
PerformanceObserver|Object|r|1|1|
PerformanceObserverEntryList|Object|i|0|1|
PerformanceTiming|Object|i|0|1|
Plugin|Object|i|0|1|
PluginArray|Object|i|0|1|
PointerEvent|MouseEvent|r|1|1|
PopStateEvent|Event|r|1|1|
ProcessingInstruction|CharacterData|i|0|1|
ProgressEvent|Event|r|1|1|
PromiseRejectionEvent|Event|r|2|1|
QuotaExceededError|DOMException|c|0|1|
RadioNodeList|NodeList|i|0|1|
Range|AbstractRange|c|0|1|START_TO_START=0,START_TO_END=1,END_TO_END=2,END_TO_START=3
ReadableByteStreamController|Object|i|0|1|
ReadableStream|Object|c|0|1|
ReadableStreamBYOBReader|Object|r|1|1|
ReadableStreamBYOBRequest|Object|i|0|1|
ReadableStreamDefaultController|Object|i|0|1|
ReadableStreamDefaultReader|Object|r|1|1|
Request|Object|r|1|1|
ResizeObserver|Object|r|1|1|
ResizeObserverEntry|Object|i|0|1|
ResizeObserverSize|Object|i|0|1|
Response|Object|c|0|1|
SVGElement|Element|i|0|1|
SVGGraphicsElement|SVGElement|i|0|1|
SVGSVGElement|SVGGraphicsElement|i|0|1|SVG_ZOOMANDPAN_UNKNOWN=0,SVG_ZOOMANDPAN_DISABLE=1,SVG_ZOOMANDPAN_MAGNIFY=2
SVGAElement|SVGGraphicsElement|i|0|1|
SVGAngle|Object|i|0|1|SVG_ANGLETYPE_UNKNOWN=0,SVG_ANGLETYPE_UNSPECIFIED=1,SVG_ANGLETYPE_DEG=2,SVG_ANGLETYPE_RAD=3,SVG_ANGLETYPE_GRAD=4
SVGAnimatedAngle|Object|i|0|1|
SVGAnimatedBoolean|Object|i|0|1|
SVGAnimatedEnumeration|Object|i|0|1|
SVGAnimatedInteger|Object|i|0|1|
SVGAnimatedLength|Object|i|0|1|
SVGAnimatedLengthList|Object|i|0|1|
SVGAnimatedNumber|Object|i|0|1|
SVGAnimatedNumberList|Object|i|0|1|
SVGAnimatedPreserveAspectRatio|Object|i|0|1|
SVGAnimatedRect|Object|i|0|1|
SVGAnimatedString|Object|i|0|1|
SVGAnimatedTransformList|Object|i|0|1|
SVGAnimationElement|SVGElement|i|0|1|
SVGClipPathElement|SVGElement|i|0|1|
SVGComponentTransferFunctionElement|SVGElement|i|0|1|SVG_FECOMPONENTTRANSFER_TYPE_UNKNOWN=0,SVG_FECOMPONENTTRANSFER_TYPE_IDENTITY=1,SVG_FECOMPONENTTRANSFER_TYPE_TABLE=2,SVG_FECOMPONENTTRANSFER_TYPE_DISCRETE=3,SVG_FECOMPONENTTRANSFER_TYPE_LINEAR=4,SVG_FECOMPONENTTRANSFER_TYPE_GAMMA=5
SVGDefsElement|SVGGraphicsElement|i|0|1|
SVGDescElement|SVGElement|i|0|1|
SVGFEBlendElement|SVGElement|i|0|1|SVG_FEBLEND_MODE_UNKNOWN=0,SVG_FEBLEND_MODE_NORMAL=1,SVG_FEBLEND_MODE_MULTIPLY=2,SVG_FEBLEND_MODE_SCREEN=3,SVG_FEBLEND_MODE_DARKEN=4,SVG_FEBLEND_MODE_LIGHTEN=5,SVG_FEBLEND_MODE_OVERLAY=6,SVG_FEBLEND_MODE_COLOR_DODGE=7,SVG_FEBLEND_MODE_COLOR_BURN=8,SVG_FEBLEND_MODE_HARD_LIGHT=9,SVG_FEBLEND_MODE_SOFT_LIGHT=10,SVG_FEBLEND_MODE_DIFFERENCE=11,SVG_FEBLEND_MODE_EXCLUSION=12,SVG_FEBLEND_MODE_HUE=13,SVG_FEBLEND_MODE_SATURATION=14,SVG_FEBLEND_MODE_COLOR=15,SVG_FEBLEND_MODE_LUMINOSITY=16
SVGFEColorMatrixElement|SVGElement|i|0|1|SVG_FECOLORMATRIX_TYPE_UNKNOWN=0,SVG_FECOLORMATRIX_TYPE_MATRIX=1,SVG_FECOLORMATRIX_TYPE_SATURATE=2,SVG_FECOLORMATRIX_TYPE_HUEROTATE=3,SVG_FECOLORMATRIX_TYPE_LUMINANCETOALPHA=4
SVGFEComponentTransferElement|SVGElement|i|0|1|
SVGFECompositeElement|SVGElement|i|0|1|SVG_FECOMPOSITE_OPERATOR_UNKNOWN=0,SVG_FECOMPOSITE_OPERATOR_OVER=1,SVG_FECOMPOSITE_OPERATOR_IN=2,SVG_FECOMPOSITE_OPERATOR_OUT=3,SVG_FECOMPOSITE_OPERATOR_ATOP=4,SVG_FECOMPOSITE_OPERATOR_XOR=5,SVG_FECOMPOSITE_OPERATOR_ARITHMETIC=6
SVGFEConvolveMatrixElement|SVGElement|i|0|1|SVG_EDGEMODE_UNKNOWN=0,SVG_EDGEMODE_DUPLICATE=1,SVG_EDGEMODE_WRAP=2,SVG_EDGEMODE_NONE=3
SVGFEDiffuseLightingElement|SVGElement|i|0|1|
SVGFEDisplacementMapElement|SVGElement|i|0|1|SVG_CHANNEL_UNKNOWN=0,SVG_CHANNEL_R=1,SVG_CHANNEL_G=2,SVG_CHANNEL_B=3,SVG_CHANNEL_A=4
SVGFEDistantLightElement|SVGElement|i|0|1|
SVGFEDropShadowElement|SVGElement|i|0|1|
SVGFEFloodElement|SVGElement|i|0|1|
SVGFEFuncAElement|SVGComponentTransferFunctionElement|i|0|1|
SVGFEFuncBElement|SVGComponentTransferFunctionElement|i|0|1|
SVGFEFuncGElement|SVGComponentTransferFunctionElement|i|0|1|
SVGFEFuncRElement|SVGComponentTransferFunctionElement|i|0|1|
SVGFEGaussianBlurElement|SVGElement|i|0|1|
SVGFEImageElement|SVGElement|i|0|1|
SVGFEMergeElement|SVGElement|i|0|1|
SVGFEMergeNodeElement|SVGElement|i|0|1|
SVGFEMorphologyElement|SVGElement|i|0|1|SVG_MORPHOLOGY_OPERATOR_UNKNOWN=0,SVG_MORPHOLOGY_OPERATOR_ERODE=1,SVG_MORPHOLOGY_OPERATOR_DILATE=2
SVGFEOffsetElement|SVGElement|i|0|1|
SVGFEPointLightElement|SVGElement|i|0|1|
SVGFESpecularLightingElement|SVGElement|i|0|1|
SVGFESpotLightElement|SVGElement|i|0|1|
SVGFETileElement|SVGElement|i|0|1|
SVGFETurbulenceElement|SVGElement|i|0|1|SVG_TURBULENCE_TYPE_UNKNOWN=0,SVG_TURBULENCE_TYPE_FRACTALNOISE=1,SVG_TURBULENCE_TYPE_TURBULENCE=2,SVG_STITCHTYPE_UNKNOWN=0,SVG_STITCHTYPE_STITCH=1,SVG_STITCHTYPE_NOSTITCH=2
SVGFilterElement|SVGElement|i|0|1|
SVGForeignObjectElement|SVGGraphicsElement|i|0|1|
SVGGElement|SVGGraphicsElement|i|0|1|
SVGGeometryElement|SVGGraphicsElement|i|0|1|
SVGGradientElement|SVGElement|i|0|1|SVG_SPREADMETHOD_UNKNOWN=0,SVG_SPREADMETHOD_PAD=1,SVG_SPREADMETHOD_REFLECT=2,SVG_SPREADMETHOD_REPEAT=3
SVGImageElement|SVGGraphicsElement|i|0|1|
SVGLength|Object|i|0|1|SVG_LENGTHTYPE_UNKNOWN=0,SVG_LENGTHTYPE_NUMBER=1,SVG_LENGTHTYPE_PERCENTAGE=2,SVG_LENGTHTYPE_EMS=3,SVG_LENGTHTYPE_EXS=4,SVG_LENGTHTYPE_PX=5,SVG_LENGTHTYPE_CM=6,SVG_LENGTHTYPE_MM=7,SVG_LENGTHTYPE_IN=8,SVG_LENGTHTYPE_PT=9,SVG_LENGTHTYPE_PC=10
SVGLengthList|Object|i|0|1|
SVGLineElement|SVGGeometryElement|i|0|1|
SVGLinearGradientElement|SVGGradientElement|i|0|1|
SVGMPathElement|SVGElement|i|0|1|
SVGMarkerElement|SVGElement|i|0|1|SVG_MARKERUNITS_UNKNOWN=0,SVG_MARKERUNITS_USERSPACEONUSE=1,SVG_MARKERUNITS_STROKEWIDTH=2,SVG_MARKER_ORIENT_UNKNOWN=0,SVG_MARKER_ORIENT_AUTO=1,SVG_MARKER_ORIENT_ANGLE=2
SVGMaskElement|SVGElement|i|0|1|
SVGMatrix|Object|i|0|1|
SVGMetadataElement|SVGElement|i|0|1|
SVGNumber|Object|i|0|1|
SVGNumberList|Object|i|0|1|
SVGPathElement|SVGGeometryElement|i|0|1|
SVGPatternElement|SVGElement|i|0|1|
SVGPoint|Object|i|0|1|
SVGPointList|Object|i|0|1|
SVGPolygonElement|SVGGeometryElement|i|0|1|
SVGPolylineElement|SVGGeometryElement|i|0|1|
SVGPreserveAspectRatio|Object|i|0|1|SVG_PRESERVEASPECTRATIO_UNKNOWN=0,SVG_PRESERVEASPECTRATIO_NONE=1,SVG_PRESERVEASPECTRATIO_XMINYMIN=2,SVG_PRESERVEASPECTRATIO_XMIDYMIN=3,SVG_PRESERVEASPECTRATIO_XMAXYMIN=4,SVG_PRESERVEASPECTRATIO_XMINYMID=5,SVG_PRESERVEASPECTRATIO_XMIDYMID=6,SVG_PRESERVEASPECTRATIO_XMAXYMID=7,SVG_PRESERVEASPECTRATIO_XMINYMAX=8,SVG_PRESERVEASPECTRATIO_XMIDYMAX=9,SVG_PRESERVEASPECTRATIO_XMAXYMAX=10,SVG_MEETORSLICE_UNKNOWN=0,SVG_MEETORSLICE_MEET=1,SVG_MEETORSLICE_SLICE=2
SVGRadialGradientElement|SVGGradientElement|i|0|1|
SVGRect|Object|i|0|1|
SVGRectElement|SVGGeometryElement|i|0|1|
SVGScriptElement|SVGElement|i|0|1|
SVGSetElement|SVGAnimationElement|i|0|1|
SVGStopElement|SVGElement|i|0|1|
SVGStringList|Object|i|0|1|
SVGStyleElement|SVGElement|i|0|1|
SVGSwitchElement|SVGGraphicsElement|i|0|1|
SVGSymbolElement|SVGGraphicsElement|i|0|1|
SVGTextContentElement|SVGGraphicsElement|i|0|1|LENGTHADJUST_UNKNOWN=0,LENGTHADJUST_SPACING=1,LENGTHADJUST_SPACINGANDGLYPHS=2
SVGTextPathElement|SVGTextContentElement|i|0|1|TEXTPATH_METHODTYPE_UNKNOWN=0,TEXTPATH_METHODTYPE_ALIGN=1,TEXTPATH_METHODTYPE_STRETCH=2,TEXTPATH_SPACINGTYPE_UNKNOWN=0,TEXTPATH_SPACINGTYPE_AUTO=1,TEXTPATH_SPACINGTYPE_EXACT=2
SVGTextPositioningElement|SVGTextContentElement|i|0|1|
SVGTitleElement|SVGElement|i|0|1|
SVGTransform|Object|i|0|1|SVG_TRANSFORM_UNKNOWN=0,SVG_TRANSFORM_MATRIX=1,SVG_TRANSFORM_TRANSLATE=2,SVG_TRANSFORM_SCALE=3,SVG_TRANSFORM_ROTATE=4,SVG_TRANSFORM_SKEWX=5,SVG_TRANSFORM_SKEWY=6
SVGTransformList|Object|i|0|1|
SVGUnitTypes|Object|i|0|1|SVG_UNIT_TYPE_UNKNOWN=0,SVG_UNIT_TYPE_USERSPACEONUSE=1,SVG_UNIT_TYPE_OBJECTBOUNDINGBOX=2
SVGUseElement|SVGGraphicsElement|i|0|1|
SVGViewElement|SVGElement|i|0|1|SVG_ZOOMANDPAN_UNKNOWN=0,SVG_ZOOMANDPAN_DISABLE=1,SVG_ZOOMANDPAN_MAGNIFY=2
SVGAnimateElement|SVGAnimationElement|i|0|1|
SVGAnimateMotionElement|SVGAnimationElement|i|0|1|
SVGAnimateTransformElement|SVGAnimationElement|i|0|1|
SVGCircleElement|SVGGeometryElement|i|0|1|
SVGEllipseElement|SVGGeometryElement|i|0|1|
SVGTSpanElement|SVGTextPositioningElement|i|0|1|
SVGTextElement|SVGTextPositioningElement|i|0|1|
Screen|EventTarget|i|0|1|
ScreenOrientation|EventTarget|i|0|1|
SecurityPolicyViolationEvent|Event|r|1|1|
Selection|Object|i|0|1|
ShadowRoot|DocumentFragment|i|0|1|
StaticRange|AbstractRange|r|1|1|
Storage|Object|i|0|1|
StorageEvent|Event|r|1|1|
StylePropertyMapReadOnly|Object|i|0|1|
StylePropertyMap|StylePropertyMapReadOnly|i|0|1|
StyleSheetList|Object|i|0|1|
SubmitEvent|Event|r|1|1|
TextDecoder|Object|c|0|1|
TextDecoderStream|Object|c|0|1|
TextEncoder|Object|c|0|1|
TextEncoderStream|Object|c|0|1|
TextEvent|UIEvent|i|0|1|
TextMetrics|Object|i|0|1|
TextTrack|EventTarget|i|0|1|
TextTrackCue|EventTarget|i|0|1|
VTTCue|TextTrackCue|r|3|1|
TextTrackCueList|Object|i|0|1|
TextTrackList|EventTarget|i|0|1|
TimeRanges|Object|i|0|1|
ToggleEvent|Event|r|1|1|
Touch|Object|r|1|1|
TouchEvent|UIEvent|r|1|1|
TouchList|Object|i|0|1|
TrackEvent|Event|r|1|1|
TransformStream|Object|c|0|1|
TransformStreamDefaultController|Object|i|0|1|
TransitionEvent|Event|r|1|1|
TreeWalker|Object|i|0|1|
URL|Object|r|1|1|
URLSearchParams|Object|c|0|1|
UserActivation|Object|i|0|1|
ValidityState|Object|i|0|1|
VisualViewport|EventTarget|i|0|1|
WebKitMutationObserver|Object|r|1|MutationObserver|
WebSocket|EventTarget|r|1|1|CONNECTING=0,OPEN=1,CLOSING=2,CLOSED=3
WheelEvent|MouseEvent|r|1|1|DOM_DELTA_PIXEL=0,DOM_DELTA_LINE=1,DOM_DELTA_PAGE=2
Window||i|0|1|TEMPORARY=0,PERSISTENT=1
Worker|EventTarget|r|1|1|
WritableStream|Object|c|0|1|
WritableStreamDefaultController|Object|i|0|1|
WritableStreamDefaultWriter|Object|r|1|1|
XMLDocument|Document|i|0|1|
XMLHttpRequestEventTarget|EventTarget|i|0|1|
XMLHttpRequest|XMLHttpRequestEventTarget|c|0|1|UNSENT=0,OPENED=1,HEADERS_RECEIVED=2,LOADING=3,DONE=4
XMLHttpRequestUpload|XMLHttpRequestEventTarget|i|0|1|
XMLSerializer|Object|c|0|1|
XPathEvaluator|Object|c|0|1|
XPathExpression|Object|i|0|1|
XPathResult|Object|i|0|1|ANY_TYPE=0,NUMBER_TYPE=1,STRING_TYPE=2,BOOLEAN_TYPE=3,UNORDERED_NODE_ITERATOR_TYPE=4,ORDERED_NODE_ITERATOR_TYPE=5,UNORDERED_NODE_SNAPSHOT_TYPE=6,ORDERED_NODE_SNAPSHOT_TYPE=7,ANY_UNORDERED_NODE_TYPE=8,FIRST_ORDERED_NODE_TYPE=9
TrustedHTML|Object|i|0|1|
TrustedScript|Object|i|0|1|
TrustedScriptURL|Object|i|0|1|
TrustedTypePolicy|Object|i|0|1|
TrustedTypePolicyFactory|Object|i|0|1|
Permissions|Object|i|0|1|
PermissionStatus|EventTarget|i|0|1|
Clipboard|EventTarget|i|0|1|
ClipboardItem|Object|r|1|1|
BaseAudioContext|EventTarget|i|0|1|
AudioContext|BaseAudioContext|c|0|1|
OfflineAudioContext|BaseAudioContext|r|1|1|
AudioNode|EventTarget|i|0|1|
AudioScheduledSourceNode|AudioNode|i|0|1|
AudioDestinationNode|AudioNode|i|0|1|
AudioParam|Object|i|0|1|
AudioListener|Object|i|0|1|
AudioBuffer|Object|r|1|1|
PeriodicWave|Object|r|1|1|
AudioBufferSourceNode|AudioScheduledSourceNode|r|1|1|
OscillatorNode|AudioScheduledSourceNode|r|1|1|
ConstantSourceNode|AudioScheduledSourceNode|r|1|1|
GainNode|AudioNode|r|1|1|
DelayNode|AudioNode|r|1|1|
BiquadFilterNode|AudioNode|r|1|1|
IIRFilterNode|AudioNode|r|2|1|
StereoPannerNode|AudioNode|r|1|1|
PannerNode|AudioNode|r|1|1|
ChannelSplitterNode|AudioNode|r|1|1|
ChannelMergerNode|AudioNode|r|1|1|
AnalyserNode|AudioNode|r|1|1|
WaveShaperNode|AudioNode|r|1|1|
DynamicsCompressorNode|AudioNode|r|1|1|
ConvolverNode|AudioNode|r|1|1|
ScriptProcessorNode|AudioNode|i|0|1|
MediaElementAudioSourceNode|AudioNode|r|2|1|
Worklet|Object|i|0|1|
AudioWorklet|Worklet|i|0|1|
AudioWorkletNode|AudioNode|r|2|1|
AudioParamMap|Object|i|0|1|
AudioProcessingEvent|Event|r|2|1|
OfflineAudioCompletionEvent|Event|r|2|1|
MediaKeySystemAccess|Object|i|0|1|
MediaKeys|Object|i|0|1|
MediaKeySession|EventTarget|i|0|1|
MediaKeyStatusMap|Object|i|0|1|
MediaKeyMessageEvent|Event|r|2|1|
MediaEncryptedEvent|Event|r|1|1|
LockManager|Object|i|0|1|
Scheduler|Object|i|0|1|
TaskSignal|AbortSignal|i|0|1|
TaskController|AbortController|r|0|1|
TaskPriorityChangeEvent|Event|r|2|1|
Navigation|EventTarget|i|0|1|
NavigationHistoryEntry|EventTarget|i|0|1|
NavigateEvent|Event|r|2|1|
NavigationCurrentEntryChangeEvent|Event|r|2|1|
NavigationDestination|Object|i|0|1|
NavigationTransition|Object|i|0|1|
NavigationActivation|Object|i|0|1|
Lock|Object|i|0|1|
FontFaceSet|EventTarget|i|0|1|
FontFaceSetLoadEvent|Event|r|1|1|
MediaSource|EventTarget|r|0|1|
SourceBuffer|EventTarget|i|0|1|
SourceBufferList|EventTarget|i|0|1|
SharedWorker|EventTarget|r|1|1|
StorageManager|Object|i|0|1|
MediaCapabilities|Object|i|0|1|
IdleDeadline|Object|i|0|1|
Gamepad|Object|i|0|1|
GamepadButton|Object|i|0|1|`;
var NODEP=W.Node&&W.Node.prototype;
var fromPrelude=NV.__vitaFromPrelude||function(){return false;};
var SHAPE=NV.__vitaShapeInterfaces;
delete NV.__vitaShapeInterfaces;
if(typeof SHAPE!=='function')return;
var ORIG=Object.create(null);
NV.__vitaOrig=ORIG;
function define(o,k,d){try{Object.defineProperty(o,k,d);}catch(e){}}
/* each interface object that is not a node's: the prelude makes its own
   objects through the same names, and is let through what a page is
   refused (__vitaFromPrelude) */
function mk(C,name,len,kind){
 if(kind==='i')return function(){
  if(!fromPrelude())throw new TypeError("Failed to construct '"+name+
   "': Illegal constructor");
  return new.target?Reflect.construct(C,arguments,new.target)
                   :C.apply(this,arguments);};
 return function(){
  if(!new.target){
   if(fromPrelude())return C.apply(this,arguments);
   throw new TypeError("Failed to construct '"+name+
    "': Please use the 'new' operator, this DOM object constructor cannot be called as a function.");}
  if(arguments.length<len&&!fromPrelude())
   throw new TypeError("Failed to construct '"+name+"': "+len+
    " argument"+(len>1?'s':'')+" required, but only "+
    arguments.length+" present.");
  return Reflect.construct(C,arguments,new.target);};}
/*
 * The rest is done in C (__vitaShapeInterfaces, vita/js/ifaces.c), row by
 * row in TABLE's order, which the script here did and which cost a tenth
 * of the prelude's time:
 *
 *  - an interface that is a node, by WebIDL's inheritance or by sharing
 *    the nodes' prototype, keeps its constructor and prototype, and gets
 *    its length;
 *  - any other gets mk's wrapper, with its name and length, the
 *    implementation's statics, a prototype that says its constructor and
 *    toStringTag, under its parent's where it inherited from nothing or
 *    from an interface further up that its parent sits below;
 *  - a prototype already taken (by the language, or by an interface
 *    earlier in the table) is not shared: the second interface gets one
 *    of its own. One constructor under the names of an interface and one
 *    under it (StyleSheet and CSSStyleSheet) leaves the prototype with
 *    the name the function has, and failing that the one furthest down;
 *  - its interface object is under its parent's, its constants are on it
 *    and on its prototype, and the global is writable, configurable and
 *    not enumerable.
 *
 * The language's own prototypes are never an interface's: TouchList was
 * once Array itself, and giving Array.prototype TouchList's constructor
 * made every array's slice() an illegal construction. A global still
 * waiting for its unit (lazy.js) is not read, which would run the unit:
 * it is shaped when the unit has run.
 */
var ST={win:W,done:Object.create(null),orig:ORIG,claimed:[],nodeP:NODEP,
 mk:mk,later:Object.create(null)};
['Object','Function','Array','Error','Map','Set','WeakMap','WeakSet',
 'Promise','Date','RegExp','String','Number','Boolean','Symbol','BigInt',
 'ArrayBuffer','DataView','Uint8Array','Proxy'].forEach(function(n){
 var c=globalThis[n];if(c&&c.prototype)ST.claimed.push(c.prototype);});
/* a script element's alone: the element interfaces were made with one set of
   statics, and each had it */
if(W.HTMLScriptElement)W.HTMLScriptElement.supports=function(type){
 type=String(type);
 return type==='classic'||type==='module'||type==='importmap';};
SHAPE(TABLE,ST);
/* Audio, Image and Option are functions that make an element, under no
   interface; and a window is an EventTarget */
['Audio','Image','Option'].forEach(function(n){
 if(W[n])Object.setPrototypeOf(W[n],Function.prototype);});
if(W.Window&&W.EventTarget)Object.setPrototypeOf(W.Window,W.EventTarget);
/* what every kind of sheet has is StyleSheet's */
if(W.StyleSheet&&W.CSSStyleSheet)['type','href','ownerNode','parentStyleSheet','title','media',
 'disabled'].forEach(function(k){
 var P=W.CSSStyleSheet.prototype,d=Object.getOwnPropertyDescriptor(P,k);
 if(d&&delete P[k])define(W.StyleSheet.prototype,k,d);});
/* the interfaces of a unit that has run since (lazy.js) */
if(Object.keys(ST.later).length)
 Object.defineProperty(NV,'__vitaShapeLater',{value:function(){
  if(Object.keys(ST.later).length)SHAPE(TABLE,ST,true);}});
/* what the browser's own code says REAL.X for (natives-open.js), taken from
   the window before a page has it, or as the unit that makes it has run */
var OWNED=(
 'AbortController AbortSignal AnimationEvent AnimationPlaybackEvent Attr '+
 'BeforeUnloadEvent Blob CSSFontFaceRule CSSGroupingRule '+
 'CSSKeyframesRule CSSMediaRule CSSRule CSSRuleList CSSStyleDeclaration '+
 'CSSStyleRule CSSStyleSheet CaretPosition CharacterData ClipboardEvent '+
 'CloseEvent CompositionEvent CookieChangeEvent Crypto '+
 'CustomElementRegistry DOMException DOMImplementation DOMMatrix '+
 'DOMMatrixReadOnly DOMParser DOMPoint DOMPointReadOnly DOMQuad DOMRect '+
 'DOMRectReadOnly DOMStringList DataTransfer DataTransferItem '+
 'DataTransferItemList Document Element ErrorEvent Event EventTarget '+
 'File FileList FocusEvent FontFace FormData FormDataEvent Gamepad '+
 'GamepadButton GamepadEvent GeolocationPositionError HTMLElement '+
 'HTMLMediaElement HTMLOptionsCollection HTMLScriptElement '+
 'HTMLUnknownElement HashChangeEvent Headers History Image ImageData '+
 'InputEvent IntersectionObserver KeyboardEvent Location Lock '+
 'MediaDeviceInfo MediaError MediaList MediaQueryList '+
 'MediaQueryListEvent MediaSource MessageChannel MessageEvent '+
 'MessagePort MimeTypeArray MouseEvent MutationObserver MutationRecord '+
 'Navigator Node Notification PageTransitionEvent PerformanceObserver '+
 'PluginArray PointerEvent PopStateEvent ProgressEvent '+
 'PromiseRejectionEvent QuotaExceededError RadioNodeList Range Request '+
 'Response SVGGraphicsElement SVGUnitTypes SecurityPolicyViolationEvent '+
 'Selection ShadowRoot SharedWorker SourceBuffer SourceBufferList '+
 'SpeechSynthesisErrorEvent SpeechSynthesisEvent '+
 'SpeechSynthesisUtterance Storage StorageEvent StyleSheetList '+
 'SubmitEvent TaskPriorityChangeEvent TaskSignal TextDecoder TextEncoder TimeRanges ToggleEvent Touch '+
 'TouchEvent TouchList TrackEvent TransitionEvent UIEvent URL '+
 'URLSearchParams WebSocket WheelEvent Window Worker XMLDocument '+
 'XMLHttpRequest XMLSerializer XPathEvaluator XPathResult'+
 ' Object Array Function String Number Boolean Symbol Date RegExp Error'+
 ' EvalError RangeError ReferenceError SyntaxError TypeError URIError'+
 ' Promise Proxy Reflect Map Set WeakMap WeakSet WeakRef'+
 ' FinalizationRegistry Math JSON ArrayBuffer DataView Int8Array'+
 ' Uint8Array Uint8ClampedArray Int32Array Uint32Array Float32Array'+
 ' Float64Array BigInt').split(' ');
Object.defineProperty(NV,'__vitaKeepReal',{value:function(names){
 var lazy=NV.__vitaIsLazy;
 (names||OWNED).forEach(function(n){
  if(names&&OWNED.indexOf(n)<0||typeof lazy==='function'&&lazy(W,n))return;
  var d=Object.getOwnPropertyDescriptor(W,n);
  if(d&&d.value)Object.defineProperty(REAL,n,{value:d.value,writable:true,
   configurable:true});});}});
NV.__vitaKeepReal();
/* history's states are copied by it (prelude.js) */
NV.__vitaClone=W.structuredClone;
/* the same interface under its old name, as in a browser */
if(W.MutationObserver)define(W,'WebKitMutationObserver',{value:W.MutationObserver,
 writable:true,enumerable:false,configurable:true});
if(W.URL)define(W,'webkitURL',{value:W.URL,writable:true,enumerable:false,
 configurable:true});
if(W.DOMMatrix)define(W,'WebKitCSSMatrix',{value:W.DOMMatrix,
 writable:true,enumerable:false,configurable:true});
/* Document answers instanceof for every document (the prelude makes the
   others with a prototype of their own), and XMLDocument, under it,
   inherited that: none of them is an XMLDocument, as none is one in a
   browser that parses them, so it asks the ordinary way */
if(W.XMLDocument)define(W.XMLDocument,Symbol.hasInstance,{configurable:true,
 value:{[Symbol.hasInstance](v){
  return Function.prototype[Symbol.hasInstance].call(this,v);}}[Symbol.hasInstance]});
/* interfaces no browser shows on a window, and that do nothing here:
   media tracks (behind flags elsewhere), a callback interface that is
   not an object, the worker-only reader, and SharedArrayBuffer, which a
   page that is not cross-origin isolated does not get */
['AudioTrack','AudioTrackList','VideoTrack','VideoTrackList',
 'XPathNSResolver'].forEach(function(n){try{delete W[n];}catch(e){}});
/* a worker's realm runs this as a window first: it gets FileReaderSync
   back when it becomes a worker (__vitaBecomeWorker) */
if(W.FileReaderSync)ORIG.FileReaderSync=W.FileReaderSync;
try{delete W.FileReaderSync;}catch(e){}
/* the engine's own: an error only it throws, and where a function is written */
try{delete W.InternalError;}catch(e){}
['fileName','lineNumber','columnNumber'].forEach(function(k){
 try{delete Function.prototype[k];}catch(e){}});
if(!W.crossOriginIsolated)try{delete W.SharedArrayBuffer;}catch(e){}
/* the prototype every el.dataset is made with (prelude.js) */
if(W.DOMStringMap)NV.__vitaDatasetProto=W.DOMStringMap.prototype;
/* and the DOM's own methods, now that they are what they will be */
ownMethods();
/*
 * What a page is told of the window's own members (VitaSurf): in a browser
 * each is an accessor, and scripts that wrap the browser take its getter --
 * Transcend's consent manager, of getOwnPropertyDescriptor(window,
 * 'document').get, and it stopped there on every site with it. These are
 * values, as `document` made a call each time it is said would cost every
 * page; the engine asks here when a script looks (JS_SetDescriber).
 */
(function(){
 if(typeof NV.__vitaDescribe!=='function')return;
 /* 0 read only; 1 replaced by what a page puts there; 2 kept from it */
 var HOW={__proto__:null,document:2,window:2,top:2,navigator:0,history:0,customElements:0,crypto:0,
  indexedDB:0,clientInformation:1,crossOriginIsolated:0,originAgentCluster:0,
  self:1,frames:1,screen:1,external:1,screenX:1,screenY:1,offscreenBuffering:1,screenLeft:1,screenTop:1,
  locationbar:1,menubar:1,personalbar:1,scrollbars:1,statusbar:1,toolbar:1};
 var WAS={__proto__:null},made={__proto__:null},within=false,k;
 for(k in HOW)if(HOW[k]!==2&&k!=='indexedDB')WAS[k]=W[k];
 ['document','window','navigator','history','customElements','crypto',
  'crossOriginIsolated','originAgentCluster'].forEach(function(k){
  /* an accessor has no value to keep, and made a value was undefined: every
     page's crypto on the Vita, and in no test, as the harness had none */
  var d=Object.getOwnPropertyDescriptor(W,k);
  if(d&&'value' in d)define(W,k,{writable:false});});
 define(W,'console',{enumerable:false});
 define(W,'queueMicrotask',{enumerable:true});
 function called(f,name){
  if(f&&f.name!==name&&(f.name==='get'||f.name==='set'||f.name===''||f.name==='frameGone'))
   define(f,'name',{value:name,configurable:true});}
 /* whose it is asked of: this window, or another, whose getter it is as well */
 function whose(o){
  if(o===undefined||o===null||o===W)return W;
  if(typeof o!=='object'||o.window!==o)throw new TypeError('Illegal invocation');
  return o;}
 NV.__vitaDescribe(W,function(d,name){
  var how=HOW[name],p;
  if(typeof name!=='string')return undefined;
  if(!('value' in d)){
   if(how===undefined&&!/^on[a-z]+$|^(?:inner|outer)(?:Width|Height)$|^(?:scroll|page)[XY]|^(?:devicePixelRatio|name|length|closed|parent|opener|origin|frameElement|isSecureContext|caches|cookieStore|scheduler|status|speechSynthesis|localStorage|sessionStorage|trustedTypes)$/.test(name))return undefined;
   called(d.get,'get '+name);called(d.set,'set '+name);
   if(how===2)d.configurable=false;
   return undefined;}
  if(how===undefined||name in WAS&&d.value!==WAS[name])return undefined;
  /* a script that puts back the descriptor it was given (a test, or one
     that hides a global for a while) makes it the property there is, which
     asked itself for ever */
  p=made[name]||(made[name]={
   get:{get(){var w=whose(this),v;
    if(w!==W)return w[name];
    if(within)return WAS[name];
    within=true;
    try{v=w[name];}finally{within=false;}
    return v;}}.get,
   set:how===1?{set(v){var w=whose(this);
    if(w!==W)w[name]=v;
    else define(W,name,{value:v,writable:true,enumerable:d.enumerable,configurable:true});}}.set:undefined});
  called(p.get,'get '+name);called(p.set,'set '+name);
  return {get:p.get,set:p.set,enumerable:d.enumerable,configurable:how===2?false:d.configurable};});
 /*
  * The document's own getters answer for the page's document alone, which is
  * all `document.body` asks. One a script takes from Document.prototype it may
  * use on a document it made: Transcend's script parses what the page is given
  * in one, and had the page's own body emptied and filled instead.
  */
 var doc=W.document,DP=doc&&W.Document&&W.Document.prototype,taken=new WeakMap(),
  text=Function.prototype.toString;
 if(!DP)return;
 function other(o){
  if(o===doc)return false;
  if(!o||o.nodeType!==9)throw new TypeError('Illegal invocation');
  return true;}
 NV.__vitaDescribe(DP,function(d,name){
  var g=d.get,s=d.set,t;
  if(typeof name!=='string'||!g||!/\{\s*\[native code\]\s*\}\s*$/.test(text.call(g)))return undefined;
  t=taken.get(g);
  if(!t){
   t={get:{get(){return other(this)&&name in this?this[name]:g.call(doc);}}.get,
    set:s?{set(v){if(other(this))this[name]=v;else s.call(doc,v);}}.set:undefined};
   called(t.get,'get '+name);called(t.set,'set '+name);
   taken.set(g,t);taken.set(t.get,t);}
  return {get:t.get,set:t.set,enumerable:d.enumerable,configurable:d.configurable};});
})();
})();
