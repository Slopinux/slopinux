#!/bin/sh
# Regression tests for scripts/analyze.sh source discovery.
#
# 1. A scratch root with a NULL-dereference source must be discovered and rejected,
#    and the log must name the file and the analyzer warning.
# 2. A copy of the tree with a new top-level component (slopfoo/bad.c) must
#    also be discovered by the default whole-repository search and rejected.
# 3. A root with no C sources must fail cleanly: a named reason, a written report and
#    no shell error.
#    A repository of Rust crates only must pass when Clippy covers them, and fail when
#    there is neither C nor Rust (D-254).
# 4. An unreadable directory under the search root must make source discovery fail
#    with the cause named, not silently analyse fewer files, in both the
#    ANALYZE_ROOTS branch and the default repository search.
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
LOCKED=$BUILD/test/analyze-locked
REPORTS=$BUILD/reports
LOGS=$BUILD/logs
stamp=$(date -u +%Y%m%dT%H%M%SZ)-$$
report="$REPORTS/analyze-test-$stamp.txt"
log="$LOGS/analyze-test-scratch-$stamp.log"
tree_log="$LOGS/analyze-test-tree-$stamp.log"
locked_log="$LOGS/analyze-test-locked-root-$stamp.log"
locked_repo_log="$LOGS/analyze-test-locked-repo-$stamp.log"
failures=0
locked_skipped=0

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
# same $BUILD/test/analyze/malloc-debug.o and libc-test-debug.o (#68).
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

# 2. Default discovery: copy the tree and add a new top-level component. Git does not track the tree with
# the components' sources (D-287).
tree_files() {
    if [ -f SOURCES ]; then find . -path ./build -prune -o ! -type d -print0; else git ls-files -z; fi
}
rm -rf "$TREE"
mkdir -p "$TREE" || exit 1
if ! tree_files | cpio --null -pdm --quiet "$TREE" 2>>"$tree_log"; then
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

RUST=$BUILD/test/analyze-rust
rust_log="$LOGS/analyze-test-rust-$stamp.log"
rm -rf "$RUST"
mkdir -p "$RUST/sdk" "$RUST/lib" || exit 1
cp scripts/analyze.sh "$RUST/sdk/analyze.sh" || exit 1
# Two components of slopsh scripts. The second one has a bad C source for its tests.
SCRIPTS=$BUILD/test/analyze-scripts
for directory in "$SCRIPTS" "$SCRIPTS-bad"; do
    mkdir -p "$directory/sdk" || exit 1
    cp scripts/analyze.sh "$directory/sdk/analyze.sh" || exit 1
done
bad_source "$SCRIPTS-bad/bad.c"
rust_run() { # rust_run WHAT EXPECTED-STATUS EXPECTED-TEXT CLIPPY_ROOTS [ONLY_SCRIPTS [ROOT]]
    status=0
    BUILD="$RUST/build" CC="$CC" CFLAGS="$CFLAGS" CLIPPY_ROOTS="$4" ONLY_SCRIPTS="${5:-}" \
        "${6:-$RUST}/sdk/analyze.sh" >"$rust_log" 2>&1 || status=$?
    if [ "$status" -ne "$2" ] || ! grep -q "$3" "$rust_log"; then
        fail "$1: status $status, not $2 with '$3'"
        sed 's/^/    /' "$rust_log" >&2
    fi
}
rust_run "neither C nor Rust" 1 'FAIL: no C sources and no Rust crates found' lib/lib.rs
rust_run "only scripts" 0 'PASS (0 C source(s), 0 Rust crate(s))' '' hello "$SCRIPTS"
rust_run "a script and bad C" 1 'analyzer-null-dereference' '' hello "$SCRIPTS-bad"
echo '#![no_std]' >"$RUST/lib/lib.rs"
rust_run "Rust only" 0 'PASS (0 C source(s), 1 Rust crate(s))' lib/lib.rs
rust_run "Rust only, not all covered" 1 'lib/lib.rs is a Rust crate root that no Clippy' other.rs
rust_run "Rust only, nothing covered" 1 'FAIL: no C sources found' ''
rust_run "a script and Rust, nothing covered" 1 'lib/lib.rs is a Rust crate root that no Clippy' '' hello

# 4. Unreadable directory: a valid source outside it would let the run pass while
#    silently skipping the C source inside it unless source search fails.
unlock_fixture() {
    if [ -d "$LOCKED/root/locked" ]; then
        chmod 0755 "$LOCKED/root/locked" || exit 1
    fi
}
unlock_fixture
trap unlock_fixture EXIT
trap 'exit 1' HUP INT TERM
rm -rf "$LOCKED"
mkdir -p "$LOCKED/root/locked" "$LOCKED/root/scripts" || exit 1
cat >"$LOCKED/root/ok.c" <<'EOF'
int ok(void)
{
    return 0;
}
EOF
bad_source "$LOCKED/root/locked/hidden.c"
cp scripts/analyze.sh "$LOCKED/root/scripts/analyze.sh" || exit 1
chmod 0755 "$LOCKED/root/scripts/analyze.sh"
chmod 0000 "$LOCKED/root/locked"
# Skip only where this host does not enforce directory permissions (root or a mount).
if find "$LOCKED/root/locked" -type f -name '*.c' >/dev/null 2>&1; then
    locked_skipped=1
    echo "analyze-test: SKIP unreadable-directory cases (permissions are not enforced)" >&2
