#!/usr/bin/env bash
# vproc's tests natively, in every configuration it is built in:
#   suite under AddressSanitizer + UBSan (native flag and errno values)
#   suite with -DVPROC_LINUX_ABI (Linux/ARM values, as an Android .so passes)
#   suite under ThreadSanitizer
#   wrap-test.c: the -Wl,--wrap link exactly as CMakeLists.txt does it
# Run from anywhere; prints "all passed" for each, and fails on the first error.
set -euo pipefail
root=$(cd "$(dirname "$0")/../.." && pwd)
out=$(mktemp -d)
trap 'rm -rf "$out"' EXIT
cd "$root"
warn="-std=gnu99 -Wall -Wextra -Wmissing-prototypes -Wshadow -Werror -Ivita/vproc"
suite="-DVPROC_TEST_BLOCKS tests/vproc/vproc-test.c tests/vproc/vproc_tests.c vita/vproc/vproc.c"

gcc $warn -O1 -g -fsanitize=address,undefined -fno-omit-frame-pointer \
    $suite -lpthread -o "$out/asan"
gcc $warn -O1 -g -fsanitize=address,undefined -fno-omit-frame-pointer \
    -DVPROC_LINUX_ABI $suite -lpthread -o "$out/linuxabi"
gcc $warn -O1 -g -fsanitize=thread $suite -lpthread -o "$out/tsan"
gcc $warn -O1 -g -U_FORTIFY_SOURCE \
    -DVPROC_WRAP -DVPROC_WRAP_PREAD -DVPROC_WRAP_STAT -DVPROC_WRAP_STDIO \
    tests/vproc/wrap-test.c vita/vproc/vproc.c \
    -Wl,--wrap=open,--wrap=openat,--wrap=read,--wrap=close \
    -Wl,--wrap=lseek,--wrap=fstat,--wrap=pread,--wrap=stat,--wrap=fopen \
    -lpthread -o "$out/wrap"

for t in asan linuxabi tsan wrap; do
    printf '%-9s ' "$t"
    "$out/$t" > "$out/$t.log" 2>&1 || { echo FAILED; cat "$out/$t.log"; exit 1; }
    if grep -q 'ThreadSanitizer' "$out/$t.log"; then echo "FAILED (race)"; cat "$out/$t.log"; exit 1; fi
    tail -1 "$out/$t.log"
done
