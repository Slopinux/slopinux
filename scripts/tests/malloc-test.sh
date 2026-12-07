#!/bin/sh
# Allocator scaling and differential tests (D-121). The malloc-test programs link
# sloplibc's allocator built with the test-only instrumentation (-DSLOP_MALLOC_TEST=1):
# a count of the block headers, list nodes and size-class words the allocator examines,
# and a simulated brk(2) limit. Work is counted, not timed, so the bounds hold under
# emulation as well.
set -u

root=$(CDPATH= cd -- "$(dirname -- "$0")/../.." && pwd)
cd "$root" || exit 1

BUILD=${BUILD:-build}
case "$BUILD" in
    /*) ;;
    *) BUILD="$root/$BUILD" ;;
esac

BIN=$BUILD/bin/malloc-test
BIN_DEBUG=$BUILD/bin/malloc-test-debug
BIN_UBSAN=$BUILD/bin/malloc-test-ubsan
BIN_UBSAN_DEBUG=$BUILD/bin/malloc-test-ubsan-debug
BIN_RUST=$BUILD/bin/malloc-scale-rust
LIBS="$BUILD/lib/libsloplibc.a $BUILD/lib/libsloplibc-debug.a $BUILD/lib/libsloplibc-ubsan.a $BUILD/lib/libsloplibc-ubsan-debug.a"
TMP=$BUILD/test/malloc-test
REPORTS=$BUILD/reports
LOGS=$BUILD/logs
stamp=$(date -u +%Y%m%dT%H%M%SZ)-$$
report="$REPORTS/malloc-test-$stamp.txt"
log="$LOGS/malloc-test-$stamp.log"
failures=0

# Most headers the default allocator may examine per call, averaged over a workload,
# and the sizes each workload runs at: the visits may grow at most 1.5 times as fast
# as the calls between the two sizes (16 times the calls: a linear allocator stays
# near 16, a quadratic one near 256).
BUDGET=32
SMALL=4000
LARGE=64000
WORKLOADS="fifo lifo random vector steady frag large"
# steady keeps at most 1024 blocks (up to 64 KiB) live; its heap must stay within this
# many bytes at both sizes: 1.25 times what the first-fit allocator of D-013 needed on
# the same trace (3,342,336 bytes for 4,000 calls, 3,997,696 bytes for 64,000; peak live
# payload 2,741,434 and 3,287,762 bytes).
STEADY_HEAP_MAX=4997120
# Rust: package-metadata-like entries through the global allocator (D-065 heap shim).
# Most headers examined per entry, and the entry counts it runs at.
RUST_BUDGET=128
RUST_SIZES="1024 2048 16384 131072"

mkdir -p "$TMP" "$REPORTS" "$LOGS" || exit 1
: >"$log"

fail() {
    echo "malloc-test: FAIL: $*" >&2
    echo "FAIL: $*" >>"$log"
    failures=$((failures + 1))
}

# field NAME LINE: the value of NAME=VALUE in a result line.
field() {
    printf '%s\n' "$2" | tr ' ' '\n' | sed -n "s/^$1=//p"
}

# run_scale BIN TAG WORKLOAD N [BUDGET]: runs one workload, leaves its line in $line.
run_scale() {
    bin=$1
    tag=$2
    shift 2
    out=$TMP/$tag-scale-$1-$2
    "$bin" scale "$@" >"$out.out" 2>"$out.err"
    status=$?
    line=$(grep '^malloc-test: scale ' "$out.out")
    echo "$tag scale $*: exit $status: $line" >>"$log"
    if [ "$status" -ne 0 ]; then
        fail "$tag scale $* exited $status"
        sed 's/^/    /' "$out.out" "$out.err" >>"$log"
        line=
        return 1
    fi
    if [ -s "$out.err" ]; then
        fail "$tag scale $* wrote to stderr"
        sed 's/^/    /' "$out.err" >>"$log"
    fi
    return 0
}

# The production libraries must not contain the instrumentation; the test programs must.
check_symbols() {
    for lib in $LIBS; do
        if ! nm "$lib" >"$TMP/nm.txt" 2>>"$log"; then
            fail "nm cannot read $lib"
        elif [ ! -s "$TMP/nm.txt" ]; then
            fail "nm listed no symbols for $lib"
        elif grep -q 'slop_malloc_test' "$TMP/nm.txt"; then
            fail "$lib contains the allocator test instrumentation"
        fi
    done
    for b in "$BIN" "$BIN_DEBUG" "$BIN_UBSAN" "$BIN_UBSAN_DEBUG" "$BIN_RUST"; do
        if ! nm "$b" >"$TMP/nm.txt" 2>>"$log"; then
            fail "nm cannot read $b"
        elif ! grep -q ' slop_malloc_test_visits$' "$TMP/nm.txt"; then
            fail "$b does not contain the instrumentation (the symbol check proves nothing)"
        fi
    done
}

# Default allocator: bounded visits per call and linear growth for every workload.
check_scaling() {
    for w in $WORKLOADS; do
        run_scale "$BIN" default "$w" "$SMALL" "$BUDGET" || continue
        ops1=$(field ops "$line")
        visits1=$(field visits "$line")
        heap1=$(field heap "$line")
        run_scale "$BIN" default "$w" "$LARGE" "$BUDGET" || continue
        ops2=$(field ops "$line")
        visits2=$(field visits "$line")
        heap2=$(field heap "$line")
        echo "default $w: $SMALL -> $LARGE: calls $ops1 -> $ops2, visits $visits1 -> $visits2" >>"$log"
        # visits2 / visits1 <= 1.5 * ops2 / ops1
        if [ $((2 * visits2 * ops1)) -gt $((3 * ops2 * visits1)) ]; then
            fail "default $w: visits grew from $visits1 to $visits2 while calls grew from $ops1 to $ops2"
        fi
        if [ "$w" = steady ]; then
            for h in "$heap1" "$heap2"; do
                if [ "$h" -gt "$STEADY_HEAP_MAX" ]; then
                    fail "default steady: heap of $h bytes exceeds $STEADY_HEAP_MAX"
                fi
            done
        fi
    done
}

# Every workload once in the other builds: contents, consistency, no UBSan trap.
check_other_builds() {
    for w in $WORKLOADS; do
        run_scale "$BIN_UBSAN" ubsan "$w" "$SMALL" "$BUDGET"
        run_scale "$BIN_DEBUG" debug "$w" 2000
        run_scale "$BIN_UBSAN_DEBUG" ubsan-debug "$w" 2000
    done
}

# The repository-metadata pattern through Rust's global allocator: bounded visits per
# entry, growing at most 1.5 times as fast as the entries from one size to the next.
check_rust() {
    prev_n=
    prev_v=
    for n in $RUST_SIZES; do
        out=$TMP/rust-$n
        "$BIN_RUST" "$n" >"$out.out" 2>"$out.err"
        status=$?
        line=$(cat "$out.out")
        echo "rust $n: exit $status: $line" >>"$log"
        if [ "$status" -ne 0 ] || [ -s "$out.err" ]; then
            fail "rust $n exited $status or wrote to stderr"
            sed 's/^/    /' "$out.err" >>"$log"
            continue
        fi
        v=$(field visits "$line")
        if [ "$(field entries "$line")" != "$n" ] || [ -z "$v" ]; then
            fail "rust $n: unexpected output '$line'"
            continue
        fi
        if [ "$v" -gt $((RUST_BUDGET * n)) ]; then
            # Larger sizes would only take longer: a quadratic allocator needs about
            # 20 minutes for 131,072 entries under emulation.
            fail "rust $n: $v visits exceed $RUST_BUDGET per entry"
            break
        fi
        if [ -n "$prev_n" ] && [ $((2 * v * prev_n)) -gt $((3 * n * prev_v)) ]; then
            fail "rust: visits grew from $prev_v to $v while entries grew from $prev_n to $n"
        fi
        prev_n=$n
        prev_v=$v
    done
}

# Default build: misuse the D-013 contract keeps silent (invalid free, double free; a
# realloc of either fails with EINVAL), and heap overflows into a header or a free
# block's links end in the allocator's diagnostic with status 134 (D-121), in the plain
# and the UBSan build (where a trap, 132, would mean undefined behaviour in the check).
check_probes() {
    for b in "$BIN" "$BIN_UBSAN"; do
        for mode in invalid-free double-free realloc-freed; do
            out=$TMP/probe-$(basename "$b")-$mode
            "$b" probe "$mode" >"$out.out" 2>"$out.err"
            status=$?
            echo "$(basename "$b") probe $mode: exit $status" >>"$log"
            if [ "$status" -ne 0 ] || [ -s "$out.err" ] ||
                ! grep -qx "malloc-test: probe $mode returned" "$out.out"; then
                fail "$(basename "$b") probe $mode: exit $status, expected a silent return"
                sed 's/^/    /' "$out.out" "$out.err" >>"$log"
            fi
        done
        for mode in size-outside size-inside prev-size link-outside link-inside; do
            out=$TMP/probe-$(basename "$b")-$mode
            ( (ulimit -c 0; "$b" probe "$mode") >"$out.out" 2>"$out.err"
              inner=$?
              exit "$inner" ) 2>>"$log"
            status=$?
            echo "$(basename "$b") probe $mode: exit $status: $(cat "$out.err")" >>"$log"
            if [ "$status" -ne 134 ]; then
                fail "$(basename "$b") probe $mode exited $status, expected 134"
            fi
            if ! grep -q '^sloplibc: heap corruption detected: ' "$out.err"; then
                fail "$(basename "$b") probe $mode did not print the heap diagnostic"
            fi
        done
    done
}

# run_diff BIN TAG SEED STEPS MAXSIZE LIMIT SLOTS
run_diff() {
    bin=$1
    tag=$2
    shift 2
    out=$TMP/$tag-diff-$1-$4
    "$bin" diff "$@" >"$out.out" 2>"$out.err"
    status=$?
    echo "$tag diff $*: exit $status: $(cat "$out.out")" >>"$log"
    if [ "$status" -ne 0 ]; then
        fail "$tag diff $* exited $status"
        sed 's/^/    /' "$out.out" "$out.err" >>"$log"
    elif [ -s "$out.err" ]; then
        fail "$tag diff $* wrote to stderr"
        sed 's/^/    /' "$out.err" >>"$log"
    fi
    calls=$(sed -n 's/.* calls=\([0-9]*\).*/\1/p' "$out.out")
    diff_calls=$((diff_calls + ${calls:-0}))
}

