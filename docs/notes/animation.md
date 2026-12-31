# Transitions, animations, Web Animations

What moves on a page, and what it costs. Read this before touching `motion.c`, `webanim.js`, libcss's `blend.c` or the animation half of its `select.c`.

## How it fits together

libcss works out values, NetSurf keeps time, and the prelude has the interfaces.

- **The longhands** are each kept as the text of their whole list (`enum css_animation_name_e` in libcss's `properties.h` says how; the parser is `parse/properties/animation.c`), so a list of several animations, and a longhand written over a shorthand, come out right. `!important` on one had left the bytecode a word out of step (`important.c`).
- **Values between two others** are `css__blend_property` (`select/blend.c`), one case a property: numbers, lengths (in one unit, or in pixels where the units differ; a percentage and a length together do not blend, nor does a `calc()`), colours weighed by their alpha, a rotation as an angle (`transform` and `rotate` keep theirs beside the matrix), shadows, filters as the parser folds them, grid tracks where as many are sized alike. What does not blend changes halfway; `display` and `visibility` show for as long as either end does.
- **What a box covers** (its descendant bbox, which a redraw is cut to) is worked out at layout, so a transform or a filter that changes without one has it worked out again as the style is put on, with the boxes around it as far as theirs change (`layout_bbox_restyled`, from `restyle_remap_one` and `html_restyle_area_note`). It had stayed as at the first frame, so what grew from a hundredth of its size showed a hundredth of itself: Cloudflare's checkbox was never seen, though a tap where it should be was taken (`tests/paint/grown-from-nothing.html`).
- **What is inside an `<svg>`** has no box, and its style is selected as the graphic is written (`svg_serialise_node`), by `html_select_style_drawn`: `html_select_style` is a script's reading of a style, which begins no animation, and none inside a graphic ever had. The values an animation gives are written over the element's own `style` too, which the graphic's reader puts over its attributes (`tests/paint/svg-animated-parts.html`).
- **An animation** is put on an element as it is selected (`apply_animations` in `select.c`): each property goes between the keyframes either side that set it, eased by the first one's own timing function, a keyframe's `var()`s compiled as a rule's are. CSS's come first and then a script's (`node_effects`), which reach it as a sheet with one `@keyframes` rule and how far along it is.
- **A transition** is put on after an element's style is composed: `html_motion_restyled` finds what a restyle changed that `transition-property` covers and that blends (`auto` does not, and has no events), and `html_motion_selected` blends the style on every selection while it runs, so whatever restyles the element finds it where it is. One turned back takes as long as it had come. A run stays, marked over, until its element has been drawn without it, or its last step would look like a change of its own.
- **A colour that is the text's** (`currentcolor`) moves with it, and the page hears of `color` alone (`colour_follows`), as in Chrome: `transition: all` on a link had told of its four borders too.
- **Time** is `html/motion.c`'s: a record an element, and one timer a page for starts, repeats and ends (`js_motion_event`, `__vitaMotionEvent`). The element is restyled before the page hears of an end.
- **Web Animations** is a unit (`webanim.js`): it keeps each animation's times and hands the browser its keyframes and how they run; no script runs for a frame.
- **getComputedStyle** of a changed element that has a transition makes the change first (`style_settle` in `qjs.c`): a script that sets where one starts from and reads the style had the two changes become one. What it keeps of a style is read again after a frame (`vita_motion_gen`).

## Frames

`html_animation_tick` (`html.c`) selects what is moving again, at most `css_animation_fps` a second. How long a frame took, its drawing with it, says how long the next waits: half the time for a page that has loaded, an eighth for one that is loading. What is out of view has a frame a second. A change that inherits nothing does not select an element's children (`css_computed_style_same_inherited`), so a page that fades in is one selection a frame. The log's "anim:" lines have the rates.

A frame waits while the page has no selection context, which boxes laid out for a script's reading during the parse do not (patch 1124). Each frame had failed to select its first element and had the page built again: 12 to 14 times in cnn.com's load (`tests/css/animation-while-parsing-test.sh`). A part of a graphic is in view where the graphic is, having no box of its own.

The Animations setting (`css_animations`) turns the drawing off: each shows where it comes to rest, its events come on time, and pages are told `prefers-reduced-motion: reduce`. There was a second VPK for this while it was tried.

## Not done

`composite: add`, `animation-timeline` and scroll-driven animations, `@starting-style`, a custom property registered with `@property` between two values, a length and a percentage together, and `rotate`, `scale` and `translate` read back while they move. A transition a script asks for while the page is still being parsed does not start: its element has no box yet, and what it changed is what it is first drawn with.

## Tests

`tests/css/animations.html` (71 answers, Chrome's), `tests/css/transition-events.html` (15).

### `display` in keyframes (patches 0958, 0959)

An element that an animation of its own hides goes on with it and is shown again by it: its frames had stopped with its box (`html_motion_animates`), and zendesk.com's logo, hidden for the first hundredth of its animation, stayed so. What is in it stops, as in anything hidden. An element its rules do not display is not animated by them at all. `tests/css/animated-display.html`, `animated-display-none.html`.

What is in a fixed box is judged by the window (`html_animation_seen`, patch 1128). All of it had counted as in view, and a page that fixes its body while a dialog is open had everything animated on it selected again each frame: cnn.com, under its cookie notice, 35 elements where 8 are in the window (`tests/css/fixed-animations-in-view-test.sh`).
