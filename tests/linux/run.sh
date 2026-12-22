#!/usr/bin/env bash
# Test vita/linux natively: each call by itself, then all of them under
# ASan and UBSan, ThreadSanitizer and valgrind, and as 32-bit ARM under
# qemu-arm, whichever of those are here.
#   tests/linux/run.sh
set -e
R=$(cd "$(dirname "$0")/../.." && pwd)
OUT=$(mktemp -d)
trap 'rm -rf "$OUT"' EXIT
SRC="$R/vita/linux/linux_files.c $R/tests/linux/linux-files-test.c"
CF="-std=gnu99 -g -O1 -Wall -Wextra -Werror -Wmissing-prototypes
  -Wcast-align=strict -pthread
  -Wl,--wrap=read -Wl,--wrap=close -Wl,--wrap=malloc"
n=0
fresh() { n=$((n + 1)); mkdir "$OUT/d$n"; D=$OUT/d$n; }

gcc $CF -o "$OUT/t" $SRC
for call in openat read close; do
  fresh; echo -n "$call: "; "$OUT/t" "$D" $call
done
gcc $CF -fsanitize=address,undefined -fno-sanitize-recover=all \
  -o "$OUT/asan" $SRC
fresh; echo -n "asan, ubsan: "; "$OUT/asan" "$D"
gcc $CF -fsanitize=thread -o "$OUT/tsan" $SRC
fresh; echo -n "tsan: "; "$OUT/tsan" "$D"
if command -v valgrind >/dev/null; then
  fresh; echo -n "valgrind: "
  valgrind -q --leak-check=full --show-leak-kinds=all --track-fds=yes \
    --error-exitcode=9 "$OUT/t" "$D"
else echo "valgrind: not here, skipped"; fi
if command -v arm-linux-gnueabihf-gcc >/dev/null &&
   command -v qemu-arm >/dev/null; then
  arm-linux-gnueabihf-gcc $CF -mthumb -o "$OUT/arm" $SRC
  fresh; echo -n "ARM: "
  qemu-arm -L /usr/arm-linux-gnueabihf "$OUT/arm" "$D"
else echo "ARM: no compiler or qemu-arm, skipped"; fi
