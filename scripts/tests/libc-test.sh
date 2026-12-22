#!/bin/sh
# Stage 2 libc tests: run against the default and the debug allocator, each also built
# with UBSan traps (D-017).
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
BIN_UBSAN=$BUILD/bin/libc-test-ubsan
BIN_UBSAN_DEBUG=$BUILD/bin/libc-test-ubsan-debug
TMP=$BUILD/test/libc
REPORTS=$BUILD/reports
LOGS=$BUILD/logs
stamp=$(date -u +%Y%m%dT%H%M%SZ)-$$
report="$REPORTS/libc-$stamp.txt"
log="$LOGS/libc-test-$stamp.log"
failures=0

mkdir -p "$TMP" "$REPORTS" "$LOGS" || exit 1
# Only the shared fixtures are private. ubsan_libc.py compares the tagged
# output files in TMP after both invocations have exited.
fixtures=$(mktemp -d "$TMP/streams.XXXXXX") || exit 1
trap 'rm -rf "$fixtures"' EXIT
: >"$log"

# Fixed stdin for every run; test_std_streams() expects exactly these bytes.
STDIN_FILE=$fixtures/stdin.txt
expected=$fixtures/stdout.expected

# A hung test (for example a stream list turned into a cycle) must fail, not stall
# make check. Each build's per-run limit follows D-191 (D-081's rule on the slow
# D-070 host): 4x the slowest measured run, rounded up to 30 s with a 60 s minimum.
# Measured there: default 1-3 s, UBSan 1-2 s, debug 79-86 s, UBSan-debug 213-216 s; the
# slopcc build (D-145) 10-30 s, with the debug allocator 172-667 s, its UBSan builds
# (D-150) 8.2 to 23.5 s and 138 to 488.7 s.
# RUN_TIMEOUT=N (command line or environment) overrides every run.
RUN_TIMEOUT=${RUN_TIMEOUT:-}
case "$RUN_TIMEOUT" in
    '') ;;
    *[!0-9]*|0*)
        echo "libc-test: RUN_TIMEOUT must be a positive integer" >&2
        exit 2
        ;;
esac

limit_for_tag() {
    if [ -n "$RUN_TIMEOUT" ]; then
        echo "$RUN_TIMEOUT"
        return
    fi
    case "$1" in
        debug) echo 360 ;;
        ubsan-debug) echo 870 ;;
        slopcc) echo 120 ;;
        slopcc-debug) echo 2670 ;;
        slopcc-ubsan) echo 120 ;;
        slopcc-ubsan-debug) echo 1980 ;;
        *) echo 60 ;;
    esac
}
printf 'slop-stdin\nline 2\n' >"$STDIN_FILE" || exit 1

fail() {
    echo "libc-test: FAIL: $*" >&2
    echo "FAIL: $*" >>"$log"
    failures=$((failures + 1))
}

# A host run records each check it had to skip as one line in libc-test-skips in its
# working directory (see note_skip in libc-test-sandbox.c); every distinct reason is
# reported once as a SKIP line here, in the log and in the report.
skipped=""
record_skips() {
    [ -f "$1" ] || return 0
    while IFS= read -r reason; do
        case "$skipped" in
            *"|$reason|"*) ;;
            *)
                skipped="$skipped|$reason|"
                echo "libc-test: SKIP: $reason"
                echo "SKIP: $reason" >>"$log"
                ;;
        esac
    done <"$1"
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
     timeout "$run_timeout" env -i SLOP_TEST_ENV=ok SLOP_SECOND=yes "$bin" "$@") \
        <"$STDIN_FILE" \
        >"$TMP/$tag-$label.out" 2>"$TMP/$tag-$label.err"
    status=$?
    echo "$tag $label: exit $status" >>"$log"
    record_skips "$TMP/$tag-$label.d/libc-test-skips"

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
    check_stdout "$TMP/$tag-$label.out"
}

# Stream behaviour visible only from outside, so stdout is compared byte for byte
# (order included): line-buffered printf/putchar/puts before a raw write, a pending
# prompt flushed by reading stdin, and the flush after main returns (no final newline).
printf '%s\n' 'libc-test: stdout 42 ok puts' 'libc-test: line-buffered' \
    'libc-test: prompt-order AB' 'libc-test: PASS' >"$expected" || exit 1
