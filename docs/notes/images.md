# Images, canvas and SVG

What was found, changed and measured, in the order it was written down. Build
numbers are CI builds; a patch number names a file in `patches/`.

## Decode threads and libjpeg

The image decode threads run above the compile threads and below curl's (`DECODE_THREAD_PRIORITY` in `vita_platform.c`), as a page's load waits on its pictures' conversions and the compile threads share their cores: at the compile threads' priority build 975's site test decoded an 855x1368 JPEG in 518 to 1440 ms and 320x180 ones in 70 to 97 ms; whether this was why is for the next log. vdpm's libjpeg-turbo is built with `-DWITH_SIMD=FALSE`, so every JPEG decodes in plain C. `scripts/build-libjpeg-simd.sh` rebuilds the same version with NEON over vdpm's copy.

The startup log says whether NEON is on ("libjpeg SIMD flags").

## SVG's DOM

SVG's DOM: each SVG element has its interface's prototype as Chrome has it (SVGRectElement, SVGGElement, SVGTextElement and the rest, each under SVGGeometryElement, SVGGraphicsElement or SVGElement: the tag table in nodes.js), where every SVG element had had SVGGraphicsElement's and none of its members. `vita/js/svg.js`, the prelude part after nodes.js (0.5 ms of it natively), gives them their members: the animated values (SVGAnimatedLength over SVGLength, SVGAnimatedRect for the viewBox, SVGAnimatedTransformList with `consolidate()`, which d3's transitions call, SVGAnimatedString for `href` and `xlink:href`, point, number, enumeration and string lists), read from the attributes when asked and written to them when set, at single precision and written with six significant digits, as Chrome keeps them; SVGPoint, SVGMatrix and SVGRect; and the geometry, from the attributes: `getBBox()`, a shape's box and a group's the union of its children's through their transforms (hidden ones and `defs` left out, `use` through what it references), `getCTM()` and `getScreenCTM()` through each viewport's x, y, viewBox and preserveAspectRatio, `getTotalLength()`, `getPointAtLength()`, `isPointInFill()` and `isPointInStroke()` over the path data (shapes made paths, arcs made cubics of at most an eighth of a turn, lengths by Gauss-Legendre), and the text-content methods, measured with the canvas's metrics and presentation attributes such as `font-size` (which computed style does not take in here).

`scripts/gen-interface-tables.py` places on an SVG interface only what it shares with HTMLElement, its mixins, since a name both have (`width`, `href`) is another thing on each: an svg's `width` had been HTML's number, where d3-zoom reads `svg.width.baseVal.value`. `tests/dom/svg-geometry.html` checks 67 values against Chrome's, but three lengths, where Chrome measures a curve by chords and is short (136.908 for 136.905). An SVG element's `className` is an SVGAnimatedString over its `class` attribute (`.baseVal`, settable; `stringProp` on `SVGElement.prototype`), where it had been Element's plain string and d3's `el.className.baseVal` read undefined (`tests/dom/svg-classname.html`).

Not done: text is measured a run at a time, and CSS transforms on SVG elements are not followed. An SVG or MathML element's innerHTML, insertAdjacentHTML, outerHTML and createContextualFragment parse as foreign content (`inner_html_foreign`, `inner_html_unwrap` in `qjs.c`, `parseInContext`): parsed as a body's, a framework filling an `<svg>` made HTML elements named rect and path, which take none of the page's SVG rules and none of their attributes. `localName` keeps an SVG element's case (`linearGradient`), `<![CDATA[` is a CDATA section inside SVG and MathML (patch 0782), and a `createContextualFragment` made in the context of its range's start runs its scripts once it is inserted (`tests/dom/svg-inner-html.html`, 17 cases, `tests/dom/contextual-fragment.html`, 13 cases, every answer Chrome's).

## Drawing SVG

Drawing SVG: what is inside an inline `<svg>` takes the page's rules (patch 0779): each element is selected as the graphic is serialised (`svg_child_attributes` in `box_special.c`, at most 3000 a graphic, `SVG_STYLED_MAX`) and what differs from its parent is written as its attributes, and its presentation attributes are hints of the cascade (`css_hint_svg_paint` in `css/hints.c`: fill, stroke, their widths and opacities, the font's, color, display, visibility, line caps and joins, text-anchor, dominant-baseline and fill-rule; a url() is left to the drawing), so `.icon path { fill: ... }` colours it and getComputedStyle reads it; only the outer `<svg>` had taken any rule.

