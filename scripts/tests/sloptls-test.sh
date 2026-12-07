#!/bin/sh
# Stage 8 #13 parts 3 and 4 (D-115, D-117): the sloptls unit, chain and TLS 1.3 suite,
# linked once with the normal slopcrypto and once with its UBSan-trap build, and the
# RFC 8448 trace replay (sloptls-trace: the test-hooks build of sloptls with
# slopcrypto's test-only RSA entry). Also checks that the test hooks and the test-only
# RSA entry are absent from the production library and the other programs. The
# programs only compute (no files, no network), so running them on the host is
# harmless (AGENTS.md §7).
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
for variant in sloptls-test sloptls-test-ubsan sloptls-trace; do
    banner=sloptls-test
    [ "$variant" = sloptls-trace ] && banner=sloptls-trace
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
        if [ "$status" -eq 0 ] && grep -q "^$banner: PASS (" "$log" && ! grep -q 'FAIL' "$log"; then
            result=PASS
        fi
    fi
    summary=$(grep "^$banner: \\(PASS\\|FAIL\\) (" "$log" | tail -n 1)
    summaries="$summaries$variant: ${summary:-none} (log: $log)
"
    if [ "$result" != PASS ]; then
        overall=FAIL
        grep -v ': PASS' "$log" | sed 's/^/    /' >&2
    fi
done

# D-117: the test hooks (sloptls/src/hooks.rs, compiled with --cfg sloptls_test_hooks)
# and slopcrypto's test-only RSA entry (D-110) are in the trace program only. Each check
# is shown not to be vacuous by finding the symbol where it must be.
log="$LOGS/sloptls-symbols-$stamp.log"
symbols_ok=PASS
sym() { # sym FILE PATTERN -> number of matching symbols
    nm -C "$1" 2>/dev/null | grep -c "$2"
}
hooks='sloptls::hooks::'
for f in "$BUILD/lib/libsloptls.rlib" "$BUILD/bin/sloptls-test" "$BUILD/bin/sloptls-test-ubsan" \
         "$BUILD/bin/sloptls-fuzz" "$BUILD/bin/sloptls-loopback"; do
    if [ ! -f "$f" ]; then
        echo "FAIL: $f is missing" >>"$log"; symbols_ok=FAIL
    elif [ "$(sym "$f" "$hooks")" -ne 0 ] || [ "$(sym "$f" rsa_verify_test_entry)" -ne 0 ]; then
        echo "FAIL: $f contains the test hooks or the test-only RSA entry" >>"$log"; symbols_ok=FAIL
    else
        echo "ok: $f has neither the test hooks nor the test-only RSA entry" >>"$log"
    fi
done
for f in "$BUILD/lib/hooks/libsloptls.rlib" "$BUILD/bin/sloptls-trace"; do
    if [ ! -f "$f" ] || [ "$(sym "$f" "$hooks")" -eq 0 ]; then
        echo "FAIL: $f lacks the test hooks, so the check above proves nothing" >>"$log"; symbols_ok=FAIL
    fi
done
if [ ! -f "$BUILD/bin/sloptls-trace" ] || [ "$(sym "$BUILD/bin/sloptls-trace" rsa_verify_test_entry)" -eq 0 ]; then
    echo "FAIL: sloptls-trace lacks rsa_verify_test_entry" >>"$log"; symbols_ok=FAIL
fi
if grep -rq 'rsa_verify_test_entry' sloptls/src; then
    echo "FAIL: the sloptls library source mentions the test-only RSA entry" >>"$log"; symbols_ok=FAIL
fi
summaries="${summaries}symbols: $symbols_ok (log: $log)
"
if [ "$symbols_ok" != PASS ]; then
    overall=FAIL
    grep FAIL "$log" | sed 's/^/    /' >&2
fi

{
    echo "test: sloptls-test (Stage 8 #13 parts 3 and 4: DER, X.509, chains, host names, trust anchors; TLS 1.3 key schedule, records, handshake; RFC 8448 traces)"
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
