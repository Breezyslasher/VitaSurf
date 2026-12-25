#!/bin/sh
# The bubble icon, the splash and the LiveArea pictures, from their SVGs in
# assets/livearea into out/sce_sys, laid out as in the VPK.
#
# The Vita installs only 8 bit palette PNGs here: any other kind makes the
# install fail near its end, so pngquant cuts each to 256 colours.
set -eu

root=$(cd "$(dirname "$0")/.." && pwd)
out="$root/out/sce_sys"

for tool in rsvg-convert pngquant; do
    command -v "$tool" >/dev/null || {
        echo "$tool is missing: install librsvg and pngquant" >&2
        exit 1
    }
done

rm -rf "$out"
mkdir -p "$out/livearea/contents"
tmp=$(mktemp)
trap 'rm -f "$tmp"' EXIT

render() {
    rsvg-convert -o "$tmp" "$root/assets/livearea/$1.svg"
    pngquant --force --strip --speed 1 -o "$out/$2" 256 - < "$tmp"
    # bit depth 8, colour type 3 (palette), from the header
    kind=$(od -An -tu1 -j24 -N2 "$out/$2" | tr -s ' ')
    [ "$kind" = " 8 3" ] || {
        echo "$2 is not an 8 bit palette PNG (depth and type:$kind)" >&2
        exit 1
    }
}

render icon0   icon0.png
render pic0    pic0.png
render bg      livearea/contents/bg.png
render startup livearea/contents/startup.png
