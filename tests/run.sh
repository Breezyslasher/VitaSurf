#!/usr/bin/env bash
# Run the tests that check themselves.
#
#   tests/run.sh               the native tests, those driven by commands,
#                              then every page
#   tests/run.sh native        the native tests alone
#   tests/run.sh commands      the *-test.sh ones alone
#   tests/run.sh pages         the pages alone
#   tests/run.sh PAGE...       just those pages, with what they print
#
# A page is run in the test harness (tests/harness/build.sh) and prints PASS
# and FAIL lines on its console. One passes when it printed a PASS, no FAIL,
# and nothing crashed; the few that cannot in the harness are named, with
# why, in tests/harness/expected.txt. NSMONKEY names another harness to run,
# DIRS the directories whose pages to run, SECS how long a page has (8), JOBS
# how many run at once and SCRIPT_JOBS how many of the scripts do.
set -uo pipefail

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
cd "$ROOT"
export ROOT NSMONKEY="${NSMONKEY:-$ROOT/deps/netsurf/nsmonkey}" SECS="${SECS:-8}"
# the C library fills what is freed, and what is allocated, so that a read of
# either is not of what was there by luck
export MALLOC_PERTURB_="${MALLOC_PERTURB_:-85}"
JOBS="${JOBS:-$(($(nproc 2>/dev/null || echo 2) * 2))}"
SCRIPT_JOBS="${SCRIPT_JOBS:-$(nproc 2>/dev/null || echo 2)}"
OUT="$(mktemp -d)"
trap 'rm -rf "$OUT"' EXIT
export OUT
DIRS="${DIRS:-tests/js tests/dom tests/css tests/layout tests/navigation tests/parser
    tests/images tests/forms}"

# run one page with a home of its own: its console and any crash
run_page() {
    local page="$1" name
    name="$(echo "$page" | tr '/' '_')"
    mkdir -p "$OUT/$name/ux0/data/VitaSurf/storage"
    # QUIT is read once the page has had its time; the page says it is
    # done with none of that wait where it can
    (cd "$ROOT/deps/netsurf" &&
     { echo "WINDOW NEW"; echo "WINDOW GO 0 file://$ROOT/$page"
       sleep "$SECS"; echo QUIT; } |
     HOME="$OUT/$name" VITASURF_ROOT="$ROOT" \
         timeout $((SECS + 40)) "$NSMONKEY" --enable_javascript=1 2>&1) |
        grep -aE 'console: |SIGSEGV|SIGABRT|Assertion|Sanitizer|core dumped|double free|corrupted|free\(\)' \
        > "$OUT/$name.txt"
}
export -f run_page

verdict() {
    local page="$1" t pass fail crash why
    t="$OUT/$(echo "$page" | tr '/' '_').txt"
    pass=$(grep -ac 'console: .*PASS' "$t")
    fail=$(grep -ac 'console: .*FAIL' "$t")
    crash=$(grep -acE 'SIGSEGV|SIGABRT|Assertion|Sanitizer|core dumped|double free|corrupted|free\(\)' "$t")
    if [ "$crash" -eq 0 ] && [ "$fail" -eq 0 ] && [ "$pass" -gt 0 ]; then
        return 0
    fi
    why="$(sed -n "s|^$page  *||p" tests/harness/expected.txt)"
    if [ -n "$why" ] && [ "$crash" -eq 0 ]; then
        echo "known: $page: $why"
        return 0
    fi
    echo "FAILED: $page: $pass passed, $fail failed, $crash crashes"
    grep -aE 'FAIL|SIGSEGV|SIGABRT|Assertion|Sanitizer' "$t" | head -8 |
        cut -c1-400
    return 1
}

pages() {
    local bad=0 n=0 p list
    if [ ! -x "$NSMONKEY" ]; then
        echo "no $NSMONKEY: run tests/harness/build.sh" >&2
        return 1
    fi
    # shellcheck disable=SC2086
    list="$(grep -l PASS $(find $DIRS -maxdepth 1 -name '*.html') | sort)"
    echo "$list" | xargs -P "$JOBS" -I{} bash -c 'run_page {}'
    # one that failed is run again by itself, with longer: a busy machine
    # makes a page that measures time late
    for p in $list; do
        n=$((n + 1))
        if ! verdict "$p" > "$OUT/verdict"; then
            SECS=$((SECS * 2)) run_page "$p"
            verdict "$p" > "$OUT/verdict" || bad=$((bad + 1))
        fi
        cat "$OUT/verdict"
    done
    echo "pages: $((n - bad)) of $n passed"
    return $((bad > 0))
}

# scripts that say themselves whether they passed, a few at a time: they are
# their own processes, with ports and homes of their own. One that failed is
# run again by itself, as they wait by the clock and a busy machine is late.
# scripts <what they are> <argument or nothing> <script>...
one_script() {
    local out="$OUT/$(echo "$2" | tr '/' '_').txt"
    if [ -n "$1" ]; then timeout 100 "$2" "$1"; else "$2"; fi \
        > "$out" 2>&1 && echo > "$out.ok"
}
export -f one_script

scripts() {
    local what="$1" arg="$2" bad=0 n=0 t out
    shift 2
    printf '%s\n' "$@" | xargs -P "$SCRIPT_JOBS" -I{} \
        bash -c 'one_script "$0" {}' "$arg"
    for t in "$@"; do
        n=$((n + 1))
        out="$OUT/$(echo "$t" | tr '/' '_').txt"
        [ -e "$out.ok" ] || one_script "$arg" "$t"
        if [ ! -e "$out.ok" ]; then
            echo "FAILED: $t"
            tail -40 "$out" | cut -c1-400
            bad=$((bad + 1))
        fi
    done
    echo "$what: $((n - bad)) of $n passed"
    return $((bad > 0))
}

native() {
    scripts native '' tests/media/run.sh tests/surface/run.sh \
        tests/net/run.sh tests/scheduler/run.sh tests/timezone/run.sh \
        tests/input/fbtk-test.sh tests/input/ime-test.sh tests/input/picker-test.sh \
        tests/input/logins-test.sh \
        tests/cdm/fetch-test.sh tests/cdm/run.sh tests/cdm/eme-test.sh \
        tests/linux/run.sh tests/vproc/run-native.sh \
        tests/font/run.sh tests/jit/run.sh \
        tests/js/run.sh tests/paint/run.py
}

# pages driven by commands, or from a server with slow answers: each is given
# the harness and says itself whether it passed
commands() {
    if [ ! -x "$NSMONKEY" ]; then
        echo "no $NSMONKEY: run tests/harness/build.sh" >&2
        return 1
    fi
    # shellcheck disable=SC2046
    scripts commands "$NSMONKEY" $(find tests -name '*-test.sh' \
        ! -path 'tests/cdm/*' ! -name fbtk-test.sh ! -name ime-test.sh ! -name picker-test.sh \
        ! -name logins-test.sh | sort)
}

case "${1:-}" in
'') native; a=$?; commands; b=$?; pages; c=$?; exit $((a || b || c)) ;;
native) native ;;
commands) commands ;;
pages) pages ;;
*)
    status=0
    for p in "$@"; do
        p="${p#"$ROOT/"}"
        run_page "$p"
        sed 's/^.*console: //' "$OUT/$(echo "$p" | tr '/' '_').txt"
        verdict "$p" || status=1
    done
    exit $status ;;
esac
