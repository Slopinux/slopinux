#!/bin/sh
# Static analysis: Clippy on every Rust crate, warnings as errors (docs/TESTING.md,
# D-047).
#
# The Makefile has one clippy-NAME target per crate (`make clippy-roots` lists them as
# "clippy-NAME:crate-root"). This script
#   1. finds every crate root in the tree and fails if one has no Clippy target, so a
#      new component can never be skipped because nobody added it here;
#   2. runs every target, or only those named in ANALYZE_ONLY (space-separated, for
#      checking a subset; set but empty means nothing to run, which fails), with one
#      log per crate and a PASS/FAIL line per crate;
#   3. writes a report and fails if a crate failed or nothing was analysed.
#
# A crate root is a src/main.rs, src/lib.rs or src/bin/NAME.rs, any .rs file with a
# crate-level #![no_std] or #![no_main], and any .rs file under tests/ that defines
# fn main. build/, .git, .claude and .c-reference are not searched. The deliberately
# bad std programs of the ELF audit's self-test (tests/toolchain/audit/) are not
# Slopinux crates; the report lists them as excluded.
set -u

root=$(CDPATH= cd -- "$(dirname -- "$0")/.." && pwd)
cd "$root" || exit 1

BUILD=${BUILD:-build}
case "$BUILD" in
    /*) ;;
    *) BUILD="$root/$BUILD" ;;
esac

MAKE=${MAKE:-make}
REPORTS=$BUILD/reports
LOGS=$BUILD/logs
stamp=$(date -u +%Y%m%dT%H%M%SZ)-$$
report="$REPORTS/analyze-$stamp.txt"
EXCLUDED_DIR=tests/toolchain/audit
failures=0
checked=0
passed=""
failed=""
uncovered=""
excluded=""
reason=""

mkdir -p "$REPORTS" "$LOGS" || exit 1

fail() {
    echo "analyze: FAIL: $*" >&2
    reason="$reason
reason: $*"
    failures=$((failures + 1))
}

write_report() {
    {
        echo "test: Clippy static analysis (warnings are errors)"
        echo "when: $stamp"
        if [ "${ANALYZE_ONLY+set}" = set ]; then
            echo "mode: only ANALYZE_ONLY='$ANALYZE_ONLY'"
        else
            echo "mode: every Clippy target"
        fi
        echo "crate roots found: $root_count"
        echo "crates analysed: $checked"
        echo "passed:${passed:- none}"
        echo "failed:${failed:- none}"
        echo "uncovered crate roots:${uncovered:- none}"
        echo "excluded (ELF audit fixtures, not Slopinux crates):${excluded:- none}"
        echo "result: $1"
        if [ -n "$reason" ]; then
            printf '%s\n' "$reason" | sed '/^$/d'
        fi
        echo "logs: $LOGS/analyze-*-$stamp.log"
    } >"$report"
}

# 1. The Clippy targets and the crate roots they cover.
root_count=0
if ! targets=$($MAKE -s --no-print-directory BUILD="$BUILD" clippy-roots 2>"$LOGS/analyze-roots-$stamp.log"); then
    fail "make clippy-roots failed; log $LOGS/analyze-roots-$stamp.log"
    write_report FAIL
    exit 1
fi

# 2. Every crate root in the tree must be covered by a target.
is_root() {
    case "$1" in
        */src/main.rs|*/src/lib.rs) return 0 ;;
    esac
    case "$(dirname "$1")" in
        */src/bin) return 0 ;;
    esac
    if grep -qE '^[[:space:]]*#!\[no_(std|main)\]' "$1"; then
        return 0
    fi
    case "$1" in
        tests/*) grep -qE '^[[:space:]]*(pub[[:space:]]+)?fn[[:space:]]+main[[:space:]]*\(' "$1" ;;
        *) return 1 ;;
    esac
}

# Read from a file rather than a pipe, so that the loop runs in this shell; a path
# may contain spaces.
mkdir -p "$BUILD/test" || exit 1
list="$BUILD/test/analyze-files-$stamp"
find . \( -path ./build -o -path ./.git -o -path ./.claude -o -path ./.c-reference \) \
    -prune -o -type f -name '*.rs' -print | sed 's|^\./||' | LC_ALL=C sort >"$list"
while IFS= read -r file; do
    is_root "$file" || continue
    case "$file" in
        "$EXCLUDED_DIR"/*)
            excluded="$excluded $file"
            continue
            ;;
    esac
    root_count=$((root_count + 1))
    covered=no
    for entry in $targets; do
        if [ "${entry#*:}" = "$file" ]; then
            covered=yes
            break
        fi
    done
    if [ "$covered" = no ]; then
        uncovered="$uncovered $file"
        fail "crate root $file has no Clippy target (declare it in the Makefile)"
    fi
done <"$list"
rm -f "$list"

# 3. Run the targets.
if [ "${ANALYZE_ONLY+set}" = set ]; then
    selection=$ANALYZE_ONLY
else
    selection=
    for entry in $targets; do
        case " $selection " in
            *" ${entry%%:*} "*) ;;
            *) selection="$selection ${entry%%:*}" ;;
        esac
    done
fi

for target in $selection; do
    known=no
    for entry in $targets; do
        if [ "${entry%%:*}" = "$target" ]; then
            known=yes
            break
        fi
    done
    if [ "$known" = no ]; then
        failed="$failed $target"
        fail "$target is not a Clippy target of the Makefile"
        continue
    fi
    log="$LOGS/analyze-${target#clippy-}-$stamp.log"
    checked=$((checked + 1))
    if $MAKE --no-print-directory BUILD="$BUILD" "$target" >"$log" 2>&1; then
        echo "analyze: PASS $target"
        passed="$passed $target"
    else
        echo "analyze: FAIL $target (log: $log)" >&2
        sed 's/^/    /' "$log" >&2
        failed="$failed $target"
        failures=$((failures + 1))
    fi
done

if [ "$checked" -eq 0 ]; then
    fail "nothing was analysed (no Clippy target selected)"
fi

if [ "$failures" -ne 0 ]; then
    write_report FAIL
    echo "analyze: FAIL ($failures problem(s); $checked crate(s) analysed); report: $report" >&2
    exit 1
fi
write_report PASS
echo "analyze: PASS ($checked crate(s) analysed, $root_count crate root(s) covered); report: $report"
exit 0
