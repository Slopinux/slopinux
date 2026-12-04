#!/bin/sh
# Stage 2 criterion 5b: allocator debug mode detects canary overwrites, double free
# and writes to freed memory. The probes are built against the debug sloplibc
# (--cfg slop_malloc_debug, D-013). Overflow and bounds checks are on in every Rust
# build, so the detection code itself runs checked; there is no UBSan variant (D-047).
set -u

root=$(CDPATH= cd -- "$(dirname -- "$0")/../.." && pwd)
cd "$root" || exit 1

BUILD=${BUILD:-build}
case "$BUILD" in
    /*) ;;
    *) BUILD="$root/$BUILD" ;;
esac

BIN_PLAIN=$BUILD/bin/malloc-debug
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

# A panic in the detection code (SIGABRT from abort, also 134) would print a
# "sloplibc: panic" line instead of the heap diagnostic, so the diagnostic is checked
# as well as the status.
run_mode() {
    mode=$1
    out=$TMP/$tag-$mode
    ( (ulimit -c 0; "$BIN" "$mode") >"$out.out" 2>"$out.err"
      inner=$?
      exit "$inner" ) 2>>"$log"
    status=$?
    echo "$tag $mode: exit $status" >>"$log"
    LAST_STATUS=$status
}

run_probes() {
    BIN=$1
    tag=$2
    if [ ! -x "$BIN" ]; then
        fail "$BIN is missing or not executable"
        return
    fi
    run_mode normal
    if [ "$LAST_STATUS" -ne 0 ]; then
        fail "$tag normal exited $LAST_STATUS, expected 0"
    fi
    if ! grep -qx 'malloc-debug: PASS' "$TMP/$tag-normal.out"; then
        fail "$tag normal did not print PASS"
    fi
    if [ -s "$TMP/$tag-normal.err" ]; then
        fail "$tag normal wrote to stderr"
    fi

    for mode in overflow underflow slack slack15 double uaf realloc-freed realloc-overflow; do
        run_mode "$mode"
        if [ "$LAST_STATUS" -ne 134 ]; then
            fail "$tag $mode exited $LAST_STATUS, expected 134"
        fi
        if ! grep -q 'sloplibc: heap corruption detected' "$TMP/$tag-$mode.err"; then
            fail "$tag $mode did not print the heap diagnostic"
        fi
        if grep -q 'sloplibc: panic' "$TMP/$tag-$mode.err"; then
            fail "$tag $mode panicked instead of reporting the corruption"
        fi
    done
}

run_probes "$BIN_PLAIN" plain

if [ "$failures" -eq 0 ]; then
    result=PASS
else
    result=FAIL
fi

{
    echo "test: allocator debug mode"
    echo "when: $stamp"
    echo "binaries: $BIN_PLAIN"
    echo "checks: normal allocation passes; canary overwrite (leading, trailing, alignment slack, before a realloc), double free, write-after-free and realloc-after-free end with status 134 and the heap diagnostic; probes built against the debug allocator"
    echo "result: $result"
    echo "log: $log"
} >"$report"

if [ "$failures" -ne 0 ]; then
    echo "malloc-debug: FAIL ($failures problem(s)); report: $report" >&2
    exit 1
fi
echo "malloc-debug: PASS (canary, alignment slack, double-free, use-after-free and realloc-after-free detection); report: $report"
exit 0
