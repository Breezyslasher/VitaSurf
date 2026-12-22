#!/usr/bin/env bash
# Test the ad/tracking host matcher (vita/platform/vita_blocklist.h).
set -e
R=$(cd "$(dirname "$0")/../.." && pwd)
O=$(mktemp -d); trap 'rm -rf "$O"' EXIT
gcc -O2 -Wall -Wextra -Werror -I"$R" -o "$O/t" "$R/tests/net/blocklist-test.c"
"$O/t"
