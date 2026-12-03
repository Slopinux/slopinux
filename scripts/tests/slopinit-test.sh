#!/bin/sh
# Host unit tests for the slopinit unit parser and dependency ordering (Stage 3 #4).
set -u

root=$(CDPATH= cd -- "$(dirname -- "$0")/../.." && pwd)
cd "$root" || exit 1

BUILD=${BUILD:-build}
case "$BUILD" in
    /*) ;;
    *) BUILD="$root/$BUILD" ;;
esac

TMP=$BUILD/test/slopinit-unit
REPORTS=$BUILD/reports
LOGS=$BUILD/logs
stamp=$(date -u +%Y%m%dT%H%M%SZ)-$$
report="$REPORTS/slopinit-unit-$stamp.txt"
log="$LOGS/slopinit-unit-$stamp.log"

mkdir -p "$REPORTS" "$LOGS" || exit 1
rm -rf "$TMP"
mkdir -p "$TMP" || exit 1

if (cd "$TMP" && "$BUILD/bin/slopinit-test") >"$log" 2>&1; then
    result=PASS
else
    result=FAIL
    sed 's/^/    /' "$log" >&2
fi

{
    echo "test: slopinit unit parser and dependency order"
    echo "when: $stamp"
    echo "binary: $BUILD/bin/slopinit-test"
    echo "result: $result"
    echo "log: $log"
} >"$report"

if [ "$result" != PASS ]; then
    echo "slopinit-test: FAIL; report: $report" >&2
    exit 1
fi
echo "slopinit-test: PASS; report: $report"
exit 0
