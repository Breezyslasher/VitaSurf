#!/usr/bin/env bash
# The module fetcher natively: build a stand-in recovery image (ext2, then
# extent-mapped ext4), serve it with a redirect, ranges and one cut-off
# download, fetch it, and check what comes out is the module, byte for
# byte, and that the download is gone.
#   tests/cdm/fetch-test.sh [OUT_DIR]     (needs mke2fs and libcurl's,
#   zlib's and mbedTLS's headers)
set -e
R=$(cd "$(dirname "$0")/../.." && pwd)
OUT=${1:-$(mktemp -d)}
# a directory of its own is a quarter of a gigabyte when it is done
MINE=; [ $# -gt 0 ] || MINE=$OUT
PORT=${PORT:-8797}
gcc -O1 -g -std=gnu99 -Wall -Wextra -fsanitize=address,undefined \
  -I"$R/vita/cdm" -o "$OUT/fetch-test" "$R/tests/cdm/fetch-test.c" \
  "$R/vita/cdm/cdm_fetch.c" "$R/vita/cdm/cdm_log.c" -lcurl -lz -lmbedcrypto -lpthread
# any ARM ELF shared object stands in for the module; run.sh's, else a header
MOD="$OUT/module.so"
if [ -f "$OUT/libfakecdm.so" ]; then cp "$OUT/libfakecdm.so" "$MOD"; else
  python3 -c "import struct,sys;sys.stdout.buffer.write(b'\x7fELF\x01\x01\x01'+bytes(9)+struct.pack('<HH',3,40)+bytes(4000))" > "$MOD"; fi
fails=0
SRV=
trap '[ -z "$SRV" ] || kill $SRV 2>/dev/null || true
[ -z "$MINE" ] || rm -rf "${MINE:?}"' EXIT
for kind in ext2 ext4; do
  W="$OUT/$kind"; rm -rf "$W"; mkdir -p "$W/srv" "$W/cdm"
  python3 -I "$R/tests/cdm/make-recovery.py" "$W/srv" "$MOD" "$PORT" "$kind"
  python3 -I "$R/tests/cdm/recovery-server.py" "$PORT" "$W/srv" 2> "$W/server.log" &
  SRV=$!
  sleep 1
  if "$OUT/fetch-test" "$W/cdm" "http://127.0.0.1:$PORT/recovery.json" > "$W/fetch.log" 2>&1 &&
     cmp -s "$W/cdm/libwidevinecdm.so" "$W/srv/expected.so" &&
     [ ! -e "$W/cdm/recovery.zip" ] && [ ! -e "$W/cdm/recovery.zip.part" ] &&
     [ ! -e "$W/cdm/inodes.tmp" ]; then
    echo "$kind: PASS ($(grep -c 'from its start' "$W/fetch.log" || true) restarts," \
      "$(grep -c '206' "$W/server.log" || true) ranged requests)"
  else
    echo "$kind: FAIL"; tail -20 "$W/fetch.log"; fails=$((fails + 1))
  fi
  kill $SRV; wait $SRV 2>/dev/null || true
done
# serve DIR [hard]; run WORKDIR; ends the server too
serve() {
  python3 -I "$R/tests/cdm/recovery-server.py" "$PORT" "$1" $2 2> "$W/server.log" &
  SRV=$!
  sleep 1
}
run() {
  "$OUT/fetch-test" "$W/cdm" "http://127.0.0.1:$PORT/recovery.json" > "$W/fetch.log" 2>&1
}
stop() { kill $SRV; wait $SRV 2>/dev/null || true; }
fresh() {
  W="$OUT/$1"; rm -rf "$W"; mkdir -p "$W/cdm"
  cp -r "$OUT/ext2/srv" "$W/srv"
}
say() {
  if [ "$2" = 0 ]; then echo "$1: PASS"; else
    echo "$1: FAIL"; tail -20 "$W/fetch.log"; fails=$((fails + 1)); fi
}
# pages with redirects and errors, and a server with no ranges: none of
# those pages in the file, and the whole of it taken from the start
fresh hard; serve "$W/srv" hard; r=1
run && cmp -s "$W/cdm/libwidevinecdm.so" "$W/srv/expected.so" &&
  grep -q "sends the whole image" "$W/fetch.log" && r=0
stop; say "error pages, no ranges" $r
# a partial file larger than the image, under this image's marker
fresh oversize; serve "$W/srv"; r=1
python3 -c "import json,sys;d=json.load(open(sys.argv[1]));print(d[0]['sha1'])" \
  "$W/srv/recovery.json" > "$W/cdm/recovery.sha1"
head -c 40000000 /dev/zero > "$W/cdm/recovery.zip.part"
run && cmp -s "$W/cdm/libwidevinecdm.so" "$W/srv/expected.so" && r=0
stop; say "an oversized partial file" $r
# the module cannot be written, then its inode tables cannot: the image,
# whole and checked, is kept, the module there was too, and the next run
# downloads nothing
for what in libwidevinecdm.so.new inodes.tmp; do
  fresh "local-$what"; serve "$W/srv"; r=1
  mkdir -p "$W/cdm/$what/in-the-way"; echo old > "$W/cdm/libwidevinecdm.so"
  if ! run && [ -s "$W/cdm/recovery.zip" ] &&
     [ "$(cat "$W/cdm/libwidevinecdm.so")" = old ]; then
    rmdir "$W/cdm/$what/in-the-way" "$W/cdm/$what"
    run && cmp -s "$W/cdm/libwidevinecdm.so" "$W/srv/expected.so" &&
      grep -q "downloaded before" "$W/fetch.log" && r=0
  fi
  stop; say "$what cannot be written" $r
done
# a card with no room for the module (run as root, on a small tmpfs)
if [ "$(id -u)" = 0 ]; then
  fresh full; r=1
  if mount -t tmpfs -o size=14m tmpfs "$W/cdm" 2>/dev/null; then
    serve "$W/srv"
    if ! run && [ -s "$W/cdm/recovery.zip" ] &&
       [ ! -e "$W/cdm/libwidevinecdm.so" ] &&
       grep -q "may be full" "$W/fetch.log"; then
      mount -o remount,size=40m "$W/cdm"
      run && cmp -s "$W/cdm/libwidevinecdm.so" "$W/srv/expected.so" && r=0
    fi
    stop; umount "$W/cdm"; say "a full card" $r
  else echo "a full card: skipped, no mount"; fi
fi
# an image whose modules are all 64-bit: refused, and nothing left behind
W="$OUT/arm64only"; rm -rf "$W"; mkdir -p "$W/srv" "$W/cdm"
python3 -I "$R/tests/cdm/make-recovery.py" "$W/srv" "$MOD" "$PORT" arm64only
python3 -I "$R/tests/cdm/recovery-server.py" "$PORT" "$W/srv" 2> "$W/server.log" &
SRV=$!
sleep 1
if ! "$OUT/fetch-test" "$W/cdm" "http://127.0.0.1:$PORT/recovery.json" > "$W/fetch.log" 2>&1 &&
   grep -q "has no 32-bit ARM" "$W/fetch.log" && [ ! -e "$W/cdm/libwidevinecdm.so" ] &&
   [ ! -e "$W/cdm/libwidevinecdm.so.new" ] && [ ! -e "$W/cdm/inodes.tmp" ] &&
   [ ! -e "$W/cdm/recovery.zip" ]; then
  echo "arm64only: PASS (refused: $(grep -o 'the image has no.*' "$W/fetch.log" | tail -1))"
else
  echo "arm64only: FAIL"; tail -20 "$W/fetch.log"; fails=$((fails + 1))
fi
kill $SRV; wait $SRV 2>/dev/null || true
exit $fails