printf '%s' 'libc-test: exit-flush' >>"$expected" || exit 1

check_stdout() {
    if ! cmp -s "$expected" "$1"; then
        fail "$tag $label: stdout differs from the expected stream output"
        echo "    expected:" >>"$log"
        sed 's/^/        /' "$expected" >>"$log"
        echo "    got:" >>"$log"
        sed 's/^/        /' "$1" >>"$log"
    fi
}

# A large fread from stdin reads directly into the caller's buffer; it must still flush
# the pending prompt first.
run_stdin_fread() {
    timeout "$run_timeout" "$bin" slop-stdin-fread <"$STDIN_FILE" \
        >"$TMP/$tag-fread.out" 2>"$TMP/$tag-fread.err"
    status=$?
    echo "$tag stdin-fread: exit $status" >>"$log"
    if [ "$status" -ne 0 ]; then
        fail "$tag stdin-fread exited $status, expected 0"
    fi
    if [ "$(cat "$TMP/$tag-fread.out")" != 'libc-test: fread-prompt AB' ]; then
        fail "$tag stdin-fread: a direct stdin read did not flush the prompt first"
        sed 's/^/    /' "$TMP/$tag-fread.out" >>"$log"
    fi
}

# Process termination (D-016): exit runs atexit handlers in reverse, then flushes;
# returning from main does the same; abort ends the process with SIGABRT (status 134)
# without flushing, even if SIGABRT is ignored or blocked (its fallback exit, used only
# when the signal cannot kill, is 127). Core dumps are disabled for these runs.
check_mode() {
    mode=$1
    want_status=$2
    want_out=$3
    shift 3
    # The outer subshell exits normally with the inner status, so the calling shell
    # prints no "Aborted" notice; any notice it prints itself goes to the log.
    ( (ulimit -c 0; timeout "$run_timeout" "$@" "$bin" "$mode") </dev/null \
        >"$TMP/$tag-$mode.out" 2>"$TMP/$tag-$mode.err"
      inner=$?
      exit "$inner" ) 2>>"$log"
    status=$?
    echo "$tag $mode: exit $status" >>"$log"
    if [ "$status" -ne "$want_status" ]; then
        fail "$tag $mode exited $status, expected $want_status"
    fi
    if [ "$(cat "$TMP/$tag-$mode.out")" != "$want_out" ]; then
        fail "$tag $mode: stdout is '$(cat "$TMP/$tag-$mode.out")', expected '$want_out'"
    fi
}

run_termination() {
    # C17 7.22.4.4: reverse order of registration, so [late], registered while
    # [registers] runs, is the newest and runs right after it.
    check_mode slop-exit 3 '[buffered][registers][late][second][first]'
    check_mode slop-exit-return 5 '[returned][first]'
    check_mode slop-parallel-exit 0 'TLS:32'
    check_mode slop-last-thread 0 'last:done'
    check_mode slop-abort 134 ''
    check_mode slop-abort-blocked 134 ''
    # An inherited SIG_IGN for SIGABRT must not stop abort.
    check_mode slop-abort 134 '' sh -c 'trap "" ABRT; exec "$@"' sh
}

# stderr is unbuffered: formatted text reaches fd 2 before a later raw write.
run_stderr_order() {
    timeout "$run_timeout" "$bin" slop-stderr-order </dev/null >"$TMP/$tag-stderr.out" 2>"$TMP/$tag-stderr.err"
    status=$?
    echo "$tag stderr-order: exit $status" >>"$log"
    if [ "$status" -ne 0 ]; then
        fail "$tag stderr-order exited $status, expected 0"
    fi
    if [ "$(cat "$TMP/$tag-stderr.err")" != 'libc-test: stderr order' ]; then
        fail "$tag stderr-order: stderr is buffered or wrong"
        sed 's/^/    /' "$TMP/$tag-stderr.err" >>"$log"
    fi
}

