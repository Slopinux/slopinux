#!/bin/sh
# Every run-time fault ends the process (D-017, D-040). build/bin/panic-probe is built
# with the production flags (overflow checks on) and the production sloplibc. Each mode
# performs one fault and must:
#   - die of SIGABRT (status 134 from the shell),
#   - write exactly one line to stderr: "sloplibc: panic at FILE:LINE:COL: MESSAGE",
#     with the expected message, and for faults in the probe itself the location of
#     the line marked "// fault: MODE" in tests/sloplibc/panic-probe.rs,
#   - write nothing to stdout: the text the probe left in the stdout buffer is not
#     flushed (abort semantics).
# The control mode "none" must exit 0 and flush that same buffered text.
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
modes=0
BUFFERED="panic-probe: buffered output"

mkdir -p "$TMP" "$REPORTS" "$LOGS" || exit 1
: >"$log"

fail() {
    echo "panic-probe: FAIL: $*" >&2
    echo "FAIL: $*" >>"$log"
    failures=$((failures + 1))
}

# The outer subshell returns the inner status so the calling shell prints no "Aborted"
# notice; core dumps are disabled.
run_mode() {
    mode=$1
    ( (ulimit -c 0; timeout 10 "$BIN" "$mode") </dev/null \
        >"$TMP/$mode.out" 2>"$TMP/$mode.err"
      inner=$?
      exit "$inner" ) 2>>"$log"
    LAST_STATUS=$?
    {
        echo "$mode: exit $LAST_STATUS"
        sed 's/^/    stderr: /' "$TMP/$mode.err"
    } >>"$log"
}

# expect_panic MODE MESSAGE [where]
# where = "probe" (default): the location must be the "// fault: MODE" line of the
# probe; "any": any FILE:LINE:COL (the fault is reported from inside the toolchain's
# alloc library); anything else: the file the panic must be reported in (a fault
# inside sloplibc).
expect_panic() {
    mode=$1
    message=$2
    where=${3:-probe}
    modes=$((modes + 1))
    run_mode "$mode"
    if [ "$LAST_STATUS" -ne 134 ]; then
        fail "$mode exited $LAST_STATUS, expected 134 (SIGABRT)"
    fi
    if [ -s "$TMP/$mode.out" ]; then
        fail "$mode flushed buffered stdout before aborting: $(head -c 200 "$TMP/$mode.out")"
    fi
    lines=$(wc -l <"$TMP/$mode.err" | tr -d ' ')
    if [ "$lines" != 1 ] || [ "$(tail -c 1 "$TMP/$mode.err" | od -An -c | tr -d ' ')" != '\n' ]; then
        fail "$mode wrote $lines line(s) to stderr, expected exactly one complete line"
        return
    fi
    line=$(cat "$TMP/$mode.err")
    case "$line" in
        "sloplibc: panic at "*": $message") ;;
        *)
            fail "$mode: unexpected panic report: $line"
            return
            ;;
    esac
    location=${line#sloplibc: panic at }
    location=${location%": $message"}
    # FILE:LINE:COL; FILE may not contain a colon here.
    file=${location%%:*}
    rest=${location#*:}
    lineno=${rest%%:*}
    col=${rest#*:}
    case "$lineno$col" in
        ''|*[!0-9]*)
            fail "$mode: location '$location' is not FILE:LINE:COL"
            return
            ;;
    esac
    if [ "$where" = probe ]; then
        if [ "$file" != "$SRC" ]; then
            fail "$mode: panic reported in $file, expected $SRC"
        elif ! sed -n "${lineno}p" "$SRC" | grep -q "// fault: $mode\$"; then
            fail "$mode: line $lineno of $SRC is not the '// fault: $mode' line"
        fi
    elif [ -z "$file" ]; then
        fail "$mode: panic report names no file"
    elif [ "$where" != any ] && [ "$file" != "$where" ]; then
        fail "$mode: panic reported in $file, expected $where"
    fi
}

# A panic while the first panic's message is formatted: the handler reports only the
# location of the second one, "sloplibc: panic while panicking at FILE:LINE:COL", and
# still ends the process with SIGABRT.
expect_nested_panic() {
    mode=nested
    modes=$((modes + 1))
    run_mode "$mode"
    if [ "$LAST_STATUS" -ne 134 ]; then
        fail "$mode exited $LAST_STATUS, expected 134 (SIGABRT)"
    fi
    if [ -s "$TMP/$mode.out" ]; then
        fail "$mode flushed buffered stdout before aborting: $(head -c 200 "$TMP/$mode.out")"
    fi
    lines=$(wc -l <"$TMP/$mode.err" | tr -d ' ')
    if [ "$lines" != 1 ] || [ "$(tail -c 1 "$TMP/$mode.err" | od -An -c | tr -d ' ')" != '\n' ]; then
        fail "$mode wrote $lines line(s) to stderr, expected exactly one complete line"
        return
    fi
    line=$(cat "$TMP/$mode.err")
    case "$line" in
        "sloplibc: panic while panicking at $SRC:"*) ;;
        *)
            fail "$mode: unexpected panic report: $line"
            return
            ;;
    esac
    rest=${line#"sloplibc: panic while panicking at $SRC:"}
    lineno=${rest%%:*}
    col=${rest#*:}
    case "$lineno$col" in
        ''|*[!0-9]*)
            fail "$mode: '$line' does not end in LINE:COL"
            return
            ;;
    esac
    if ! sed -n "${lineno}p" "$SRC" | grep -q "// fault: $mode\$"; then
        fail "$mode: line $lineno of $SRC is not the '// fault: $mode' line"
    fi
}

