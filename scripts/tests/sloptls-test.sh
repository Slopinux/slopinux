#!/bin/sh
# Stage 8 #13 part 3 (D-115): the sloptls unit and chain suite, linked once with the
# normal slopcrypto and once with its UBSan-trap build. The programs only compute (no
# files, no network), so running them on the host is harmless (AGENTS.md §7).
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
report="$REPORTS/sloptls-test-$stamp.txt"
mkdir -p "$REPORTS" "$LOGS" || exit 1

overall=PASS
summaries=""
for variant in sloptls-test sloptls-test-ubsan; do
    bin="$BUILD/bin/$variant"
    log="$LOGS/$variant-$stamp.log"
    result=FAIL
    if [ ! -x "$bin" ]; then
        echo "$variant: FAIL: $bin is missing; run 'make sloptls-test-run'" >"$log"
    else
        ( (ulimit -c 0; timeout 300 "$bin") </dev/null >"$log" 2>&1
          inner=$?
          exit "$inner" ) 2>>"$log"
        status=$?
        echo "exit status: $status" >>"$log"
        case "$status" in
            134) echo "$variant: panicked (SIGABRT)" >>"$log" ;;
            132) echo "$variant: UBSan trap in slopcrypto (SIGILL)" >>"$log" ;;
            124) echo "$variant: timed out after 300 s" >>"$log" ;;
        esac
        if [ "$status" -eq 0 ] && grep -q '^sloptls-test: PASS (' "$log" && ! grep -q 'FAIL' "$log"; then
            result=PASS
        fi
    fi
    summary=$(grep '^sloptls-test: \(PASS\|FAIL\) (' "$log" | tail -n 1)
    summaries="$summaries$variant: ${summary:-none} (log: $log)
"
    if [ "$result" != PASS ]; then
        overall=FAIL
        grep -v ': PASS' "$log" | sed 's/^/    /' >&2
    fi
done

{
    echo "test: sloptls-test (Stage 8 #13 part 3: DER, X.509, chains, host names, trust anchors)"
    echo "when: $stamp"
    echo "result: $overall"
    printf '%s' "$summaries"
} >"$report"

if [ "$overall" != PASS ]; then
    echo "sloptls-test: FAIL; report: $report" >&2
    exit 1
fi
printf '%s' "$summaries" | sed 's/ (log: .*//'
echo "report: $report"
exit 0
