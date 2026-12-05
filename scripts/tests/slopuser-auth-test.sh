#!/bin/sh
# Stage 6 #5b: host checks for the D-045 password hash format and lock convention.
set -u

root=$(CDPATH= cd -- "$(dirname -- "$0")/../.." && pwd)
cd "$root" || exit 1

BUILD=${BUILD:-build}
case "$BUILD" in
    /*) ;;
    *) BUILD="$root/$BUILD" ;;
esac

BIN=$BUILD/bin/slopuser-auth-test
REPORTS=$BUILD/reports
LOGS=$BUILD/logs
stamp=$(date -u +%Y%m%dT%H%M%SZ)-$$
report="$REPORTS/slopuser-auth-$stamp.txt"
log="$LOGS/slopuser-auth-$stamp.log"
failures=0

mkdir -p "$REPORTS" "$LOGS" || exit 1
: >"$log"

fail() {
    echo "slopuser-auth-test: FAIL: $*" >&2
    echo "FAIL: $*" >>"$log"
    failures=$((failures + 1))
}

if [ ! -x "$BIN" ]; then
    fail "missing $BIN"
else
    if ! "$BIN" >>"$log" 2>&1; then
        fail "hash unit suite failed; see $log"
    fi
    alice='$pbkdf2-sha256$600000$101112131415161718191a1b1c1d1e1f$101f52e78644f2f6047053c8bcfc635d0219c8b4fcd08cba0d435a49d0337dd2'
    if ! "$BIN" verify "$alice" secret >>"$log" 2>&1; then
        fail "the fixed alice vector did not verify"
    fi
    if "$BIN" verify "$alice" wrong >>"$log" 2>&1; then
        fail "the fixed alice vector accepted a wrong password"
    fi
fi

if [ "$failures" -eq 0 ]; then
    result=PASS
else
    result=FAIL
fi

{
    echo "test: password hash and lock convention (Stage 6 #5b)"
    echo "when: $stamp"
    echo "binary: $BIN"
    echo "checks: fixed PBKDF2 vector, malformed hashes, lock prefixes, hash round trip, line reader"
    echo "result: $result"
    echo "log: $log"
} >"$report"

if [ "$failures" -ne 0 ]; then
    echo "slopuser-auth-test: FAIL ($failures problem(s)); report: $report" >&2
    exit 1
fi
echo "slopuser-auth-test: PASS; report: $report"
exit 0
