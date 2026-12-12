#!/bin/sh
# Stage 8 #3/#4: parsers, signed packages and extraction in a host scratch root.
# Harmless on the host: the program writes only in its scratch directory under build/.
set -u

root=$(CDPATH= cd -- "$(dirname -- "$0")/../.." && pwd)
cd "$root" || exit 1

BUILD=${BUILD:-build}
case "$BUILD" in
    /*) ;;
    *) BUILD="$root/$BUILD" ;;
esac

BIN=$BUILD/bin/spam-unit
# Hang guard, not a performance budget. Derived from measurement (TESTING.md, Stage 8
# #9): 3,301 checks took 98 s under QEMU TCG in the documented local test VM with other
# VMs sharing the CPU (the 3,229 checks before took 71 s there, already above the old
# 60 s); 300 s is about three times that. On main the suite without the repository
# cases took 52 s for 3,355 checks in the D-070 test VM (2026-12-06) under a 180 s
# limit; 300 s covers both sets of cases together. A native host needs a few
# seconds. SPAM_UNIT_HOST_TIMEOUT overrides it.
LIMIT=${SPAM_UNIT_HOST_TIMEOUT:-300}
REPORTS=$BUILD/reports
LOGS=$BUILD/logs
stamp=$(date -u +%Y%m%dT%H%M%SZ)-$$
report="$REPORTS/spam-unit-$stamp.txt"
log="$LOGS/spam-unit-$stamp.log"
mkdir -p "$REPORTS" "$LOGS" || exit 1

scratch="$BUILD/test/spam-unit"
rm -rf "$scratch"
mkdir -p "$scratch" || exit 1
cd "$scratch" || exit 1

result=FAIL
if [ ! -x "$BIN" ]; then
    echo "spam-unit: FAIL: $BIN is missing; run 'make spam-unit-run'" >"$log"
else
    ( (ulimit -c 0; timeout "$LIMIT" "$BIN") </dev/null >"$log" 2>&1
      inner=$?
      exit "$inner" ) 2>>"$log"
    status=$?
    echo "exit status: $status" >>"$log"
    if [ "$status" -eq 0 ] && grep -q '^spam-unit: PASS (' "$log" && ! grep -q 'FAIL' "$log"; then
        result=PASS
    fi
fi

summary=$(grep '^spam-unit: \(PASS\|FAIL\) (' "$log" | tail -n 1)
{
    echo "test: spam-unit (Stage 8 #3/#4: parsers, gzip, packages, extraction, database and checked I/O)"
    echo "when: $stamp"
    echo "result: $result"
    echo "summary: ${summary:-none}"
    echo "log: $log"
} >"$report"

if [ "$result" != PASS ]; then
    grep -v ': PASS' "$log" | sed 's/^/    /' >&2
    echo "spam-unit: FAIL; report: $report" >&2
    exit 1
fi
echo "$summary; report: $report"
exit 0
