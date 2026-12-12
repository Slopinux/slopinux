#!/bin/sh
# Stage 8 #3/#4 (criterion 3): generated inputs for metadata, gzip and packages.
# A fixed seed keeps the run reproducible; SPAM_FUZZ_SEED and
# SPAM_FUZZ_COUNT override it. A crash, a panic (SIGABRT), a broken invariant or a
# timeout fails the run. Harmless on the host.
set -u

root=$(CDPATH= cd -- "$(dirname -- "$0")/../.." && pwd)
cd "$root" || exit 1

BUILD=${BUILD:-build}
case "$BUILD" in
    /*) ;;
    *) BUILD="$root/$BUILD" ;;
esac

BIN=$BUILD/bin/spam-fuzz
SEED=${SPAM_FUZZ_SEED:-0x5a3}
COUNT=${SPAM_FUZZ_COUNT:-12000}
REPORTS=$BUILD/reports
LOGS=$BUILD/logs
stamp=$(date -u +%Y%m%dT%H%M%SZ)-$$
report="$REPORTS/spam-fuzz-$stamp.txt"
log="$LOGS/spam-fuzz-$stamp.log"
mkdir -p "$REPORTS" "$LOGS" || exit 1

result=FAIL
status=none
if [ ! -x "$BIN" ]; then
    echo "spam-fuzz: FAIL: $BIN is missing; run 'make spam-fuzz-run'" >"$log"
else
    # Time limit: 103 s were measured on 2026-12-06 in the emulated test VM of
    # D-070 (eleven families x 12,000 inputs); PR #109 measured 442 s there with its
    # repository families and uses 300 s, which this matches.
    ( (ulimit -c 0; timeout 300 "$BIN" "$SEED" "$COUNT") </dev/null >"$log" 2>&1
      inner=$?
      exit "$inner" ) 2>>"$log"
    status=$?
    case "$status" in
        0) grep -q '^spam-fuzz: PASS (' "$log" && result=PASS ;;
        124) echo "spam-fuzz: timed out after 300 s" >>"$log" ;;
        134) echo "spam-fuzz: a parser panicked (SIGABRT)" >>"$log" ;;
    esac
fi

{
    echo "test: spam-fuzz (Stage 8 #3/#4, criterion 3)"
    echo "when: $stamp"
    echo "seed: $SEED"
    echo "inputs per parser: $COUNT (json, toml, version, constraint, gzip/DEFLATE, package, database, arguments, dependency metadata/resolver, NAME@SPEC, alias selection, multi-version resolver, profile names, link plans, link records, alias trees, URL, HTTP response, tar, pax, patch, links, recipe, option, file name)"
    echo "exit status: $status"
    echo "result: $result"
    echo "log: $log"
} >"$report"

if [ "$result" != PASS ]; then
    sed 's/^/    /' "$log" >&2
    echo "spam-fuzz: FAIL; report: $report" >&2
    exit 1
fi
echo "$(cat "$log"); report: $report"
exit 0
