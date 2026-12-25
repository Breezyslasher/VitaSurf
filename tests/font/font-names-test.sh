#!/bin/sh
# Two pages with a font of one name and different files (VitaSurf), in the
# harness. Usage: tests/font/font-names-test.sh path/to/nsmonkey
# Every site's icon font is "icons" or "icomoon", and faces are kept by name:
# the second page was drawn with the first one's, which its place in the cache
# held. The one shown must have its own, and so must the first when it is gone
# back to; a page naming the same file as the last one shares it.
bin=$(cd "$(dirname "${1:?usage: font-names-test.sh nsmonkey}")" && pwd)/$(basename "$1")
here=$(cd "$(dirname "$0")" && pwd)
dir=$(mktemp -d) || exit 1
trap 'rm -rf "${dir:?}"' EXIT
head -c 1000 /dev/zero > "$dir/a.woff2"
head -c 2000 /dev/zero > "$dir/b.woff2"
for p in a b; do
	echo "<!doctype html><style>@font-face{font-family:Icons;src:url($p.woff2)}
p{font-family:icons}</style><p>$p</p>" > "$dir/$p.html"
done
cp "$dir/b.html" "$dir/c.html"
cd "$here/../../deps/netsurf" || exit 1
out=$({
	echo "WINDOW NEW"
	for p in a b c; do
		echo "WINDOW GO 0 file://$dir/$p.html"; sleep 1.5
		echo "WINDOW EXEC WIN 0 console.log('names: $p')"; sleep 0.3
	done
	echo "WINDOW EXEC WIN 0 history.go(-2)"; sleep 1.5
	echo "WINDOW EXEC WIN 0 console.log('names: back')"; sleep 0.3
	echo QUIT
} | MONKEY_WEBFONTS=1 NO_PROXY='*' timeout 60 "$bin" --enable_javascript=1 2>&1 |
	grep -E '^FONT|names: [a-z]*$' | sed 's/^.*console: //')
echo "$out" | awk '
/^FONT ADD/ { held = $NF }
/^FONT REMOVE/ { held = 0 }
/^names: / {
	want = ($2 == "a" || $2 == "back") ? 1000 : 2000
	print "font-names: " (held == want ? "PASS " : "FAIL ") $2 " has " held
	n++; if (held != want) bad = 1
}
END { exit bad || n != 4 }'
