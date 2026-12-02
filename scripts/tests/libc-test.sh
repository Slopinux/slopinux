#!/bin/sh
# Stage 2 libc tests: run against the default and the debug allocator.
set -u

root=$(CDPATH= cd -- "$(dirname -- "$0")/../.." && pwd)
cd "$root" || exit 1

BUILD=${BUILD:-build}
case "$BUILD" in
    /*) ;;
    *) BUILD="$root/$BUILD" ;;
esac

BIN=$BUILD/bin/libc-test
BIN_DEBUG=$BUILD/bin/libc-test-debug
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

# Each run gets a fresh, empty working directory under build/: the file tests create
# and remove files relative to it, so nothing is written outside build/.
fresh_dir() {
    rm -rf "$TMP/$tag-$label.d" && mkdir -p "$TMP/$tag-$label.d" || exit 1
}

run_one() {
    label=$1
    shift
    fresh_dir
    (cd "$TMP/$tag-$label.d" &&
     env -i SLOP_TEST_ENV=ok SLOP_SECOND=yes "$bin" "$@") \
        >"$TMP/$tag-$label.out" 2>"$TMP/$tag-$label.err"
    status=$?
    echo "$tag $label: exit $status" >>"$log"

    if [ "$status" -ne 0 ]; then
        fail "$tag $label exited $status, expected 0"
        sed 's/^/    /' "$TMP/$tag-$label.err" >>"$log"
    fi
    if ! grep -qx 'libc-test: PASS' "$TMP/$tag-$label.out"; then
        fail "$tag $label stdout does not contain the PASS line"
        sed 's/^/    /' "$TMP/$tag-$label.out" >>"$log"
    fi
    if [ -s "$TMP/$tag-$label.err" ]; then
        fail "$tag $label wrote to stderr"
        sed 's/^/    /' "$TMP/$tag-$label.err" >>"$log"
    fi
}

run_limited() {
    if (ulimit -v 32768) 2>/dev/null; then
        label=limited
        fresh_dir
        (ulimit -v 32768
         cd "$TMP/$tag-limited.d" || exit 1
         env -i SLOP_TEST_ENV=ok SLOP_SECOND=yes SLOP_TEST_MALLOC_LIMIT=1 \
             "$bin" slop-argv-sentinel) >"$TMP/$tag-limited.out" 2>"$TMP/$tag-limited.err"
        status=$?
        echo "$tag limited: exit $status" >>"$log"

        if [ "$status" -ne 0 ]; then
            fail "$tag limited exited $status, expected 0"
            sed 's/^/    /' "$TMP/$tag-limited.err" >>"$log"
        fi
        if ! grep -qx 'libc-test: PASS' "$TMP/$tag-limited.out"; then
            fail "$tag limited stdout does not contain the PASS line"
            sed 's/^/    /' "$TMP/$tag-limited.out" >>"$log"
        fi
        if [ -s "$TMP/$tag-limited.err" ]; then
            fail "$tag limited wrote to stderr"
            sed 's/^/    /' "$TMP/$tag-limited.err" >>"$log"
        fi
    else
        echo "libc-test: SKIP: $tag limited-malloc (ulimit -v unavailable)" >&2
        echo "SKIP: $tag limited-malloc (ulimit -v unavailable)" >>"$log"
    fi
}

run_suite() {
    bin=$1
    tag=$2

    if [ ! -x "$bin" ]; then
        fail "$tag: $bin is missing or not executable"
        return
    fi

    run_one noargs
    run_one one-arg slop-argv-sentinel
    run_one three-args slop-argv-sentinel extra1 extra2
    run_limited
}

run_suite "$BIN" normal
run_suite "$BIN_DEBUG" debug

if [ "$failures" -eq 0 ]; then
    result=PASS
else
    result=FAIL
fi

{
    echo "test: sloplibc startup, syscalls, memory, heap, strings and ctype (default and debug allocator)"
    echo "when: $stamp"
    echo "binaries: $BIN, $BIN_DEBUG"
    echo "checks: argc/argv counts 1/2/4, envp/environ, auxv, pid_t, syscall errors, write EBADF, memory functions, malloc/calloc/realloc/free, limited brk, string functions, ctype (EOF and 0..255 against a reference, out-of-range values)"
    echo "result: $result"
    echo "log: $log"
} >"$report"

if [ "$failures" -ne 0 ]; then
    echo "libc-test: FAIL ($failures problem(s)); report: $report" >&2
    exit 1
fi
echo "libc-test: PASS (default and debug allocator); report: $report"
exit 0
