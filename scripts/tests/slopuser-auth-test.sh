#!/bin/sh
# Stage 6 #5b: host checks for the D-045 password hash format and lock convention.
set -u

root=$(CDPATH= cd -- "$(dirname -- "$0")/../.." && pwd)
cd "$root" || exit 1

BUILD=${BUILD:-build}
case "$BUILD" in
    /*) ;;
    *) BUILD="$root/$BUILD" ;;
esac

BIN=$BUILD/bin/slopuser-auth-test
REPORTS=$BUILD/reports
LOGS=$BUILD/logs
stamp=$(date -u +%Y%m%dT%H%M%SZ)-$$
report="$REPORTS/slopuser-auth-$stamp.txt"
log="$LOGS/slopuser-auth-$stamp.log"
failures=0

mkdir -p "$REPORTS" "$LOGS" || exit 1
: >"$log"

fail() {
    echo "slopuser-auth-test: FAIL: $*" >&2
    echo "FAIL: $*" >>"$log"
    failures=$((failures + 1))
}

if [ ! -x "$BIN" ]; then
    fail "missing $BIN"
else
    # The login PATH cases create their fixtures in the working directory.
    scratch=$BUILD/test/slopuser-auth/login-path
    mkdir -p "$scratch" || exit 1
    if ! (cd "$scratch" && "$BIN") >>"$log" 2>&1; then
        fail "hash unit suite failed; see $log"
    fi
    alice='$pbkdf2-sha256$600000$101112131415161718191a1b1c1d1e1f$101f52e78644f2f6047053c8bcfc635d0219c8b4fcd08cba0d435a49d0337dd2'
    if ! "$BIN" verify "$alice" secret >>"$log" 2>&1; then
        fail "the fixed alice vector did not verify"
    fi
    if "$BIN" verify "$alice" wrong >>"$log" 2>&1; then
        fail "the fixed alice vector accepted a wrong password"
    fi
fi

# D-082: every function that holds a password, a derived key or its encoding must
# still call slop_wipe in the linked binaries, regular and UBSan. A refactor that drops
# the wipe from one of them fails here. "a|b" means: in a, or in b when the compiler
# inlined a (a static helper) into b. The number is the minimum count of calls (or
# tail-call jumps) to slop_wipe in that function.
wipe_calls() {
    # GCC may emit a specialised copy such as NAME.constprop.0 or NAME.part.0 instead
    # of (or beside) NAME; their calls count for NAME.
    awk -v f="$2" '
        /^[0-9a-f]+ <[^>]*>:$/ {
            name = $2
            sub(/^</, "", name)
            sub(/>:$/, "", name)
            sub(/\..*$/, "", name)
            inside = name == f
            if (inside)
                found = 1
            next
        }
        inside && /^$/ { inside = 0 }
        inside && /[[:space:]](call|jmp)[[:space:]].*<slop_wipe>/ { n++ }
        END { if (!found) print "missing"; else print n + 0 }' "$1"
}

check_wipes() {
    binary=$1
    shift
    dump=$BUILD/test/slopuser-auth/$(basename "$binary").objdump
    if [ ! -x "$binary" ]; then
        fail "missing $binary"
        return
    fi
    if ! objdump -d --no-show-raw-insn "$binary" >"$dump" 2>>"$log"; then
        fail "objdump cannot disassemble $binary"
        return
    fi
    for spec in "$@"; do
        names=${spec%:*}
        minimum=${spec##*:}
        count=missing
        used=
        for name in $(echo "$names" | tr '|' ' '); do
            count=$(wipe_calls "$dump" "$name")
            used=$name
            [ "$count" != missing ] && break
        done
        echo "$(basename "$binary"): $used: $count slop_wipe call(s), need $minimum" >>"$log"
        if [ "$count" = missing ]; then
            fail "$(basename "$binary"): none of $names is in the binary"
        elif [ "$count" -lt "$minimum" ]; then
            fail "$(basename "$binary"): $used calls slop_wipe $count time(s), expected at least $minimum"
        fi
    done
}

mkdir -p "$BUILD/test/slopuser-auth" || exit 1
AUTH_WIPES="auth_verify_password:3 auth_waste_time:1 auth_hash_password:5 auth_read_line:2 auth_read_new_password:3"
# SLOPUSER_AUTH_TEST_BUILDS names the builds under $BUILD/bin to check: "regular" (no
# suffix) and "ubsan" (-ubsan); the slopcc build checks each separately (Stage 8 #14j,
# D-149; its UBSan builds since 14k, D-150).
builds=${SLOPUSER_AUTH_TEST_BUILDS:-regular ubsan}
suffixes=
for b in $builds; do
    case "$b" in
        regular) suffixes="$suffixes regular" ;;
        ubsan) suffixes="$suffixes -ubsan" ;;
        *) fail "SLOPUSER_AUTH_TEST_BUILDS: unknown build '$b'" ;;
    esac
done
for suffix in $suffixes; do
    [ "$suffix" = regular ] && suffix=
    # shellcheck disable=SC2086
    check_wipes "$BUILD/bin/login$suffix" $AUTH_WIPES "main:1"
    # shellcheck disable=SC2086
    check_wipes "$BUILD/bin/passwd$suffix" $AUTH_WIPES "verify_old_password|main:1" \
        "main:1"
    # shellcheck disable=SC2086
    check_wipes "$BUILD/bin/slopuser$suffix" $AUTH_WIPES "command_passwd|main:1"
done

# D-083: the installed account tools carry no test-only hook; the check the build runs
# on them must also find the hooks in the test builds, or it proves nothing.
for suffix in $suffixes; do
    [ "$suffix" = regular ] && suffix=
    for name in login$suffix passwd$suffix slopuser$suffix; do
        if ! scripts/check-no-test-hooks.sh "$BUILD/bin/$name" >>"$log" 2>&1; then
            fail "$name contains a test-only hook (or is missing)"
        fi
    done
done
for suffix in $suffixes; do
    [ "$suffix" = regular ] && suffix=
    for name in slopuser-test$suffix passwd-test$suffix; do
        scripts/check-no-test-hooks.sh "$BUILD/bin/$name" >>"$log" 2>&1
        status=$?
        if [ "$status" -ne 1 ]; then
            fail "the test-hook check did not find the hooks in $name (status $status)"
        fi
    done
done

if [ "$failures" -eq 0 ]; then
    result=PASS
else
    result=FAIL
fi

{
    echo "test: password hash and lock convention (Stage 6 #5b)"
    echo "when: $stamp"
    echo "binary: $BIN"
    echo "checks: fixed PBKDF2 vector, malformed hashes, lock prefixes, hash round trip, line reader, wiped output buffers, slop_wipe calls in login/passwd/slopuser (builds: $builds), no test-only hooks in them and the hooks found in the test builds"
    echo "result: $result"
    echo "log: $log"
} >"$report"

if [ "$failures" -ne 0 ]; then
    echo "slopuser-auth-test: FAIL ($failures problem(s)); report: $report" >&2
    exit 1
fi
echo "slopuser-auth-test: PASS; report: $report"
exit 0
