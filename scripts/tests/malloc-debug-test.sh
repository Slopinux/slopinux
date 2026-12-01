#!/bin/sh
# Stage 2 criterion 5b: allocator debug mode detects canary overwrites, double free
# and writes to freed memory. The probes are built against libsloplibc-debug.a.
set -u

root=$(CDPATH= cd -- "$(dirname -- "$0")/../.." && pwd)
cd "$root" || exit 1

BUILD=${BUILD:-build}
case "$BUILD" in
    /*) ;;
    *) BUILD="$root/$BUILD" ;;
esac

BIN=$BUILD/bin/malloc-debug
TMP=$BUILD/test/malloc-debug
REPORTS=$BUILD/reports
LOGS=$BUILD/logs
stamp=$(date -u +%Y%m%dT%H%M%SZ)-$$
report="$REPORTS/malloc-debug-$stamp.txt"
log="$LOGS/malloc-debug-$stamp.log"
failures=0

mkdir -p "$TMP" "$REPORTS" "$LOGS" || exit 1
: >"$log"

fail() {
    echo "malloc-debug: FAIL: $*" >&2
    echo "FAIL: $*" >>"$log"
    failures=$((failures + 1))
}

run_mode() {
    mode=$1
    "$BIN" "$mode" >"$TMP/$mode.out" 2>"$TMP/$mode.err"
    status=$?
    echo "$mode: exit $status" >>"$log"
    LAST_STATUS=$status
}

if [ ! -x "$BIN" ]; then
    fail "$BIN is missing or not executable"
else
    run_mode normal
    if [ "$LAST_STATUS" -ne 0 ]; then
        fail "normal exited $LAST_STATUS, expected 0"
    fi
    if ! grep -qx 'malloc-debug: PASS' "$TMP/normal.out"; then
        fail "normal did not print PASS"
    fi
    if [ -s "$TMP/normal.err" ]; then
        fail "normal wrote to stderr"
    fi

    for mode in overflow slack slack15 double uaf realloc-freed; do
        run_mode "$mode"
        if [ "$LAST_STATUS" -ne 134 ]; then
            fail "$mode exited $LAST_STATUS, expected 134"
        fi
        if ! grep -q 'sloplibc: heap corruption detected' "$TMP/$mode.err"; then
            fail "$mode did not print the heap diagnostic"
        fi
    done
fi

if [ "$failures" -eq 0 ]; then
    result=PASS
else
    result=FAIL
fi

{
    echo "test: allocator debug mode"
    echo "when: $stamp"
    echo "binary: $BIN"
    echo "checks: normal allocation passes; canary overwrite (including alignment slack), double free, write-after-free and realloc-after-free abort with a diagnostic"
    echo "result: $result"
    echo "log: $log"
} >"$report"

if [ "$failures" -ne 0 ]; then
    echo "malloc-debug: FAIL ($failures problem(s)); report: $report" >&2
    exit 1
fi
echo "malloc-debug: PASS (canary, alignment slack, double-free, use-after-free and realloc-after-free detection); report: $report"
exit 0
