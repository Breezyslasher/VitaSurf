#!/bin/sh
# A request's method, redirects, preflights and synchronous requests (VitaSurf);
# the answers are Chrome's. See methods-server.py.
# Usage: methods-test.sh path/to/nsmonkey
bin=$(cd "$(dirname "${1:?usage: methods-test.sh nsmonkey}")" && pwd)/$(basename "$1")
here=$(cd "$(dirname "$0")" && pwd)
port=$((20000 + $$ % 20000))
python3 "$here/methods-server.py" $port 2>/dev/null &
server=$!
out=$(mktemp)
trap 'kill $server; rm -f "${out:?}"' EXIT
until python3 -c "import socket; socket.create_connection(('127.0.0.1', $port), 1)" 2>/dev/null; do
	sleep 0.2
done
cd "$here/../../deps/netsurf" || exit 1
{ echo "WINDOW NEW http://127.0.0.1:$port/"; sleep 6; echo QUIT; } |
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
methods: GET 200 GET false GET /echo body= len=None ct=None x=None auth=None acrm=None acrh=None
methods: HEAD 200 HEAD false 
methods: POST 200 POST false POST /echo body= len=0 ct=None x=None auth=None acrm=None acrh=None
methods: PUT 200 PUT false PUT /echo body= len=0 ct=None x=None auth=None acrm=None acrh=None
methods: DELETE 200 DELETE false DELETE /echo body= len=None ct=None x=None auth=None acrm=None acrh=None
methods: PATCH 200 PATCH false PATCH /echo body= len=None ct=None x=None auth=None acrm=None acrh=None
methods: OPTIONS 200 OPTIONS false OPTIONS /echo body= len=None ct=None x=None auth=None acrm=None acrh=None
methods: put 200 PUT false PUT /echo body= len=0 ct=None x=None auth=None acrm=None acrh=None
methods: POSTb 200 POST false POST /echo body=a=1 len=3 ct=text/plain;charset=UTF-8 x=y auth=None acrm=None acrh=None
methods: PUTb 200 PUT false PUT /echo body=a=1 len=3 ct=text/plain;charset=UTF-8 x=y auth=None acrm=None acrh=None
methods: DELETEb 200 DELETE false DELETE /echo body=a=1 len=3 ct=text/plain;charset=UTF-8 x=y auth=None acrm=None acrh=None
methods: PATCHb 200 PATCH false PATCH /echo body=a=1 len=3 ct=text/plain;charset=UTF-8 x=y auth=None acrm=None acrh=None
methods: GET301 200 GET true GET /echo?after=301 body= len=None ct=None x=None auth=None acrm=None acrh=None
methods: HEAD301 200 HEAD true 
methods: POST301 200 GET true GET /echo?after=301 body= len=None ct=None x=None auth=None acrm=None acrh=None
methods: PUT301 200 PUT true PUT /echo?after=301 body=zz len=2 ct=text/plain;charset=UTF-8 x=None auth=None acrm=None acrh=None
methods: GET302 200 GET true GET /echo?after=302 body= len=None ct=None x=None auth=None acrm=None acrh=None
methods: HEAD302 200 HEAD true 
methods: POST302 200 GET true GET /echo?after=302 body= len=None ct=None x=None auth=None acrm=None acrh=None
methods: PUT302 200 PUT true PUT /echo?after=302 body=zz len=2 ct=text/plain;charset=UTF-8 x=None auth=None acrm=None acrh=None
methods: GET303 200 GET true GET /echo?after=303 body= len=None ct=None x=None auth=None acrm=None acrh=None
methods: HEAD303 200 HEAD true 
methods: POST303 200 GET true GET /echo?after=303 body= len=None ct=None x=None auth=None acrm=None acrh=None
methods: PUT303 200 GET true GET /echo?after=303 body= len=None ct=None x=None auth=None acrm=None acrh=None
methods: GET307 200 GET true GET /echo?after=307 body= len=None ct=None x=None auth=None acrm=None acrh=None
methods: HEAD307 200 HEAD true 
methods: POST307 200 POST true POST /echo?after=307 body=zz len=2 ct=text/plain;charset=UTF-8 x=None auth=None acrm=None acrh=None
methods: PUT307 200 PUT true PUT /echo?after=307 body=zz len=2 ct=text/plain;charset=UTF-8 x=None auth=None acrm=None acrh=None
methods: GET308 200 GET true GET /echo?after=308 body= len=None ct=None x=None auth=None acrm=None acrh=None
methods: HEAD308 200 HEAD true 
methods: POST308 200 POST true POST /echo?after=308 body=zz len=2 ct=text/plain;charset=UTF-8 x=None auth=None acrm=None acrh=None
methods: PUT308 200 PUT true PUT /echo?after=308 body=zz len=2 ct=text/plain;charset=UTF-8 x=None auth=None acrm=None acrh=None
methods: x-get 200  false GET /cors body= len=None ct=None x=None auth=None acrm=None acrh=None
methods: x-hdr TypeError
methods: x-put TypeError
methods: x-allput 200  false PUT /corsall body=q len=1 ct=text/plain;charset=UTF-8 x=1 auth=None acrm=None acrh=None
methods: x-json 200  false POST /corsall1 body={} len=2 ct=application/json x=None auth=None acrm=None acrh=None
methods: x-patch TypeError
methods: x-post 200  false POST /cors3 body=a len=1 ct=text/plain;charset=UTF-8 x=None auth=None acrm=None acrh=None
methods: x-ct TypeError
methods: x-nocors 0  false 
methods: xhr PUT 200 PUT PUT /echo body=b len=1 ct=text/plain;charset=UTF-8 x=q auth=None acrm=None acrh=None
methods: xhr DELETE 200 DELETE DELETE /echo body=b len=1 ct=text/plain;charset=UTF-8 x=q auth=None acrm=None acrh=None
methods: xhr HEAD 200 HEAD 
methods: xhr delete 200 DELETE DELETE /echo body=b len=1 ct=text/plain;charset=UTF-8 x=q auth=None acrm=None acrh=None
methods: x-again 200  false PUT /corsall body=r len=1 ct=text/plain;charset=UTF-8 x=2 auth=None acrm=None acrh=None
methods: x-cred TypeError
methods: x-auth TypeError
methods: exposed a  text/plain cors
methods: manual 0 opaqueredirect false  /r302
methods: error TypeError
methods: auth 200 GET true GET /echo?after=307 body= len=None ct=None x=None auth=secret acrm=None acrh=None
methods: body of a GET TypeError
methods: bad url TypeError
methods: trace TypeError
methods: request true POST patch
methods: worker 200 87
methods: asked 200 GET false ["/echo None None", "/cors1 GET x-test", "/cors2 PUT None", "/corsall PUT x-test", "/corsall1 POST content-type", "/corsall2 PATCH None", "/cors4 POST content-type", "/corsall4 GET authorization"]
methods: CONNECT SecurityError
methods: trace SecurityError
methods: b d SyntaxError
methods: hdr InvalidStateError
methods: sync 200 4 POST /echo body=sync len=4 ct=text/plain;charset=UTF-8 x=s auth=None acrm=None acrh=None readystatechange4,load4,loadend4
methods: syncr 200 /echo?after=302 GET /echo?after=302 body= len=None ct=None x=None auth=None acrm=None acrh=None
methods: syncerr NetworkError 4 0
methods: syncerr2 NetworkError 4 0
methods: syncdata 200 hi
methods: syncblob 200 blob
methods: to2 InvalidAccessError
methods: undef 4
methods: done
W
exit $bad
