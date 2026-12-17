#!/bin/sh
# Stage 8 #1 (D-065): run the Rust test program on the host.
#
# - The plain run passes its checks (allocation, alignment, formatting, errno, 128-bit
#   arithmetic) and prints exactly one PASS line.
# - Arguments arrive unchanged as bytes, including a space and a non-UTF-8 byte.
# - A panic, an arithmetic overflow and a failed allocation each end the process with
#   SIGABRT (status 134) and exactly one report line naming the source position;
#   nothing goes to standard output.
# - A write error is reported: with standard output closed the program exits 1.
# - No host path is baked in: neither the repository's path nor the Rust sysroot's
#   (panic locations in the toolchain's library sources, remapped by RUSTFLAGS).
# Harmless on the host: the program only writes to its standard streams.
set -u

root=$(CDPATH= cd -- "$(dirname -- "$0")/../.." && pwd)
cd "$root" || exit 1

BUILD=${BUILD:-build}
case "$BUILD" in
    /*) ;;
    *) BUILD="$root/$BUILD" ;;
esac

BIN=$BUILD/bin/rust-test
RUST_SYSROOT=${RUST_SYSROOT-}
SRC=tests/rust/rust-test.rs
TMP=$BUILD/test/rust-test
REPORTS=$BUILD/reports
LOGS=$BUILD/logs
stamp=$(date -u +%Y%m%dT%H%M%SZ)-$$
report="$REPORTS/rust-test-$stamp.txt"
log="$LOGS/rust-test-$stamp.log"
failures=0
cases=0

rm -rf "$TMP"
mkdir -p "$TMP" "$REPORTS" "$LOGS" || exit 1
: >"$log"

fail() {
    echo "rust-test: FAIL: $*" >&2
    echo "FAIL: $*" >>"$log"
    failures=$((failures + 1))
}

pass() {
    echo "rust-test: PASS: $*"
    echo "PASS: $*" >>"$log"
}

# position <text>: "LINE:COLUMN" of the first occurrence of <text> in the source,
# both counted from 1 as rustc reports them.
position() {
    awk -v needle="$1" '{
        i = index($0, needle)
        if (i > 0) { print NR ":" i; exit }
    }' "$SRC"
}

# run_abort <name> <mode>: runs a mode that aborts, without a core dump. The outer
# subshell returns the inner status so the calling shell prints no "Aborted" notice.
run_abort() {
    ( (ulimit -c 0; "$BIN" "$2") </dev/null \
        >"$TMP/$1.stdout" 2>"$TMP/$1.stderr"
      inner=$?
      exit "$inner" ) 2>>"$log"
}

# expect_abort <name> <mode> <expected stderr line>
expect_abort() {
    name=$1
    mode=$2
    expected=$3
    cases=$((cases + 1))
    run_abort "$name" "$mode"
    status=$?
    echo "$name: exit $status" >>"$log"
    ok=1
    if [ "$status" -ne 134 ]; then
        fail "$name: exit $status, expected 134 (SIGABRT)"
        ok=0
    fi
    if [ -s "$TMP/$name.stdout" ]; then
        fail "$name: wrote to stdout"
        ok=0
    fi
    if [ "$(wc -l <"$TMP/$name.stderr")" -ne 1 ]; then
        fail "$name: expected one stderr line"
        sed 's/^/    /' "$TMP/$name.stderr" >>"$log"
        ok=0
    elif ! grep -qxF -- "$expected" "$TMP/$name.stderr"; then
        fail "$name: stderr is not '$expected'"
        sed 's/^/    /' "$TMP/$name.stderr" >>"$log"
        ok=0
    fi
    [ "$ok" -eq 1 ] && pass "$name"
}

if [ ! -x "$BIN" ]; then
    fail "$BIN is missing; run 'make rust-test' first"
else
    # Plain run.
    cases=$((cases + 1))
    "$BIN" >"$TMP/plain.stdout" 2>"$TMP/plain.stderr"
    status=$?
    echo "plain: exit $status" >>"$log"
    if [ "$status" -ne 0 ]; then
        fail "plain run exited $status, expected 0"
        sed 's/^/    /' "$TMP/plain.stdout" >&2
    elif ! printf 'rust-test: PASS (16 checks)\n' | cmp -s - "$TMP/plain.stdout"; then
        fail "plain run printed unexpected stdout"
        sed 's/^/    /' "$TMP/plain.stdout" >&2
    elif [ -s "$TMP/plain.stderr" ]; then
        fail "plain run wrote to stderr"
    else
        pass "plain run"
    fi

    # Arguments as bytes.
    cases=$((cases + 1))
    printf 'one\ntwo words\n\377\n\n' >"$TMP/args.expected"
    "$BIN" args one 'two words' "$(printf '\377')" '' >"$TMP/args.stdout" 2>"$TMP/args.stderr"
    status=$?
    if [ "$status" -eq 0 ] && cmp -s "$TMP/args.expected" "$TMP/args.stdout" &&
            [ ! -s "$TMP/args.stderr" ]; then
        pass "arguments"
    else
        fail "arguments: exit $status or wrong output"
    fi

    # Panics.
    at=$(position 'panic!("deliberate panic')
    expect_abort panic panic "sloplibc: panic at $SRC:$at: deliberate panic 42"
    at=$(position 'black_box(u8::MAX) + black_box(1u8)')
    expect_abort overflow overflow "sloplibc: panic at $SRC:$at: attempt to add with overflow"
    # The location is inside the toolchain's alloc library; only the message is fixed.
    cases=$((cases + 1))
    run_abort oom oom
    status=$?
    if [ "$status" -eq 134 ] && [ ! -s "$TMP/oom.stdout" ] &&
            [ "$(wc -l <"$TMP/oom.stderr")" -eq 1 ] &&
            grep -q '^sloplibc: panic at .*: memory allocation of 70368744177664 bytes failed$' \
                "$TMP/oom.stderr"; then
        pass "failed allocation"
    else
        fail "failed allocation: exit $status"
        sed 's/^/    /' "$TMP/oom.stderr" >&2
    fi

    # A write error is not ignored.
    cases=$((cases + 1))
    "$BIN" >&- 2>"$TMP/closed.stderr"
    status=$?
    if [ "$status" -eq 1 ]; then
        pass "closed stdout gives exit 1"
    else
        fail "closed stdout: exit $status, expected 1"
    fi

    # Host paths.
    cases=$((cases + 1))
    leaked=""
    for path in "$root" "$RUST_SYSROOT"; do
        [ -n "$path" ] || continue
        if grep -aqF -- "$path" "$BIN"; then
            leaked="$leaked $path"
        fi
    done
    if [ -z "$RUST_SYSROOT" ]; then
        fail "RUST_SYSROOT is not set; run 'make rust-test-run'"
    elif [ -n "$leaked" ]; then
        fail "host paths baked into $BIN:$leaked"
    else
        pass "no host paths in the binary"
    fi

    # Usage error.
    cases=$((cases + 1))
    "$BIN" bogus >"$TMP/usage.stdout" 2>"$TMP/usage.stderr"
    status=$?
    if [ "$status" -eq 2 ] && [ ! -s "$TMP/usage.stdout" ] &&
            grep -q '^usage: rust-test' "$TMP/usage.stderr"; then
        pass "usage error"
    else
        fail "usage error: exit $status"
    fi
fi

if [ "$failures" -eq 0 ]; then
    result=PASS
else
    result=FAIL
fi
{
    echo "test: rust-test (Stage 8 #1, D-065)"
    echo "when: $stamp"
    echo "cases: $cases"
    echo "result: $result"
    echo "log: $log"
} >"$report"

if [ "$failures" -ne 0 ]; then
    echo "rust-test: FAIL ($failures problem(s) in $cases case(s)); report: $report" >&2
    exit 1
fi
echo "rust-test: PASS ($cases cases); report: $report"
exit 0
