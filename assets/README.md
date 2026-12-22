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
