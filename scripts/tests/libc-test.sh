#!/bin/sh
# Stage 2 #1: run the sloplibc startup/syscall test on the host and check its result.
set -u

root=$(CDPATH= cd -- "$(dirname -- "$0")/../.." && pwd)
cd "$root" || exit 1

BUILD=${BUILD:-build}
case "$BUILD" in
    /*) ;;
    *) BUILD="$root/$BUILD" ;;
esac

BIN=$BUILD/bin/libc-test
TMP=$BUILD/test/libc
REPORTS=$BUILD/reports
LOGS=$BUILD/logs
stamp=$(date -u +%Y%m%dT%H%M%SZ)-$$
report="$REPORTS/libc-$stamp.txt"
log="$LOGS/libc-test-$stamp.log"
failures=0

mkdir -p "$TMP" "$REPORTS" "$LOGS" || exit 1
: >"$log"

fail() {
    echo "libc-test: FAIL: $*" >&2
    echo "FAIL: $*" >>"$log"
    failures=$((failures + 1))
}

if [ ! -x "$BIN" ]; then
    fail "$BIN is missing or not executable"
else
    # A controlled environment (exactly two entries) and several argument counts make
    # the argc/envp/auxv positions unambiguous.
    run_one() {
        label=$1
        shift
        env -i SLOP_TEST_ENV=ok SLOP_SECOND=yes "$BIN" "$@" \
            >"$TMP/$label.out" 2>"$TMP/$label.err"
        status=$?
        echo "run $label: exit $status" >>"$log"

        if [ "$status" -ne 0 ]; then
            fail "$label exited $status, expected 0"
            sed 's/^/    /' "$TMP/$label.err" >>"$log"
        fi
        if ! grep -qx 'libc-test: PASS' "$TMP/$label.out"; then
            fail "$label stdout does not contain the PASS line"
            sed 's/^/    /' "$TMP/$label.out" >>"$log"
        fi
        if [ -s "$TMP/$label.err" ]; then
            fail "$label wrote to stderr"
            sed 's/^/    /' "$TMP/$label.err" >>"$log"
        fi
    }

    run_one noargs
    run_one one-arg slop-argv-sentinel
    run_one three-args slop-argv-sentinel extra1 extra2

    # Low address-space limit: malloc(64 MiB) must fail through brk(2) with ENOMEM.
    if (ulimit -v 32768) 2>/dev/null; then
        (ulimit -v 32768
         env -i SLOP_TEST_ENV=ok SLOP_SECOND=yes SLOP_TEST_MALLOC_LIMIT=1 \
             "$BIN" slop-argv-sentinel) >"$TMP/limited.out" 2>"$TMP/limited.err"
        status=$?
        echo "run limited: exit $status" >>"$log"

        if [ "$status" -ne 0 ]; then
            fail "limited run exited $status, expected 0"
            sed 's/^/    /' "$TMP/limited.err" >>"$log"
        fi
        if ! grep -qx 'libc-test: PASS' "$TMP/limited.out"; then
            fail "limited run stdout does not contain the PASS line"
            sed 's/^/    /' "$TMP/limited.out" >>"$log"
        fi
        if [ -s "$TMP/limited.err" ]; then
            fail "limited run wrote to stderr"
            sed 's/^/    /' "$TMP/limited.err" >>"$log"
        fi
    else
        echo "libc-test: SKIP: limited-malloc (ulimit -v unavailable)" >&2
        echo "SKIP: limited-malloc (ulimit -v unavailable)" >>"$log"
    fi
fi

if [ "$failures" -eq 0 ]; then
    result=PASS
else
    result=FAIL
fi

{
    echo "test: sloplibc startup and syscall layer"
    echo "when: $stamp"
    echo "binary: $BIN"
    echo "checks: argc/argv count for 1, 2 and 4 arguments, envp/environ, auxv, pid_t, syscall error range, write EBADF, memory functions, malloc/calloc/realloc/free, limited brk"
    echo "result: $result"
    echo "log: $log"
} >"$report"

if [ "$failures" -ne 0 ]; then
    echo "libc-test: FAIL ($failures problem(s)); report: $report" >&2
    exit 1
fi
echo "libc-test: PASS (startup, environ, auxv, syscalls, memory and heap); report: $report"
exit 0
