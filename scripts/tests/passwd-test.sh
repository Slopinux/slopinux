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
unset SLOPUSER_TEST_AGING_DAY

# Limits in seconds (D-081): STEP_LIMIT for a step that computes one password hash or
# waits for the lock, STOP_LIMIT for the two hashes before the test build stops itself
# under the lock. The slopcc build's target passes its own: its code is not optimised
# (Stage 8 #14j, D-149).
STEP_LIMIT=${PASSWD_TEST_STEP_LIMIT:-15}
STOP_LIMIT=${PASSWD_TEST_STOP_LIMIT:-20}
for limit in "$STEP_LIMIT" "$STOP_LIMIT"; do
    case "$limit" in
        *[!0-9]* | 0*)
            echo "passwd-test: PASSWD_TEST_STEP_LIMIT='$STEP_LIMIT' PASSWD_TEST_STOP_LIMIT='$STOP_LIMIT': expected positive integers" >&2
            exit 2 ;;
    esac
done

ALICE='$pbkdf2-sha256$600000$101112131415161718191a1b1c1d1e1f$101f52e78644f2f6047053c8bcfc635d0219c8b4fcd08cba0d435a49d0337dd2'
ROOT='$pbkdf2-sha256$600000$000102030405060708090a0b0c0d0e0f$cfeb644c6c843e330cd35b9c5499c988df8d6ac40bc47d077fa9b90cb8e49fd1'
LOCKED='$pbkdf2-sha256$600000$202122232425262728292a2b2c2d2e2f$bd6fc9d79e5a9af593730578e914c1dac1374b1e8d7f20644509138d40870f6c'

mkdir -p "$REPORTS" "$LOGS" || exit 1
: >"$log"
rm -rf "$SCRATCH" || exit 1
mkdir -p "$ETC/home/alice" "$ETC/home/locked" "$ETC/home/expired" \
    "$ETC/home/inactive" || exit 1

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
    rm -f "$ETC/.slopuser.attempts"
    printf 'root:x:0:0:root:/root:/bin/slopsh\n' >"$ETC/passwd"
    printf 'alice:x:1000:1000:Alice:/home/alice:/bin/slopsh\n' >>"$ETC/passwd"
    printf 'locked:x:1001:1001:Locked:/home/locked:/bin/slopsh\n' >>"$ETC/passwd"
    printf 'expired:x:1002:1002:Expired:/home/expired:/bin/slopsh\n' >>"$ETC/passwd"
    printf 'inactive:x:1003:1003:Inactive:/home/inactive:/bin/slopsh\n' >>"$ETC/passwd"
    printf 'root:x:0:\nalice:x:1000:\nlocked:x:1001:\nexpired:x:1002:\ninactive:x:1003:\n' \
        >"$ETC/group"
    printf 'root:%s:19000:0:99999:7:::\n' "$ROOT" >"$ETC/shadow"
    printf 'alice:%s:19000:0:99999:7:::\n' "$ALICE" >>"$ETC/shadow"
    printf 'locked:!%s:19000:0:99999:7:::\n' "$LOCKED" >>"$ETC/shadow"
    # Shadow aging fields: expired has sp_expire=19001 (in the past); inactive has
    # sp_lstchg=19000, sp_max=0 and sp_inact=1 (deadline 19001, also in the past).
    printf 'expired:%s:19000:0:99999:7::19001:\n' "$ALICE" >>"$ETC/shadow"
    printf 'inactive:%s:19000:0:0:7:1::\n' "$ALICE" >>"$ETC/shadow"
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

# A process that holds the slopuser lock until the release file appears (at most four
# times STEP_LIMIT, 60 s by default, so that it outlives the steps that wait for it).
start_holder() {
    rm -f "$SCRATCH/holder.ready" "$SCRATCH/holder.release"
    python3 - "$ETC/.slopuser.lock" "$SCRATCH/holder.ready" "$SCRATCH/holder.release" \
        $((STEP_LIMIT * 4)) <<'PY' &
import fcntl
import os
import sys
import time

lock = open(sys.argv[1], "a+")
fcntl.flock(lock, fcntl.LOCK_EX)
open(sys.argv[2], "w").close()
deadline = time.monotonic() + int(sys.argv[4])
while not os.path.exists(sys.argv[3]) and time.monotonic() < deadline:
    time.sleep(0.05)
PY
    holder=$!
    tries=0
    while [ ! -e "$SCRATCH/holder.ready" ] && [ "$tries" -lt 200 ]; do
        sleep 0.05
        tries=$((tries + 1))
    done
    [ -e "$SCRATCH/holder.ready" ]
}

stop_holder() {
    : >"$SCRATCH/holder.release"
    wait "$holder" 2>/dev/null
}

# wait_for_text FILE TEXT SECONDS
wait_for_text() {
    tries=0
    while ! grep -qF "$2" "$1" 2>/dev/null; do
        if [ "$tries" -ge $(($3 * 20)) ]; then
            return 1
        fi
        sleep 0.05
        tries=$((tries + 1))
    done
}

# state_of PID: the process state letter from /proc (T = stopped), empty when gone.
state_of() {
    awk '{ print $3 }' "/proc/$1/stat" 2>/dev/null
}

# wait_for_state PID LETTER: wait up to STOP_LIMIT seconds for the state letter in /proc/PID/stat.
wait_for_state() {
    tries=0
    while [ "$(state_of "$1")" != "$2" ] && [ "$tries" -lt $((STOP_LIMIT * 20)) ]; do
        sleep 0.05
        tries=$((tries + 1))
    done
    [ "$(state_of "$1")" = "$2" ]
}

# start_stopped_at STAGE OLD NEW: a passwd for alice that stops itself at STAGE
# with the test build's SLOPUSER_TEST_STOP_AT.
start_stopped_at() {
    stage=$1
    old=$2
    new=$3
    printf '%s\n%s\n%s\n' "$old" "$new" "$new" |
        SLOPUSER_TEST_STOP_AT="$stage" "$BIN" --root "$ETC" --uid 1000 --euid 0 \
            alice >>"$log" 2>&1 &
    stopped=$!
    wait_for_state "$stopped" T
}

reset_database
# The shadow file gets a group other than the process's egid, so a writer that does
# not copy the owner (a new file gets the egid) fails the ownership assertion below.
# A supplementary group serves; root may use any other gid (D-087). Without either the check
# would prove nothing, so it fails instead of passing silently (D-083).
if [ "$(id -u)" -eq 0 ]; then
    alt_group=$(awk -v primary="$(id -g)" 'BEGIN { print (primary == 1 ? 2 : 1) }')
