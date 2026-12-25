#!/bin/sh
# Build and run logins-test.c, the store of saved logins, and autofill-test.c,
# when they are asked about, offered and filled.
# Usage: tests/input/logins-test.sh
set -e
cd "$(dirname "$0")/../.."
out=$(mktemp -d)
trap 'rm -rf "${out:?}"' EXIT
mkdir "$out/data"
flags="-g -Wall -Wextra -fsanitize=address,undefined -std=gnu99
	-DVITASURF_LOGINS_PATH=\"$out/data/logins\" -Ivita/platform -Ivita/input
	-Ideps/netsurf -Ideps/netsurf/include -Ideps/libnsfb/include
	-Ideps/libwapcaplet/include"
gcc $flags tests/input/logins-test.c vita/platform/vita_logins.c \
	-lmbedcrypto -o "$out/t"
gcc $flags tests/input/autofill-test.c vita/input/vita_autofill.c \
	vita/platform/vita_logins.c -lmbedcrypto -o "$out/a"
"$out/t"
"$out/a"