else
    if ANALYZE_ROOTS="$LOCKED/root" BUILD="$LOCKED/build-root" CC="$CC" CFLAGS="$CFLAGS" \
            scripts/analyze.sh >"$locked_log" 2>&1; then
        fail "ANALYZE_ROOTS discovery accepted an unreadable directory"
    else
        if ! grep -q 'analyze: FAIL: source search failed under: ' "$locked_log"; then
            fail "ANALYZE_ROOTS failure does not name a failed source search"
        fi
        if ! grep -q "$LOCKED/root/locked" "$locked_log"; then
            fail "ANALYZE_ROOTS failure does not name the unreadable directory"
        fi
        if ! grep -q 'reason: source search failed under: ' \
                "$LOCKED"/build-root/reports/analyze-*.txt 2>/dev/null; then
            fail "ANALYZE_ROOTS failure wrote no report naming the failed source search"
        fi
    fi
    if BUILD="$LOCKED/build-repo" CC="$CC" CFLAGS="$CFLAGS" \
            "$LOCKED/root/scripts/analyze.sh" >"$locked_repo_log" 2>&1; then
        fail "default repository discovery accepted an unreadable directory"
    else
        if ! grep -q 'analyze: FAIL: source search failed under: the repository' "$locked_repo_log"; then
            fail "repository-search failure does not name a failed source search"
        fi
        if ! grep -q '\./locked' "$locked_repo_log"; then
            fail "repository-search failure does not name the unreadable directory"
        fi
        if ! grep -q 'reason: source search failed under: the repository' \
                "$LOCKED"/build-repo/reports/analyze-*.txt 2>/dev/null; then
            fail "repository-search failure wrote no report naming the failed source search"
        fi
    fi
fi
unlock_fixture
trap - EXIT HUP INT TERM

# 5. Rust discovery must distinguish a non-crate from a failed read. A fake
# find also exercises a Rust-only failure on hosts that bypass permissions.
rust_log="$LOGS/analyze-test-rust-$stamp.log"
rust="$LOCKED/root/module with spaces.rs"
rm -f "$LOCKED/root/locked/hidden.c"
printf '#![no_std]\n' >"$rust" || exit 1
chmod 0000 "$rust" || exit 1
if [ ! -r "$rust" ]; then
    if BUILD="$LOCKED/rust" CC="$CC" CFLAGS="$CFLAGS" \
            "$LOCKED/root/scripts/analyze.sh" >"$rust_log" 2>&1 ||
            ! grep -Fq 'FAIL: cannot read Rust source: module with spaces.rs' "$rust_log"; then
        fail "Rust discovery did not report the unreadable file"
    fi
fi
chmod 0644 "$rust" || exit 1
mkdir -p "$LOCKED/bin" || exit 1
real_find=$(command -v find) || exit 1
cat >"$LOCKED/bin/find" <<'EOF'
#!/bin/sh
case "$*" in
    *'*.rs'*) echo 'Rust lookup interrupted' >&2; exit 7 ;;
esac
exec "$REAL_FIND" "$@"
EOF
chmod 0755 "$LOCKED/bin/find" || exit 1
if REAL_FIND="$real_find" PATH="$LOCKED/bin:$PATH" BUILD="$LOCKED/rust-find" \
        CC="$CC" CFLAGS="$CFLAGS" "$LOCKED/root/scripts/analyze.sh" >"$rust_log" 2>&1 ||
        ! grep -q 'Rust lookup interrupted' "$rust_log" ||
        ! grep -q 'find exited with status 7' "$LOCKED"/rust-find/reports/analyze-*.txt; then
    fail "Rust-only find failure not reported"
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
    echo "unreadable-directory case: $(if [ "$locked_skipped" -eq 1 ]; then echo 'SKIP (permissions are not enforced)'; else echo 'ran (ANALYZE_ROOTS and repository searches)'; fi)"
    echo "checks: known bad sources, empty root, unreadable directory, Rust find failure and unreadable Rust source where permissions apply"
    echo "result: $result"
    echo "logs: $log, $tree_log, $empty_log, $locked_log, $locked_repo_log, $rust_log"
} >"$report"

if [ "$failures" -ne 0 ]; then
    echo "analyze-test: FAIL ($failures problem(s)); report: $report" >&2
    exit 1
fi
if [ "$locked_skipped" -eq 1 ]; then
    echo "analyze-test: PASS (scratch, whole-tree and empty-root cases; unreadable-directory cases SKIP: permissions are not enforced); report: $report"
else
    echo "analyze-test: PASS (scratch, whole-tree, empty-root and unreadable-directory cases); report: $report"
fi
exit 0