else
    alt_group=$(id -G | tr ' ' '\n' | awk -v primary="$(id -g)" '$1 != primary { print; exit }')
fi
if [ -z "$alt_group" ]; then
    fail "the ownership check needs the test user in a supplementary group (id -G: $(id -G)); make check-env names this requirement (D-083)"
elif ! chgrp "$alt_group" "$ETC/shadow"; then
    fail "cannot give the scratch shadow file the group $alt_group"
fi
original_owner=$(stat -c %u:%g "$ETC/shadow")
case "$original_owner" in
    *:"$(id -g)") fail "the scratch shadow file still has the primary group" ;;
esac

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

# Issue #142: an account that login treats as expired or inactive must not change
# its password as a non-root caller. A wrong old password still reports only an
# authentication failure (no account state before authentication); the right old
# password is refused after verification, leaving the hash, mode and /etc without
# changes. Root may still reset the account so an administrator can renew it.
reset_database
expired_before=$(hash_of expired)
expired_mode=$(stat -c %a "$ETC/shadow")
: >"$SCRATCH/expired-wrong.out"
if printf 'wrong\nnewsecret\nnewsecret\n' |
        "$BIN" --root "$ETC" --uid 1002 --euid 0 expired \
            >"$SCRATCH/expired-wrong.out" 2>&1; then
    fail "an expired account accepted a wrong old password"
fi
cat "$SCRATCH/expired-wrong.out" >>"$log"
if ! grep -q 'authentication failure' "$SCRATCH/expired-wrong.out"; then
    fail "an expired account with a wrong old password did not report authentication failure"
fi
if grep -Eq 'account expired|password inactive|may not change its password' \
        "$SCRATCH/expired-wrong.out"; then
    fail "a wrong old password revealed the expired account's state: $(cat "$SCRATCH/expired-wrong.out")"
fi
if [ "$(hash_of expired)" != "$expired_before" ] ||
        [ "$(stat -c %a "$ETC/shadow")" != "$expired_mode" ]; then
    fail "a wrong old password changed an expired account's shadow entry"
fi
if find "$ETC" -name 'shadow.tmp.*' | grep -q .; then
    fail "a wrong old password on an expired account left a temporary shadow file"
fi

: >"$SCRATCH/expired-refused.out"
if printf 'secret\nnewsecret\nnewsecret\n' |
        "$BIN" --root "$ETC" --uid 1002 --euid 0 expired \
            >"$SCRATCH/expired-refused.out" 2>&1; then
    fail "an expired account changed its password with the correct old password"
fi
cat "$SCRATCH/expired-refused.out" >>"$log"
if ! grep -qF 'passwd: the account expired may not change its password: account expired' \
        "$SCRATCH/expired-refused.out"; then
    fail "an expired account's refusal did not name its state: $(cat "$SCRATCH/expired-refused.out")"
fi
if [ "$(hash_of expired)" != "$expired_before" ] ||
        [ "$(stat -c %a "$ETC/shadow")" != "$expired_mode" ]; then
    fail "an expired account's refused change altered the shadow entry"
fi
if find "$ETC" -name 'shadow.tmp.*' | grep -q .; then
    fail "an expired account's refused change left a temporary shadow file"
fi
expect_password expired secret
if ! printf 'rootset\nrootset\n' | run_root expired; then
    fail "root could not reset an expired account's password"
fi
expect_password expired rootset
if [ "$(stat -c %a "$ETC/shadow")" != 600 ] ||
        find "$ETC" -name 'shadow.tmp.*' | grep -q .; then
    fail "root's reset of an expired account left the wrong shadow mode or temporary file"
fi

reset_database
inactive_before=$(hash_of inactive)
inactive_mode=$(stat -c %a "$ETC/shadow")
: >"$SCRATCH/inactive-wrong.out"
if printf 'wrong\nnewsecret\nnewsecret\n' |
        "$BIN" --root "$ETC" --uid 1003 --euid 0 inactive \
            >"$SCRATCH/inactive-wrong.out" 2>&1; then
    fail "an inactive account accepted a wrong old password"
fi
cat "$SCRATCH/inactive-wrong.out" >>"$log"
if ! grep -q 'authentication failure' "$SCRATCH/inactive-wrong.out"; then
    fail "an inactive account with a wrong old password did not report authentication failure"
fi
if grep -Eq 'account expired|password inactive|may not change its password' \
        "$SCRATCH/inactive-wrong.out"; then
    fail "a wrong old password revealed the inactive account's state: $(cat "$SCRATCH/inactive-wrong.out")"
fi
if [ "$(hash_of inactive)" != "$inactive_before" ] ||
        [ "$(stat -c %a "$ETC/shadow")" != "$inactive_mode" ]; then
    fail "a wrong old password changed an inactive account's shadow entry"
fi
if find "$ETC" -name 'shadow.tmp.*' | grep -q .; then
    fail "a wrong old password on an inactive account left a temporary shadow file"
fi

: >"$SCRATCH/inactive-refused.out"
if printf 'secret\nnewsecret\nnewsecret\n' |
        "$BIN" --root "$ETC" --uid 1003 --euid 0 inactive \
            >"$SCRATCH/inactive-refused.out" 2>&1; then
    fail "an inactive account changed its password with the correct old password"
fi
cat "$SCRATCH/inactive-refused.out" >>"$log"
if ! grep -qF 'passwd: the account inactive may not change its password: password inactive' \
        "$SCRATCH/inactive-refused.out"; then
    fail "an inactive account's refusal did not name its state: $(cat "$SCRATCH/inactive-refused.out")"
fi
if [ "$(hash_of inactive)" != "$inactive_before" ] ||
        [ "$(stat -c %a "$ETC/shadow")" != "$inactive_mode" ]; then
    fail "an inactive account's refused change altered the shadow entry"
fi
if find "$ETC" -name 'shadow.tmp.*' | grep -q .; then
    fail "an inactive account's refused change left a temporary shadow file"
fi
expect_password inactive secret
# Pin only shadow aging, including the write, across slow password hashes.
# Day 20000 is Alice's last eligible day. At midnight the same entry must
# be refused, as happened when CI crossed UTC midnight (#440).
export SLOPUSER_TEST_AGING_DAY=20000
if ! printf 'rootset\nrootset\n' | run_root inactive; then
    fail "root could not reset an inactive account's password"
