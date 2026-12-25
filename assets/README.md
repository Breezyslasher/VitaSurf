# Assets

`icons/` holds the toolbar's icons and the loading spinner as SVG, edited
with any vector editor (Inkscape, for one) or as text.

`scripts/build-netsurf.sh` renders each to a PNG of the SVG's `width` and
`height`, with `rsvg-convert`, and compiles it into the browser. Edit, then
rebuild; there is nothing else to run.

The size is the size on screen, and the toolbar makes its button around it.
A toolbar icon taller than 56 pixels does not fit. Keep the file names:
`vita/netsurf/Makefile.config` names each one. `_g` is a greyed-out button,
and `throbber0` is the spinner at rest, `throbber1` to `8` its frames.

`livearea/` holds what the system shows of the app: `icon0` (the bubble,
128x128, which the Vita crops to a circle, so it fills the square), `pic0`
(the splash, 960x544), `bg` (the LiveArea page, 840x500, whose middle the
start button covers) and `startup` (that button, 280x158).
`scripts/render-livearea.sh` renders them into `out/sce_sys` with
`rsvg-convert` and cuts them to the 256 colours the Vita asks for with
`pngquant`; `scripts/build-netsurf.sh` runs it, and it can be run alone to
look at a change. The lettering is drawn as paths, so no font is needed.
Keep each file's size.