A change inside a drawn graphic (an attribute, a child, a class, a hover) serialises that graphic again and swaps its picture once a turn (`html_svg_note`, `html_svg_refresh` in `html.c`, `box_svg_refresh`), where the page had been built again (`tests/images/svg-inner-styles-test.sh`, 11 cases, of which the build before fails 8; `tests/css/svg-computed-paint.html`, 10 elements, every answer Chrome's). Text is drawn as it is set (libsvgtiny, patch 0781; `svg_redraw_text` in `image/svg.c`): size, weight, slant, a sans, serif or monospace face, fill and opacity, text-anchor over a chunk of runs, dominant-baseline, x, y, dx and dy lists, nested tspans, white space collapsed, and text turned by a transform through a bitmap as a turned box's is (`html_redraw_turned_text`); every text had been 8 points, black and at its own x whatever it asked for, so a chart's labels ran into each other (`tests/images/svg-text-test.sh`, 19 cases, the places Chrome's to a pixel, of which the build before fails all). fill-rule: evenodd fills a path by that rule (`fill_even_odd` in `plot_style_t`, `fb_aa_fill`), text-anchor, dominant-baseline and fill-rule are properties of libcss (patch 0780), libsvgtiny's lengths are CSS's (96 to the inch, an em 16 px, where `em` was read as an exponent and gave 0), a stroke through a quarter turn or a flip keeps its width, and visibility and display are followed. libsvgtiny's elements were gone through against Chrome (patches 0783, 0784): rounded rects, `use` with its own place, size, paint and clip, `symbol`, nested `svg` viewports with every preserveAspectRatio, percentages of the viewBox, clip-path (nested, by clip-rule, of a shape's box), mask by luminance and alpha, patterns, markers, linear and radial gradients with focus, spread, transform, stop-opacity and href, line caps, joins and mitre limits, currentColor and `inherit`, hsl(), CSS transforms and their origin, rules with descendant and child selectors, vector-effect, `switch`, what follows a close without a move, functions and numbers run together as minifiers write them, and an element in error left out where it had ended the drawing.

Gradients, clips and masks are handed to the plotter with the shape (`struct plot_gradient`, `struct plot_path_clip` in `plot_style.h`, made from the parse in `image/svg.c`), where a linear gradient had been hundreds of triangles and the rest nothing; a wide stroke that is not round, or one scaled more one way than the other, is drawn as the shape of its outline (`svgtiny_wants_outline`). A small graphic is drawn at four times its size and averaged down, and its strokes had not been made wider with it, so Lucide's and Feather's lines were up to a quarter of their width; and a stroke thinner than a pixel covers that much less, where it had been drawn a pixel wide.

The painter is `frontends/framebuffer/aa_path.h`, apart from the plotters so that the native harness paints with it: `VITASURF_PLOT_PAINT=file` writes each WINDOW REDRAW's rectangles, paths and bitmaps (not text) there as a PPM. Set beside Chrome's pictures so, flag-icons' 556 flags differ by 0.5 of 255 a channel on average and none by more than 3.4, where 23 of 100 had differed by more than 5, and samples of devicon, Lucide, openmoji, material-icon-theme, file-icon-vectors and payment-icons come as close; what is left is mix-blend-mode (cryptocurrency-icons) and an opacity over a group whose shapes overlap (`tests/images/svg-features-test.py`, 31 drawings held to Chrome's colours at some 2,600 points).

A page's graphic can say anything: some 100,000 mutated files run under AddressSanitizer with no error or leak, coordinates kept within a million pixels, a path's dashes to 16384, and the elements drawn, one referred to again counting again, to 20000. Not done: textLength, letter-spacing, text along a path (drawn straight), text outlines (outlined text with no fill is drawn whole in its stroke's colour), text through a clip, filters, `image`, and mix-blend-mode.

## Canvas

Canvas: the 2D context (`CanvasRenderingContext2D` in `prelude.js`) keeps its state, flattens curves and puts points through its transform, and `vita/js/canvas.c` rasterises paths into the bitmap NetSurf paints for the element. The path is one Float64Array of points and an Int32Array of subpath lengths that grow in place (`__pts`, `__cnt`), handed to `__vitaCanvasPath` as views; it had been an array a subpath, copied whole into a new buffer at every fill and stroke, and a path of more than 4096 subpaths was not drawn.

The filler sorts the edges once and keeps those each sub-scanline crosses, in their order across it, where every edge had been tried at every sub-scanline and the crossings sorted afresh; an edge's part past the right side is left out, as nothing right of it is on the canvas; and a pixel's blend divides by the result alpha through a table of reciprocals (`canvas_recip`), the Cortex-A9 having no divide instruction. A page that strokes a path it keeps adding to without beginning a new one draws every line again at each stroke, as the specification has it: an analytics script's canvas fingerprint on cnn.com does that, and it was 8 s of its load in build 793's log.

`tests/dom/canvas-path-strokes.html` (its checksum is the old build's) and `tests/bench/canvas-strokes.html` (150 strokes, 2008M to 1584M instructions in the rasteriser natively, the divisions apart).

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

`decode()` waits for the picture, and rejects for one that is broken or has no address. `tests/images/script-images.html`, Chrome's answers.

