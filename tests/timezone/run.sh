#!/bin/sh
# The console's time zones (vita/js/timezone.c), natively under the sanitizers,
# against the system's time zone database; see timezone-test.c.
here=$(cd "$(dirname "$0")" && pwd)
[ -e /usr/share/zoneinfo/America/New_York ] || {
	echo "no time zone database here, not run"; exit 0; }
out=$(mktemp)
trap 'rm -f "${out:?}"' EXIT
${CC:-gcc} -std=c99 -D_DEFAULT_SOURCE -O1 -g -Wall -Wextra \
	-fsanitize=address,undefined -fno-sanitize-recover=undefined \
	-I"$here/../../vita/js" -o "$out" "$here/timezone-test.c" && "$out"