run_limited() {
    if (ulimit -v 32768) 2>/dev/null; then
        label=limited
        fresh_dir
        (ulimit -v 32768
         cd "$TMP/$tag-limited.d" || exit 1
         timeout "$run_timeout" env -i SLOP_TEST_ENV=ok SLOP_SECOND=yes \
             SLOP_TEST_MALLOC_LIMIT=1 \
             "$bin" slop-argv-sentinel) <"$STDIN_FILE" \
            >"$TMP/$tag-limited.out" 2>"$TMP/$tag-limited.err"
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
        check_stdout "$TMP/$tag-limited.out"
    else
        echo "libc-test: SKIP: $tag limited-malloc (ulimit -v unavailable)" >&2
        echo "SKIP: $tag limited-malloc (ulimit -v unavailable)" >>"$log"
    fi
}

run_suite() {
    # Resolve before run_one and run_limited enter their scratch directories.
    case "$1" in
        /*|"") bin=$1 ;;
        *) bin=$root/$1 ;;
    esac
    tag=$2
    run_timeout=$(limit_for_tag "$tag")
    echo "$tag per-run timeout: ${run_timeout}s" >>"$log"

    if [ ! -x "$bin" ]; then
        fail "$tag: $bin is missing or not executable"
        return
    fi

    run_one noargs
    run_one one-arg slop-argv-sentinel
    run_one three-args slop-argv-sentinel extra1 extra2
    run_limited
    run_stderr_order
    run_stdin_fread
    run_termination
}

# LIBC_TEST_SUITES, when set, names other builds as TAG=PATH words and only those run
# (make slopcc-libc-test: the slopcc build of Stage 8 #14i, D-145); it must name at
# least one suite, while unset keeps the default builds.
if [ "${LIBC_TEST_SUITES+x}" = x ]; then
    binaries=""
    builds=""
    entries=0
    for pair in ${LIBC_TEST_SUITES:-}; do
        entries=$((entries + 1))
        case "$pair" in
            ?*=?*) ;;
            *)
                fail "LIBC_TEST_SUITES: '$pair' is not TAG=PATH"
                continue
                ;;
        esac
        run_suite "${pair#*=}" "${pair%%=*}"
        binaries="$binaries${binaries:+, }${pair#*=}"
        builds="$builds${builds:+, }${pair%%=*}"
    done
    if [ "$entries" -eq 0 ]; then
        fail "LIBC_TEST_SUITES is set but names no TAG=PATH suites"
    fi
else
    run_suite "$BIN" normal
    run_suite "$BIN_DEBUG" debug
    run_suite "$BIN_UBSAN" ubsan
    run_suite "$BIN_UBSAN_DEBUG" ubsan-debug
    binaries="$BIN, $BIN_DEBUG, $BIN_UBSAN, $BIN_UBSAN_DEBUG"
    builds="default and debug allocator, each with and without UBSan traps"
fi

# The binary decides this itself (test_module in libc-test-fs.c); its output format is
# fixed, so the skip is named here. As root the host kernel would not refuse the call,
# so it is never made; QEMU (run-test-libc) covers finit_module as root.
if [ "$(id -u)" -eq 0 ]; then
    echo "libc-test: SKIP: finit_module without CAP_SYS_MODULE (running as root; the host kernel is never offered a module)"
    echo "SKIP: finit_module without CAP_SYS_MODULE (running as root)" >>"$log"
fi

if [ "$failures" -eq 0 ]; then
    result=PASS
else
    result=FAIL
fi

{
    echo "test: sloplibc startup, syscalls, memory, heap, strings, ctype, files, stdio, environment, termination, maths and time ($builds)"
    echo "when: $stamp"
    echo "binaries: $binaries"
    echo "checks: argc/argv counts 1/2/4, envp/environ, auxv, pid_t, syscall errors, write EBADF, memory functions, malloc/calloc/realloc/free, limited brk, string functions, ctype (EOF and 0..255 against a reference, out-of-range values), file wrappers, printf formatting, stdio streams, stdin/stdout/stderr buffering, flush at exit, fopen ENOMEM (limited run), environment, exit/atexit and abort modes, maths, time and time zones; every check in every build ($builds)"
    echo "result: $result"
    grep '^SKIP: ' "$log" | sed 's/^SKIP: /skipped: /'
    echo "log: $log"
} >"$report"

if [ "$failures" -ne 0 ]; then
    echo "libc-test: FAIL ($failures problem(s)); report: $report" >&2
    exit 1
fi
echo "libc-test: PASS ($builds); report: $report"
exit 0