fi
expect_password inactive rootset
today=$SLOPUSER_TEST_AGING_DAY
actual=$(awk -F: '$1=="inactive"{print $3}' "$ETC/shadow")
if [ "$actual" != "$today" ]; then
    fail "inactive reset: expected day $today, got $actual"
fi
if ! printf 'rootset\nfresh\nfresh\n' | "$BIN" --root "$ETC" --uid 1003 --euid 0 inactive >>"$log" 2>&1; then
    fail "reset did not reactivate inactive"
fi
awk -F: -v day="$today" 'BEGIN { OFS=":" } $1=="alice" { $3=day-1; $5=1; $7=1 } {print}' \
    "$ETC/shadow" >"$ETC/shadow.new" && cat "$ETC/shadow.new" >"$ETC/shadow"
cp "$ETC/shadow" "$SCRATCH/before-deadline" || exit 1
if printf 'secret\nrenewed\nrenewed\n' | SLOPUSER_TEST_AGING_DAY=20001 \
        "$BIN" --root "$ETC" --uid 1000 --euid 0 alice >"$SCRATCH/deadline.out" 2>&1 ||
        ! grep -qF 'the account alice may not change its password: password inactive' "$SCRATCH/deadline.out" ||
        ! cmp -s "$ETC/shadow" "$SCRATCH/before-deadline"; then
    fail "alice must be refused without a shadow change at the day 20001 deadline"
fi
if ! printf 'secret\nrenewed\nrenewed\n' | run_user alice; then
    fail "alice renewal failed on day $today before the day 20001 deadline"
elif ! grep -q "^alice:[^:]*:$today:0:1:7:1::" "$ETC/shadow"; then
    actual=$(awk -F: '$1=="alice"{print $3}' "$ETC/shadow")
    fail "alice renewal: expected day $today and aging 0:1:7:1::, got day $actual"
fi
unset SLOPUSER_TEST_AGING_DAY
if [ "$(stat -c %a "$ETC/shadow")" != 600 ] ||
        find "$ETC" -name 'shadow.tmp.*' | grep -q .; then
    fail "root's reset of an inactive account left the wrong shadow mode or temporary file"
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
# The diagnostic names the file and line of the damage (D-077).
if ! grep -qF "passwd: cannot look up the shadow entry for alice: $ETC/shadow:6: expected 9 colon-separated fields" \
        "$log"; then
    fail "a corrupt shadow file was not reported as FILE:LINE"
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

# D-083/issue #119: every password is read before the lock is taken. A passwd stopped
# by its caller at the first prompt holds no lock (another change succeeds and the
# shadow is unchanged), and SIGCONT with the buffered input completes the change.
reset_database
rm -f "$ETC/.slopuser.lock" "$SCRATCH/stdin.fifo"
mkfifo "$SCRATCH/stdin.fifo" || exit 1
# Hold the FIFO open for writing without ever writing, so the reader just waits.
exec 7<>"$SCRATCH/stdin.fifo"
: >"$SCRATCH/prompt.err"
"$BIN" --root "$ETC" --uid 1000 --euid 0 alice <"$SCRATCH/stdin.fifo" \
    >/dev/null 2>"$SCRATCH/prompt.err" &
prompting=$!
if ! wait_for_text "$SCRATCH/prompt.err" 'Current password: ' 10; then
    fail "passwd did not reach its first prompt"
fi
if ! kill -STOP "$prompting" 2>/dev/null || ! wait_for_state "$prompting" T; then
    fail "the caller could not stop passwd at its first prompt (state $(state_of "$prompting"))"
else
    if ! printf 'other\nother\n' |
            SLOPUSER_TEST_LOCK_WAIT=5 timeout "$STEP_LIMIT" "$BIN" --root "$ETC" --uid 0 --euid 0 \
                locked >>"$log" 2>&1; then
        fail "a passwd stopped at its prompt blocked another password change"
    elif [ "$(hash_of locked)" = "!$LOCKED" ]; then
        fail "the second password change did not write the shadow file"
    fi
    if [ "$(hash_of alice)" != "$ALICE" ]; then
        fail "the shadow entry changed while passwd was stopped at its prompt"
    fi
    if find "$ETC" -name 'shadow.tmp.*' | grep -q .; then
        fail "a passwd stopped at its prompt left a temporary file"
    fi
    kill -CONT "$prompting" 2>/dev/null
    printf 'secret\npromptpass\npromptpass\n' >&7
    wait "$prompting"
    status=$?
    if [ "$status" -ne 0 ]; then
        fail "a continued passwd at its prompt failed (status $status)"
    fi
    expect_password alice promptpass
    if find "$ETC" -name 'shadow.tmp.*' | grep -q .; then
        fail "a continued passwd at its prompt left a temporary file"
    fi
fi
if [ -n "$(state_of "$prompting")" ]; then
    kill -KILL "$prompting" 2>/dev/null
fi
wait "$prompting" 2>/dev/null
exec 7>&-
rm -f "$SCRATCH/stdin.fifo"

# The caller can also SIGKILL its passwd stopped at the prompt: the shadow is
# unchanged, no temporary file exists and the lock is free.
reset_database
rm -f "$SCRATCH/stdin.fifo"
mkfifo "$SCRATCH/stdin.fifo" || exit 1
exec 7<>"$SCRATCH/stdin.fifo"
: >"$SCRATCH/promptkill.err"
"$BIN" --root "$ETC" --uid 1000 --euid 0 alice <"$SCRATCH/stdin.fifo" \
    >/dev/null 2>"$SCRATCH/promptkill.err" &
prompting=$!
if ! wait_for_text "$SCRATCH/promptkill.err" 'Current password: ' 10; then
    fail "passwd did not reach its first prompt for the kill test"
elif ! kill -STOP "$prompting" 2>/dev/null ||
        ! wait_for_state "$prompting" T; then
    fail "the caller could not stop passwd at its first prompt for the kill test"
else
    kill -KILL "$prompting" 2>/dev/null
    wait "$prompting"
    status=$?
    if [ "$status" -ne 137 ]; then
        fail "the caller could not kill its prompt-stopped passwd (status $status)"
    fi
    if [ "$(hash_of alice)" != "$ALICE" ]; then
        fail "a prompt-stopped passwd changed the shadow entry when killed"
    fi
    if find "$ETC" -name 'shadow.tmp.*' | grep -q .; then
        fail "a prompt-stopped passwd left a temporary file when killed"
    fi
