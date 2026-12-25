#!/bin/sh
# Variables that outlive their sheet, asked of libcss as the harness has it.
# See vars-lifetime.c.
R=$(cd "$(dirname "$0")/../.." && pwd)
N=${NATIVE:-$R/out/native}
out=$(mktemp -d) || exit 1
trap 'rm -rf "${out:?}"' EXIT
${CC:-cc} -std=gnu99 -g -O1 -w "-D_ALIGNED=__attribute__((aligned))" $CFLAGS -I"$R/deps/libcss/src" -I"$N/include" \
	-o "$out/vars" "$R/tests/css/vars-lifetime.c" "$N/lib/libcss.a" \
	"$N/lib/libparserutils.a" "$N/lib/libwapcaplet.a" -lm || exit 1
MALLOC_PERTURB_=165 "$out/vars"
