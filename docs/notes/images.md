# Images, canvas and SVG

What was found, changed and measured, in the order it was written down. Build
numbers are CI builds; a patch number names a file in `patches/`.

## Decode threads and libjpeg

The image decode threads run above the compile threads and below curl's (`DECODE_THREAD_PRIORITY` in `vita_platform.c`), as a page's load waits on its pictures' conversions and the compile threads share their cores: at the compile threads' priority build 975's site test decoded an 855x1368 JPEG in 518 to 1440 ms and 320x180 ones in 70 to 97 ms; whether this was why is for the next log. vdpm's libjpeg-turbo is built with `-DWITH_SIMD=FALSE`, so every JPEG decodes in plain C. `scripts/build-libjpeg-simd.sh` rebuilds the same version with NEON over vdpm's copy.

The startup log says whether NEON is on ("libjpeg SIMD flags").

## AVIF

AVIF is read by `vita/media/avif.c` (the HEIF container: the primary item, alone or a grid, its alpha, rotation and mirroring) and decoded by dav1d (`scripts/build-av-codecs.sh`: its own files compiled without meson, its NEON code in the Vita's, 850 KB of the program), 8, 10 and 12 bits, every subsampling and matrix, on the decode threads, which it needs 30 KB of stack of; NetSurf's handler is `image/nsavif.c` (patch 0854). A picture far larger than it is wanted is averaged down by 2, 4 or 8 as its planes become pixels. NEON's pictures are byte for byte C's.

A `<source type="image/avif">` is passed over, and the Accept header does not name the type: it takes several times as long to decode as the JPEG or WebP a page has beside it, so an AVIF is shown only where it is what an address gives. A file sent as another type is known by its `ftyp` box (`mimesniff__is_avif`), as Chrome knows it. Saved to Photos, one becomes a PNG as a WebP does.

Held to Chrome's (`tests/images/avif.html`, `tests/media/avif-test.c` with 3000 broken files): the crop of a clean aperture is not applied, as Chrome does not either. Not done: a moving AVIF shows its still; colour profiles and wide primaries (BT.2020's come out paler); 4:2:0 colour is not smoothed between its samples, so a hard red edge is blockier. How long one takes on a Vita is not measured.

An `<img>` whose WebP, AVIF or PNG ended before its picture began now gets its `error` event: a PNG had fired `load`, a WebP nothing.

## Which form is asked for (patch 1022)

A picture's Accept header names `image/webp` only where the address has a `.png` in it, path or query (`fetch_names_png` in `content/fetch.c`). A server that picks by the header flattens a transparent picture to JPEG for who does not take WebP, which was a black box behind healthline.com's pictures, and a photograph kept as a PNG is several times the size. Any other address gets the header without it, so a JPEG stays one: in the user's logs since build 980 a WebP took 1250 ms a megapixel (18 pictures) and a JPEG 400 (5), for a file a quarter smaller. Name it for all if a WebP is ever decoded as fast. `tests/headers/image-accept-test.sh`.

## SVG's DOM

SVG's DOM: each SVG element has its interface's prototype as Chrome has it (SVGRectElement, SVGGElement, SVGTextElement and the rest, each under SVGGeometryElement, SVGGraphicsElement or SVGElement: the tag table in nodes.js), where every SVG element had had SVGGraphicsElement's and none of its members. `vita/js/svg.js`, the prelude part after nodes.js (0.5 ms of it natively), gives them their members: the animated values (SVGAnimatedLength over SVGLength, SVGAnimatedRect for the viewBox, SVGAnimatedTransformList with `consolidate()`, which d3's transitions call, SVGAnimatedString for `href` and `xlink:href`, point, number, enumeration and string lists), read from the attributes when asked and written to them when set, at single precision and written with six significant digits, as Chrome keeps them; SVGPoint, SVGMatrix and SVGRect; and the geometry, from the attributes: `getBBox()`, a shape's box and a group's the union of its children's through their transforms (hidden ones and `defs` left out, `use` through what it references), `getCTM()` and `getScreenCTM()` through each viewport's x, y, viewBox and preserveAspectRatio, `getTotalLength()`, `getPointAtLength()`, `isPointInFill()` and `isPointInStroke()` over the path data (shapes made paths, arcs made cubics of at most an eighth of a turn, lengths by Gauss-Legendre), and the text-content methods, measured with the canvas's metrics and presentation attributes such as `font-size` (which computed style does not take in here).

