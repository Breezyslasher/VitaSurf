#!/usr/bin/env bash
# Build mbedTLS 3's crypto library for the machine the test harness runs on.
#
# vdpm's mbedTLS is version 3, which vita/js/subtle.c is written to; Debian's
# and Ubuntu's are 2, so the harness had no crypto.subtle, and a page that
# needs one (epicurious.com's subscription scripts) failed there and nowhere
# else. Static, and under a name of VitaSurf's own, so that the system's is
# not taken in its place. mbedTLS is under the Apache License 2.0 or the GPLv2.
#
# Usage: ./scripts/build-mbedcrypto-native.sh
set -euo pipefail

export VITASURF_NATIVE=1
. "$(dirname "${BASH_SOURCE[0]}")/vita-env.sh"

VER="${MBEDTLS_VER:-3.6.2}"
SUM="${MBEDTLS_SUM:-8b54fb9bcf4d5a7078028e0520acddefb7900b3e66fec7f7175bb5b7d85ccdca}"

work="$(mktemp -d)"
trap 'rm -rf "${work:?}"' EXIT

curl -fsSL --retry 4 -o "$work/mbedtls.tar.bz2" \
    "https://github.com/Mbed-TLS/mbedtls/releases/download/mbedtls-$VER/mbedtls-$VER.tar.bz2"
echo "$SUM  $work/mbedtls.tar.bz2" | sha256sum -c --quiet
tar -xjf "$work/mbedtls.tar.bz2" -C "$work"
src="$work/mbedtls-$VER"
make -C "$src/library" -j"$JOBS" CFLAGS="-O2 -fPIC" libmbedcrypto.a > "$work/log" 2>&1 || {
    tail -20 "$work/log" >&2
    exit 1
}
mkdir -p "$PREFIX/include/vitambed" "$PREFIX/lib"
cp -r "$src/include/mbedtls" "$src/include/psa" "$PREFIX/include/vitambed/"
cp "$src/library/libmbedcrypto.a" "$PREFIX/lib/libvitambedcrypto.a"
echo "built $PREFIX/lib/libvitambedcrypto.a"
