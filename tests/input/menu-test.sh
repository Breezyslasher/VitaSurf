#!/bin/sh
# Build and run menu-test.c. Needs the harness built once (out/native and the
# monkey frontend's generated headers) and FreeType.
# Usage: tests/input/menu-test.sh [nsmonkey] [folder for pictures of the screens]
set -e
shots=${2:+$(mkdir -p "$2" && cd "$2" && pwd)}
cd "$(dirname "$0")/../.."
root=$PWD
fb=deps/netsurf/frontends/framebuffer
out=$(mktemp -d)
trap 'rm -rf "${out:?}"' EXIT
(cd "$out" && ar x "$root/out/native/lib/libnsfb.a" src_surface_ram.o)
flags="-g -w -fsanitize=address,undefined -std=gnu99 -Dnsframebuffer
	-DFB_USE_FREETYPE -Iout/native/include -Ideps/netsurf
	-Ideps/netsurf/include -Ideps/netsurf/frontends
	-Ideps/netsurf/content/handlers -Ideps/netsurf/build/Linux-monkey
	-Ivita/input -Ivita/platform -Ivita/surface -Ivita/js -Ivita/media
	-Ivita/cdm -Itests/surface/sdk"
# shellcheck disable=SC2086
gcc $flags $(pkg-config --cflags freetype2) tests/input/menu-test.c \
	tests/input/menu-stubs.c vita/input/vita_menu.c \
	vita/input/vita_settings.c vita/input/vita_picker.c \
	vita/input/vita_logview.c $fb/fbtk/event.c $fb/fbtk/fbtk.c \
	$fb/fbtk/text.c $fb/fbtk/window.c $fb/fbtk/fill.c $fb/fbtk/user.c \
	"$out/src_surface_ram.o" out/native/lib/libnsfb.a \
	$(pkg-config --libs freetype2) -o "$out/t"
cd "$out"
mkdir -p "ux0:/picture/holiday" "ux0:/data/VitaSurf/downloads" "ux0:/music"
# both ways the browser has of naming it
ln -s "ux0:/data" "ux0:data"
for i in 1 2 3 4 5 6 7 8 9; do
	head -c $((i * 90000)) /dev/zero > "ux0:/picture/screenshot-$i.png"
done
echo x > "ux0:/picture/holiday/beach.jpg"
echo x > "ux0:/data/VitaSurf/downloads/song.mp3"
# a log longer than is read of it, with lines longer than a row
i=0
while [ $i -lt 700 ]; do
	echo "[   $i.123] qjs: script $i KB compiled in 12 ms, ran in 34 ms"
	if [ $((i % 7)) = 0 ]; then
		echo "[   $i.200] css: 3 sheets joined or left the cascade after the page was built, 375 of 6501 elements with a key of theirs, restyled in place in 1110 ms: 23 elements selected again in 878 ms, the layout 232 ms"
	fi
	i=$((i + 1))
done > "ux0:data/VitaSurf/log.txt"
ASAN_OPTIONS=detect_leaks=0 ./t "$root/resources/fonts/DejaVuSans.ttf" "$shots"
