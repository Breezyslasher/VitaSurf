#!/bin/sh
# Build and run picker-test.c, the file chooser's folders.
# Usage: tests/input/picker-test.sh
set -e
cd "$(dirname "$0")/../.."
out=$(mktemp -d)
trap 'rm -rf "${out:?}"' EXIT
gcc -g -Wall -fsanitize=address,undefined -std=gnu99 -Ivita/input \
	-Ivita/platform -Ideps/libnsfb/include tests/input/picker-test.c \
	vita/input/vita_picker.c -o "$out/t"
mkdir "$out/files"
"$out/t" "$out/files"
