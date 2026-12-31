#!/bin/sh
# The Encrypted Media Extensions host with a stand-in module, natively under
# AddressSanitizer and ThreadSanitizer. Needs OpenSSL's headers.
# Usage: tests/cdm/eme-test.sh
set -e
root=$(cd "$(dirname "$0")/../.." && pwd)
out=$(mktemp -d)
trap 'rm -rf "${out:?}"' EXIT
cd "$root"
cxx="${CXX:-c++} -O1 -g -Wall -Wextra -std=c++17 -fno-exceptions -fno-rtti"
build() {
	mkdir -p "$out/$1" "$out/$1-broken"
	$cxx -fsanitize="$2" -fPIC -shared -Ivita/cdm/api \
		-o "$out/$1/libwidevinecdm.so" tests/cdm/eme-cdm.cpp -lcrypto
	$cxx -fsanitize="$2" -DVITASURF_CDM_HARNESS -Ivita/cdm -Ivita/media \
		-o "$out/$1/eme-test" tests/cdm/eme-test.cpp \
		vita/cdm/cdm_eme.cpp -lpthread -ldl
	echo "no module" > "$out/$1-broken/libwidevinecdm.so"
}
build asan address,undefined &
build tsan thread &
wait
for k in asan tsan; do
	echo "== $k"
	"$out/$k/eme-test" "$out/$k" 2> "$out/err" || { cat "$out/err"; exit 1; }
	if grep -E 'BAD|Sanitizer|runtime error' "$out/err"; then
		cat "$out/err"; exit 1
	fi
	"$out/$k/eme-test" "$out/$k-broken" broken
done
