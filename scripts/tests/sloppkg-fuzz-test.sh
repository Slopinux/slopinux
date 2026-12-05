#!/bin/sh
# Stage 8 #3 and #5: feed a generated corpus of manifests, whole packages and repository
# indexes to the readers in a UBSan-trap build (2 s per input, SLOPPKG_FUZZ_TIMEOUT overall).
set -u

root=$(CDPATH= cd -- "$(dirname -- "$0")/../.." && pwd)
cd "$root" || exit 1

BUILD=${BUILD:-build}
case "$BUILD" in
    /*) ;;
    *) BUILD="$root/$BUILD" ;;
esac
PYTHON=${PYTHON-python3}
CORPUS=$BUILD/test/sloppkg-fuzz
MANIFESTS=${SLOPPKG_FUZZ_MANIFESTS:-10000}
PACKAGES=${SLOPPKG_FUZZ_PACKAGES:-500}
INDEXES=${SLOPPKG_FUZZ_INDEXES:-2000}
RESPONSES=${SLOPPKG_FUZZ_HTTP:-10000}
SEED=${SLOPPKG_FUZZ_SEED:-0x5108}
TIMEOUT=${SLOPPKG_FUZZ_TIMEOUT:-90}
REPORTS=$BUILD/reports
LOGS=$BUILD/logs
stamp=$(date -u +%Y%m%dT%H%M%SZ)-$$
report="$REPORTS/sloppkg-fuzz-$stamp.txt"
log="$LOGS/sloppkg-fuzz-$stamp.log"
bin=$BUILD/bin/sloppkg-parse-fuzz-ubsan
result=PASS

mkdir -p "$REPORTS" "$LOGS" "$BUILD/test" || exit 1
: >"$log"

# The corpus is generated once per seed and size (signing is slow in Python).
stampfile="$CORPUS/.generated-$SEED-$MANIFESTS-$PACKAGES-$INDEXES-$RESPONSES"
if [ ! -f "$stampfile" ]; then
    rm -rf "$CORPUS"
    if ! $PYTHON -I tests/sloppkg/gen-fuzz.py "$CORPUS" "$MANIFESTS" "$PACKAGES" "$INDEXES" \
            "$RESPONSES" "$SEED" \
            >>"$log" 2>&1; then
        echo "sloppkg-fuzz: FAIL: corpus generation; log: $log" >&2
        result=FAIL
    else
        : >"$stampfile"
    fi
fi

if [ "$result" = PASS ]; then
    start=$(date +%s)
    if (ulimit -c 0; cd "$BUILD/test" &&
        timeout "$TIMEOUT" "$bin" "$CORPUS" "$MANIFESTS" "$PACKAGES" "$INDEXES" \
            "$RESPONSES") >>"$log" 2>&1; then
        elapsed=$(( $(date +%s) - start ))
        if ! grep -q "parsed $((MANIFESTS + PACKAGES + INDEXES + RESPONSES)) inputs" "$log"; then
            echo "sloppkg-fuzz: FAIL: not every input was parsed; log: $log" >&2
            result=FAIL
        fi
    else
        status=$?
        echo "sloppkg-fuzz: FAIL: exit $status (timeout ${TIMEOUT}s); log: $log" >&2
        result=FAIL
    fi
fi

{
    echo "test: .slpkg reader fuzz (manifests and whole packages, UBSan-trap build)"
    echo "when: $stamp"
    echo "seed: $SEED"
    echo "inputs: $MANIFESTS manifests, $PACKAGES packages, $INDEXES indexes, $RESPONSES HTTP responses"
    echo "limits: 2 s per input, ${TIMEOUT} s overall"
    grep 'sloppkg-parse-fuzz:' "$log" | sed 's/^/summary: /'
    echo "result: $result"
    echo "log: $log"
} >"$report"
if [ "$result" != PASS ]; then
    exit 1
fi
echo "sloppkg-fuzz: PASS ($(grep -o 'parsed.*' "$log")); report: $report"
exit 0