`scripts/gen-interface-tables.py` places on an SVG interface only what it shares with HTMLElement, its mixins, since a name both have (`width`, `href`) is another thing on each: an svg's `width` had been HTML's number, where d3-zoom reads `svg.width.baseVal.value`. `tests/dom/svg-geometry.html` checks 67 values against Chrome's, but three lengths, where Chrome measures a curve by chords and is short (136.908 for 136.905). An SVG element's `className` is an SVGAnimatedString over its `class` attribute (`.baseVal`, settable; `stringProp` on `SVGElement.prototype`), where it had been Element's plain string and d3's `el.className.baseVal` read undefined (`tests/dom/svg-classname.html`).

CSS transforms inside a graphic: the page's rules are written into the drawing as a `matrix()` in the element's `style` (`svg_child_transform` in `box_special.c`, patch 0912), and given to script by `NV.__vitaSvgMatrix`, for `getCTM`, `getBBox`, `getBoundingClientRect` and the computed transform. A percentage is of the viewBox, or with `transform-box: fill-box` of the element's own box, which libsvgtiny measures first by drawing it into a scratch diagram (`svgtiny_element_extent`, patch 0913); stroke-box is taken as fill-box. The origin is 0 0 inside a graphic, by a hint (`hints.c`) as Chrome's own sheet has it. A transform on an outer `<svg>` is its box's, and only its `transform` attribute, under any property, is the drawing's, about the middle and cut at its edges. `tests/paint/svg-inner-transforms.html`, `tests/paint/transform-outer-svg.html`, `tests/images/svg-shape-boxes.html`.

Taps: what a point of an inline `<svg>` is on is found by a second parse of its markup, made when first asked and kept for the graphic last asked about (`box_svg_node_at` in `box_special.c`). `svg_hit_attribute` writes on each element its node's address and which of its fill and stroke take a hit, from `pointer-events`, the paint and visibility; libsvgtiny, with the diagram's `hits` set, makes an area of each; `svg_diagram_hit` (`image/svg.c`) finds the uppermost one, and the address is looked for in the graphic, never followed. A graphic with `pointer-events: none` is asked the same, as Leaflet's is. A link inside one is `box_svg_link`. The D-pad does not stop at such links. `tests/images/svg-hit.html` (650 points), `tests/images/svg-tap-test.sh`.

Not done: text is measured a run at a time, and filters inside a graphic are not drawn, but one (below). An SVG or MathML element's innerHTML, insertAdjacentHTML, outerHTML and createContextualFragment parse as foreign content (`inner_html_foreign`, `inner_html_unwrap` in `qjs.c`, `parseInContext`): parsed as a body's, a framework filling an `<svg>` made HTML elements named rect and path, which take none of the page's SVG rules and none of their attributes. `localName` keeps an SVG element's case (`linearGradient`), `<![CDATA[` is a CDATA section inside SVG and MathML (patch 0782), and a `createContextualFragment` made in the context of its range's start runs its scripts once it is inserted (`tests/dom/svg-inner-html.html`, 17 cases, `tests/dom/contextual-fragment.html`, 13 cases, every answer Chrome's).

## Drawing SVG

Drawing SVG: what is inside an inline `<svg>` takes the page's rules (patch 0779): each element is selected as the graphic is serialised (`svg_child_attributes` in `box_special.c`, at most 3000 a graphic, `SVG_STYLED_MAX`) and what differs from its parent is written as its attributes, and its presentation attributes are hints of the cascade (`css_hint_svg_paint` in `css/hints.c`: fill, stroke, their widths and opacities, the font's, color, display, visibility, line caps and joins, text-anchor, dominant-baseline and fill-rule; a url() is left to the drawing), so `.icon path { fill: ... }` colours it and getComputedStyle reads it; only the outer `<svg>` had taken any rule.

