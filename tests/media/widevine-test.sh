#!/bin/sh
# Encrypted Media Extensions with a content decryption module: widevine.html
# with the stand-in module (tests/cdm/eme-cdm.cpp) where the user's would be,
# and the module's instances gone once the page is.
# Usage: widevine-test.sh path/to/nsmonkey
bin=$(cd "$(dirname "${1:?usage: widevine-test.sh nsmonkey}")" && pwd)/$(basename "$1")
root=$(cd "$(dirname "$0")/../.." && pwd)
home=$(mktemp -d)
trap 'rm -rf "${home:?}"' EXIT
mkdir -p "$home/ux0/data/VitaSurf/cdm" "$home/ux0/data/VitaSurf/storage"
${CXX:-c++} -O1 -g -Wall -Wextra -std=c++17 -fPIC -shared -fno-exceptions \
	-fno-rtti -I"$root/vita/cdm/api" \
	-o "$home/ux0/data/VitaSurf/cdm/libwidevinecdm.so" \
	"$root/tests/cdm/eme-cdm.cpp" -lcrypto || exit 1
out="$home/out"
: > "$out"
cd "$root/deps/netsurf" || exit 1
{ echo "WINDOW NEW"
echo "WINDOW GO 0 file://$root/tests/media/widevine.html"
i=0
until grep -qa 'console: .*wv: done' "$out" || [ $i -ge 60 ]; do
	sleep 1; i=$((i + 1))
done
echo "WINDOW GO 0 about:blank"
sleep 3
echo QUIT; } | HOME="$home" VITASURF_ROOT="$root" \
	timeout 90 "$bin" --enable_javascript=1 > "$out" 2>&1
grep -a 'console: .*wv: ' "$out" | sed 's/.*wv: /wv: /'
grep -a 'eme-cdm: ' "$out"
bad=0
grep -qa 'console: .*wv: done' "$out" || { echo "FAIL: not done"; bad=1; }
grep -qaE 'console: .*wv: .*FAIL|eme-cdm: BAD|SIGSEGV|SIGABRT|Sanitizer' "$out" && bad=1
grep -a 'eme-cdm: .* live' "$out" | tail -1 | grep -q ' 0 live' ||
	{ echo "FAIL: instances were left once the page had gone"; bad=1; }
exit $bad
