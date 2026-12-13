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
# Hang guard, not a performance budget. Derived from measurement (TESTING.md, Stage 8
# #9): the default seed and count took 992 s under QEMU TCG in the documented local
# test VM with other VMs sharing the CPU (95-106 s run directly under Rosetta, far
# less on CI's native runners); 2,400 s is that slowest measurement times about 2.4.
# On main the families without the repository ones took 103 s in the D-070 test VM
# (2026-12-06) under a 300 s limit; this run has both sets of families.
# SPAM_FUZZ_TIMEOUT overrides it.
LIMIT=${SPAM_FUZZ_TIMEOUT:-2400}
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
    # The publisher sequences (D-116) write repositories: in a scratch
    # directory under BUILD only.
    scratch="$BUILD/test/spam-fuzz"
    rm -rf "$scratch" && mkdir -p "$scratch" || exit 1
    ( (ulimit -c 0; cd "$scratch" && timeout "$LIMIT" "$BIN" "$SEED" "$COUNT") </dev/null >"$log" 2>&1
      inner=$?
      exit "$inner" ) 2>>"$log"
    status=$?
    case "$status" in
        0) grep -q '^spam-fuzz: PASS (' "$log" && result=PASS ;;
        124) echo "spam-fuzz: timed out after $LIMIT s" >>"$log" ;;
        134) echo "spam-fuzz: a parser panicked (SIGABRT)" >>"$log" ;;
    esac
fi

{
    echo "test: spam-fuzz (Stage 8 #3/#4, criterion 3)"
    echo "when: $stamp"
    echo "seed: $SEED"
    echo "inputs per parser: $COUNT (json, toml, version, constraint, gzip/DEFLATE, package, database, arguments, dependency metadata/resolver, NAME@SPEC, alias selection, multi-version resolver, profile names, link plans, link records, alias trees, URL, HTTP response, history records, tar, pax, patch, links, recipe, option, file name, repository root/timestamp/snapshot/targets metadata, repository trusted state, multi-update repository workflow oracle, repository selection oracle, repository lists, repository result codes, repository command lines, publisher dates, private and public key files, pending plans, publisher command lines, lockfiles, export files; COUNT/4 publisher operations in sequences with injected failures checked by a client; COUNT/24 HTTP repository transport scenarios against a scripted hostile loopback server checked by the local-transport oracle; plus single-bit mutation of every repository metadata byte, also with re-signed listings)"
    echo "time limit: $LIMIT s"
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