fi
if [ -n "$(state_of "$prompting")" ]; then
    kill -KILL "$prompting" 2>/dev/null
fi
wait "$prompting" 2>/dev/null
exec 7>&-
rm -f "$SCRATCH/stdin.fifo"
reset_database

# A lock that stays held makes passwd give up with a clear message instead of waiting
# forever, and nothing is written.
reset_database
if ! start_holder; then
    fail "the lock-holder process did not start"
else
    before=$(hash_of alice)
    printf 'rootset\nrootset\n' |
        SLOPUSER_TEST_LOCK_WAIT=1 timeout "$STEP_LIMIT" "$BIN" --root "$ETC" --uid 0 --euid 0 \
            alice >"$SCRATCH/busy.out" 2>&1
    status=$?
    stop_holder
    cat "$SCRATCH/busy.out" >>"$log"
    if [ "$status" -ne 1 ]; then
        fail "passwd did not give up on a held lock (status $status)"
    fi
    if ! grep -qF 'cannot lock the database: another passwd or slopuser has held the account database lock for 1 seconds' \
            "$SCRATCH/busy.out"; then
        fail "a lock timeout was not explained: $(cat "$SCRATCH/busy.out")"
    fi
    if [ "$(hash_of alice)" != "$before" ]; then
        fail "passwd wrote the shadow file without the lock"
    fi
fi

reset_database
if ! start_holder; then
    fail "expiry lock holder did not start"
else
    printf 'secret\nraced\nraced\n' |
        SLOPUSER_TEST_LOCK_WAIT=60 "$BIN" --root "$ETC" --uid 1000 --euid 0 alice \
            >>"$log" 2>"$SCRATCH/expiry.err" &
    racer=$!
    if wait_for_text "$SCRATCH/expiry.err" 'New password: ' "$STEP_LIMIT"; then
        awk -F: 'BEGIN { OFS=":" } $1=="alice" { $8=19001 } {print}' \
            "$ETC/shadow" >"$ETC/shadow.new" && cat "$ETC/shadow.new" >"$ETC/shadow"
    else
        fail "missing new password prompt during expiry race"
    fi
    stop_holder
    if wait "$racer" || ! grep -q 'account expired' "$SCRATCH/expiry.err" ||
            [ "$(hash_of alice)" != "$ALICE" ]; then
        fail "passwd did not refuse expiry under the lock"
    fi
fi

# Under the lock the stored hash is read again: if root changed it while this passwd
# waited, the old-password check no longer applies and nothing is written.
reset_database
if ! start_holder; then
    fail "the lock-holder process did not start"
else
    : >"$SCRATCH/race.err"
    printf 'secret\nraced\nraced\n' |
        SLOPUSER_TEST_LOCK_WAIT=60 "$BIN" --root "$ETC" --uid 1000 --euid 0 alice \
            >>"$log" 2>"$SCRATCH/race.err" &
    racer=$!
    if wait_for_text "$SCRATCH/race.err" 'Current password: ' 10; then
        awk -F: -v hash="$LOCKED" 'BEGIN { OFS=":" } $1 == "alice" { $2 = hash } { print }' \
            "$ETC/shadow" >"$ETC/shadow.new" && mv "$ETC/shadow.new" "$ETC/shadow"
        chmod 0600 "$ETC/shadow"
    else
        fail "passwd did not prompt while another process held the lock"
    fi
    stop_holder
    wait "$racer"
    status=$?
    cat "$SCRATCH/race.err" >>"$log"
    if [ "$status" -eq 0 ]; then
        fail "passwd overwrote a password that changed while it waited for the lock"
    fi
    if ! grep -qF 'passwd: the password of alice was changed while passwd was running; nothing was written' \
            "$SCRATCH/race.err"; then
        fail "a changed stored hash was not reported: $(cat "$SCRATCH/race.err")"
    fi
    if [ "$(hash_of alice)" != "$LOCKED" ]; then
        fail "the hash set while passwd waited was not kept"
    fi
fi

# Block a transaction diagnostic, not a prompt. Another edit must commit
# before we drain stderr, even though the first passwd is still in write(2).
for cause in changed-hash attempt-reset; do
    reset_database
    if ! python3 - "$BIN" "$ETC" "$STEP_LIMIT" "$cause" <<'PY'
import fcntl
import os
from pathlib import Path
import select
import subprocess
import sys
import time

binary, root = sys.argv[1:3]
step = int(sys.argv[3])
cause = sys.argv[4]
cmd = [binary, "--root", root, "--euid", "0", "--uid"]
read_fd, write_fd = os.pipe()
with subprocess.Popen(cmd + ["1000", "alice"], stdin=subprocess.PIPE,
                      stderr=write_fd) as child:
    try:
        child.stdin.write(b"secret\nraced\n")
        child.stdin.flush()
        prompts = b""
        while not prompts.endswith(b"Retype new password: "):
            if not select.select([read_fd], [], [], step)[0]:
                raise RuntimeError("missing final prompt")
            prompts += os.read(read_fd, 1024)
        shadow = Path(root, "shadow")
        attempts = Path(root, ".slopuser.attempts")
        if cause == "attempt-reset":
            # Verification succeeded. Only the pre-commit reset sees bad state.
            attempts.write_bytes(b"slopuser-attempts 1\nalice 0 1\n")
            attempts.chmod(0o600)
            expected = b"cannot reset the attempt state: malformed state"
        else:
            shadow.write_bytes(shadow.read_bytes().replace(b"alice:", b"alice:!", 1))
            expected = b"was changed while passwd"
        before = shadow.read_bytes()
        size = fcntl.fcntl(write_fd, fcntl.F_GETPIPE_SZ)
        if os.write(write_fd, b"x" * size) != size:
            raise RuntimeError("short pipe fill")
        child.stdin.write(b"raced\n")
        child.stdin.flush()
        syscall = Path(f"/proc/{child.pid}/syscall")
        deadline = time.monotonic() + step
        while syscall.read_text().split()[:2] != ["1", "0x2"]:  # x86_64 write(stderr)
            if child.poll() is not None or time.monotonic() >= deadline:
                raise RuntimeError("passwd did not block writing stderr")
            time.sleep(0.01)
        if shadow.read_bytes() != before:
            raise RuntimeError("failed transaction modified shadow")
        if cause == "attempt-reset":
            attempts.unlink()  # Restore valid state while stderr is still blocked.
        subprocess.run(cmd + ["0", "locked"], input=b"other\nother\n", check=True,
                       env=dict(os.environ, SLOPUSER_TEST_LOCK_WAIT="1"), timeout=step,
                       capture_output=True)
        os.close(write_fd)
        with os.fdopen(read_fd, "rb") as pipe:
            pipe.read(size)
            if child.wait(timeout=10) != 1 or expected not in pipe.read():
                raise RuntimeError(f"missing {cause} diagnostic")
    finally:
        if child.poll() is None:
            child.kill()
