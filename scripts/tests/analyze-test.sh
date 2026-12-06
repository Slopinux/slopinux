#!/bin/sh
# Regression tests for scripts/analyze.sh source discovery.
#
# 1. A scratch root with a NULL-dereference source must be discovered and rejected,
#    and the log must name the file and the analyzer warning.
# 2. A copy of the tracked tree with a new top-level component (slopfoo/bad.c) must
#    also be discovered by the default whole-repository search and rejected.
# 3. A root with no C sources must fail cleanly: a named reason, a written report and
#    no shell error.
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
TREE=$BUILD/test/analyze-tree
REPORTS=$BUILD/reports
LOGS=$BUILD/logs
stamp=$(date -u +%Y%m%dT%H%M%SZ)-$$
report="$REPORTS/analyze-test-$stamp.txt"
log="$LOGS/analyze-test-scratch-$stamp.log"
tree_log="$LOGS/analyze-test-tree-$stamp.log"
failures=0

mkdir -p "$TMP" "$REPORTS" "$LOGS" || exit 1

fail() {
    echo "analyze-test: FAIL: $*" >&2
    failures=$((failures + 1))
}

bad_source() {
    cat >"$1" <<'EOF'
/* Deliberate analyzer finding: dereference of a NULL pointer. */
int bad(void)
{
    int *p = 0;
    return *p;
}
EOF
}

# 1. Explicit root, as used by the self-test hook.
bad_source "$TMP/bad.c"
# Its own BUILD: `make analyze` may run at the same time under make -j and writes the
# same $BUILD/test/analyze/stdlib-debug.o and libc-test-debug.o (#68).
if ANALYZE_ROOTS="$TMP" BUILD="$BUILD/test/analyze-root" CC="$CC" CFLAGS="$CFLAGS" \
        scripts/analyze.sh >"$log" 2>&1; then
    fail "analyze accepted a scratch source with a NULL dereference"
else
    if ! grep -q 'bad\.c' "$log"; then
        fail "analyzer log does not name bad.c"
    fi
    if ! grep -q 'analyzer-null-dereference' "$log"; then
        fail "analyzer log does not mention analyzer-null-dereference"
    fi
fi

# 2. Default discovery: copy the tracked tree and add a new top-level component.
rm -rf "$TREE"
mkdir -p "$TREE" || exit 1
if ! git ls-files -z | cpio --null -pdm --quiet "$TREE" 2>>"$tree_log"; then
    fail "could not copy the tracked tree into $TREE"
else
    mkdir -p "$TREE/slopfoo"
    bad_source "$TREE/slopfoo/bad.c"
    if BUILD="$TREE/build" CC="$CC" CFLAGS="$CFLAGS" \
            "$TREE/scripts/analyze.sh" >"$tree_log" 2>&1; then
        fail "default discovery missed the new top-level slopfoo/bad.c"
    else
        if ! grep -q 'slopfoo/bad\.c' "$tree_log"; then
            fail "default discovery log does not name slopfoo/bad.c"
        fi
        if ! grep -q 'analyzer-null-dereference' "$tree_log"; then
            fail "default discovery log does not mention analyzer-null-dereference"
        fi
    fi
fi

# 3. No sources: a clean failure with a reason and a report, not a shell error.
EMPTY=$BUILD/test/analyze-empty
empty_log="$LOGS/analyze-test-empty-$stamp.log"
rm -rf "$EMPTY"
mkdir -p "$EMPTY/src" || exit 1
if ANALYZE_ROOTS="$EMPTY/src" BUILD="$EMPTY/build" CC="$CC" CFLAGS="$CFLAGS" \
        scripts/analyze.sh >"$empty_log" 2>&1; then
    fail "analyze accepted a root with no C sources"
else
    if ! grep -q 'analyze: FAIL: no C sources found under: ' "$empty_log"; then
        fail "empty-root failure does not give the no-sources reason"
    fi
    if grep -q 'unbound variable\|parameter not set' "$empty_log"; then
        fail "empty-root failure is a shell error"
    fi
    empty_report=$(grep -l 'reason: no C sources found' "$EMPTY"/build/reports/analyze-*.txt 2>/dev/null)
    if [ -z "$empty_report" ]; then
        fail "empty-root failure wrote no report"
    fi
fi

if [ "$failures" -eq 0 ]; then
    result=PASS
else
    result=FAIL
fi

{
    echo "test: analyze source discovery"
    echo "when: $stamp"
    echo "scratch root: $TMP"
    echo "copied tree: $TREE (with slopfoo/bad.c)"
    echo "checks: known bad sources are discovered and rejected by both roots; an empty root fails cleanly"
    echo "result: $result"
    echo "logs: $log, $tree_log, $empty_log"
} >"$report"

if [ "$failures" -ne 0 ]; then
    echo "analyze-test: FAIL ($failures problem(s)); report: $report" >&2
    exit 1
fi
echo "analyze-test: PASS (scratch, whole-tree and empty-root cases); report: $report"
exit 0
