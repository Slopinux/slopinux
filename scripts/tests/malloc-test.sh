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

# The most headers, list entries and class words any single call of the default
# allocator may examine (D-121), checked after every call of every workload, the Rust
# test and the differential traces. The seven workloads also run at two sizes, where
# the total visits may grow at most 1.5 times as fast as the calls (16 times the calls:
# a linear allocator stays near 16, a quadratic one near 256).
BUDGET=64
SMALL=4000
LARGE=64000
WORKLOADS="fifo lifo random vector steady frag large"
# Adversarial workloads (the PR #128 review and D-121's placement rule) at three sizes.
ADVERSARIAL="scan straddle creep ladder"
ADV_SIZES="1000 4000 16000"
# Rust: package-metadata-like entries through the global allocator (D-065 heap shim).
# Most headers examined per entry, and the entry counts it runs at.
RUST_BUDGET=128
RUST_SIZES="1024 2048 16384 131072"

# The heap D-013's first-fit allocator needed on the same trace (measured 2026-12-07
# with D-013's allocator linked into this test). The heap may be at most 5/4 of it for
# steady, 3/2 for the other six workloads and 2 times for the adversarial ones.
old_heap() {
    case "$1" in
        fifo-4000|lifo-4000) echo 524288 ;;
        fifo-64000|lifo-64000) echo 7909376 ;;
        random-4000) echo 589824 ;;
        random-64000) echo 8425472 ;;
        vector-4000) echo 1507328 ;;
        vector-64000) echo 23330816 ;;
        steady-4000) echo 3342336 ;;
        steady-64000) echo 3997696 ;;
        frag-4000) echo 786432 ;;
        frag-64000) echo 12099584 ;;
        large-4000) echo 15118336 ;;
        large-64000) echo 34455552 ;;
        scan-1000) echo 3014656 ;;
        scan-4000) echo 11665408 ;;
        scan-16000) echo 45395968 ;;
        straddle-1000) echo 851968 ;;
        straddle-4000|straddle-16000) echo 1310720 ;;
        creep-1000) echo 7454720 ;;
        creep-4000) echo 12046336 ;;
        creep-16000) echo 12226560 ;;
        ladder-1000) echo 131072 ;;
        ladder-4000) echo 196608 ;;
        ladder-16000) echo 667648 ;;
        *) echo 0 ;;
    esac
}

# heap_factor WORKLOAD: numerator and denominator of the allowed factor.
heap_factor() {
    case "$1" in
        steady) echo "5 4" ;;
        scan|straddle|creep|ladder) echo "2 1" ;;
        *) echo "3 2" ;;
    esac
}

# check_heap TAG WORKLOAD N LINE: the heap against D-013's on the same trace and, for
# the bounded live sets, against D-121's bound: live peak + (live blocks + 1) times
# (the requests' class limit + 48) + 64 KiB.
check_heap() {
    heap=$(field heap "$4")
    old=$(old_heap "$2-$3")
    set -- "$1" "$2" "$3" "$4" $(heap_factor "$2")
    if [ "$old" -eq 0 ]; then
        fail "$1 $2 $3: no reference heap size for this trace"
    elif [ $((heap * $6)) -gt $((old * $5)) ]; then
        fail "$1 $2 $3: heap of $heap bytes exceeds $5/$6 of D-013's $old"
    fi
    case "$2" in
        straddle) bound=$(( $(field peak "$4") + 1025 * (1280 + 48) + 65536 )) ;;
        creep) bound=$(( $(field peak "$4") + 65 * (163840 + 48) + 65536 )) ;;
        *) bound= ;;
    esac
    if [ -n "$bound" ] && [ "$heap" -gt "$bound" ]; then
        fail "$1 $2 $3: heap of $heap bytes exceeds the bounded-live-set limit $bound"
    fi
    echo "$1 $2 $3: heap $heap, D-013 $old${bound:+, limit $bound}" >>"$log"
}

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