PY
    then
        fail "blocked passwd diagnostic regression: $cause"
    else
        expect_password locked other
    fi
done

# The milliseconds run_user alice, given the old password $1, neither computed nor waited
# for a processor: its run time without the two times the kernel counts in schedstat.
blocked_ms() {
    printf '%s\n' "$1" >"$SCRATCH/old-password"
    python3 - "$log" "$SCRATCH/old-password" "$STEP_LIMIT" \
        "$BIN" --root "$ETC" --uid 1000 --euid 0 alice <<'PY'
import os
import signal
import subprocess
import sys
import time

log, answer, limit, *command = sys.argv[1:]
signal.alarm(4 * int(limit))
with open(log, "ab") as out, open(answer, "rb") as stdin:
    started = time.monotonic_ns()
    child = subprocess.Popen(command, stdin=stdin, stdout=out, stderr=out)
    # Not reaped yet, so that its counters can still be read.
    os.waitid(os.P_PID, child.pid, os.WEXITED | os.WNOWAIT)
    elapsed = time.monotonic_ns() - started
    with open(f"/proc/{child.pid}/schedstat") as counters:
        running, waiting = map(int, counters.read().split()[:2])
    child.wait()
print((elapsed - running - waiting) // 1000000)
PY
}

# D-083: a wrong old password is reported only after a fixed two-second delay, as
# login does. The PBKDF2 check itself can take seconds under emulation or on a busy
# machine, so only blocked time counts, against a run that verifies the right old
# password and then stops at the next prompt.
reset_database
if right=$(blocked_ms secret) && wrong=$(blocked_ms wrong); then
    echo "old password: blocked $right ms for the right one, $wrong ms for a wrong one" >>"$log"
    if [ $((wrong - right)) -lt 1400 ]; then
        fail "passwd was blocked $wrong ms for a wrong old password, $right ms for the right one: no 2 s delay"
    fi
else
    fail "the delay after a wrong old password could not be measured"
fi
reset_database

# D-083: a passwd killed between writing and renaming the new shadow file leaves its
# temporary file; the next change removes it. A SIGTERM at the same point waits until
# the change is complete and the lock released, so no temporary file is left.
reset_database
printf 'secret\nkilled\nkilled\n' |
    SLOPUSER_TEST_KILL_AT=staged:shadow "$BIN" --root "$ETC" --uid 1000 --euid 0 alice \
        >>"$log" 2>&1
status=$?
if [ "$status" -ne 137 ]; then
    fail "the test seam did not kill passwd before the rename (status $status)"
fi
if [ "$(find "$ETC" -name 'shadow.tmp.*' | wc -l)" -ne 1 ]; then
    fail "a passwd killed before the rename did not leave its temporary file"
fi
expect_password alice secret
if ! printf 'secret\nafter\nafter\n' | run_user alice; then
    fail "the change after a killed passwd failed"
fi
expect_password alice after
if find "$ETC" -name 'shadow.tmp.*' | grep -q .; then
    fail "the next change did not remove the stale temporary shadow file"
fi
reset_database
printf 'secret\ntermed\ntermed\n' |
    SLOPUSER_TEST_TERM_AT=staged:shadow "$BIN" --root "$ETC" --uid 1000 --euid 0 alice \
        >>"$log" 2>&1
status=$?
if [ "$status" -ne 143 ]; then
    fail "a SIGTERM before the rename did not wait for the change (status $status)"
fi
expect_password alice termed
if find "$ETC" -name 'shadow.tmp.*' | grep -q .; then
    fail "a SIGTERM during the change left a temporary shadow file"
fi
reset_database

# D-083 residual (no shield since the PR #90 review), accepted by the owner
# Issue #119: simulate a root-controlled stop while holding the account lock.
# The test build stops itself at the exact transaction stages with
# SLOPUSER_TEST_STOP_AT. While stopped the flock stays held: another change gives up
# after the lock wait with a clear message and writes nothing. The caller can continue
# it (the change completes) or kill it (the kernel releases the flock; the staged file
# is removed by the next change, or the atomically renamed hash stays).

# Staged stage: stop after the shadow temp is fsynced, before the rename.
reset_database
if ! start_stopped_at staged:shadow secret stagedplain; then
    fail "passwd did not stop at staged:shadow while holding the lock (state $(state_of "$stopped"))"
    kill -KILL "$stopped" 2>/dev/null
    wait "$stopped" 2>/dev/null
else
    before=$(hash_of alice)
    printf 'rootset\nrootset\n' |
        SLOPUSER_TEST_LOCK_WAIT=1 timeout "$STEP_LIMIT" "$BIN" --root "$ETC" --uid 0 --euid 0 \
            alice >"$SCRATCH/stopped.out" 2>&1
    status=$?
    cat "$SCRATCH/stopped.out" >>"$log"
    if [ "$status" -ne 1 ] ||
            ! grep -qF 'cannot lock the database: another passwd or slopuser has held the account database lock for 1 seconds' \
                "$SCRATCH/stopped.out"; then
        fail "a change did not give up on a stopped lock holder (status $status): $(cat "$SCRATCH/stopped.out")"
    fi
    if [ "$(hash_of alice)" != "$before" ]; then
        fail "the shadow file changed while the staged lock holder was stopped"
    fi
    if [ "$(find "$ETC" -name 'shadow.tmp.*' | wc -l)" -ne 1 ]; then
        fail "the stopped passwd did not leave exactly its staged shadow file"
    fi
    temp=$(find "$ETC" -name 'shadow.tmp.*' | head -n 1)
    if [ -n "$temp" ]; then
        if [ "$(stat -c %a "$temp")" != "600" ]; then
            fail "the staged shadow temporary file is mode $(stat -c %a "$temp"), want 600"
        fi
        if grep -qF 'stagedplain' "$temp"; then
            fail "the staged shadow temporary file contains the plaintext new password"
        fi
        if grep -qF 'secret' "$temp"; then
            fail "the staged shadow temporary file contains the plaintext old password"
        fi
    fi
    kill -KILL "$stopped"
    wait "$stopped"
    status=$?
    if [ "$status" -ne 137 ]; then
        fail "the caller could not kill its staged, stopped passwd (status $status)"
    fi
    expect_password alice secret
    if ! printf 'secret\nafterstop\nafterstop\n' | run_user alice; then
        fail "the change after a killed, staged passwd failed"
    fi
    expect_password alice afterstop
    if find "$ETC" -name 'shadow.tmp.*' | grep -q .; then
        fail "the change after a killed, staged passwd left a temporary shadow file"
    fi
fi
reset_database
if ! start_stopped_at staged:shadow secret continued; then
    fail "passwd did not stop at staged:shadow for the continue test (state $(state_of "$stopped"))"
    kill -KILL "$stopped" 2>/dev/null
    wait "$stopped" 2>/dev/null
else
    kill -CONT "$stopped"
    wait "$stopped"
    status=$?
    if [ "$status" -ne 0 ]; then
        fail "a continued passwd at staged did not finish its change (status $status)"
    fi
    expect_password alice continued
    if find "$ETC" -name 'shadow.tmp.*' | grep -q .; then
        fail "a continued passwd at staged left a temporary shadow file"
    fi
    if ! printf 'continued\ncontinued2\ncontinued2\n' | run_user alice; then
        fail "the edit after a continued passwd at staged failed"
    fi
    expect_password alice continued2
fi
reset_database

# Renamed stage: stop after the atomic rename and directory fsync, before unlock.
if ! start_stopped_at renamed:shadow secret renamednew; then
    fail "passwd did not stop at renamed:shadow while holding the lock (state $(state_of "$stopped"))"
    kill -KILL "$stopped" 2>/dev/null
    wait "$stopped" 2>/dev/null
else
    expect_password alice renamednew
    if "$AUTH" verify "$(hash_of alice)" secret >>"$log" 2>&1; then
        fail "the renamed stage still accepted the old password"
    fi
    if find "$ETC" -name 'shadow.tmp.*' | grep -q .; then
        fail "the renamed stop left a temporary shadow file"
    fi
    before=$(hash_of alice)
    printf 'rootset\nrootset\n' |
        SLOPUSER_TEST_LOCK_WAIT=1 timeout "$STEP_LIMIT" "$BIN" --root "$ETC" --uid 0 --euid 0 \
            alice >"$SCRATCH/renamed.out" 2>&1
    status=$?
    cat "$SCRATCH/renamed.out" >>"$log"
    if [ "$status" -ne 1 ] ||
            ! grep -qF 'cannot lock the database: another passwd or slopuser has held the account database lock for 1 seconds' \
                "$SCRATCH/renamed.out"; then
        fail "a change did not give up on a renamed lock holder (status $status): $(cat "$SCRATCH/renamed.out")"
    fi
    if [ "$(hash_of alice)" != "$before" ]; then
        fail "the renamed shadow contents changed while the lock holder was stopped"
    fi
    kill -KILL "$stopped"
    wait "$stopped"
    status=$?
    if [ "$status" -ne 137 ]; then
        fail "the caller could not kill its renamed, stopped passwd (status $status)"
    fi
    expect_password alice renamednew
    if find "$ETC" -name 'shadow.tmp.*' | grep -q .; then
        fail "killing the renamed passwd left a temporary shadow file"
    fi
    if ! printf 'renamednew\nafterrenamed\nafterrenamed\n' | run_user alice; then
        fail "the edit after a killed renamed passwd failed"
    fi
    expect_password alice afterrenamed
fi
reset_database
if ! start_stopped_at renamed:shadow secret renamedcont; then
    fail "passwd did not stop at renamed:shadow for the continue test (state $(state_of "$stopped"))"
    kill -KILL "$stopped" 2>/dev/null
    wait "$stopped" 2>/dev/null
else
    expect_password alice renamedcont
    kill -CONT "$stopped"
    wait "$stopped"
    status=$?
    if [ "$status" -ne 0 ]; then
        fail "a continued passwd at renamed did not finish its change (status $status)"
    fi
    expect_password alice renamedcont
    if find "$ETC" -name 'shadow.tmp.*' | grep -q .; then
        fail "a continued passwd at renamed left a temporary shadow file"
    fi
    if ! printf 'renamedcont\nafterrenamedcont\nafterrenamedcont\n' | run_user alice; then
        fail "the edit after a continued renamed passwd failed"
    fi
    expect_password alice afterrenamedcont
fi
reset_database

# Issue #118 / D-194: shared per-account failure policy. A seeded count of four
# lets six parallel wrong attempts race for the same account's pending verification
# lock: at most one can verify and move the count to five (active 30 s cooldown), the
# other five must be refused without adding failures.
attempt_state=$ETC/.slopuser.attempts
write_attempts() {
    printf 'slopuser-attempts 1\n' >"$attempt_state"
    if [ -n "${1:-}" ]; then
        printf '%s\n' "$1" >>"$attempt_state"
    fi
    chmod 0600 "$attempt_state"
}
attempt_count() {
    awk -v name="$1" '$1 == name { print $2 }' "$attempt_state" 2>/dev/null
}
attempt_line() {
    awk -v name="$1" '$1 == name { print }' "$attempt_state" 2>/dev/null
}
tamper_refused() {
    label=$1
    mode=${2:-user}
    before=$(hash_of alice)
    : >"$SCRATCH/tamper.out"
    if [ "$mode" = root ]; then
        if printf 'rootset\nrootset\n' | "$BIN" --root "$ETC" --uid 0 --euid 0 alice \
                >"$SCRATCH/tamper.out" 2>&1; then
            fail "$label was accepted"
        fi
    elif printf 'secret\nnewsecret\nnewsecret\n' | \
            "$BIN" --root "$ETC" --uid 1000 --euid 0 alice \
                >"$SCRATCH/tamper.out" 2>&1; then
        fail "$label was accepted"
    fi
    cat "$SCRATCH/tamper.out" >>"$log"
    if [ "$(hash_of alice)" != "$before" ]; then
        fail "$label changed the shadow entry"
    fi
    if ! grep -q 'attempt state' "$SCRATCH/tamper.out"; then
        fail "$label did not report the attempt-state problem: $(cat "$SCRATCH/tamper.out")"
    fi
}
reset_database
write_attempts
# Freeze the scratch build while the shared state lock is held. Inspect the
# terminal signal mask here; QEMU checks the real uid-based SIGSTOP denial.
if ! start_stopped_at charged:attempts secret secret; then
    fail "passwd did not stop with the attempt charge committed"
    kill -KILL "$stopped" 2>/dev/null
    wait "$stopped" 2>/dev/null
else
    if [ "$(attempt_count alice)" != 1 ]; then
        fail "missing charge while holding the state lock"
    fi
    if ! python3 - "$stopped" <<'PY'
import signal
import sys
with open(f"/proc/{sys.argv[1]}/status") as status:
    ignored = next(int(line.split()[1], 16) for line in status if line.startswith("SigIgn:"))
for sig in (signal.SIGTSTP, signal.SIGTTIN, signal.SIGTTOU, signal.SIGINT, signal.SIGQUIT):
    if not ignored & (1 << (sig - 1)):
        sys.exit(f"{sig.name} not ignored")
PY
    then
        fail "terminal signals can interrupt the state lock holder"
    fi
    printf 'rootset\nrootset\n' | run_root root &
    waiter=$!
    kill -CONT "$stopped"
    wait "$stopped" || fail "verification did not finish after resume"
    wait "$waiter" || fail "root could not reset another account after resume"
    expect_password root rootset
fi
reset_database
write_attempts
rc=0
printf 'wrong\n' | "$BIN" --root "$ETC" --uid 1000 --euid 0 --interrupt-verify alice \
    >"$SCRATCH/interrupted.out" 2>&1 || rc=$?
if [ "$rc" != 137 ] || [ "$(attempt_count alice)" != 1 ]; then
    fail "a kill after verification must leave one charged attempt (status $rc)"
fi
# One slopcc hash can exceed both the default 10 s lock wait and the 30 s
# cooldown. Give waiters one hash step and model all six arrivals at one time.
now=1700000000
write_attempts "alice 4 $now"
par_pids=
for i in 1 2 3 4 5 6; do
    (printf 'wrong\n' | SLOPUSER_TEST_LOCK_WAIT="$STEP_LIMIT" SLOPUSER_TEST_ATTEMPT_TIME="$now" \
        "$BIN" --root "$ETC" --uid 1000 --euid 0 alice \
        >"$SCRATCH/par-$i.out" 2>&1) &
    par_pids="$par_pids $!"
done
for pid in $par_pids; do
    if wait "$pid"; then
        fail "a parallel wrong old-password attempt succeeded"
    fi
done
for i in 1 2 3 4 5 6; do
    cat "$SCRATCH/par-$i.out" >>"$log"
    if ! grep -q 'authentication failure' "$SCRATCH/par-$i.out"; then
        fail "parallel attempt $i did not report an authentication failure"
    fi
done
if [ "$(attempt_line alice)" != "alice 5 $now" ] ||
        [ "$(grep -c '^alice ' "$attempt_state")" != 1 ]; then
    fail "six parallel failures were not bounded to one recorded failure after 4: $(cat "$attempt_state")"
fi
if [ "$(stat -c %a "$attempt_state")" != 600 ] ||
        [ "$(stat -c %u "$attempt_state")" != "$(id -u)" ] ||
        [ "$(stat -c %h "$attempt_state")" != 1 ]; then
    fail "attempts state has the wrong mode, owner or link count: $(stat -c '%a %u %h' "$attempt_state")"
fi

# A correct old password cannot bypass an active cooldown, and the refused attempt
# does not change the stored count or the shadow hash.
reset_database
write_attempts "alice 5 $(date +%s)"
before=$(hash_of alice)
: >"$SCRATCH/cooldown.out"
if printf 'secret\nnewsecret\nnewsecret\n' |
        "$BIN" --root "$ETC" --uid 1000 --euid 0 alice \
            >"$SCRATCH/cooldown.out" 2>&1; then
    fail "the correct old password bypassed an active cooldown"
fi
cat "$SCRATCH/cooldown.out" >>"$log"
if ! grep -q 'authentication failure' "$SCRATCH/cooldown.out"; then
    fail "a cooldown refusal did not report authentication failure"
fi
if [ "$(hash_of alice)" != "$before" ] || [ "$(attempt_count alice)" != 5 ]; then
    fail "a cooldown refusal changed the shadow hash or failure count"
fi

# The 30 s cooldown expires: a wrong guess then raises the count to six and starts
# the 60 s cooldown; after that expiry the correct password succeeds, changes the
# password and clears the attempt record.
reset_database
now=$(date +%s)
write_attempts "alice 5 $((now - 31))"
if printf 'wrong\nnewsecret\nnewsecret\n' | run_user alice; then
    fail "a wrong old password after the 30 s cooldown was accepted"
fi
if [ "$(attempt_count alice)" != 6 ]; then
    fail "the failure after the 30 s cooldown was not counted: $(cat "$attempt_state")"
fi
before=$(hash_of alice)
if printf 'secret\nnewsecret\nnewsecret\n' | run_user alice; then
    fail "the correct old password bypassed the 60 s cooldown"
fi
if [ "$(hash_of alice)" != "$before" ]; then
    fail "the 60 s cooldown refusal changed the shadow entry"
fi
now=$(date +%s)
write_attempts "alice 6 $((now - 61))"
if ! printf 'secret\nnewsecret\nnewsecret\n' | run_user alice; then
    fail "the correct old password was refused after the 60 s cooldown"
fi
expect_password alice newsecret
if [ -n "$(attempt_line alice)" ] ||
        [ "$(cat "$attempt_state")" != "slopuser-attempts 1" ]; then
    fail "a successful password change did not reset the attempt record: $(cat "$attempt_state")"
fi

# 15 minutes without a failure reset the count: an old count of nine followed by a
# wrong password starts again at one.
reset_database
write_attempts "alice 9 $(( $(date +%s) - 900 ))"
if printf 'wrong\nnewsecret\nnewsecret\n' | run_user alice; then
    fail "a wrong old password after the 15-minute expiry was accepted"
fi
if [ "$(attempt_count alice)" != 1 ]; then
    fail "15 minutes without a failure did not reset the count: $(cat "$attempt_state")"
fi

# A successful root password change clears any cooldown for the account.
reset_database
write_attempts "alice 9 $(date +%s)"
cp "$attempt_state" "$SCRATCH/attempts.before"
cp "$ETC/shadow" "$SCRATCH/shadow.before"
printf 'rootset\nrootset\n' |
    SLOPUSER_TEST_KILL_AT=staged:shadow "$BIN" --root "$ETC" --uid 0 --euid 0 alice >>"$log" 2>&1
if [ "$?" -ne 137 ] || ! cmp -s "$SCRATCH/attempts.before" "$attempt_state" ||
        ! cmp -s "$SCRATCH/shadow.before" "$ETC/shadow"; then
    fail "interrupted root passwd did not preserve shadow and attempt state"
fi
if ! printf 'rootset\nrootset\n' | run_root alice; then
    fail "root could not reset an account in cooldown"
fi
expect_password alice rootset
if [ -n "$(attempt_line alice)" ] ||
        [ "$(cat "$attempt_state")" != "slopuser-attempts 1" ]; then
    fail "a root password change did not reset the attempt record: $(cat "$attempt_state")"
fi

# Tampering with the attempt state or its lock file is refused without changing
# the shadow file or the tampered state.
reset_database
printf 'slopuser-attempts 1\n' >"$SCRATCH/attempts.target"
chmod 0600 "$SCRATCH/attempts.target"
ln -s "$SCRATCH/attempts.target" "$attempt_state"
tamper_refused "a symlinked attempts state" user
if [ ! -L "$attempt_state" ] ||
        [ "$(cat "$SCRATCH/attempts.target")" != "slopuser-attempts 1" ]; then
    fail "the symlinked attempts state or its target was modified"
fi
rm -f "$attempt_state" "$SCRATCH/attempts.target"

reset_database
printf 'slopuser-attempts 1\nalice 0 1\n' >"$attempt_state"
chmod 0600 "$attempt_state"
cp "$attempt_state" "$SCRATCH/attempts.before"
tamper_refused "a malformed attempts state" user
if ! cmp -s "$SCRATCH/attempts.before" "$attempt_state"; then
    fail "a malformed attempts state was modified"
fi

reset_database
write_attempts
chmod 0644 "$attempt_state"
tamper_refused "a mode-0644 attempts state" user
if [ "$(stat -c %a "$attempt_state")" != 644 ] ||
        [ "$(cat "$attempt_state")" != "slopuser-attempts 1" ]; then
    fail "a mode-0644 attempts state was modified"
fi

reset_database
write_attempts
ln "$attempt_state" "$SCRATCH/attempts.hard"
tamper_refused "a hard-linked attempts state" user
if [ "$(stat -c %h "$attempt_state")" != 2 ]; then
    fail "a hard-linked attempts state was modified"
fi
rm -f "$attempt_state" "$SCRATCH/attempts.hard"

reset_database
awk 'BEGIN { print "slopuser-attempts 1"; for (i = 0; i < 5000; i++)
    printf "user%d 1 100\n", i }' >"$attempt_state"
