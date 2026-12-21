#!/bin/sh
# Stage 6 #2c: feed a generated identity-database corpus to the libc parsers in the
# default, UBSan-trap and debug-allocator builds. A crash, trap, timeout or a run that
# does not parse every file fails.
set -u

root=$(CDPATH= cd -- "$(dirname -- "$0")/../.." && pwd)
cd "$root" || exit 1

BUILD=${BUILD:-build}
case "$BUILD" in
    /*) ;;
    *) BUILD="$root/$BUILD" ;;
esac

PYTHON=${PYTHON-python3}
CORPUS=$BUILD/test/userdb-fuzz
COUNT=${USERDB_FUZZ_COUNT:-10000}
SEED=${USERDB_FUZZ_SEED:-0x6A10}
# Hang guard per build, not a performance budget: 4x the slowest measured run, rounded up
# to 30 s (D-081's rule). The debug allocator took 70-77 s with the files in random
# directory orders and 126 s in the worst one (largest first; TESTING.md).
TIMEOUT=${USERDB_FUZZ_TIMEOUT:-510}
REPORTS=$BUILD/reports
LOGS=$BUILD/logs
stamp=$(date -u +%Y%m%dT%H%M%SZ)-$$
report="$REPORTS/userdb-fuzz-$stamp.txt"
log="$LOGS/userdb-fuzz-$stamp.log"
failures=0

mkdir -p "$REPORTS" "$LOGS" "$BUILD/test" || exit 1
: >"$log"

fail() {
    echo "userdb-fuzz: FAIL: $*" >&2
    echo "FAIL: $*" >>"$log"
    failures=$((failures + 1))
}

rm -rf "$CORPUS" || exit 1
# shellcheck disable=SC2086
if ! $PYTHON -I tests/sloplibc/gen/gen-userdb-fuzz.py "$CORPUS" "$COUNT" "$SEED" \
        >>"$log" 2>&1; then
    fail "corpus generation failed; log: $log"
fi

# USERDB_FUZZ_BINS names the builds under $BUILD/bin to run (the slopcc build's UBSan
# suite runs only libc-test-ubsan: Stage 8 #14k, D-150 choice 20).
bins=${USERDB_FUZZ_BINS:-libc-test-debug libc-test-ubsan libc-test}
for name in $bins; do
    bin=$BUILD/bin/$name
    tag=$(basename "$bin")
    run_log="$LOGS/userdb-fuzz-$tag-$stamp.log"
    if [ ! -x "$bin" ]; then
        fail "missing binary: $bin"
        continue
    fi
    start=$(date +%s)
    # Disable core dumps and use build/ as the working directory so a crash cannot leave
    # a core file in the repository root.
    if (ulimit -c 0; cd "$BUILD/test" &&
        timeout "$TIMEOUT" "$bin" slop-userdb-fuzz "$CORPUS" >/dev/null 2>"$run_log")
    then
        elapsed=$(( $(date +%s) - start ))
        if ! grep -q "userdb-fuzz: parsed $COUNT files" "$run_log"; then
            fail "$tag did not report $COUNT parsed files; log: $run_log"
        else
            echo "userdb-fuzz: PASS $tag ($COUNT cases, ${elapsed}s)" >>"$log"
        fi
    else
        status=$?
        fail "$tag exited $status (timeout ${TIMEOUT}s); log: $run_log"
    fi
    cat "$run_log" >>"$log" 2>/dev/null || true
done

if [ "$failures" -eq 0 ]; then
    result=PASS
else
    result=FAIL
fi

{
    echo "test: identity database parser fuzz"
    echo "when: $stamp"
    echo "count: $COUNT"
    echo "seed: $SEED"
    echo "corpus: $CORPUS"
    echo "binaries: $bins"
    echo "timeout per run: ${TIMEOUT}s"
    echo "result: $result"
    echo "log: $log"
} >"$report"

if [ "$failures" -ne 0 ]; then
    echo "userdb-fuzz: FAIL ($failures problem(s)); report: $report" >&2
    exit 1
fi
echo "userdb-fuzz: PASS ($COUNT cases; $bins); report: $report"
exit 0