A change inside a drawn graphic (an attribute, a child, a class, a hover) serialises that graphic again and swaps its picture once a turn (`html_svg_note`, `html_svg_refresh` in `html.c`, `box_svg_refresh`), where the page had been built again (`tests/images/svg-inner-styles-test.sh`, 11 cases, of which the build before fails 8; `tests/css/svg-computed-paint.html`, 10 elements, every answer Chrome's). Text is drawn as it is set (libsvgtiny, patch 0781; `svg_redraw_text` in `image/svg.c`): size, weight, slant, a sans, serif or monospace face, fill and opacity, text-anchor over a chunk of runs, dominant-baseline, x, y, dx and dy lists, nested tspans, white space collapsed, and text turned by a transform through a bitmap as a turned box's is (`html_redraw_turned_text`); every text had been 8 points, black and at its own x whatever it asked for, so a chart's labels ran into each other (`tests/images/svg-text-test.sh`, 19 cases, the places Chrome's to a pixel, of which the build before fails all). fill-rule: evenodd fills a path by that rule (`fill_even_odd` in `plot_style_t`, `fb_aa_fill`), text-anchor, dominant-baseline and fill-rule are properties of libcss (patch 0780), libsvgtiny's lengths are CSS's (96 to the inch, an em 16 px, where `em` was read as an exponent and gave 0), a stroke through a quarter turn or a flip keeps its width, and visibility and display are followed. libsvgtiny's elements were gone through against Chrome (patches 0783, 0784): rounded rects, `use` with its own place, size, paint and clip, `symbol`, nested `svg` viewports with every preserveAspectRatio, percentages of the viewBox, clip-path (nested, by clip-rule, of a shape's box), mask by luminance and alpha, patterns, markers, linear and radial gradients with focus, spread, transform, stop-opacity and href, line caps, joins and mitre limits, currentColor and `inherit`, hsl(), CSS transforms and their origin, rules with descendant and child selectors, vector-effect, `switch`, what follows a close without a move, functions and numbers run together as minifiers write them, and an element in error left out where it had ended the drawing.

A change in a graphic that has no box, a hidden store of icons, makes no boxes either: the drawn graphics that have a `<use>` are made again, and every one where a gradient, pattern, clip, mask, filter or marker is in what changed, as a rule may name those (`html_svg_undrawn`, patch 1075, `tests/images/svg-hidden-store-test.sh`). One whose markup comes out the same keeps its picture. eBay fills its store as its icons are first shown, and the page was built again for each, 1.35 s on the Vita; with a rebuild waiting, every `innerText` after it selected its elements by itself, 3.2 s more.

A presentation attribute that spends a variable (`fill="var(--ink)"`) is a declaration: `css_hint_svg_paint` gathers those into one text, parsed as a style attribute is and kept with them (`box_kept_inline_style`), and `css_select_ctx_set_presentation` gives it to the selection, which cascades it under every rule of the page's (in the user's origin, at no specificity). What the cascade does not have, `stop-color` and what is in a `style`, gets its variables' text put in as the graphic is written out (`svg_text_vars` in `box_special.c`). `tests/css/svg-attribute-variables.html`.

Text is drawn as the outline of its letters where a letter's bitmap will not do: in a mask or a clipping path, seen through one that is more than a plain rectangle, or with a stroke. libsvgtiny hands a clip's text over as shapes (`svgtiny_clip_part.text`), and `svg_text_outlines` in `image/svg.c` asks the fonts for the letters as a path (`gui_layout_table.outline`, `framebuffer/glyph_path.h`). Text painted with a gradient still has its mean colour. `tests/paint/svg-text-masks.html`.