if [ ! -x "$BIN" ]; then
    fail "$BIN is missing or not executable (run 'make panic-probe')"
else
    modes=$((modes + 1))
    run_mode none
    if [ "$LAST_STATUS" -ne 0 ]; then
        fail "none exited $LAST_STATUS, expected 0"
    fi
    if [ "$(cat "$TMP/none.out")" != "$BUFFERED" ]; then
        fail "none did not flush its buffered output at exit"
    fi
    if [ -s "$TMP/none.err" ]; then
        fail "none wrote to stderr"
    fi

    expect_panic add-signed "attempt to add with overflow"
    expect_panic sub-signed "attempt to subtract with overflow"
    expect_panic mul-signed "attempt to multiply with overflow"
    expect_panic add-unsigned "attempt to add with overflow"
    expect_panic sub-unsigned "attempt to subtract with overflow"
    expect_panic mul-unsigned "attempt to multiply with overflow"
    expect_panic neg "attempt to negate with overflow"
    expect_panic shl "attempt to shift left with overflow"
    expect_panic shr "attempt to shift right with overflow"
    expect_panic div-zero "attempt to divide by zero"
    expect_panic rem-zero "attempt to calculate the remainder with a divisor of zero"
    expect_panic div-overflow "attempt to divide with overflow"
    expect_panic index "index out of bounds: the len is 4 but the index is 4"
    expect_panic slice "range end index 9 out of range for slice of length 4"
    expect_panic unwrap-none 'called `Option::unwrap()` on a `None` value'
    expect_panic panic "panic-probe: explicit panic"
    expect_panic alloc "memory allocation of 9223372036854771712 bytes failed" any
    expect_panic refcell "RefCell already borrowed"
    expect_panic library "RefCell already borrowed" sloplibc/src/env.rs
    expect_nested_panic
fi

if [ "$failures" -eq 0 ]; then
    result=PASS
else
    result=FAIL
fi

{
    echo "test: panic probe (production overflow checks and abort on panic)"
    echo "when: $stamp"
    echo "binary: $BIN"
    echo "checks: 'none' exits 0 and flushes stdout; every other mode dies of SIGABRT (134) with exactly one 'sloplibc: panic at FILE:LINE:COL: MESSAGE' line on stderr, at the marked line of $SRC (alloc: inside the alloc library; library: inside sloplibc/src/env.rs), and without flushing stdout; 'nested' (a panic while a panic message is formatted) dies the same way with one 'sloplibc: panic while panicking at FILE:LINE:COL' line"
    echo "modes: $modes"
    echo "result: $result"
    echo "log: $log"
} >"$report"

if [ "$failures" -ne 0 ]; then
    echo "panic-probe: FAIL ($failures problem(s) in $modes mode(s)); report: $report" >&2
    exit 1
fi
echo "panic-probe: PASS ($modes modes: $((modes - 1)) fault classes abort with one report line, none flushes); report: $report"
exit 0
