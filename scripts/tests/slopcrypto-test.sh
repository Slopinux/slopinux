#!/bin/sh
# Stage 6 #5a: run the slopcrypto vector suite in the normal and UBSan-trap builds.
set -u

root=$(CDPATH= cd -- "$(dirname -- "$0")/../.." && pwd)
cd "$root" || exit 1

BUILD=${BUILD:-build}
case "$BUILD" in
    /*) ;;
    *) BUILD="$root/$BUILD" ;;
esac

REPORTS=$BUILD/reports
LOGS=$BUILD/logs
stamp=$(date -u +%Y%m%dT%H%M%SZ)-$$
report="$REPORTS/slopcrypto-$stamp.txt"
log="$LOGS/slopcrypto-$stamp.log"
failures=0

mkdir -p "$REPORTS" "$LOGS" || exit 1
: >"$log"

fail() {
    echo "slopcrypto-test: FAIL: $*" >&2
    echo "FAIL: $*" >>"$log"
    failures=$((failures + 1))
}

for bin in "$BUILD/bin/slopcrypto-test" "$BUILD/bin/slopcrypto-test-ubsan"; do
    if [ ! -x "$bin" ]; then
        fail "missing binary: $bin"
        continue
    fi
    if timeout 120 "$bin" >"$log.run" 2>>"$log"; then
        if ! grep -qx 'slopcrypto-test: PASS' "$log.run"; then
            fail "$(basename "$bin") did not print the PASS line"
        fi
    else
        status=$?
        fail "$(basename "$bin") exited $status"
    fi
done

if [ "$failures" -eq 0 ]; then
    result=PASS
else
    result=FAIL
fi

{
    echo "test: slopcrypto vectors (SHA-256, HMAC-SHA256, PBKDF2-HMAC-SHA256)"
    echo "when: $stamp"
    echo "binaries: slopcrypto-test, slopcrypto-test-ubsan"
    echo "result: $result"
    echo "log: $log"
} >"$report"

if [ "$failures" -ne 0 ]; then
    echo "slopcrypto-test: FAIL ($failures problem(s)); report: $report" >&2
    exit 1
fi
echo "slopcrypto-test: PASS; report: $report"
exit 0