# Differential traces: sizes up to 4 MiB with no limit and an 8 MiB heap limit in the
# default builds; smaller traces in the debug builds, which re-check every freed byte
# on each call.
check_diff() {
    diff_calls=0
    for seed in 1 2 3 4 5 6; do
        run_diff "$BIN" default "$seed" 100000 4194304 0 256
        run_diff "$BIN" default "$((seed + 100))" 100000 4194304 8388608 256
    done
    for seed in 7 8; do
        run_diff "$BIN_UBSAN" ubsan "$seed" 100000 4194304 0 256
        run_diff "$BIN_UBSAN" ubsan "$((seed + 100))" 100000 4194304 8388608 256
    done
    for seed in 9 10; do
        run_diff "$BIN_DEBUG" debug "$seed" 20000 65536 0 64
        run_diff "$BIN_DEBUG" debug "$((seed + 100))" 20000 65536 1048576 64
        run_diff "$BIN_UBSAN_DEBUG" ubsan-debug "$seed" 20000 65536 0 64
        run_diff "$BIN_UBSAN_DEBUG" ubsan-debug "$((seed + 100))" 20000 65536 1048576 64
    done
    echo "differential calls in all builds: $diff_calls" >>"$log"
}

for b in "$BIN" "$BIN_DEBUG" "$BIN_UBSAN" "$BIN_UBSAN_DEBUG" "$BIN_RUST"; do
    if [ ! -x "$b" ]; then
        fail "$b is missing or not executable"
    fi
