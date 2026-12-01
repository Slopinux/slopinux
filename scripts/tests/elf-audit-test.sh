#!/bin/sh
# Tests for scripts/elf-audit.py (ROADMAP Stage 0 #5).
#
# The audit must accept the clean toolchain probe and reject:
#   - an ordinary dynamically linked host binary,
#   - a static host binary that pulls in CRT objects and libgcc,
#   - a binary whose linker map is missing.
#
# All artifacts go under build/test/audit/. Failures print the audit log.
set -u

root=$(CDPATH= cd -- "$(dirname -- "$0")/../.." && pwd)
cd "$root" || exit 1

CC=${CC:-gcc}
TMP=build/test/audit
LOGS=build/logs
AUDIT="python3 scripts/elf-audit.py"
GOOD=build/bin/toolchain-probe
failures=0
cases=0

mkdir -p "$TMP" "$LOGS" || exit 1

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

    # shellcheck disable=SC2086
    $AUDIT --map "$map" "$binary" >"$log" 2>&1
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
if "$CC" -Wl,-Map="$TMP/host-dynamic.map" \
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
if "$CC" -static -Wl,-Map="$TMP/host-static.map" \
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

echo
if [ "$failures" -ne 0 ]; then
    echo "elf-audit-test: FAIL ($failures problem(s) in $cases audit run(s))" >&2
    exit 1
fi
echo "elf-audit-test: PASS ($cases audit runs)"
exit 0
