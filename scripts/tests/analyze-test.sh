#!/bin/sh
# Self-test of scripts/analyze.sh (Clippy on every crate, D-047).
#
# Works on a copy of the source tree under build/test/analyze-tree, with three small
# crates added to it and declared in its Makefile:
#   1. a clean crate passes, and crate roots under build/, .git, .claude and
#      .c-reference are ignored;
#   2. a crate with a Clippy finding (needless_return) fails, and the log names the lint;
#   3. a crate with a compile error fails, and the log names the error;
#   4. an unknown target and an empty selection fail cleanly, with a report;
#   5. crate roots that no Clippy target covers (a new component's src/main.rs and
#      src/bin/NAME.rs, a test program under tests/) fail the analysis and are named.
set -u

root=$(CDPATH= cd -- "$(dirname -- "$0")/../.." && pwd)
cd "$root" || exit 1

BUILD=${BUILD:-build}
case "$BUILD" in
    /*) ;;
    *) BUILD="$root/$BUILD" ;;
esac

MAKE=${MAKE:-make}
TREE=$BUILD/test/analyze-tree
REPORTS=$BUILD/reports
LOGS=$BUILD/logs
stamp=$(date -u +%Y%m%dT%H%M%SZ)-$$
report="$REPORTS/analyze-test-$stamp.txt"
failures=0
cases=""

mkdir -p "$REPORTS" "$LOGS" || exit 1

fail() {
    echo "analyze-test: FAIL: $*" >&2
    failures=$((failures + 1))
}

# run_analyze <name> <expected: pass|fail> [VAR=value...]: runs the copy's analyze.sh
# with the given environment; its output goes to $LOGS/analyze-test-<name>-$stamp.log.
run_analyze() {
    name=$1
    expected=$2
    shift 2
    log="$LOGS/analyze-test-$name-$stamp.log"
    cases="$cases $name"
    if (cd "$TREE" && env BUILD="$TREE/build" MAKE="$MAKE" "$@" scripts/analyze.sh) \
            >"$log" 2>&1; then
        got=pass
    else
        got=fail
    fi
    if [ "$got" = "$expected" ]; then
        echo "analyze-test: PASS: $name (analysis ${got}ed as expected)"
    else
        fail "$name: expected the analysis to $expected, it ${got}ed; log $log"
        sed 's/^/    /' "$log" >&2
    fi
}

need_text() {
    if ! grep -qF -- "$2" "$LOGS/analyze-test-$1-$stamp.log"; then
        fail "$1: output does not mention '$2'; log $LOGS/analyze-test-$1-$stamp.log"
    fi
}

# The newest report of the copy's analyze.sh must contain the given text.
need_report() {
    latest=$(ls -t "$TREE"/build/reports/analyze-*.txt 2>/dev/null | head -n 1)
    if [ -z "$latest" ]; then
        fail "$1: analyze.sh wrote no report"
    elif ! grep -qF -- "$2" "$latest"; then
        fail "$1: report $latest does not contain '$2'"
    fi
}

# A program of the Slopinux kind: no_std, sloplibc's entry point. $2 is its body.
crate() {
    mkdir -p "$(dirname "$TREE/$1")" || exit 1
    cat >"$TREE/$1" <<EOF
#![no_std]
#![no_main]

sloplibc::entry!(main);

$2
EOF
}

# The copy: every file of the tree except build output, VCS data and agent worktrees.
rm -rf "$TREE"
mkdir -p "$TREE" || exit 1
if ! find . \( -path ./build -o -path ./.git -o -path ./.claude -o -path ./.c-reference \) \
        -prune -o -print | cpio -pdm --quiet "$TREE" 2>"$LOGS/analyze-test-copy-$stamp.log"; then
    fail "could not copy the tree into $TREE; log $LOGS/analyze-test-copy-$stamp.log"
fi

# The test crates link sloplibc; a library already built from the same sources saves
# building it again (make builds it if it is missing or older than its sources).
if [ -f "$BUILD/lib/libsloplibc.rlib" ]; then
    mkdir -p "$TREE/build/lib" && cp -p "$BUILD/lib/libsloplibc.rlib" "$TREE/build/lib/"
fi

crate slopclean/src/main.rs 'fn main() -> i32 {
    0
}'
crate slopwarn/src/main.rs 'fn main() -> i32 {
    return 0;
}'
crate slopbroken/src/main.rs 'fn main() -> i32 {
    let status: i32 = "zero";
    status
}'
cat >>"$TREE/Makefile" <<'EOF'

# Added by scripts/tests/analyze-test.sh.
$(eval $(call RUST_BIN,slopclean,slopclean/src/main.rs,$(SLOPLIBC_RLIB),))
$(eval $(call RUST_BIN,slopwarn,slopwarn/src/main.rs,$(SLOPLIBC_RLIB),))
$(eval $(call RUST_BIN,slopbroken,slopbroken/src/main.rs,$(SLOPLIBC_RLIB),))
EOF

# Crate roots in directories the discovery must not search.
for ignored in build .git .claude .c-reference; do
    crate "$ignored/slopignored/src/main.rs" 'fn main() -> i32 {
    return 0;
}'
done

# 1. A clean crate passes.
run_analyze clean pass ANALYZE_ONLY=clippy-slopclean
need_text clean "analyze: PASS clippy-slopclean"
need_report clean "result: PASS"
need_report clean "uncovered crate roots: none"
need_report clean "excluded (ELF audit fixtures, not Slopinux crates): tests/toolchain/audit/"

# 2. A Clippy finding fails the crate.
run_analyze clippy-finding fail ANALYZE_ONLY=clippy-slopwarn
need_text clippy-finding "analyze: FAIL clippy-slopwarn"
need_text clippy-finding "needless_return"
need_report clippy-finding "failed: clippy-slopwarn"

# 3. A compile error fails the crate.
run_analyze compile-error fail ANALYZE_ONLY=clippy-slopbroken
need_text compile-error "analyze: FAIL clippy-slopbroken"
need_text compile-error "error[E0308]: mismatched types"

# A run over several crates reports each one.
run_analyze mixed fail ANALYZE_ONLY="clippy-slopclean clippy-slopwarn clippy-slopbroken"
need_text mixed "analyze: PASS clippy-slopclean"
need_text mixed "analyze: FAIL clippy-slopwarn"
need_text mixed "analyze: FAIL clippy-slopbroken"
need_report mixed "passed: clippy-slopclean"
need_report mixed "failed: clippy-slopwarn clippy-slopbroken"

# 4. An unknown target, and a selection that analyses nothing.
run_analyze unknown-target fail ANALYZE_ONLY=clippy-slopmissing
need_text unknown-target "clippy-slopmissing is not a Clippy target of the Makefile"
run_analyze nothing fail ANALYZE_ONLY=" "
need_text nothing "nothing was analysed"
need_report nothing "result: FAIL"
if grep -q 'unbound variable\|parameter not set' "$LOGS/analyze-test-nothing-$stamp.log"; then
    fail "nothing: the failure is a shell error"
fi

# 5. Crate roots without a Clippy target.
crate slopnew/src/main.rs 'fn main() -> i32 {
    0
}'
crate "slopnew/src/bin/new tool.rs" 'fn main() -> i32 {
    0
}'
mkdir -p "$TREE/tests/slopnew"
cat >"$TREE/tests/slopnew/probe.rs" <<'EOF'
//! A test program written as one file, the way test programs under tests/ are.

#![no_std]
#![no_main]

sloplibc::entry!(main);

fn main() -> i32 {
    0
}
EOF
# A module beside it is not a crate root.
printf 'pub fn helper() -> i32 {\n    0\n}\n' >"$TREE/tests/slopnew/helper.rs"
run_analyze uncovered fail ANALYZE_ONLY=clippy-slopclean
need_text uncovered "crate root slopnew/src/main.rs has no Clippy target"
need_text uncovered "crate root slopnew/src/bin/new tool.rs has no Clippy target"
need_text uncovered "crate root tests/slopnew/probe.rs has no Clippy target"
need_text uncovered "analyze: PASS clippy-slopclean"
need_report uncovered "uncovered crate roots: slopnew/src/bin/new tool.rs slopnew/src/main.rs tests/slopnew/probe.rs"
if grep -q 'helper\.rs\|slopignored' "$LOGS/analyze-test-uncovered-$stamp.log"; then
    fail "uncovered: a module or an ignored directory was taken for a crate root"
fi

if [ "$failures" -eq 0 ]; then
    result=PASS
else
    result=FAIL
fi

{
    echo "test: analyze.sh self-test"
    echo "when: $stamp"
    echo "copied tree: $TREE"
    echo "cases:$cases"
    echo "checks: a clean crate passes; a Clippy finding and a compile error fail and are named; an unknown target and an empty selection fail; uncovered crate roots fail and are named; build/, .git, .claude, .c-reference and modules are not crate roots"
    echo "result: $result"
    echo "logs: $LOGS/analyze-test-*-$stamp.log"
} >"$report"

if [ "$failures" -ne 0 ]; then
    echo "analyze-test: FAIL ($failures problem(s)); report: $report" >&2
    exit 1
fi
echo "analyze-test: PASS (clean, finding, compile error, selection and coverage cases); report: $report"
exit 0
