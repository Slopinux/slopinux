#!/bin/sh
# Stage 8 #13 part 3 (D-115, Stage 8 criterion 3): generated inputs for X.509, chains,
# trust-anchor files and host names. A fixed seed keeps the run reproducible;
# SLOPTLS_FUZZ_SEED and SLOPTLS_FUZZ_COUNT override it. A crash, a panic (SIGABRT), a
# broken property or a timeout fails the run. Harmless on the host (computation only).
set -u

root=$(CDPATH= cd -- "$(dirname -- "$0")/../.." && pwd)
cd "$root" || exit 1

BUILD=${BUILD:-build}
case "$BUILD" in
    /*) ;;
    *) BUILD="$root/$BUILD" ;;
esac

BIN=$BUILD/bin/sloptls-fuzz
SEED=${SLOPTLS_FUZZ_SEED:-0x5115}
COUNT=${SLOPTLS_FUZZ_COUNT:-12000}
REPORTS=$BUILD/reports
LOGS=$BUILD/logs
stamp=$(date -u +%Y%m%dT%H%M%SZ)-$$
report="$REPORTS/sloptls-fuzz-$stamp.txt"
log="$LOGS/sloptls-fuzz-$stamp.log"
mkdir -p "$REPORTS" "$LOGS" || exit 1

result=FAIL
status=none
if [ ! -x "$BIN" ]; then
    echo "sloptls-fuzz: FAIL: $BIN is missing; run 'make sloptls-fuzz-run'" >"$log"
else
    ( (ulimit -c 0; timeout 600 "$BIN" "$SEED" "$COUNT") </dev/null >"$log" 2>&1
      inner=$?
      exit "$inner" ) 2>>"$log"
    status=$?
    case "$status" in
        0) grep -q '^sloptls-fuzz: PASS (' "$log" && result=PASS ;;
        124) echo "sloptls-fuzz: timed out after 600 s" >>"$log" ;;
        134) echo "sloptls-fuzz: a parser panicked (SIGABRT)" >>"$log" ;;
    esac
fi

{
    echo "test: sloptls-fuzz (Stage 8 #13 part 3, criterion 3)"
    echo "when: $stamp"
    echo "seed: $SEED"
    echo "inputs per family: $COUNT (x509 mutations, chains, trust-anchor files, host names)"
    echo "exit status: $status"
    echo "result: $result"
    echo "log: $log"
} >"$report"

if [ "$result" != PASS ]; then
    sed 's/^/    /' "$log" >&2
    echo "sloptls-fuzz: FAIL; report: $report" >&2
    exit 1
fi
echo "$(cat "$log"); report: $report"
exit 0