chmod 0600 "$attempt_state"
cp "$attempt_state" "$SCRATCH/attempts.before"
tamper_refused "an oversized attempts state" user
if ! cmp -s "$SCRATCH/attempts.before" "$attempt_state"; then
    fail "an oversized attempts state was modified"
fi

reset_database
printf 'slopuser-attempts 1\nalice 0 1\n' >"$attempt_state"
chmod 0600 "$attempt_state"
cp "$attempt_state" "$SCRATCH/attempts.before"
tamper_refused "a malformed attempts state on a root change" root
if ! cmp -s "$SCRATCH/attempts.before" "$attempt_state"; then
    fail "a root change modified a malformed attempts state"
fi

reset_database
rm -f "$ETC/.slopuser.attempts.lock"
ln -s "$SCRATCH/attempts.target" "$ETC/.slopuser.attempts.lock"
tamper_refused "a symlinked attempts lock file" user
if [ ! -L "$ETC/.slopuser.attempts.lock" ]; then
    fail "a symlinked attempts lock file was modified"
fi
rm -f "$ETC/.slopuser.attempts.lock" "$SCRATCH/attempts.target"
reset_database

# STATUS audit 2026-12-10: the test build must never fall back to the real /etc.
# An unknown user with no input only reads, so the unfixed build looked the name
# up in the host database instead.
"$BIN" --uid 1000 --euid 0 slop-no-such-user </dev/null >>"$log" 2>"$SCRATCH/noroot.err"
status=$?
cat "$SCRATCH/noroot.err" >>"$log"
if [ "$status" -ne 2 ] || ! grep -qF 'the test build requires --root DIR' "$SCRATCH/noroot.err"; then
    fail "the test build ran without --root (status $status): $(cat "$SCRATCH/noroot.err")"