A `<use>` may name a drawing in another file (`href="icons.svg#heart"`), of the page's origin alone. `svg_file.c` fetches each file once for a page, as text (two megabytes at most, three for a page: Lifehacker's icons are 1.2), and has the graphics that asked drawn again when it comes; `svg_file_use` in `box_special.c` copies the element out of it, before the `<use>`, with what it refers to there and the file's STYLEs, every id and class under a name of the copy's own, since each file calls its icon `icon`. The copy's variables and `currentColor` are the `<use>`'s. An element is looked for by going over every tag, attribute values skipped at once. `tests/paint/svg-file-use.html`, `large-sprite-test.sh`.

`object-fit` does nothing to an inline `<svg>`, which "img, svg { object-fit: contain }" had shrunk to a picture of 300 by 150 (`tests/paint/svg-object-fit.html`).

An `<image>` in a graphic is a shape of its own in libsvgtiny (`svgtiny_image`: its address, box, matrix and preserveAspectRatio), and `svg_redraw_picture` in `image/svg.c` paints it (patches 1023, 1024): with nothing but rectangles it lies inside to cut it, as any content is drawn; else what shows of it is drawn in white through its clips, masks and opacity, the picture is laid on that, and the result is kept for the next redraw, 4 MB for all graphics. The pictures come through `image/svg_picture.c`, one for each address and shared by every graphic that has it, kept five seconds after the last lets go, since an animation makes its graphic again for each frame. A graphic holds its own as data: addresses, and may name no other, as in any browser; the page's own `<svg>` may, whose addresses `svg_picture_address` in `box_special.c` writes out resolved, asked of the page's policy and marked with a number of this run's (`svg_picture_page_mark`). In a mask it is nothing, a mask being of shapes. USA.gov's icons, Figma's and Illustrator's exports (a pattern of one `<image>`) and faces cut round by an `<svg>` were blank. `tests/paint/svg-pictures.html`.

A mask takes shapes and no lines, so every stroke in one is drawn as its outline (`in_mask` in libsvgtiny, patch 1000): a thin one, or one with round ends and corners, had been left to the painter as a line, and icons drawn as a mask of such strokes (Codecademy's, Streamline's) were blank (`tests/paint/svg-mask-strokes.html`). A pattern of more than 64 tiles is one shape for each of the tile's, its path that of all tiles, where nothing in the tile reaches over its edge (`tiles_fill`); more than a thousand tiles had drawn nothing, and so the dotted grounds of many sites. Tiles under 64 square pixels, when their paths would be longer than `PATTERN_PATH_MAX`, are the mean of their colours. Any other pattern is still drawn a tile at a time, to 1024 (`tests/paint/svg-pattern-tiles.html`).

A mask whose content is one group with a filter that only changes its opacity (`feComponentTransfer` with a `feFuncA` table of two values) lets through what that says: Lottie writes an inverted matte so, and duolingo.com's man in the corner was not drawn (`mask_turned` in libsvgtiny, patch 0994). It is a rectangle of the group's box with the group's shapes over it, so the painter knows nothing of it. No other SVG filter is drawn. `tests/paint/svg-inverted-mask.html`.

A graphic that changes for every frame is paced as CSS animations are (`html_svg_refresh`, patch 0995): what the last picture took to write, read and draw says how long the next waits, twice that once the page has loaded and seven times while it loads, up to two seconds. One out of view is made again once a second. Duolingo's animation is 2200 elements, 750 KB as markup and 13 ms a picture natively, so about a third of a second on the console. Two thirds of that is selecting the elements' styles; the next thing to save is that, for elements no rule of the page can match. `tests/images/svg-away-test.sh`.

Gradients, clips and masks are handed to the plotter with the shape (`struct plot_gradient`, `struct plot_path_clip` in `plot_style.h`, made from the parse in `image/svg.c`), where a linear gradient had been hundreds of triangles and the rest nothing; a wide stroke that is not round, or one scaled more one way than the other, is drawn as the shape of its outline (`svgtiny_wants_outline`). A small graphic is drawn at four times its size and averaged down, and its strokes had not been made wider with it, so Lucide's and Feather's lines were up to a quarter of their width; and a stroke thinner than a pixel covers that much less, where it had been drawn a pixel wide.

