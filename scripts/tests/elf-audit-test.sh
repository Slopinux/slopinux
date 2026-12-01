#!/bin/sh
# Tests for scripts/elf-audit.py (ROADMAP Stage 0 #5).
#
# The audit must accept the clean toolchain probe and a legitimate input path that
# contains whitespace, and reject:
#   - an ordinary dynamically linked host binary,
#   - a static host binary that pulls in CRT objects and libgcc,
#   - a binary whose linker map is missing, unreadable or contains no LOAD lines,
#   - maps whose input paths contain dots, leading dots, repeated slashes, unknown
#     suffixes or spaces, and an empty or malformed LOAD line,
#   - a static ET_EXEC carrying relocation sections,
#   - a binary with a defined host-runtime symbol whose size readelf prints in hex.
#
# All artifacts go under build/test/audit/. Failures print the audit log.
set -u

root=$(CDPATH= cd -- "$(dirname -- "$0")/../.." && pwd)
cd "$root" || exit 1

BUILD=${BUILD:-build}
case "$BUILD" in
    /*) ;;
    *) BUILD="$root/$BUILD" ;;
esac

CC=${CC-gcc}
PYTHON=${PYTHON-python3}
TMP=$BUILD/test/audit
LOGS=$BUILD/logs
REPORTS=$BUILD/reports
GOOD=$BUILD/bin/toolchain-probe
stamp=$(date -u +%Y%m%dT%H%M%SZ)-$$
report="$REPORTS/elf-audit-$stamp.txt"
failures=0
cases=0

mkdir -p "$TMP" "$LOGS" "$REPORTS" || exit 1

run_audit() {
    # PYTHON may contain arguments; split it on purpose (shellcheck SC2086).
    # shellcheck disable=SC2086
    $PYTHON scripts/elf-audit.py "$@"
}

fail() {
    echo "elf-audit-test: FAIL: $*" >&2
    failures=$((failures + 1))
}

# expect_audit <name> <expected-status> <map> <binary>
# Runs the audit, stores output in $TMP/<name>.log and checks the exit status.
expect_audit() {
    name=$1
    expected=$2
    map=$3
    binary=$4
    log="$TMP/$name.log"
    cases=$((cases + 1))

    run_audit --map "$map" "$binary" >"$log" 2>&1
    status=$?

    if [ "$status" -eq "$expected" ]; then
        echo "elf-audit-test: PASS: $name (exit $status)"
    else
        fail "$name: expected exit $expected, got $status; log $log"
        sed 's/^/    /' "$log" >&2
    fi
}

need_text() {
    name=$1
    text=$2
    if ! grep -qF -- "$text" "$TMP/$name.log"; then
        fail "$name: audit output does not mention '$text'; log $TMP/$name.log"
    fi
}

# 0. Parser unit tests (dotted paths, repeated slashes, hex symbol sizes, fail-closed).
# shellcheck disable=SC2086
if $PYTHON scripts/tests/map-parser-test.py; then
    echo "elf-audit-test: PASS: map/symbol parser unit tests"
else
    fail "map-parser-test.py reported problems"
fi

if [ ! -x "$GOOD" ] || [ ! -f "$GOOD.map" ]; then
    echo "elf-audit-test: $GOOD missing; run 'make' first" >&2
    exit 1
fi

# 1. The clean probe must pass.
expect_audit good 0 "$GOOD.map" "$GOOD"
need_text good "RESULT: PASS"
need_text good "checks: 6/6 passed"
need_text good "inputs: 2 linker input(s)"

# 2. A normal dynamically linked host binary must fail.
if $CC -Wl,-Map="$TMP/host-dynamic.map" \
        -o "$TMP/host-dynamic" tests/toolchain/audit/dynamic.c \
        >"$LOGS/audit-case-dynamic-build.log" 2>&1; then
    expect_audit host-dynamic 1 "$TMP/host-dynamic.map" "$TMP/host-dynamic"
    need_text host-dynamic "RESULT: FAIL"
    need_text host-dynamic "E_INTERP"
    need_text host-dynamic "E_DYNAMIC_PHDR"
    need_text host-dynamic "E_MAP_FOREIGN"
    need_text host-dynamic "E_UNDEFINED"
else
    fail "could not build the dynamic host test binary; log $LOGS/audit-case-dynamic-build.log"
fi

# 3. A static host binary with CRT objects, libc.a and libgcc must fail.
if $CC -static -Wl,-Map="$TMP/host-static.map" \
        -o "$TMP/host-static" tests/toolchain/audit/static-libgcc.c \
        >"$LOGS/audit-case-static-build.log" 2>&1; then
    expect_audit host-static 1 "$TMP/host-static.map" "$TMP/host-static"
    need_text host-static "RESULT: FAIL"
    need_text host-static "E_MAP_FOREIGN"
    need_text host-static "crt1.o"
    need_text host-static "libgcc.a"
    need_text host-static "E_FOREIGN_SYMBOL"
    need_text host-static "E_FOREIGN_STRING"
else
    fail "could not build the static host test binary; log $LOGS/audit-case-static-build.log"
fi

# 4. A binary without a linker map must fail: the map is the primary check.
expect_audit missing-map 1 "$TMP/does-not-exist.map" "$GOOD"
need_text missing-map "E_MAP_MISSING"

# 5. A host library in a dotted directory must not be mistaken for build/input.
cp "$GOOD.map" "$TMP/dotted-foreign.map"
printf 'LOAD /opt/cross-1.2/build/libgcc.a\n' >>"$TMP/dotted-foreign.map"
expect_audit dotted-foreign 1 "$TMP/dotted-foreign.map" "$GOOD"
need_text dotted-foreign "E_MAP_FOREIGN"
need_text dotted-foreign "/opt/cross-1.2/build/libgcc.a"

# 6. A host object with a dotted file name must be checked, not skipped.
cp "$GOOD.map" "$TMP/dotted-file.map"
printf 'LOAD /usr/lib/foo.bar.o\n' >>"$TMP/dotted-file.map"
expect_audit dotted-file 1 "$TMP/dotted-file.map" "$GOOD"
need_text dotted-file "E_MAP_FOREIGN"
need_text dotted-file "/usr/lib/foo.bar.o"

# 7. Inputs inside build/ whose path contains dotted components and repeated slashes
#    must pass. (A repo cloned under a dotted directory must not break the allowlist.)
mkdir -p "$TMP/v1.0/obj" || fail "could not create $TMP/v1.0/obj"
if cp "$BUILD/obj/toolchain-probe/start.o" "$TMP/v1.0/obj/start.v1.o" &&
   cp "$BUILD/obj/toolchain-probe/probe.o" "$TMP/v1.0/obj/probe.v2.o"; then
    cat >"$TMP/dotted-good.map" <<EOF
LOAD $TMP//v1.0/obj/start.v1.o
LOAD $TMP/v1.0/obj/probe.v2.o
EOF
    expect_audit dotted-good 0 "$TMP/dotted-good.map" "$GOOD"
    need_text dotted-good "RESULT: PASS"
    need_text dotted-good "inputs: 2 linker input(s)"
else
    fail "could not prepare the dotted build input copies"
fi

# 8. A legitimate input path containing a space must pass: the LOAD lines are
#    authoritative and section lines are not tokenised.
mkdir -p "$TMP/my dir/obj" || fail "could not create $TMP/my dir/obj"
if cp "$BUILD/obj/toolchain-probe/start.o" "$TMP/my dir/obj/start o.o" &&
   cp "$BUILD/obj/toolchain-probe/probe.o" "$TMP/my dir/obj/probe o.o"; then
    if $CC -static -no-pie -nostdlib -nostartfiles -nodefaultlibs \
            -Wl,-Map="$TMP/space.map" -o "$TMP/space" \
            "$TMP/my dir/obj/start o.o" "$TMP/my dir/obj/probe o.o" \
            >"$LOGS/audit-case-space-build.log" 2>&1; then
        expect_audit space-path 0 "$TMP/space.map" "$TMP/space"
        need_text space-path "RESULT: PASS"
        need_text space-path "inputs: 2 linker input(s)"
    else
        fail "could not link the space-path test binary; log $LOGS/audit-case-space-build.log"
    fi
else
    fail "could not prepare the space-path object copies"
fi

# 9. A dot-prefixed relative path is a path, not a section name.
cp "$GOOD.map" "$TMP/dot-relative.map"
printf 'LOAD .libs/libfoo.a\n' >>"$TMP/dot-relative.map"
expect_audit dot-relative 1 "$TMP/dot-relative.map" "$GOOD"
need_text dot-relative "E_MAP_FOREIGN"
need_text dot-relative ".libs/libfoo.a"

# 10. Repeated slashes in a path must not hide an input.
cp "$GOOD.map" "$TMP/double-slash.map"
printf 'LOAD /opt//cross/libgcc.a\n' >>"$TMP/double-slash.map"
expect_audit double-slash 1 "$TMP/double-slash.map" "$GOOD"
need_text double-slash "E_MAP_FOREIGN"
need_text double-slash "/opt/cross/libgcc.a"

# 11. LOAD lines whose suffix the old parser did not know must be checked, and their
#     path is taken whole, including spaces.
cp "$GOOD.map" "$TMP/unrecognised-load.map"
cat >>"$TMP/unrecognised-load.map" <<'EOF'
LOAD /usr/lib/libweird.lib
LOAD /usr/lib/libgcc
LOAD /usr/lib/crt1.O
LOAD /opt/my build/libgcc.a
EOF
expect_audit unrecognised-load 1 "$TMP/unrecognised-load.map" "$GOOD"
need_text unrecognised-load "E_MAP_FOREIGN"
need_text unrecognised-load "/usr/lib/libweird.lib"
need_text unrecognised-load "/usr/lib/libgcc"
need_text unrecognised-load "/usr/lib/crt1.O"
need_text unrecognised-load "/opt/my build/libgcc.a"

# 12. Relative LOAD paths that escape build/ are rejected.
cp "$GOOD.map" "$TMP/load-traversal.map"
cat >>"$TMP/load-traversal.map" <<'EOF'
LOAD build/../../outside/x.o
LOAD ../other/libc.a
EOF
expect_audit load-traversal 1 "$TMP/load-traversal.map" "$GOOD"
need_text load-traversal "E_MAP_FOREIGN"
need_text load-traversal "build/../../outside/x.o"
need_text load-traversal "../other/libc.a"

# 13. A LOAD line without a path is an error, not a silent skip.
cp "$GOOD.map" "$TMP/load-empty.map"
printf 'LOAD\n' >>"$TMP/load-empty.map"
expect_audit load-empty 1 "$TMP/load-empty.map" "$GOOD"
need_text load-empty "E_MAP_MALFORMED"

# 14. A malformed LOAD line is an error, not a silent skip.
cp "$GOOD.map" "$TMP/malformed-load.map"
printf 'LOAD/usr/lib/libc.a\n' >>"$TMP/malformed-load.map"
expect_audit malformed-load 1 "$TMP/malformed-load.map" "$GOOD"
need_text malformed-load "E_MAP_MALFORMED"

# 15. A path the OS cannot resolve is a finding, not a traceback.
cp "$GOOD.map" "$TMP/load-nul.map"
printf 'LOAD /tmp/evil\000.o\n' >>"$TMP/load-nul.map"
expect_audit load-nul 1 "$TMP/load-nul.map" "$GOOD"
need_text load-nul "E_MAP_UNRESOLVABLE"

# 16. An unreadable map is a clean finding, not a traceback.
cp "$GOOD.map" "$TMP/unreadable.map"
chmod 000 "$TMP/unreadable.map"
if [ -r "$TMP/unreadable.map" ]; then
    echo "elf-audit-test: SKIP: unreadable-map (still readable, running as root?)"
else
    expect_audit unreadable-map 1 "$TMP/unreadable.map" "$GOOD"
    need_text unreadable-map "E_MAP_MISSING"
fi
chmod 644 "$TMP/unreadable.map" 2>/dev/null || true

# 17. A map without LOAD lines cannot be audited, even when section lines look valid.
if ! grep -v '^LOAD ' "$GOOD.map" >"$TMP/no-load.map"; then
    fail "could not strip LOAD lines from $GOOD.map"
fi
printf ' .text 0x0 0x0 build/obj/toolchain-probe/start.o\n' >>"$TMP/no-load.map"
expect_audit no-load 1 "$TMP/no-load.map" "$GOOD"
need_text no-load "E_MAP_EMPTY"

# 18. A defined host symbol whose size readelf prints in hex must not be skipped.
if $CC -Wl,-Map="$TMP/large-symbol.map" \
        -o "$TMP/large-symbol" tests/toolchain/audit/large-symbol.c \
        >"$LOGS/audit-case-large-symbol-build.log" 2>&1; then
    expect_audit large-symbol 1 "$TMP/large-symbol.map" "$TMP/large-symbol"
    need_text large-symbol "RESULT: FAIL"
    need_text large-symbol "E_FOREIGN_SYMBOL"
    need_text large-symbol "__libc_huge"
else
    fail "could not build the large-symbol test binary; log $LOGS/audit-case-large-symbol-build.log"
fi

# 19. Relocation sections are rejected even in a static ET_EXEC.
if $CC -static -no-pie -nostdlib -nostartfiles -nodefaultlibs -Wl,--emit-relocs \
        -Wl,-Map="$TMP/relocs.map" -o "$TMP/relocs" \
        "$BUILD/obj/toolchain-probe/start.o" "$BUILD/obj/toolchain-probe/probe.o" \
        >"$LOGS/audit-case-relocs-build.log" 2>&1; then
    expect_audit relocs 1 "$TMP/relocs.map" "$TMP/relocs"
    need_text relocs "RESULT: FAIL"
    need_text relocs "E_DYNAMIC_SECTION"
    need_text relocs ".rela.text"
else
    fail "could not build the relocation test binary; log $LOGS/audit-case-relocs-build.log"
fi

echo
if [ "$failures" -ne 0 ]; then
    result=FAIL
else
    result=PASS
fi

{
    echo "test: ELF audit self-tests"
    echo "when: $stamp"
    echo "audit cases: $cases"
    echo "result: $result"
    echo "logs and maps: $TMP"
} >"$report"

if [ "$failures" -ne 0 ]; then
    echo "elf-audit-test: FAIL ($failures problem(s) in $cases audit run(s)); report: $report" >&2
    exit 1
fi
echo "elf-audit-test: PASS ($cases audit runs plus parser unit tests); report: $report"
exit 0
