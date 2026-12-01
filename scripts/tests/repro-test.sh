#!/bin/sh
# ARCHITECTURE.md §8: two clean builds on the same host must be bit-identical.
# Builds twice into separate build directories and compares the runtime binary and
# the initramfs archive.
set -u

root=$(CDPATH= cd -- "$(dirname -- "$0")/../.." && pwd)
cd "$root" || exit 1

BUILD=${BUILD:-build}
case "$BUILD" in
    /*) ;;
    *) BUILD="$root/$BUILD" ;;
esac

TMP=$BUILD/test/repro
B1=$TMP/b1
B2=$TMP/b2
REPORTS=$BUILD/reports
LOGS=$BUILD/logs
NOTES=$TMP/failures
stamp=$(date -u +%Y%m%dT%H%M%SZ)-$$
report="$REPORTS/repro-$stamp.txt"
log1="$LOGS/repro-b1-$stamp.log"
log2="$LOGS/repro-b2-$stamp.log"
failures=0

mkdir -p "$REPORTS" "$LOGS" || exit 1
rm -rf "$TMP"
mkdir -p "$TMP" || exit 1
: >"$NOTES"

fail() {
    echo "repro-test: FAIL: $*" >&2
    echo "$*" >>"$NOTES"
    failures=$((failures + 1))
}

if ! make --no-print-directory BUILD="$B1" all initramfs >"$log1" 2>&1; then
    fail "first build failed; log: $log1"
fi
if ! make --no-print-directory BUILD="$B2" all initramfs >"$log2" 2>&1; then
    fail "second build failed; log: $log2"
fi

if [ -f "$B1/bin/slophello" ] && [ -f "$B2/bin/slophello" ]; then
    if ! cmp -s "$B1/bin/slophello" "$B2/bin/slophello"; then
        fail "two clean builds produced different slophello binaries"
    fi
else
    fail "a clean build did not produce slophello"
fi

if [ -f "$B1/slopinux-initramfs.cpio" ] && [ -f "$B2/slopinux-initramfs.cpio" ]; then
    if ! cmp -s "$B1/slopinux-initramfs.cpio" "$B2/slopinux-initramfs.cpio"; then
        fail "two clean builds produced different initramfs archives"
    fi
else
    fail "a clean build did not produce the initramfs"
fi

if [ "$failures" -eq 0 ]; then
    result=PASS
else
    result=FAIL
fi

{
    echo "test: build reproducibility"
    echo "when: $stamp"
    echo "builds: $B1, $B2"
    echo "checks: slophello and initramfs are byte-identical"
    echo "result: $result"
    if [ -s "$NOTES" ]; then
        sed 's/^/failure: /' "$NOTES"
    fi
    echo "logs: $log1, $log2"
} >"$report"

if [ "$failures" -ne 0 ]; then
    echo "repro-test: FAIL ($failures problem(s)); report: $report" >&2
    exit 1
fi
echo "repro-test: PASS (two clean builds are byte-identical); report: $report"
exit 0
