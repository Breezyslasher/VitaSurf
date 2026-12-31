#!/bin/sh
# Build and run the media tests that need nothing but a compiler:
# hostile-test.c natively under AddressSanitizer and ThreadSanitizer, and,
# where arm-linux-gnueabihf-gcc and qemu-arm are installed, as 32-bit ARM,
# where sizes wrap as they do on the Vita. Usage: tests/media/run.sh
set -e
cd "$(dirname "$0")/../.."
out=$(mktemp -d)
trap 'rm -rf "$out"' EXIT
src="tests/media/hostile-test.c tests/media/no-codec.c vita/media/bytestore.c
vita/media/webaudio.c vita/media/audio_out.c vita/media/demux.c
vita/media/mp4.c vita/media/audio_demux.c vita/media/codec.c
vita/media/h264.c vita/media/mse.c vita/media/ogg.c vita/media/webm.c
vita/media/yuv.c"
flags="-std=gnu11 -O1 -g -Wall -Wextra -Ivita/media -Ivita/platform"
gcc $flags -fsanitize=address,undefined -fno-sanitize-recover=undefined \
	$src -o "$out/asan" -lpthread -lm
gcc $flags -fsanitize=address,undefined tests/media/yuv-test.c \
	vita/media/yuv.c -o "$out/yuv" -lm
gcc $flags -fsanitize=address,undefined -fno-sanitize-recover=undefined \
	tests/media/sps-test.c vita/media/h264.c -o "$out/sps"
echo "== H.264 headers"
"$out/sps"
echo "== colours"
"$out/yuv"
if [ -f out/native/lib/libvitadav1d.a ]; then
	gcc $flags -fsanitize=address,undefined \
		-Iout/native/include/vitaav tests/media/avif-test.c \
		vita/media/avif.c vita/media/yuv.c \
		out/native/lib/libvitadav1d.a -o "$out/avif" -lpthread -lm
	echo "== AVIF"
	"$out/avif"
fi
echo "== natively, AddressSanitizer"
"$out/asan"
wrap=
for f in mse_tracks mse_cfg_unref mse_next vdec_open vdec_decode vdec_close \
	vdec_drain vdec_flush adec_open adec_decode adec_close adec_flush; do
	wrap="$wrap -Wl,--wrap=$f"
done
gcc $flags -fsanitize=address,undefined tests/media/reconfigure-test.c \
	vita/media/player.c ${src#tests/media/hostile-test.c } $wrap \
	-o "$out/reconf" -lpthread -lm
echo "== a configuration that cannot be opened"
"$out/reconf"
"$out/reconf" sound
gcc $flags -fsanitize=thread $src -o "$out/tsan" -lpthread -lm
echo "== natively, ThreadSanitizer"
"$out/tsan" | tail -1
if command -v arm-linux-gnueabihf-gcc >/dev/null &&
   command -v qemu-arm >/dev/null; then
	arm-linux-gnueabihf-gcc $flags -static $src -o "$out/arm" -lpthread -lm
	arm-linux-gnueabihf-gcc $flags -mfpu=neon -static \
		tests/media/yuv-test.c vita/media/yuv.c -o "$out/yuvarm" -lm
	echo "== colours, with NEON"
	qemu-arm "$out/yuvarm"
	echo "== 32-bit ARM"
	# a page of the heap past every large block, so a write past one stops
	MALLOC_PERTURB_=165 qemu-arm "$out/arm"
else
	echo "== 32-bit ARM: skipped, no cross compiler or qemu-arm"
fi
