#!/usr/bin/env bash
# Build the stand-in module and the module test for Linux ARM and run them
# under qemu-arm: VitaSurf's own loader and glibc stand-ins (vita/cdm) load
# a glibc-built ARM shared object as the Vita loads a real module.
# Needs gcc-arm-linux-gnueabihf, g++-arm-linux-gnueabihf and qemu-user.
#   tests/cdm/run.sh [OUT_DIR]
# TRACE=FILE writes the module's calls into VitaSurf there (cdm_trace.c)
set -eo pipefail
R=$(cd "$(dirname "$0")/../.." && pwd)
OUT=${1:-$(mktemp -d)}
[ $# -gt 0 ] || trap 'rm -rf "${OUT:?}"' EXIT
CC=arm-linux-gnueabihf-gcc
CXX=arm-linux-gnueabihf-g++
# MODE=thumb builds both sides as Thumb-2, as the Vita build is
CF="-O1 -g -Wall -Wextra -m${MODE:-arm}"
$CXX $CF -std=c++17 -fPIC -shared -fvisibility=hidden -fno-exceptions \
  -fno-rtti -static-libstdc++ -static-libgcc -I"$R/vita/cdm/api" \
  -Wl,-z,separate-code -Wl,-z,max-page-size=0x10000 \
  -o "$OUT/libfakecdm.so" "$R/tests/cdm/fake-cdm.cpp" -lpthread
for f in elf_arm glibc_shim cdm_log cdm_trace; do
  $CC $CF -std=gnu99 -Wmissing-prototypes -I"$R/vita/vproc" \
    -c "$R/vita/cdm/$f.c" -o "$OUT/$f.o"
done
$CC $CF -std=gnu99 -c "$R/vita/vproc/vproc.c" -o "$OUT/vproc.o"
$CXX $CF -std=c++17 -fno-exceptions -fno-rtti -I"$R/vita/cdm" \
  -c "$R/vita/cdm/cdm_host.cpp" -o "$OUT/cdm_host.o"
$CC $CF -std=gnu99 -I"$R/vita/cdm" -c "$R/tests/cdm/cdm-load-test.c" \
  -o "$OUT/cdm-load-test.o"
$CXX -o "$OUT/cdm-load-test" "$OUT"/cdm-load-test.o "$OUT"/elf_arm.o \
  "$OUT"/glibc_shim.o "$OUT"/cdm_log.o "$OUT"/cdm_trace.o "$OUT"/vproc.o \
  "$OUT"/cdm_host.o -lpthread -lm
echo "imports the stand-in module has:"
arm-linux-gnueabihf-nm -D --undefined-only "$OUT/libfakecdm.so" | awk '{print $2}' | tr '\n' ' '
echo
mkdir -p "$OUT/store"
qemu-arm -L /usr/arm-linux-gnueabihf "$OUT/cdm-load-test" \
  "$OUT/libfakecdm.so" "$OUT/store" ${TRACE:+"$TRACE"}
# the stand-ins against glibc
$CC $CF -std=gnu99 -static -I"$R/vita/cdm" -Wl,--wrap=vsnprintf -w \
  -o "$OUT/shim-test" "$R/tests/cdm/shim-test.c" "$OUT/glibc_shim.o" \
  "$OUT/elf_arm.o" "$OUT/cdm_log.o" "$OUT/vproc.o" -lpthread -lm
qemu-arm "$OUT/shim-test"
# the loader against changed modules, laid out in one block and a segment
# at a time
$CC $CF -fPIC -shared -nostartfiles -Wl,-z,max-page-size=0x1000 \
  -Wl,-z,separate-code -Wl,--hash-style=${HASH:-both} -w \
  -o "$OUT/small.so" "$R/tests/cdm/small-module.c"
$CC $CF -std=gnu99 -static -I"$R/vita/cdm" -o "$OUT/elf-fuzz" \
  "$R/tests/cdm/elf-fuzz.c" "$OUT/elf_arm.o" "$OUT/vproc.o" -lpthread
qemu-arm "$OUT/elf-fuzz" "$OUT/small.so" "${ROUNDS:-4000}" "${SEED:-1}"
CDM_SEGMENTED=1 qemu-arm "$OUT/elf-fuzz" "$OUT/small.so" "${ROUNDS:-4000}" \
  "${SEED:-1}"