done
if [ "$failures" -eq 0 ]; then
    check_symbols
    check_scaling
    check_rust
    check_probes
    check_other_builds
    check_diff
fi

if [ "$failures" -eq 0 ]; then
    result=PASS
else
    result=FAIL
fi

{
    echo "test: allocator scaling (headers examined per call) and differential traces"
    echo "when: $stamp"
    echo "binaries: $BIN, $BIN_DEBUG, $BIN_UBSAN, $BIN_UBSAN_DEBUG, $BIN_RUST"
    echo "checks: no test instrumentation in the four libraries; workloads $WORKLOADS at $SMALL and $LARGE in the default build within $BUDGET visits per call and with visits growing at most 1.5 times as fast as calls; steady-state heap within $STEADY_HEAP_MAX bytes; Rust metadata entries ($RUST_SIZES) within $RUST_BUDGET visits per entry, growing at most 1.5 times as fast as the entries; default build: invalid free and double free silent, realloc of either EINVAL, five header and free-list overwrites end in the diagnostic with status 134 (plain and UBSan); every workload in the UBSan and both debug builds; differential traces against a model of every live block (alignment, arena bounds, no overlap, contents, calloc zeroing, ENOMEM only when nothing fits and the heap cannot grow, heap consistency) in all four builds with and without a brk limit"
    echo "result: $result"
    echo "log: $log"
} >"$report"

if [ "$failures" -ne 0 ]; then
    echo "malloc-test: FAIL ($failures problem(s)); report: $report" >&2
    exit 1
fi
echo "malloc-test: PASS (scaling within $BUDGET visits per call, differential traces in all four builds); report: $report"
exit 0
