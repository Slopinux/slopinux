#!/bin/sh
# Regression test for scripts/analyze.sh: a C file with a known analyzer finding must
# make the target FAIL, even when nobody added it to a list. The analyzer discovers
# sources under ANALYZE_ROOTS, so an isolated scratch root proves the discovery path.
set -u

root=$(CDPATH= cd -- "$(dirname -- "$0")/../.." && pwd)
cd "$root" || exit 1

BUILD=${BUILD:-build}
case "$BUILD" in
    /*) ;;
    *) BUILD="$root/$BUILD" ;;
esac

CC=${CC:-gcc}
CFLAGS=${CFLAGS:-}
TMP=$BUILD/test/analyze-src
REPORTS=$BUILD/reports
LOGS=$BUILD/logs
stamp=$(date -u +%Y%m%dT%H%M%SZ)-$$
report="$REPORTS/analyze-test-$stamp.txt"
log="$LOGS/analyze-test-$stamp.log"

mkdir -p "$TMP" "$REPORTS" "$LOGS" || exit 1

cat >"$TMP/bad.c" <<'EOF'
/* Deliberate analyzer finding: dereference of a NULL pointer. */
int bad(void)
{
    int *p = 0;
    return *p;
}
EOF

if ANALYZE_ROOTS="$TMP" BUILD="$BUILD" CC="$CC" CFLAGS="$CFLAGS" \
        scripts/analyze.sh >"$log" 2>&1; then
    result=FAIL
    reason="analyze accepted a source with a known NULL dereference"
else
    result=PASS
    reason="discovered the scratch source and rejected it"
fi

{
    echo "test: analyze source discovery"
    echo "when: $stamp"
    echo "scratch root: $TMP"
    echo "checks: a new C file with a NULL dereference makes analyze fail"
    echo "result: $result"
    echo "reason: $reason"
    echo "log: $log"
} >"$report"

if [ "$result" != PASS ]; then
    echo "analyze-test: FAIL: $reason; report: $report" >&2
    exit 1
fi
echo "analyze-test: PASS ($reason); report: $report"
exit 0
