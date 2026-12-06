#!/bin/sh
# Stage 6 #5b: passwd on a scratch /etc. Covers old-password authentication, the
# real-uid check, locked accounts, unsafe shadow files, the setuid refusal and the
# privilege-drop failure paths. The test binary never touches the host's /etc.
set -u

root=$(CDPATH= cd -- "$(dirname -- "$0")/../.." && pwd)
cd "$root" || exit 1

BUILD=${BUILD:-build}
case "$BUILD" in
    /*) ;;
    *) BUILD="$root/$BUILD" ;;
esac

BIN=${PASSWD_TEST_BIN:-$BUILD/bin/passwd-test}
AUTH=$BUILD/bin/slopuser-auth-test
PROD=${PROD:-$BUILD/bin/passwd}
# One scratch directory per test binary (passwd-test, passwd-test-ubsan), so make -j
# can run both variants at once (#68).
SCRATCH=$BUILD/test/$(basename "$BIN")
ETC=$SCRATCH/etc
REPORTS=$BUILD/reports
LOGS=$BUILD/logs
stamp=$(date -u +%Y%m%dT%H%M%SZ)-$$
report="$REPORTS/passwd-$stamp.txt"
log="$LOGS/passwd-$stamp.log"
failures=0

ALICE='$pbkdf2-sha256$600000$101112131415161718191a1b1c1d1e1f$101f52e78644f2f6047053c8bcfc635d0219c8b4fcd08cba0d435a49d0337dd2'
ROOT='$pbkdf2-sha256$600000$000102030405060708090a0b0c0d0e0f$cfeb644c6c843e330cd35b9c5499c988df8d6ac40bc47d077fa9b90cb8e49fd1'
LOCKED='$pbkdf2-sha256$600000$202122232425262728292a2b2c2d2e2f$bd6fc9d79e5a9af593730578e914c1dac1374b1e8d7f20644509138d40870f6c'

mkdir -p "$REPORTS" "$LOGS" || exit 1
: >"$log"
rm -rf "$SCRATCH" || exit 1
mkdir -p "$ETC/home/alice" "$ETC/home/locked" || exit 1

fail() {
    echo "passwd-test: FAIL: $*" >&2
    echo "FAIL: $*" >>"$log"
    failures=$((failures + 1))
}

skip() {
    echo "passwd-test: SKIP: $*"
    echo "SKIP: $*" >>"$log"
}

reset_database() {
    printf 'root:x:0:0:root:/root:/bin/slopsh\n' >"$ETC/passwd"
    printf 'alice:x:1000:1000:Alice:/home/alice:/bin/slopsh\n' >>"$ETC/passwd"
    printf 'locked:x:1001:1001:Locked:/home/locked:/bin/slopsh\n' >>"$ETC/passwd"
    printf 'root:x:0:\nalice:x:1000:\nlocked:x:1001:\n' >"$ETC/group"
    printf 'root:%s:19000:0:99999:7:::\n' "$ROOT" >"$ETC/shadow"
    printf 'alice:%s:19000:0:99999:7:::\n' "$ALICE" >>"$ETC/shadow"
    printf 'locked:!%s:19000:0:99999:7:::\n' "$LOCKED" >>"$ETC/shadow"
    chmod 0644 "$ETC/passwd" "$ETC/group"
    chmod 0600 "$ETC/shadow"
}

hash_of() {
    awk -F: -v name="$1" '$1 == name { print $2 }' "$ETC/shadow"
}

expect_password() {
    name=$1
    password=$2
    if ! "$AUTH" verify "$(hash_of "$name")" "$password" >>"$log" 2>&1; then
        fail "$name does not accept the expected password"
    fi
}

run_root() {
    "$BIN" --root "$ETC" --uid 0 --euid 0 "$@" >>"$log" 2>&1
}

run_user() {
    "$BIN" --root "$ETC" --uid 1000 --euid 0 "$@" >>"$log" 2>&1
}

reset_database
original_owner=$(stat -c %u:%g "$ETC/shadow")
# Use a group different from the process's egid when a supplementary group exists,
# so the ownership-preservation assertion fails on the old code. Root may give the
# file any other gid (D-087).
if [ "$(id -u)" -eq 0 ]; then
    alt_group=$(awk -v primary="$(id -g)" 'BEGIN { print (primary == 1 ? 2 : 1) }')
else
    alt_group=$(id -G | tr ' ' '\n' | awk -v primary="$(id -g)" '$1 != primary { print; exit }')
fi
if [ -n "$alt_group" ] && chgrp "$alt_group" "$ETC/shadow" 2>/dev/null; then
    original_owner=$(stat -c %u:%g "$ETC/shadow")
fi

# The production binary without its setuid mode must refuse a non-root caller.
if [ "$(id -u)" -ne 0 ]; then
    if "$PROD" >>"$log" 2>&1; then
        fail "production passwd accepted a non-root caller without setuid"
    elif ! grep -q 'must be setuid root' "$log"; then
        fail "production passwd refused for the wrong reason"
    fi
else
    # As root the production binary would change the host's /etc/shadow: never run it.
    skip "production setuid refusal (running as root)"
fi

# Wrong old password: no write, no success message.
before=$(hash_of alice)
if printf 'wrong\nnewsecret\nnewsecret\n' | run_user alice; then
    fail "a wrong old password was accepted"
fi
if [ "$(hash_of alice)" != "$before" ]; then
    fail "a wrong old password changed the shadow entry"
fi
if ! grep -q 'authentication failure' "$log"; then
    fail "a wrong old password did not report authentication failure"
fi

# Correct old password, atomic write and mode 0600.
if ! printf 'secret\nnewsecret\nnewsecret\n' | run_user alice; then
    fail "changing the own password with the correct old password failed"
fi
expect_password alice newsecret
if [ "$(stat -c %a "$ETC/shadow")" != 600 ]; then
    fail "shadow is not mode 0600 after the write"
fi
if [ "$(stat -c %u:%g "$ETC/shadow")" != "$original_owner" ]; then
    fail "shadow ownership changed after the write: $(stat -c %u:%g "$ETC/shadow")"
fi
if find "$ETC" -name 'shadow.tmp.*' | grep -q .; then
    fail "a temporary shadow file was left behind"
fi

# The old password no longer works.
if printf 'secret\nother\nother\n' | run_user alice; then
    fail "the old password still authenticates after the change"
fi

# Cross-user attempt: only root may change another account.
root_before=$(hash_of root)
if printf 'secret\nother\nother\n' | run_user root; then
    fail "a non-root caller changed root's password"
fi
if [ "$(hash_of root)" != "$root_before" ]; then
    fail "a rejected cross-user attempt changed root's shadow entry"
fi
if ! grep -q 'only root may change' "$log"; then
    fail "a cross-user attempt was refused without the expected message"
fi

# Root changes another password without the old one.
if ! printf 'rootset\nrootset\n' | run_root alice; then
    fail "root could not change another user's password"
fi
expect_password alice rootset

# A locked account refuses a non-root change even with the right password.
reset_database
awk -F: -v hash="!$ALICE" 'BEGIN { OFS=":" } $1 == "alice" { $2 = hash } { print }' \
    "$ETC/shadow" >"$ETC/shadow.new" && mv "$ETC/shadow.new" "$ETC/shadow"
chmod 0600 "$ETC/shadow"
if printf 'secret\nother\nother\n' | run_user alice; then
    fail "a locked account accepted a password change"
fi
if ! grep -q 'locked' "$log"; then
    fail "a locked account was refused without the expected message"
fi
reset_database

# Symlinked, hard-linked, writable and unreadable shadow files are refused.
mv "$ETC/shadow" "$ETC/shadow.real"
ln -s shadow.real "$ETC/shadow"
if printf 'new\nnew\n' | run_root alice; then
    fail "a symlinked shadow file was accepted"
fi
rm -f "$ETC/shadow"
mv "$ETC/shadow.real" "$ETC/shadow"

ln "$ETC/shadow" "$ETC/shadow.second"
if printf 'new\nnew\n' | run_root alice; then
    fail "a hard-linked shadow file was accepted"
fi
rm -f "$ETC/shadow.second"

chmod 0666 "$ETC/shadow"
if printf 'new\nnew\n' | run_root alice; then
    fail "a group/world-writable shadow file was accepted"
fi
chmod 0600 "$ETC/shadow"

if [ "$(id -u)" -ne 0 ]; then
    chmod 0000 "$ETC/shadow"
    if printf 'new\nnew\n' | run_root alice; then
        fail "an unreadable shadow file was accepted"
    fi
    chmod 0600 "$ETC/shadow"
else
    skip "unreadable shadow file (root reads a mode-0000 file)"
fi

# A missing account is "does not exist", never an errno text such as "Success" or
# "No such file or directory" (POSIX not-found leaves errno alone, D-075).
reset_database
if printf 'new\nnew\n' | "$BIN" --root "$ETC" --uid 0 --euid 0 ghost \
        >"$SCRATCH/ghost.out" 2>&1; then
    fail "passwd for a missing user was accepted"
fi
cat "$SCRATCH/ghost.out" >>"$log"
if ! grep -q '^passwd: the user ghost does not exist$' "$SCRATCH/ghost.out"; then
    fail "a missing user was not reported as not existing: $(cat "$SCRATCH/ghost.out")"
fi
if "$BIN" --root "$ETC" --uid 4242 --euid 0 </dev/null \
        >"$SCRATCH/nouid.out" 2>&1; then
    fail "passwd for a uid without an account was accepted"
fi
cat "$SCRATCH/nouid.out" >>"$log"
if ! grep -q '^passwd: the account for uid 4242 does not exist$' \
        "$SCRATCH/nouid.out"; then
    fail "a uid without an account was not reported as such: $(cat "$SCRATCH/nouid.out")"
fi

# A malformed line anywhere fails the lookup closed.
reset_database
printf 'corrupt-line\n' >>"$ETC/shadow"
if printf 'new\nnew\n' | run_root alice; then
    fail "a corrupt shadow file was accepted"
fi
reset_database

# Every privilege-drop stage is checked; the test build injects the failure.
for stage in setgroups setgid setuid; do
    reset_database
    if printf 'secret\nother\nother\n' |
        run_user --fail-drop "$stage" alice; then
        fail "a $stage failure was ignored"
    fi
    if ! grep -q 'cannot drop privileges' "$log"; then
        fail "a $stage failure did not report the failed drop"
    fi
done
reset_database

# Closed standard descriptors: a setuid caller can close fd 1/2 so the lock file or a
# database file takes that number. Prompts and diagnostics must not land in it, and
# the change must still work.
for closed in 2 1 12; do
    reset_database
    rm -f "$ETC/.slopuser.lock"
    case "$closed" in
        2) printf 'secret\nfd-new\nfd-new\n' |
               "$BIN" --root "$ETC" --uid 1000 --euid 0 alice >>"$log" 2>&- ;;
        1) printf 'secret\nfd-new\nfd-new\n' |
               "$BIN" --root "$ETC" --uid 1000 --euid 0 alice >&- 2>>"$log" ;;
        12) printf 'secret\nfd-new\nfd-new\n' |
               "$BIN" --root "$ETC" --uid 1000 --euid 0 alice >&- 2>&- ;;
    esac
    status=$?
    if [ -s "$ETC/.slopuser.lock" ]; then
        fail "with fd $closed closed, output was written into the lock file"
    fi
    if [ "$status" -ne 0 ]; then
        fail "with fd $closed closed, passwd failed (status $status)"
    else
        expect_password alice fd-new
    fi
done
reset_database

if [ "$failures" -eq 0 ]; then
    result=PASS
else
    result=FAIL
fi

{
    echo "test: passwd on a scratch /etc (Stage 6 #5b)"
    echo "when: $stamp"
    echo "root: $ETC"
    echo "checks: setuid refusal, wrong/correct old password, atomic mode-0600 write, old-password revocation, cross-user refusal, root change, locked account, symlink/hard-link/mode/unreadable/corrupt shadow, setgroups/setgid/setuid failure injection, closed stdout/stderr"
    echo "result: $result"
    echo "log: $log"
} >"$report"

if [ "$failures" -ne 0 ]; then
    echo "passwd-test: FAIL ($failures problem(s)); report: $report" >&2
    exit 1
fi
echo "passwd-test: PASS; report: $report"
exit 0