The painter is `frontends/framebuffer/aa_path.h`, apart from the plotters so that the native harness paints with it: `VITASURF_PLOT_PAINT=file` writes each WINDOW REDRAW's rectangles, paths and bitmaps (not text) there as a PPM. Set beside Chrome's pictures so, flag-icons' 556 flags differ by 0.5 of 255 a channel on average and none by more than 3.4, where 23 of 100 had differed by more than 5, and samples of devicon, Lucide, openmoji, material-icon-theme, file-icon-vectors and payment-icons come as close; what is left is mix-blend-mode (cryptocurrency-icons) and an opacity over a group whose shapes overlap (`tests/images/svg-features-test.py`, 31 drawings held to Chrome's colours at some 2,600 points).

A page's graphic can say anything: some 100,000 mutated files run under AddressSanitizer with no error or leak, coordinates kept within a million pixels, a path's dashes to 16384, and the elements drawn, one referred to again counting again, to 20000. Not done: textLength, letter-spacing, text along a path (drawn straight), text outlines (outlined text with no fill is drawn whole in its stroke's colour), text through a clip, filters, `image`, and mix-blend-mode.

## Canvas

`canvas.js` is a unit (`lazy.js`) run when a page first gets a context or touches `Path2D`, `ImageData`, `ImageBitmap`, `OffscreenCanvas` or `createImageBitmap`. It keeps a context's state, turns curves into lines in the canvas's own pixels, the transform applied as each part of a path is added, and hands points, text and pictures to `canvas.c`, which draws into the bitmap NetSurf paints for the element. Clips, dashes, joins, caps, shadows, patterns, `Path2D`, hit testing, all 26 compositing operations, `toDataURL` and `toBlob` were stubs that drew nothing or answered with a blank picture. `tests/dom/canvas-scenes.html` holds 80 drawings to Chrome's, `canvas-api.html` 169 answers.

What an object holds is in a private field put on it from outside (`hold`, `held`), out of a page's sight; an `ImageBitmap` and an `OffscreenCanvas` carry theirs in `__vsCanvas` as well, as one made in a worker is drawn by the page. Both are canvas elements the page never sees, a worker's in a document of the unit's own. Setting `width` or `height`, to anything, clears a canvas and its context (`canvas_reset` in `qjs.c`). A picture from another origin without `crossorigin` taints a canvas, which then cannot be read. `filter` takes only `none`, as Safari's lacks it. No WebGL.

In `canvas.c` everything drawn is a coverage (`shape_rows`: 16 sub-scanlines a row, 4 for a shape of very many edges, the spans added up exactly along the row) with a paint, put down through one place, `canvas_lay`, which has the clip, the alpha and the operation in it. A stroke is a box a segment, a wedge or a disc a corner and a cap an end, all wound the same way and filled as one, worked out before the transform so a skewed pen is right. Rectangles of whole pixels in one opaque colour, clearing, and upright pictures into whole pixels have quick paths of their own (natively 0.06 ms to clear 960x544 from 1.3, 8 ms to enlarge a picture to it from 17). A pixel's blend divides by the result alpha through a table of reciprocals (`canvas_recip`), the Cortex-A9 having no divide instruction. A shape wholly outside is left out, and a line's dashes are held to 20,000, as a page can ask for millions.

Text upright and up to 40 px is drawn from the engine's own glyphs, as the page's is; larger, turned, squeezed, stroked or shadowed from their outlines (`fb_getglyph_outline`, patch 0821), at the same advances. The page harness has no font engine: `tests/font/canvas-text-test.c` draws text natively, and 600 drawings of any numbers under AddressSanitizer.

A page that strokes a path it keeps adding to without beginning a new one draws every line again at each stroke, as the specification has it: an analytics script's canvas fingerprint on cnn.com does that, and it was 8 s of its load in build 793's log (`tests/bench/canvas-strokes.html`).

## Blobs as pictures

`URL.createObjectURL`'s addresses have a fetcher (`vita/js/blobfetch.c`), so an `<img>`, a style sheet or a frame can show a Blob: only script's own `fetch` had read the table, and such an image neither loaded nor failed. The bytes are taken when the fetch is made, as a page may revoke the address straight after. A frame's own Blobs are in its top same-origin window's table with bytes of another realm, so the fetcher asks `ArrayBuffer.isView`, not `instanceof`: no `blob:` frame or picture inside a frame had loaded, and Cloudflare's check stood at "Verifying..." for good. A frame's address may be taken back straight after it is set (`blobGone` in `prelude.js`, five seconds and 16 MB), and its document has the Content-Security-Policy of the page that made the address (`js_blob_policy`). `tests/dom/blob-frames.html`.

## Lazy images

Lazy images: an `<img loading=lazy>` is asked for once its box comes within 1250 px of the rows a redraw shows, as Chrome does on a fast network (`html_fetch_object_lazy`, `html_object_lazy_seen` from `html_redraw`, patch 0428); until then its object holds only the address (`lazy_url`), the page's load does not wait for it, a script changing its `src` keeps it waiting, and the speculative fetch of an inserted `<img>` (`html_process_inserted_img`) skips it. Every image had been fetched as its box was made: cnn.com asked for two hundred at once, its carousels' far below the screen, and its own images queued behind them for half a minute.

`tests/images/lazy-server.py`.

## Image sources

Image sources: an `<img>` shows what the HTML standard's selection gives (`html_image_source` in `content/handlers/html/image_source.c`, patch 0458): the first `<source>` of its `<picture>` whose `media` matches and whose `type` this build decodes, else its own `srcset`, with `src` as the 1x candidate unless the set has one or uses widths; a width becomes a density by the `sizes` entry whose media condition matches first (lengths in px, em, rem, viewport units and calc(), min(), max(), clamp(); 100vw by default), and the least density at least 1 wins, else the greatest.

Media are matched by libcss's own parser and matcher (`css_media_query_matches`, patch 0456), as `@media` is. NetSurf had fetched `src` alone: Next.js's images, whose `src` is their largest width, came at full size for a 960 pixel screen, a `<picture>` showed its fallback, and an `<img>` with a `srcset` and no `src` showed nothing. Box construction, the parser's early fetch and a change of `src`, `srcset` or `sizes` on the img, or of `srcset` or `sizes` on its picture's source, all choose this way; `currentSrc` reads it (`__vitaCurrentSrc`). libhubbub knew neither `<source>` nor `<track>` and left them open, so a picture's `<img>` became its source's child; they are inserted and closed at once in body, as the standard has them (patch 0457).

`tests/images/srcset-server.py`.

## Sizes with no source, and SVG by its width (patch 0810)

An `<img>` with no source and no alt text is a replaced box of no natural size (`box_image_no_source`), so one a lazy loader gives its `src` later holds the place its style or its width and height give it; it had been an empty inline. With alt text it is that text.

An inline SVG given a width and no height took its natural height rather than the one its ratio gives: `content_reformat` in `layout_line` read the height back from the object, which only a page's height is for. Sizes by ratio are to the nearest pixel (`layout_ratio`). An image's or object's `border` attribute is a solid border; an iframe is 300 by 150 with a 2px inset border, none where `frameborder` is not a number other than 0. Test, with Chrome's answers: `tests/layout/picture-frame-sizes.html`.

## Pictures on their way (patch 0816)

An `<img>` whose picture has not come (`IMG_WAITING`, `box_image_wait`) is a
replaced box of no size of its own, with the ratio of its `width` and `height`
attributes and no alt text, so it holds the place its style gives it. When the
picture comes, `layout_image_settled` says whether the place was the right
size already, and then the page is not laid out again, only drawn. One that
fails shows its alt text (`box_image_gone`). Each had been nothing tall until
it came, and moved the page. Test, with Chrome's answers:
`tests/images/loading-place-test.sh`.

## Pictures set aside (patch 0815)

When the boxes laid out during the parse are dropped, their pictures wait in
the reuse table for the page's own boxes, and scripts and fetches run
meanwhile. Each is marked `aside`: its box is freed, so the callback touches
nothing but the counts, and a picture that came whole then sends its load
event once taken back. Without it a picture arriving in between wrote to freed
memory; yahoo.com hung the Vita so.

## data: URLs

A long `data:` URL in use is found again by its text (`nsurl__data_find`, the last 16, none held) and its contents are not a path to take dots from. Each naming had been read through some fifteen times: weather.com's restyles spent 1.3 s on the Vita on a dozen icons. The CSS lexer takes the plain characters of a `url()` or a string in one step (`consumePlainChars`). Test: `tests/dom/data-urls-repeated.html`.

## Images with no box

An image script made, or one not displayed, has no box to be fetched for, and had been neither fetched nor heard from: preloaders, galleries and canvas games waited for good. It has a record of its own now (`html_loose_image` in `object.h`, patch 0820), kept on the element and freed with it, asked for as its `src` or `srcset` is set, as markup is parsed into an element outside the document, or as something listens for its load or error (`loose_image_ask` in `qjs.c`). It starts from a task: one in the document by then waits for the boxes, and is dropped if it has got one. The window's load waits for these; building the boxes does not. An image not displayed that no one listens to is still not fetched, where Chrome fetches every one. 256 keep their pictures; the oldest let theirs go and keep their size.

A picture the page has whole, in another image or a preloaded one, is given to a new box at once (`html_object_available`, the HTML standard's list of available images; `hlcache_handle_clone`), so a page that shows what it has fetched and measures it finds its size. Its load event still comes from a task. Pictures that have arrived are laid out when script measures the page, if a layout takes 30 ms or less (`layout_flush_node`).

It asks for a picture's kind before its address (patch 1118). One not yet arrived has no kind, and its address is found by walking every fetch there is, so a page that asks for hundreds at once spent a fifth of its start-up there (Apple Music, 224 ms natively).

`decode()` waits for the picture, and rejects for one that is broken or has no address. `tests/images/script-images.html`, Chrome's answers.

The fetch begun as an image goes into the document is the one it is shown by, box or none (`loose_take_early`, patch 0847). Boxes made during the parse and made again for the page let go of an early fetch no box had taken, and a hidden image then asked for the picture a second time, which an address that answers once refuses. `tests/images/once-test.sh`.

### A changed `alt` (patch 0893)

An image's `alt` set by script is no reason to build anything again: with a picture there, or one on its way, nothing changes, as the text is read when that fails (`box_image_gone`), and with none its text is put in its box and laid out (`box_image_alt_changed`). It had the whole page built again, which cnn.com paid twice a load, 2 s each on the Vita. Test: `tests/layout/img-alt-later.html`.

### Text along a path (patches 0909, 0910)

A `<textPath>` had been drawn as a `<tspan>`, straight from where it stood. libsvgtiny gives a chunk of text the outline of the `<path>` it names, flattened to at most 1024 points (`text_track`; browsers follow no other shape), with its `startOffset`, `textLength` and the `dy` so far, and `svg_redraw_track` in `image/svg.c` stands each character on it, turned the way the line runs under its middle, none past either end. Round badges and MDN's head are made of it. `tests/paint/text-on-path.html`.

A graphic plotted through a transform that makes it a quarter larger or more is drawn at the size it comes to (`html_plot_enlarged`, `svg_raster_for`), and `html_transform_resample` averages a picture down no further than that. `tests/paint/svg-enlarged.html`.

The outer element of an inline graphic is written for the parser as 100% wide and high, since CSS sizes its box. Where the stylesheet leaves a side automatic, its own `width` and `height` go beside that as `data-vs-width` and `data-vs-height` (`svg_natural_side`, patch 0945), and `svg_scan_root_size` takes its natural size and shape from them, as Chrome does: Trello's logo, under `svg { width: auto; height: auto }`, had been as large as its `viewBox`. `tests/layout/svg-natural-size.html`.

### Sizes of pictures and of SVG with little said (patch 0949)

- A name with a prefix other than `xlink:` or `xml:` is not written into an inline graphic's markup (`svg_name_ok`): to the XML reader an unknown one is an error of the whole picture, and Alpine and Vue leave `:class` and `x-on:click` on icons (mashable.com's logo). `tests/paint/svg-odd-attributes.html`.
- An inline `<svg>` that draws nothing has its picture too, made of its tag alone (`svg_markup`, `bare`), so it has its size: a chart or an animation library measures the element it is about to fill, and it had been an empty inline (duolingo.com's animation was not seen at all).
- An SVG with no `viewBox` that does not give both sides has no ratio (`content_get_no_ratio`): at `width: 50px` it is 150 high, where it kept 2 to 1. It is read for the size it is drawn at, not stretched.
- A picture, frame or form control whose `display` is a container's or a table's is a block or an inline-block, and has no box for `contents` (`box_display_of`, which `used_display` in `qjs.c` asks as well): slack.com's logos, `<img>` of `display: flex`, had no height.
- An `<object>` or `<embed>` whose answer is not a success shows nothing of it (`HLCACHE_RETRIEVE_SUCCESS_ONLY`). Not done: its fallback content in its place, and 300 by 150 for one that holds a page.
- `tests/css/replaced-display.html`, `tests/images/empty-svg-size.html`, `svg-no-viewbox-size.html`, `object-missing-test.sh`.

### What a graphic paints with (patch 0954)

- A picture with a size and no `viewBox` is stretched to where it is put, as with `preserveAspectRatio="none"` (`svgtiny_wants_aspect`). `tests/paint/svg-picture-stretched.html`.
- A gradient, pattern, clip or mask in one `<svg>` of a page is for all of them: what the markup of one names in a `url(#...)` and does not hold is written after it (`svg_refs_urls`), as what a `<use>` names is written before. An id the graphic has itself is its own, though another element of the page has it first.
- `fill` and `stroke` take a `url()` in a rule, with what is painted where there is none of that name: the type is none, the colour `CSS_PAINT_SERVER` and the value kept as text on the element it was declared for (`css_computed_kept`), which writes it into the graphic; the ones that inherit it do so in the graphic. A rule's `clip-path: url()` and `mask: url()` are written the same way, for what is in a graphic and not for HTML boxes.
- A `<style>` in an inline `<svg>` is a sheet of the page (`html_element_tag_type` in `dom_event.c`, `isStyle` in the prelude); it had been left unread, and logos out of Illustrator were black.
- `tests/paint/svg-shared-paint.html`, `svg-paint-rules.html`, `tests/css/svg-style-sheet.html`.

The shortest blank GIF pages are given (`R0lGODlhAQABAAAAACwAAAAAAQABAAA=`) ends at its first frame's descriptor, with no picture: browsers show nothing at its size, and here it was an error (patch 1098, libnsgif), so an `onerror` fallback took the placeholder's place. A `src` a script sets to nothing is an error the image is told of (`given`, patch 1099), when it has no box.

## A picture that moves nothing (patch 1127)

The page is laid out for a picture that has come only where that can change it (`html_object_lays_out`): its box has no size of its own, and the picture is not of the size of the one it takes the place of, with no layout between. Two things had it laid out whole for each frame of an animated inline `<svg>`, which is a new picture each time. A page whose load waits for a frame or a script is told "all objects have arrived" whenever nothing else is on its way, and laid itself out each time; and `html_replace_object` marked a loaded page as loading, so that it was laid out and told it was done again for every frame, for good. CNN natively, the clock six times as fast: layout went from 1,285 samples of 4 ms to 162 in its first 25 s, all it did from 5,425 to 4,045 (`tests/css/animated-svg-no-layout.html`).
