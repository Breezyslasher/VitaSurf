#!/bin/sh
# Dates in a time zone (VitaSurf; timezone.c): what a date's text ends with, the
# zone Intl says, and local times on the days the clocks change, as Chrome has
# them for the same TZ.
# Usage: time-zone-test.sh path/to/nsmonkey
bin=$(cd "$(dirname "${1:?usage: time-zone-test.sh nsmonkey}")" && pwd)/$(basename "$1")
here=$(cd "$(dirname "$0")" && pwd)
work=$(mktemp -d)
trap 'rm -rf "${work:?}"' EXIT
cat > "$work/z.html" <<'P'
<!DOCTYPE html><script>
var f = [[2026,2,8,1,30],[2026,2,8,2,30],[2026,2,8,3,0],[2026,10,1,1,30],
	[2026,10,1,2,0],[2026,2,29,2,30],[2026,9,25,2,30]].map(function (a) {
	return new Date(...a).getTime() / 6e4; });
console.log('dates: ' + [Intl.DateTimeFormat().resolvedOptions().timeZone,
	new Date(1767700800e3), new Date(1783339200e3).toTimeString(),
	f.join(' ')].join('; '));
</script>
P
cd "$here/../../deps/netsurf" || exit 1
bad=0
is() {
	mkdir -p "$work/$2"
	: > "$work/$2.txt"
	{ echo "WINDOW NEW file://$work/z.html"
	n=0
	until grep -qa 'dates: ' "$work/$2.txt" || [ $n -ge 150 ]; do
		sleep 0.2; n=$((n + 1))
	done
	echo QUIT; } | TZ=$1 HOME="$work/$2" VITASURF_ROOT="$here/../.." \
		timeout 60 "$bin" --enable_javascript=1 > "$work/$2.txt" 2>&1
	got=$(grep -ao 'dates: .*' "$work/$2.txt" | head -1)
	if [ "$got" = "dates: $3" ]; then
		echo "PASS $1"
	else
		echo "FAIL $1: $got, not $3"; bad=1
	fi
}
is America/New_York AmericaNew_York 'America/New_York; Tue Jan 06 2026 07:00:00 GMT-0500 (Eastern Standard Time); 08:00:00 GMT-0400 (Eastern Daylight Time); 29549190 29549250 29549220 29891850 29891940 29579430 29881830'
is Europe/Berlin EuropeBerlin 'Europe/Berlin; Tue Jan 06 2026 13:00:00 GMT+0100 (Central European Standard Time); 14:00:00 GMT+0200 (Central European Summer Time); 29548830 29548890 29548920 29891550 29891580 29579130 29881470'
is Asia/Tokyo AsiaTokyo 'Asia/Tokyo; Tue Jan 06 2026 21:00:00 GMT+0900 (Japan Standard Time); 21:00:00 GMT+0900 (Japan Standard Time); 29548350 29548410 29548440 29891070 29891100 29578650 29881050'
is UTC UTC 'UTC; Tue Jan 06 2026 12:00:00 GMT+0000 (Coordinated Universal Time); 12:00:00 GMT+0000 (Coordinated Universal Time); 29548890 29548950 29548980 29891610 29891640 29579190 29881590'
exit $bad
