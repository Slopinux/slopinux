#!/bin/sh
# Stage 2 criterion 5a (D-040): run-time checks really stop the program. Every probe
# mode of build/bin/panic-probe commits one error that Rust checks at run time
# (arithmetic overflow, division by zero, an index out of bounds, unwrap of None, an
# explicit panic, a failed allocation, a panic inside sloplibc, a panic while
# reporting a panic). Each must end with SIGABRT (status 134), print exactly one line
# naming the location and the message, and leave buffered output unflushed; "none"
# must pass. The check of a mode that does not panic fails, so a build without
# overflow checks cannot pass.
set -u

root=$(CDPATH= cd -- "$(dirname -- "$0")/../.." && pwd)
cd "$root" || exit 1

BUILD=${BUILD:-build}
case "$BUILD" in
    /*) ;;
    *) BUILD="$root/$BUILD" ;;
esac

BIN=$BUILD/bin/panic-probe
SRC=tests/sloplibc/panic-probe.rs
TMP=$BUILD/test/panic-probe
REPORTS=$BUILD/reports
LOGS=$BUILD/logs
stamp=$(date -u +%Y%m%dT%H%M%SZ)-$$
report="$REPORTS/panic-probe-$stamp.txt"
log="$LOGS/panic-probe-$stamp.log"
failures=0
probes=0

mkdir -p "$TMP" "$REPORTS" "$LOGS" || exit 1
: >"$log"

fail() {
    echo "panic-probe: FAIL: $*" >&2
    echo "FAIL: $*" >>"$log"
    failures=$((failures + 1))
}

# The outer subshell returns the inner status so the calling shell prints no
# "Aborted" notice; core dumps are disabled. One environment variable is set for the
# "library" probe, which walks the environment.
run_mode() {
    mode=$1
    ( (ulimit -c 0; timeout 10 env -i SLOP_PANIC_PROBE_ENV=1 "$BIN" "$mode") </dev/null \
        >"$TMP/$mode.out" 2>"$TMP/$mode.err"
      inner=$?
      exit "$inner" ) 2>>"$log"
    LAST_STATUS=$?
    echo "$mode: exit $LAST_STATUS" >>"$log"
}

# The source line of a probe, found by its match arm, so the expected location
# follows edits to the probe file.
line_of() {
    grep -n "b\"$1\" =>" "$SRC" | head -n 1 | cut -d: -f1
}

# expect_panic MODE LOCATION-REGEX MESSAGE: the whole of stderr must be one line,
# "sloplibc: panic at LOCATION:COLUMN: MESSAGE".
expect_panic() {
    mode=$1
    location=$2
    message=$3
    probes=$((probes + 1))
    run_mode "$mode"
    if [ "$LAST_STATUS" -ne 134 ]; then
        fail "$mode exited $LAST_STATUS, expected 134 (SIGABRT after a panic)"
    fi
    if [ -s "$TMP/$mode.out" ]; then
        fail "$mode flushed standard output after a panic"
    fi
    if [ "$(wc -l <"$TMP/$mode.err")" -ne 1 ]; then
        fail "$mode: stderr is not exactly one line"
    fi
    if ! grep -qE "^sloplibc: panic at ${location}:[0-9]+: " "$TMP/$mode.err" ||
        [ "$(sed -E 's/^sloplibc: panic at [^ ]+:[0-9]+:[0-9]+: //' "$TMP/$mode.err")" != "$message" ]; then
        fail "$mode: stderr is not the expected panic line (location ${location}, message '$message')"
    fi
    sed 's/^/    /' "$TMP/$mode.err" >>"$log"
}

here() {
    echo "$SRC:$(line_of "$1")"
}

if [ ! -x "$BIN" ]; then
    fail "$BIN is missing or not executable"
elif [ ! -f "$SRC" ]; then
    fail "$SRC is missing"
else
    run_mode none
    if [ "$LAST_STATUS" -ne 0 ]; then
        fail "none exited $LAST_STATUS, expected 0"
    fi
    if ! grep -qx 'panic-probe: PASS' "$TMP/none.out" || [ -s "$TMP/none.err" ]; then
        fail "none did not print PASS alone"
    fi

    expect_panic add "$(here add)" 'attempt to add with overflow'
    expect_panic sub "$(here sub)" 'attempt to subtract with overflow'
    expect_panic mul "$(here mul)" 'attempt to multiply with overflow'
    expect_panic neg "$(here neg)" 'attempt to negate with overflow'
    expect_panic shift "$(here shift)" 'attempt to shift left with overflow'
    expect_panic divide "$(here divide)" 'attempt to divide by zero'
    expect_panic remainder "$(here remainder)" 'attempt to calculate the remainder with overflow'
    expect_panic bounds "$(here bounds)" 'index out of bounds: the len is 4 but the index is 4'
    expect_panic slice "$(here slice)" 'range end index 9 out of range for slice of length 4'
    expect_panic unwrap "$(here unwrap)" 'called `Option::unwrap()` on a `None` value'
    expect_panic explicit "$(here explicit)" 'explicit panic 7'
    # The allocation error is raised inside the toolchain's alloc crate.
    expect_panic alloc '[^ ]*alloc[^ ]*\.rs:[0-9]+' 'memory allocation of 4611686018427387904 bytes failed'
    # Inside sloplibc: the environment's state is already borrowed by for_each.
    expect_panic library 'sloplibc/src/env\.rs:[0-9]+' 'RefCell already borrowed'

    # A panic while formatting the first panic's message: the second is reported by
    # location only, and the process still ends.
    probes=$((probes + 1))
    run_mode nested
    if [ "$LAST_STATUS" -ne 134 ]; then
        fail "nested exited $LAST_STATUS, expected 134"
    fi
    if [ "$(cat "$TMP/nested.err")" != \
        "sloplibc: panic while panicking at $SRC:$(grep -n 'second panic while formatting' "$SRC" | cut -d: -f1):9" ]; then
        fail "nested: stderr is not the expected nested-panic line"
    fi
    sed 's/^/    /' "$TMP/nested.err" >>"$log"
    if [ -s "$TMP/nested.out" ]; then
        fail "nested flushed standard output after a panic"
    fi
fi

if [ "$failures" -eq 0 ]; then
    result=PASS
else
    result=FAIL
fi

{
    echo "test: run-time checks end the program through the sloplibc panic handler"
    echo "when: $stamp"
    echo "binary: $BIN"
    echo "checks: probe 'none' passes; $probes probes (add, sub, mul, neg, shift, divide, remainder, bounds, slice, unwrap, explicit, alloc, library, nested) each end with status 134, one stderr line with location and message, nothing flushed"
    echo "result: $result"
    echo "log: $log"
} >"$report"

if [ "$failures" -ne 0 ]; then
    echo "panic-probe: FAIL ($failures problem(s)); report: $report" >&2
    exit 1
fi
echo "panic-probe: PASS ($probes probes end with a panic report and SIGABRT, one inside sloplibc); report: $report"
exit 0
