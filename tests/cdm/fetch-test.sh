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
PORT=${PORT:-8797}
gcc -O1 -g -std=gnu99 -Wall -Wextra -fsanitize=address,undefined \
  -I"$R/vita/cdm" -o "$OUT/fetch-test" "$R/tests/cdm/fetch-test.c" \
  "$R/vita/cdm/cdm_fetch.c" "$R/vita/cdm/cdm_log.c" -lcurl -lz -lmbedcrypto -lpthread
# any ARM ELF shared object stands in for the module; run.sh's, else a header
MOD="$OUT/module.so"
if [ -f "$OUT/libfakecdm.so" ]; then cp "$OUT/libfakecdm.so" "$MOD"; else
  python3 -c "import struct,sys;sys.stdout.buffer.write(b'\x7fELF\x01\x01\x01'+bytes(9)+struct.pack('<HH',3,40)+bytes(4000))" > "$MOD"; fi
fails=0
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