# Default allocator: at most $BUDGET visits in any call (the workload stops at the first
# call over it), linear growth and a bounded heap for every workload.
check_scaling() {
    for w in $WORKLOADS; do
        run_scale "$BIN" default "$w" "$SMALL" "$BUDGET" || continue
        ops1=$(field ops "$line")
        visits1=$(field visits "$line")
        heap1=$(field heap "$line")
        check_heap default "$w" "$SMALL" "$line"
        run_scale "$BIN" default "$w" "$LARGE" "$BUDGET" || continue
        check_heap default "$w" "$LARGE" "$line"
        ops2=$(field ops "$line")
        visits2=$(field visits "$line")
        heap2=$(field heap "$line")
        echo "default $w: $SMALL -> $LARGE: calls $ops1 -> $ops2, visits $visits1 -> $visits2" >>"$log"
        # visits2 / visits1 <= 1.5 * ops2 / ops1
        if [ $((2 * visits2 * ops1)) -gt $((3 * ops2 * visits1)) ]; then
            fail "default $w: visits grew from $visits1 to $visits2 while calls grew from $ops1 to $ops2"
        fi
        : "$heap1" "$heap2"
    done
    for w in $ADVERSARIAL; do
        for n in $ADV_SIZES; do
            run_scale "$BIN" default "$w" "$n" "$BUDGET" || continue
            check_heap default "$w" "$n" "$line"
        done
    done
}

# Every workload once in the other builds: contents, consistency, no UBSan trap.
check_other_builds() {
    for w in $WORKLOADS $ADVERSARIAL; do
        run_scale "$BIN_UBSAN" ubsan "$w" "$SMALL" "$BUDGET"
        # The debug builds never merge free blocks, so scan's "every larger free block
        # used up" does not apply there.
        [ "$w" = scan ] && continue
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
        if [ "$(field maxcall "$line")" -gt "$BUDGET" ]; then
            fail "rust $n: one call examined $(field maxcall "$line") headers, more than $BUDGET"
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

# run_probe BIN MODE [ARG...]: one probe with its own time limit and no core file;
# leaves the exit status in $status and the output in $out.out and $out.err.
run_probe() {
    pb=$1
    shift
    out=$TMP/probe-$(basename "$pb")-$(echo "$*" | tr ' ' '-')
    ( (ulimit -c 0; timeout 20 "$pb" probe "$@") >"$out.out" 2>"$out.err"
      inner=$?
      exit "$inner" ) 2>>"$log"
    status=$?
    echo "$(basename "$pb") probe $*: exit $status: $(cat "$out.out" "$out.err" | tr '\n' ' ')" >>"$log"
}

# expect_abort BIN MODE [TEXT]: status 134 and the diagnostic (ending in TEXT if given).
expect_abort() {
    eb=$1
    mode=$2
    want=${3:-}
    run_probe "$eb" "$mode"
    if [ "$status" -ne 134 ]; then
        fail "$(basename "$eb") probe $mode exited $status, expected 134"
    elif ! grep -q "^sloplibc: heap corruption detected: $want" "$out.err"; then
        fail "$(basename "$eb") probe $mode: not the diagnostic expected ('$want')"
    fi
}

# Default build (plain and UBSan, where a trap, 132, would mean undefined behaviour in a
# check). Silent: an invalid free, a double free, calloc shapes (D-013). Detected
# (status 134 and the diagnostic, D-121): realloc of a freed block (the owner's decision
# of 2026-12-07); overwrites of a size, a previous size, a list link; a forged size that
# keeps the magic and stays in its class, taken without a split (exact and near-exact
# fit: nosplit-exact, nosplit-near), merged by realloc, reaching the end of the arena,
# or on the last block before the heap grows; sizes just past the arena name the header.
# Characterised (logged; never a block outside the arena, never a crash): overflows of
# 1, 8, 16, 17 and 32 bytes of zeros or 'A's into a live or a free block, writes after
# free over the links, and a consistent forger (forge-*, uaf-forge with heap addresses).
check_probes() {
    for b in "$BIN" "$BIN_UBSAN"; do
        for mode in invalid-free double-free calloc; do
            run_probe "$b" "$mode"
            if [ "$status" -ne 0 ] || [ -s "$out.err" ] ||
                ! grep -qx "malloc-test: probe $mode returned" "$out.out"; then
                fail "$(basename "$b") probe $mode: exit $status, expected a silent return"
            fi
        done
        for mode in size-outside size-inside prev-size link-outside link-inside \
                realloc-freed end-size free-grow nosplit-exact nosplit-near realloc-merge \
                last-shrink last-grow; do
            expect_abort "$b" "$mode"
        done
        for mode in size-past-end16 size-past-end32 prev-past-start; do
            expect_abort "$b" "$mode" "block header overwritten"
        done
        for mode in size-skip prev-skip; do
            expect_abort "$b" "$mode" "boundary tags do not match"
        done
        for k in 1 8 16 17 32; do
            for fill in 0 65; do
                for victim in live free; do
                    run_probe "$b" ovf "$k" "$fill" "$victim"
                    case $status in
                        0|134) ;;
                        *) fail "$(basename "$b") probe ovf $k $fill $victim exited $status" ;;
                    esac
                done
            done
        done
        for args in "uaf-links 0" "uaf-links 65" forge-small; do
            # shellcheck disable=SC2086
            run_probe "$b" $args
            case $status in
                0|134) ;;
                *) fail "$(basename "$b") probe $args exited $status" ;;
            esac
        done
        # The residual of D-121: a consistent forger can get an overlapping block, but
        # only inside the arena.
        for mode in forge-large uaf-forge; do
            run_probe "$b" "$mode"
            case $status in
                0|3|134) ;;
                *) fail "$(basename "$b") probe $mode exited $status" ;;
            esac
        done
    done
}

