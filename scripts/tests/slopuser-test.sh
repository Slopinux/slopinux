#!/bin/sh
# Stage 6 #3: slopuser account administration against a scratch /etc under build/.
set -u

root=$(CDPATH= cd -- "$(dirname -- "$0")/../.." && pwd)
cd "$root" || exit 1

BUILD=${BUILD:-build}
case "$BUILD" in
    /*) ;;
    *) BUILD="$root/$BUILD" ;;
esac

BIN=$BUILD/bin/slopuser-test
PROD=$BUILD/bin/slopuser
ETC=$BUILD/test/slopuser/etc
REPORTS=$BUILD/reports
LOGS=$BUILD/logs
stamp=$(date -u +%Y%m%dT%H%M%SZ)-$$
report="$REPORTS/slopuser-$stamp.txt"
log="$LOGS/slopuser-$stamp.log"
failures=0

mkdir -p "$REPORTS" "$LOGS" || exit 1
: >"$log"

fail() {
    echo "slopuser-test: FAIL: $*" >&2
    echo "FAIL: $*" >>"$log"
    failures=$((failures + 1))
}

rm -rf "$BUILD/test/slopuser" || exit 1
mkdir -p "$ETC/home" || exit 1
printf 'root:x:0:0:root:/root:/bin/sh\n' >"$ETC/passwd"
printf 'root:x:0:\n' >"$ETC/group"
printf 'root:!:19000:0:99999:7:::\n' >"$ETC/shadow"
chmod 0644 "$ETC/passwd" "$ETC/group"
chmod 0600 "$ETC/shadow"

run() {
    "$BIN" --root "$ETC" "$@" >>"$log" 2>&1
}

expect_ok() {
    if ! "$@"; then
        fail "command failed: $*"
    fi
}

if ! run add alice; then
    fail "add alice"
fi
expect_ok grep -q '^alice:x:1000:1000:alice:' "$ETC/passwd"
expect_ok grep -q '^alice:x:1000:$' "$ETC/group"
expect_ok grep -q '^alice:!:19000:' "$ETC/shadow"
expect_ok test -d "$ETC/home/alice"

if run add alice; then
    fail "duplicate user was accepted"
fi

printf 'secret\nsecret\n' | run passwd alice || fail "passwd alice"
expect_ok grep -qF 'alice:$pbkdf2-sha256$600000$' "$ETC/shadow"
printf 'wrong\nother\n' | run passwd alice && fail "mismatched passwords were accepted"

if run lock alice; then
    expect_ok grep -qF 'alice:!$pbkdf2-sha256$600000$' "$ETC/shadow"
else
    fail "lock alice"
fi
if run lock alice; then
    fail "double lock was accepted"
fi
if run unlock alice; then
    expect_ok grep -qF 'alice:$pbkdf2-sha256$600000$' "$ETC/shadow"
else
    fail "unlock alice"
fi
if run unlock alice; then
    fail "double unlock was accepted"
fi

if run groupadd staff 200; then
    expect_ok grep -q '^staff:x:200:$' "$ETC/group"
else
    fail "groupadd staff"
fi
if run groupadd staff 201; then
    fail "duplicate group was accepted"
fi
if run groupdel staff; then
    expect_ok test -z "$(grep '^staff:' "$ETC/group")"
else
    fail "groupdel staff"
fi

if run del alice; then
    expect_ok test -z "$(grep '^alice:' "$ETC/passwd" "$ETC/shadow")"
else
    fail "del alice"
fi
if run del root; then
    fail "root deletion was accepted"
fi
if run groupdel root; then
    fail "root group deletion was accepted"
fi

# A newly added user has no hash; unlocking must not create a passwordless entry.
if ! run add bob; then
    fail "add bob"
fi
if run unlock bob; then
    fail "unlock of a passwordless user was accepted"
fi
if run del bob; then :; else fail "del bob"; fi

if run add clone 0 0; then
    fail "duplicate uid/gid were accepted"
fi
if run passwd ghost <<EOF
secret
secret
EOF
then
    fail "passwd for a missing user was accepted"
fi

expect_ok test "$(stat -c %a "$ETC/passwd")" = 644
expect_ok test "$(stat -c %a "$ETC/group")" = 644
expect_ok test "$(stat -c %a "$ETC/shadow")" = 600
expect_ok test "$(stat -c %a "$ETC/.slopuser.lock")" = 600

# A read-only /etc must fail without leaving a partial entry.
chmod 0555 "$ETC"
if run add charlie; then
    fail "add succeeded on a read-only database"
fi
chmod 0755 "$ETC"
if grep -q '^charlie:' "$ETC/passwd"; then
    fail "read-only add left a passwd entry"
fi

# The production binary must refuse a non-root caller without touching /etc.
if [ ! -x "$PROD" ]; then
    fail "production slopuser is missing"
elif [ "$(id -u)" -ne 0 ]; then
    output=$("$PROD" add nobody 2>&1) && fail "production slopuser accepted a non-root caller"
    case "$output" in
        *"must be run as root"*) ;;
        *) fail "production slopuser did not report the root check: $output" ;;
    esac
else
    echo "slopuser-test: SKIP production non-root check (running as root)" >>"$log"
fi

if [ "$failures" -eq 0 ]; then
    result=PASS
else
    result=FAIL
fi

{
    echo "test: slopuser account administration"
    echo "when: $stamp"
    echo "root: $ETC"
    echo "result: $result"
    echo "log: $log"
} >"$report"

if [ "$failures" -ne 0 ]; then
    echo "slopuser-test: FAIL ($failures problem(s)); report: $report" >&2
    exit 1
fi
echo "slopuser-test: PASS; report: $report"
exit 0
