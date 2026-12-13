#!/bin/sh
# Stage 2 criterion 5a: the UBSan trap build really traps. Each probe mode performs one
# kind of undefined behaviour and must end with SIGILL (status 132) from the inserted
# ud2; "none" must pass. "libc-abs" overflows inside sloplibc, proving the library and
# not only the probe is instrumented. Also checks that no sanitizer runtime is
# referenced, that every UBSan library contains traps, and that each UBSan binary was
# linked against a UBSan library.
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
SUITE_DEBUG=$BUILD/bin/libc-test-ubsan-debug
MALLOC=$BUILD/bin/malloc-debug-ubsan
LIB=$BUILD/lib/libsloplibc-ubsan.a
LIB_DEBUG=$BUILD/lib/libsloplibc-ubsan-debug.a
CRYPTO_LIB=$BUILD/lib/libslopcrypto-ubsan.a
TMP=$BUILD/test/ubsan-trap
REPORTS=$BUILD/reports
LOGS=$BUILD/logs
stamp=$(date -u +%Y%m%dT%H%M%SZ)-$$
report="$REPORTS/ubsan-trap-$stamp.txt"
log="$LOGS/ubsan-trap-$stamp.log"
failures=0
MODES="signed-overflow shift divide bounds alignment null float-cast unreachable libc-abs"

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

# count_traps <file>: sets TRAPS to the number of ud2 instructions, or fails.
count_traps() {
    TRAPS=0
    if ! objdump -d "$1" >"$TMP/objdump.txt" 2>>"$log"; then
        fail "objdump cannot disassemble $1"
        return 1
    fi
    TRAPS=$(grep -c 'ud2' "$TMP/objdump.txt")
    echo "$1: $TRAPS ud2 instructions" >>"$log"
}

# -fsanitize-trap=all must leave no call into a sanitizer runtime. The ELF audit already
# rejects unresolved and foreign symbols; this names the specific failure. nm's own
# status is checked, so an nm failure cannot pass as "no symbols". Every binary this build
# produces with a -ubsan name is checked (Stage 6 criterion 8 adds the runtime
# components), plus the two probes whose names do not end in -ubsan.
check_binary() {
    b=$1

    if [ ! -f "$b" ]; then
        fail "$b is missing"
        return
    fi
    if ! nm "$b" >"$TMP/nm.txt" 2>>"$log"; then
        fail "nm cannot read $b"
    elif [ ! -s "$TMP/nm.txt" ]; then
        fail "nm listed no symbols for $b"
    elif grep -qi 'ubsan\|sanitizer' "$TMP/nm.txt"; then
        fail "$b contains sanitizer runtime symbols"
    fi
    if count_traps "$b" && [ "$TRAPS" -eq 0 ]; then
        fail "$b contains no trap instructions; is it instrumented?"
    fi
    if [ ! -f "$b.map" ]; then
        fail "$b has no linker map"
    else
        if ! grep -qE '^LOAD .*/libsloplibc-ubsan(-debug)?\.a$' "$b.map" \
                >>"$log" 2>&1; then
            fail "$b was not linked against a UBSan sloplibc"
        fi
        if grep -qE '^LOAD .*/libsloplibc(-debug)?\.a$' "$b.map" >>"$log" 2>&1; then
            fail "$b was linked against an uninstrumented sloplibc"
        fi
        if grep -qE '^LOAD .*/libslopcrypto\.a$' "$b.map" >>"$log" 2>&1; then
            fail "$b was linked against an uninstrumented slopcrypto"
        fi
    fi
}

for b in "$BUILD"/bin/*-ubsan; do
    check_binary "$b"
done
check_binary "$SUITE_DEBUG"
check_binary "$BIN"
# The slopnet parser and resolver tests are UBSan builds whose names do not end in -ubsan
# (Stage 8 #14k, D-146 choice 15).
check_binary "$BUILD/bin/slopnet-parser-test"
check_binary "$BUILD/bin/resolv-test"

# The libraries themselves must be instrumented, independent of the test objects.
for l in "$LIB" "$LIB_DEBUG" "$CRYPTO_LIB"; do
    if [ ! -f "$l" ]; then
        fail "$l is missing"
    elif count_traps "$l" && [ "$TRAPS" -eq 0 ]; then
        fail "$l contains no trap instructions; the library is not instrumented"
    fi
done

# Each UBSan binary must link its UBSan library, not the plain one. The map's LOAD lines
# name every archive the linker read.
check_link() {
    if ! grep -q "^LOAD .*/$2\$" "$1.map" 2>>"$log"; then
        fail "$1 was not linked against $2"
    fi
    if grep -qE '^LOAD .*/libsloplibc(-debug)?\.a$' "$1.map" 2>>"$log"; then
        fail "$1 was linked against an uninstrumented sloplibc"
    fi
}
check_link "$BIN" libsloplibc-ubsan.a
check_link "$SUITE" libsloplibc-ubsan.a
check_link "$SUITE_DEBUG" libsloplibc-ubsan-debug.a
check_link "$MALLOC" libsloplibc-ubsan-debug.a

if [ "$failures" -eq 0 ]; then
    result=PASS
else
    result=FAIL
fi

{
    echo "test: UBSan trap build"
    echo "when: $stamp"
    echo "binaries: every $BUILD/bin/*-ubsan, $SUITE_DEBUG, $BIN, slopnet-parser-test and resolv-test; libraries: $LIB, $LIB_DEBUG, $CRYPTO_LIB"
    echo "checks: probe 'none' passes; $MODES each end with SIGILL (132); no sanitizer runtime symbols (nm status checked); every UBSan binary and library contains ud2 traps; every UBSan binary links a UBSan sloplibc and no plain sloplibc/slopcrypto"
    echo "result: $result"
    echo "log: $log"
} >"$report"

if [ "$failures" -ne 0 ]; then
    echo "ubsan-trap: FAIL ($failures problem(s)); report: $report" >&2
    exit 1
fi
echo "ubsan-trap: PASS (9 probes trap, one inside sloplibc; libraries instrumented and linked; no sanitizer runtime); report: $report"
exit 0