# A free block that ends the heap and fits, behind eight smaller free blocks of its
# class (the PR #128 review), must be used without growing the heap, with an
# unrestricted break and with the break pinned at the heap end, in all four builds.
check_tail() {
    for pair in "$BIN default" "$BIN_UBSAN ubsan" "$BIN_DEBUG debug" \
            "$BIN_UBSAN_DEBUG ubsan-debug"; do
        # shellcheck disable=SC2086
        set -- $pair
        for mode in unlimited pinned; do
            out=$TMP/$2-tail-$mode
            "$1" tail "$mode" >"$out.out" 2>"$out.err"
            status=$?
            line=$(grep '^malloc-test: tail ' "$out.out")
            echo "$2 tail $mode: exit $status: $line" >>"$log"
            if [ "$status" -ne 0 ] || [ -s "$out.err" ] ||
                ! printf '%s\n' "$line" | grep -q ' grew=0 .* ok$'; then
                fail "$2 tail $mode: exit $status, expected the free last block reused"
                sed 's/^/    /' "$out.out" "$out.err" >>"$log"
                continue
            fi
            case $2 in
                default|ubsan)
                    if [ "$(field call "$line")" -gt "$BUDGET" ]; then
                        fail "$2 tail $mode: the call examined $(field call "$line") headers, more than $BUDGET"
                    fi
                    ;;
            esac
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
    maxcall=$(sed -n 's/.* maxcall=\([0-9]*\).*/\1/p' "$out.out")
    case $tag in
        default|ubsan)
            if [ "${maxcall:-0}" -gt "$BUDGET" ]; then
                fail "$tag diff $*: one call examined $maxcall headers, more than $BUDGET"
            fi
            ;;
    esac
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
    check_tail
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
    echo "checks: no test instrumentation in the four libraries; default build: at most $BUDGET headers examined by any single call (checked after every call) in workloads $WORKLOADS at $SMALL and $LARGE and $ADVERSARIAL at $ADV_SIZES, in the Rust test and in the default and UBSan differential traces; total visits growing at most 1.5 times as fast as calls; heap within 5/4 (steady), 3/2 (others) or 2 (adversarial) of D-013's on the same trace and, for the bounded live sets, within D-121's limit; Rust metadata entries ($RUST_SIZES) within $RUST_BUDGET visits per entry, growing at most 1.5 times as fast as the entries; default build: invalid free and double free silent, calloc shapes and overflow boundaries, realloc of a freed block and every header, boundary-tag and free-list corruption probe end in the diagnostic with status 134, overflow and forgery probes characterised (plain and UBSan); a fitting free last block behind eight smaller free blocks of its class reused without heap growth, with the break unrestricted and pinned, in all four builds; every workload in the UBSan and both debug builds; differential traces of malloc, calloc, posix_memalign with mixed alignments and sizes interleaved with realloc and free against a model of every live block (alignment, arena bounds, no overlap, contents, calloc zeroing, posix_memalign ENOMEM and unchanged errno/output, ENOMEM only when nothing fits and the heap cannot grow, heap consistency) in all four builds with and without a brk limit"
    echo "result: $result"
    echo "log: $log"
} >"$report"

if [ "$failures" -ne 0 ]; then
    echo "malloc-test: FAIL ($failures problem(s)); report: $report" >&2
    exit 1
fi
echo "malloc-test: PASS (at most $BUDGET visits in any call, heaps within bounds, probes, free last block reuse, differential traces in all four builds); report: $report"
exit 0
