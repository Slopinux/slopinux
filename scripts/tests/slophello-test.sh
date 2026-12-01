#!/bin/sh
# Stage 1 #2: run slophello on the host and check the exact banner and exit codes.
set -u

root=$(CDPATH= cd -- "$(dirname -- "$0")/../.." && pwd)
cd "$root" || exit 1

BUILD=${BUILD:-build}
case "$BUILD" in
    /*) ;;
    *) BUILD="$root/$BUILD" ;;
esac

BIN=$BUILD/bin/slophello
TMP=$BUILD/test/slophello
REPORTS=$BUILD/reports
LOGS=$BUILD/logs
stamp=$(date -u +%Y%m%dT%H%M%SZ)-$$
report="$REPORTS/slophello-$stamp.txt"
log="$LOGS/slophello-test-$stamp.log"
banner='Slopinux slophello: boot ok'
failures=0

mkdir -p "$TMP" "$REPORTS" "$LOGS" || exit 1
: >"$log"

fail() {
    echo "slophello-test: FAIL: $*" >&2
    echo "FAIL: $*" >>"$log"
    failures=$((failures + 1))
}

if [ ! -x "$BIN" ]; then
    fail "$BIN is missing or not executable; run make first"
else
    printf '%s\n' "$banner" >"$TMP/expected"

    "$BIN" >"$TMP/stdout" 2>"$TMP/stderr"
    status=$?
    echo "plain run: exit $status" >>"$log"

    if [ "$status" -ne 0 ]; then
        fail "plain run exited $status, expected 0"
    fi
    if ! cmp -s "$TMP/expected" "$TMP/stdout"; then
        fail "plain run printed unexpected stdout"
        sed 's/^/    /' "$TMP/stdout" >>"$log"
    fi
    if [ -s "$TMP/stderr" ]; then
        fail "plain run wrote to stderr"
        sed 's/^/    /' "$TMP/stderr" >>"$log"
    fi

    "$BIN" --fail >"$TMP/fail.stdout" 2>"$TMP/fail.stderr"
    status=$?
    echo "--fail run: exit $status" >>"$log"

    if [ "$status" -ne 1 ]; then
        fail "--fail exited $status, expected 1"
    fi
    if ! cmp -s "$TMP/expected" "$TMP/fail.stdout"; then
        fail "--fail printed unexpected stdout"
    fi
    if [ -s "$TMP/fail.stderr" ]; then
        fail "--fail wrote to stderr"
    fi
fi

if [ "$failures" -eq 0 ]; then
    result=PASS
else
    result=FAIL
fi

{
    echo "test: slophello host behaviour"
    echo "when: $stamp"
    echo "binary: $BIN"
    echo "expected banner: $banner"
    echo "checks: plain exit 0, exact stdout, --fail exit 1, stderr empty"
    echo "result: $result"
    echo "log: $log"
} >"$report"

if [ "$failures" -ne 0 ]; then
    echo "slophello-test: FAIL ($failures problem(s)); report: $report" >&2
    exit 1
fi
echo "slophello-test: PASS (banner and exit codes); report: $report"
exit 0
