#!/bin/sh
# Stage 6 #7/#8: feed a generated journal-record corpus to journal_decode in the
# default, UBSan-trap and debug-allocator builds. A crash, trap, timeout or a run that
# does not parse every file fails.
set -u

root=$(CDPATH= cd -- "$(dirname -- "$0")/../.." && pwd)
cd "$root" || exit 1

BUILD=${BUILD:-build}
case "$BUILD" in
    /*) ;;
    *) BUILD="$root/$BUILD" ;;
esac

PYTHON=${PYTHON-python3}
CORPUS=$BUILD/test/journal-fuzz
COUNT=${JOURNAL_FUZZ_COUNT:-10000}
SEED=${JOURNAL_FUZZ_SEED:-0x6A11}
TIMEOUT=${JOURNAL_FUZZ_TIMEOUT:-90}
REPORTS=$BUILD/reports
LOGS=$BUILD/logs
stamp=$(date -u +%Y%m%dT%H%M%SZ)-$$
report="$REPORTS/journal-fuzz-$stamp.txt"
log="$LOGS/journal-fuzz-$stamp.log"
failures=0
expected_records=

mkdir -p "$REPORTS" "$LOGS" "$BUILD/test" || exit 1
: >"$log"

fail() {
    echo "journal-fuzz: FAIL: $*" >&2
    echo "FAIL: $*" >>"$log"
    failures=$((failures + 1))
}

rm -rf "$CORPUS" || exit 1
# shellcheck disable=SC2086
if ! $PYTHON -I tests/sloplogd/gen/gen-journal-fuzz.py "$CORPUS" "$COUNT" "$SEED" \
        >>"$log" 2>&1; then
    fail "corpus generation failed; log: $log"
fi

# JOURNAL_FUZZ_BINS names the builds under $BUILD/bin to run (the slopcc build runs each
# separately: Stage 8 #14j, D-149; its UBSan build since 14k, D-150).
bins=${JOURNAL_FUZZ_BINS:-journal-fuzz-debug journal-fuzz-ubsan journal-fuzz}
case "$bins" in
    *[![:space:]]*) ;;
    *) fail "JOURNAL_FUZZ_BINS must name at least one binary" ;;
esac
for name in $bins; do
    bin=$BUILD/bin/$name
    tag=$(basename "$bin")
    run_log="$LOGS/journal-fuzz-$tag-$stamp.log"
    if [ ! -x "$bin" ]; then
        fail "missing binary: $bin"
        continue
    fi
    start=$(date +%s)
    # Disable core dumps and use build/ as the working directory so a crash cannot leave
    # a core file in the repository root.
    if (ulimit -c 0; cd "$BUILD/test" &&
        timeout "$TIMEOUT" "$bin" "$CORPUS" >/dev/null 2>"$run_log")
    then
        elapsed=$(( $(date +%s) - start ))
        parsed=$(sed -n 's/.*journal-fuzz: parsed \([0-9][0-9]*\) files, \([0-9][0-9]*\) records.*/\1 \2/p' "$run_log" | tail -n 1)
        files_seen=${parsed%% *}
        records_seen=${parsed##* }
        if [ -z "$parsed" ] || [ "$files_seen" != "$COUNT" ]; then
            fail "$tag did not report $COUNT parsed files; log: $run_log"
        elif [ "$records_seen" -le 0 ]; then
            fail "$tag decoded no valid records; log: $run_log"
        elif [ -n "$expected_records" ] && [ "$records_seen" != "$expected_records" ]; then
            fail "$tag decoded $records_seen records, expected $expected_records; log: $run_log"
        else
            expected_records=$records_seen
            echo "journal-fuzz: PASS $tag ($COUNT cases, $records_seen records, ${elapsed}s)" >>"$log"
        fi
    else
        status=$?
        fail "$tag exited $status (timeout ${TIMEOUT}s); log: $run_log"
    fi
    cat "$run_log" >>"$log" 2>/dev/null || true
done

if [ "$failures" -eq 0 ]; then
    result=PASS
else
    result=FAIL
fi

{
    echo "test: journal record parser fuzz"
    echo "when: $stamp"
    echo "count: $COUNT"
    echo "seed: $SEED"
    echo "corpus: $CORPUS"
    echo "binaries: $bins"
    echo "timeout per run: ${TIMEOUT}s"
    echo "result: $result"
    echo "log: $log"
} >"$report"

if [ "$failures" -ne 0 ]; then
    echo "journal-fuzz: FAIL ($failures problem(s)); report: $report" >&2
    exit 1
fi
echo "journal-fuzz: PASS ($COUNT cases, builds: $bins); report: $report"
exit 0
