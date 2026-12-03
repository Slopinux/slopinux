#!/bin/sh
# Stage 2 criterion 5a: the UBSan trap build really traps. Each probe mode performs one
# kind of undefined behaviour and must end with SIGILL (status 132) from the inserted
# ud2; "none" must pass. Also checks that no sanitizer runtime is referenced.
set -u

root=$(CDPATH= cd -- "$(dirname -- "$0")/../.." && pwd)
cd "$root" || exit 1

BUILD=${BUILD:-build}
case "$BUILD" in
    /*) ;;
    *) BUILD="$root/$BUILD" ;;
esac

BIN=$BUILD/bin/ubsan-trap
SUITE=$BUILD/bin/libc-test-ubsan
TMP=$BUILD/test/ubsan-trap
REPORTS=$BUILD/reports
LOGS=$BUILD/logs
stamp=$(date -u +%Y%m%dT%H%M%SZ)-$$
report="$REPORTS/ubsan-trap-$stamp.txt"
log="$LOGS/ubsan-trap-$stamp.log"
failures=0
MODES="signed-overflow shift divide bounds alignment null float-cast unreachable"

mkdir -p "$TMP" "$REPORTS" "$LOGS" || exit 1
: >"$log"

fail() {
    echo "ubsan-trap: FAIL: $*" >&2
    echo "FAIL: $*" >>"$log"
    failures=$((failures + 1))
}

# The outer subshell returns the inner status so the calling shell prints no
# "Illegal instruction" notice; core dumps are disabled.
run_mode() {
    mode=$1
    ( (ulimit -c 0; timeout 10 "$BIN" "$mode") </dev/null \
        >"$TMP/$mode.out" 2>"$TMP/$mode.err"
      inner=$?
      exit "$inner" ) 2>>"$log"
    LAST_STATUS=$?
    echo "$mode: exit $LAST_STATUS" >>"$log"
}

if [ ! -x "$BIN" ]; then
    fail "$BIN is missing or not executable"
else
    run_mode none
    if [ "$LAST_STATUS" -ne 0 ]; then
        fail "none exited $LAST_STATUS, expected 0"
    fi
    if ! grep -qx 'ubsan-trap: PASS' "$TMP/none.out"; then
        fail "none did not print PASS"
    fi

    for mode in $MODES; do
        run_mode "$mode"
        if [ "$LAST_STATUS" -ne 132 ]; then
            fail "$mode exited $LAST_STATUS, expected 132 (SIGILL from the UBSan trap)"
        fi
    done
fi

# -fsanitize-trap=all must leave no call into a sanitizer runtime. The ELF audit already
# rejects unresolved and foreign symbols; this names the specific failure.
for b in "$BIN" "$SUITE"; do
    if [ -f "$b" ]; then
        if nm "$b" 2>>"$log" | grep -qi 'ubsan\|sanitizer'; then
            fail "$b contains sanitizer runtime symbols"
        fi
        traps=$(objdump -d "$b" 2>>"$log" | grep -c 'ud2')
        echo "$b: $traps ud2 instructions" >>"$log"
        if [ "$traps" -eq 0 ]; then
            fail "$b contains no trap instructions; is it instrumented?"
        fi
    else
        fail "$b is missing"
    fi
done

if [ "$failures" -eq 0 ]; then
    result=PASS
else
    result=FAIL
fi

{
    echo "test: UBSan trap build"
    echo "when: $stamp"
    echo "binaries: $BIN, $SUITE"
    echo "checks: probe 'none' passes; $MODES each end with SIGILL (132); no sanitizer runtime symbols; both binaries contain ud2 traps"
    echo "result: $result"
    echo "log: $log"
} >"$report"

if [ "$failures" -ne 0 ]; then
    echo "ubsan-trap: FAIL ($failures problem(s)); report: $report" >&2
    exit 1
fi
echo "ubsan-trap: PASS (8 kinds of undefined behaviour trap, no sanitizer runtime); report: $report"
exit 0
