#!/bin/sh
# Stage 6 #6: feed a generated configuration corpus to the shared key = value parser in
# the UBSan-trap, debug-allocator and default builds. A crash, trap or timeout fails.
set -u

root=$(CDPATH= cd -- "$(dirname -- "$0")/../.." && pwd)
cd "$root" || exit 1

BUILD=${BUILD:-build}
case "$BUILD" in
    /*) ;;
    *) BUILD="$root/$BUILD" ;;
esac

PYTHON=${PYTHON-python3}
CORPUS=$BUILD/test/config-fuzz
COUNT=${CONFIG_FUZZ_COUNT:-10000}
SEED=${CONFIG_FUZZ_SEED:-0x6C0F}
TIMEOUT=${CONFIG_FUZZ_TIMEOUT:-90}
REPORTS=$BUILD/reports
LOGS=$BUILD/logs
stamp=$(date -u +%Y%m%dT%H%M%SZ)-$$
report="$REPORTS/config-fuzz-$stamp.txt"
log="$LOGS/config-fuzz-$stamp.log"
failures=0

mkdir -p "$REPORTS" "$LOGS" || exit 1
: >"$log"

fail() {
    echo "config-fuzz: FAIL: $*" >&2
    echo "FAIL: $*" >>"$log"
    failures=$((failures + 1))
}

rm -rf "$CORPUS" || exit 1
if ! "$PYTHON" -I tests/sloplibc/gen/gen-config-fuzz.py "$CORPUS" "$COUNT" "$SEED" \
        >>"$log" 2>&1; then
    fail "corpus generation failed; log: $log"
fi

# CONFIG_FUZZ_BINS names the builds under $BUILD/bin to run (the slopcc build's UBSan
# suite runs only libc-test-ubsan: Stage 8 #14k, D-150 choice 20).
bins=${CONFIG_FUZZ_BINS:-libc-test-debug libc-test-ubsan libc-test}
for name in $bins; do
    bin=$BUILD/bin/$name
    if [ ! -x "$bin" ]; then
        fail "missing binary: $bin"
        continue
    fi
    start=$(date +%s)
    if timeout "$TIMEOUT" "$bin" slop-config-fuzz "$CORPUS" >/dev/null 2>>"$log"; then
        elapsed=$(( $(date +%s) - start ))
        echo "config-fuzz: PASS $(basename "$bin") ($COUNT cases, ${elapsed}s)" >>"$log"
    else
        status=$?
        fail "$(basename "$bin") exited $status (timeout ${TIMEOUT}s); log: $log"
    fi
done

if [ "$failures" -eq 0 ]; then
    result=PASS
else
    result=FAIL
fi

{
    echo "test: shared key = value configuration parser fuzz"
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
    echo "config-fuzz: FAIL ($failures problem(s)); report: $report" >&2
    exit 1
fi
echo "config-fuzz: PASS ($COUNT cases; $bins); report: $report"
exit 0