fi

if [ "$failures" -eq 0 ]; then
    result=PASS
else
    result=FAIL
fi

{
    echo "test: passwd on a scratch /etc (Stage 6 #5b)"
    echo "when: $stamp"
    echo "root: $ETC"
    echo "checks: setuid refusal, wrong/correct old password, atomic mode-0600 write, old-password revocation, cross-user refusal, root change, locked account, expired/inactive account refusal with no state leak and root reset, symlink/hard-link/mode/unreadable/corrupt shadow, setgroups/setgid/setuid failure injection, closed stdout/stderr, no lock while prompting, lock wait limit, stored hash re-checked under the lock, 2 s wrong-password delay, stale temporary file removed by the next change, SIGTERM deferred until the change is complete, stopped lock holder at the prompt (no lock, continue/kill), staged (timeout, no plaintext in temp, kill/continue cleanup), and renamed (timeout, new hash active, kill/continue, no temp), shared per-account attempt policy: parallel failures, cooldown schedule and bypass refusal, success reset, expiry/recovery, state and lock tampering (D-194)"
    echo "timeout per password step: ${STEP_LIMIT}s, until the stop under the lock: ${STOP_LIMIT}s"
    echo "result: $result"
    echo "log: $log"
} >"$report"

if [ "$failures" -ne 0 ]; then
    echo "passwd-test: FAIL ($failures problem(s)); report: $report" >&2
    exit 1
fi
echo "passwd-test: PASS; report: $report"
exit 0
