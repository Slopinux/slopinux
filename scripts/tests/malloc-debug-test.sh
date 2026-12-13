#!/bin/sh
# Stage 2 criterion 5b: allocator debug mode detects canary overwrites, double free
# and writes to freed memory. The probes are built against libsloplibc-debug.a, and
# again against libsloplibc-ubsan-debug.a so the detection paths also run under UBSan
# traps (D-017).
set -u

root=$(CDPATH= cd -- "$(dirname -- "$0")/../.." && pwd)
cd "$root" || exit 1

BUILD=${BUILD:-build}
case "$BUILD" in
    /*) ;;
    *) BUILD="$root/$BUILD" ;;
esac

BIN_PLAIN=$BUILD/bin/malloc-debug
BIN_UBSAN=$BUILD/bin/malloc-debug-ubsan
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

# A UBSan trap (SIGILL, 132) instead of the expected abort (134) fails the mode, so the
# UBSan run shows the detection code itself has no undefined behaviour.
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

    for mode in overflow slack slack15 double uaf uaf-first uaf-last realloc-freed; do
        run_mode "$mode"
        if [ "$LAST_STATUS" -ne 134 ]; then
            fail "$tag $mode exited $LAST_STATUS, expected 134"
        fi
        if ! grep -q 'sloplibc: heap corruption detected' "$TMP/$tag-$mode.err"; then
            fail "$tag $mode did not print the heap diagnostic"
        fi
    done
}

# MALLOC_DEBUG_BUILDS names the builds to run, plain and ubsan by default (the slopcc
# build of Stage 8 #14k, D-146, makes only the UBSan one).
binaries=""
for build in ${MALLOC_DEBUG_BUILDS:-plain ubsan}; do
    case "$build" in
        plain) run_probes "$BIN_PLAIN" plain; bin=$BIN_PLAIN ;;
        ubsan) run_probes "$BIN_UBSAN" ubsan; bin=$BIN_UBSAN ;;
        *) fail "MALLOC_DEBUG_BUILDS: unknown build '$build'"; continue ;;
    esac
    binaries="$binaries${binaries:+, }$bin"
done

if [ "$failures" -eq 0 ]; then
    result=PASS
else
    result=FAIL
fi

{
    echo "test: allocator debug mode"
    echo "when: $stamp"
    echo "binaries: $binaries"
    echo "checks: normal allocation passes; canary overwrite (including alignment slack), double free, write-after-free (including the first and the last byte of a freed payload) and realloc-after-free abort with a diagnostic; probes built against the debug allocator, with and without UBSan traps"
    echo "result: $result"
    echo "log: $log"
} >"$report"

if [ "$failures" -ne 0 ]; then
    echo "malloc-debug: FAIL ($failures problem(s)); report: $report" >&2
    exit 1
fi
echo "malloc-debug: PASS (canary, alignment slack, double-free, use-after-free and realloc-after-free detection, with and without UBSan traps); report: $report"
exit 0
