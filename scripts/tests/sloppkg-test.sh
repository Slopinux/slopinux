#!/bin/sh
# Stage 8: run the sloppkg host tests (tests/sloppkg/test_sloppkg.py) against the
# normal and the UBSan-trap build. Everything is written below $BUILD/test/sloppkg.
set -u

root=$(CDPATH= cd -- "$(dirname -- "$0")/../.." && pwd)
cd "$root" || exit 1

BUILD=${BUILD:-build}
case "$BUILD" in
    /*) ;;
    *) BUILD="$root/$BUILD" ;;
esac
PYTHON=${PYTHON-python3}
REPORTS=$BUILD/reports
LOGS=$BUILD/logs
stamp=$(date -u +%Y%m%dT%H%M%SZ)-$$
report="$REPORTS/sloppkg-$stamp.txt"
log="$LOGS/sloppkg-$stamp.log"
failures=0

mkdir -p "$REPORTS" "$LOGS" || exit 1
: >"$log"

for bin in "$BUILD/bin/sloppkg" "$BUILD/bin/sloppkg-ubsan"; do
    if [ ! -x "$bin" ]; then
        echo "sloppkg-test: FAIL: missing binary: $bin" >&2
        failures=$((failures + 1))
        continue
    fi
    echo "== $(basename "$bin")" >>"$log"
    mode=""
    case "$bin" in *-ubsan) mode=fault-injection ;; esac
    if (ulimit -c 0; timeout 1800 $PYTHON -I tests/sloppkg/test_sloppkg.py "$BUILD" "$bin" \
            $mode) \
        >>"$log" 2>&1; then
        tail -n 1 "$log"
    else
        echo "sloppkg-test: FAIL: $(basename "$bin"); log: $log" >&2
        grep 'FAIL' "$log" | head -n 20 >&2
        failures=$((failures + 1))
    fi
done

if [ "$failures" -eq 0 ]; then result=PASS; else result=FAIL; fi
{
    echo "test: sloppkg host tests (format, builders, reader refusals, keys, versions, install/upgrade/remove, interrupted transactions in the UBSan build)"
    echo "when: $stamp"
    echo "binaries: sloppkg, sloppkg-ubsan"
    echo "result: $result"
    echo "log: $log"
} >"$report"
if [ "$failures" -ne 0 ]; then
    echo "sloppkg-test: FAIL; report: $report" >&2
    exit 1
fi
echo "sloppkg-test: PASS; report: $report"
exit 0
