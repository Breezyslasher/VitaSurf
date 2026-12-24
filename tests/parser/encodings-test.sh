#!/bin/sh
# Pages, scripts, forms, links and requests in legacy encodings (VitaSurf); the
# answers are Chrome's. See encodings-server.py.
# Usage: encodings-test.sh path/to/nsmonkey
bin=$(cd "$(dirname "${1:?usage: encodings-test.sh nsmonkey}")" && pwd)/$(basename "$1")
here=$(cd "$(dirname "$0")" && pwd)
port=$((20000 + $$ % 20000))
python3 "$here/encodings-server.py" $port 2>/dev/null &
server=$!
out=$(mktemp)
trap 'kill $server; rm -f "${out:?}"' EXIT
until python3 -c "import socket; socket.create_connection(('127.0.0.1', $port), 1)" 2>/dev/null; do
	sleep 0.2
done
cd "$here/../../deps/netsurf" || exit 1
pages="page/shift_jis/shift_jis/header page/shift_jis/x-sjis/meta
page/shift_jis/windows-31j/http page/euc_jp/euc-jp/meta
page/iso2022_jp/iso-2022-jp/meta page/euc_kr/ks_c_5601-1987/http
page/euc_kr/euc-kr/header page/gbk/gb2312/meta page/gb18030/gb18030/header
page/big5/big5/meta page/koi8_r/koi8-r/meta page/cp866/cp866/header
page/cp1251/windows-1251/meta page/utf-16/utf-16/header
page/mac_roman/macintosh/meta page/cp874/tis-620/header"
{
	for p in $pages scripts; do
		echo "WINDOW NEW http://127.0.0.1:$port/$p"
		sleep 0.6
	done
	echo "WINDOW NEW http://127.0.0.1:$port/"
	sleep 5
	echo QUIT
} |
	NO_PROXY='*' no_proxy='*' VITASURF_WIN_SIZE=960x3000 \
	timeout 60 "$bin" --enable_javascript=1 > "$out" 2>&1
bad=0
while IFS= read -r want; do
	if grep -qaF "console: $want" "$out"; then
		printf '%s: PASS\n' "$want"
	else
		printf '%s: FAIL\n' "$want"; bad=1
	fi
done <<'W'
encodings: page shift_jis Shift_JIS true
encodings: script shift_jis %u65E5%u672C%u8A9E%u30C6%u30B9%u30C8
encodings: page x-sjis Shift_JIS true
encodings: script x-sjis %u65E5%u672C%u8A9E%u30C6%u30B9%u30C8
encodings: page windows-31j Shift_JIS true
encodings: script windows-31j %u65E5%u672C%u8A9E%u30C6%u30B9%u30C8
encodings: page euc-jp EUC-JP true
encodings: script euc-jp %u65E5%u672C%u8A9E%u30C6%u30B9%u30C8
encodings: page iso-2022-jp ISO-2022-JP true
encodings: script iso-2022-jp %u65E5%u672C%u8A9E%u30C6%u30B9%u30C8
encodings: page ks_c_5601-1987 EUC-KR true
encodings: script ks_c_5601-1987 %uD55C%uAD6D%uC5B4
encodings: page euc-kr EUC-KR true
encodings: script euc-kr %uD55C%uAD6D%uC5B4
encodings: page gb2312 GBK true
encodings: script gb2312 %u4E2D%u6587%u6E2C%u8A66
encodings: page gb18030 gb18030 true
encodings: script gb18030 %u4E2D%u6587%u6E2C%u8A66%u1234
encodings: page big5 Big5 true
encodings: script big5 %u4E2D%u6587%u6E2C%u8A66
encodings: page koi8-r KOI8-R true
encodings: script koi8-r %u0420%u0443%u0441%u0441%u043A%u0438%u0439
encodings: page cp866 IBM866 true
encodings: script cp866 %u0420%u0443%u0441%u0441%u043A%u0438%u0439
encodings: page windows-1251 windows-1251 true
encodings: script windows-1251 %u0420%u0443%u0441%u0441%u043A%u0438%u0439
encodings: page utf-16 UTF-16LE true
encodings: script utf-16 %u65E5%u672C
encodings: page macintosh macintosh true
encodings: script macintosh %E9%u221E
encodings: page tis-620 windows-874 true
encodings: script tis-620 %u0E44%u0E17%u0E22
encodings: script in none %C3%A9%E6%u2014%A5
encodings: script in named %E9%u65E5
encodings: script in utf8 %E9%u65E5
encodings: script in bad %uFFFD%uFFFDx
encodings: script in utf16 %E9%u65E5
encodings: script in bom %E9%u65E5
encodings: script in sjis %u65E5
encodings: script in none %E9%u65E5
encodings: text true %u8868%u984C
encodings: css %22%u524D%22 %22%u5F8C%22
encodings: href ?q=%93%FA&w=%26%23233%3B
encodings: url ?q=%E6%97%A5
encodings: xhr2 %uFFFD%uFFFD%uFFFD%7B
encodings: xhrq %3Cbody%3E/r%3Fq%3D%2593%25FA
encodings: fetch %uFFFD%uFFFD%uFFFD%7B
encodings: get /r?q=%93%FA%96%7B%8C%EA%26%238364%3B%FB%FC%26%23233%3B&_charset_=Shift_JIS
encodings: xhr %u65E5%u672C
encodings: xud %uF793%uF7FA%uF796%7B
encodings: click /r?q=%93%FA&w=%26%23233%3B
W
exit $bad
