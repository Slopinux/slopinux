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

BIN=${SLOPUSER_TEST_BIN:-$BUILD/bin/slopuser-test}
PROD=${PROD:-$BUILD/bin/slopuser}
# One scratch directory per test binary (slopuser-test, slopuser-test-ubsan), so
# make -j can run both variants at once (#68).
SCRATCH=$BUILD/test/$(basename "$BIN")
ETC=$SCRATCH/etc
SNAP=$SCRATCH/snapshot
LONG=$SCRATCH/longlines
REPORTS=$BUILD/reports
LOGS=$BUILD/logs
stamp=$(date -u +%Y%m%dT%H%M%SZ)-$$
report="$REPORTS/slopuser-$stamp.txt"
log="$LOGS/slopuser-$stamp.log"
failures=0

# The limit of one step that computes a password hash or waits for the lock, in seconds
# (D-081). The slopcc build's target passes its own: its code is not optimised (Stage 8
# #14j, D-149).
STEP_LIMIT=${SLOPUSER_TEST_STEP_LIMIT:-15}
case "$STEP_LIMIT" in
    *[!0-9]* | 0*)
        echo "slopuser-test: SLOPUSER_TEST_STEP_LIMIT='$STEP_LIMIT': expected a positive integer" >&2
        exit 2 ;;
esac

mkdir -p "$REPORTS" "$LOGS" || exit 1
: >"$log"

fail() {
    echo "slopuser-test: FAIL: $*" >&2
    echo "FAIL: $*" >>"$log"
    failures=$((failures + 1))
}

rm -rf "$SCRATCH" || exit 1
mkdir -p "$ETC/home" || exit 1
printf 'root:x:0:0:root:/root:/bin/sh\n' >"$ETC/passwd"
printf 'root:x:0:\n' >"$ETC/group"
printf 'root:!:19000:0:99999:7:::\n' >"$ETC/shadow"
chmod 0644 "$ETC/passwd" "$ETC/group"
chmod 0600 "$ETC/shadow"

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

run() {
    "$BIN" --root "$ETC" "$@" >>"$log" 2>&1
}

expect_ok() {
    if ! "$@"; then
        fail "command failed: $*"
    fi
}

run_injected() {
    fail_at=$1
    shift
    SLOPUSER_TEST_FAIL_WRITE=$fail_at "$BIN" --root "$ETC" "$@" >>"$log" 2>&1
}

snapshot_db() {
    mkdir -p "$SNAP" || exit 1
    cp "$ETC/passwd" "$SNAP/passwd" || exit 1
    cp "$ETC/shadow" "$SNAP/shadow" || exit 1
    cp "$ETC/group" "$SNAP/group" || exit 1
}

db_unchanged() {
    cmp -s "$SNAP/passwd" "$ETC/passwd" &&
        cmp -s "$SNAP/shadow" "$ETC/shadow" &&
        cmp -s "$SNAP/group" "$ETC/group"
}

# Temporary files and the intent record an interrupted edit can leave (D-083).
leftovers() {
    find "$ETC" -maxdepth 1 \( -name '*.tmp.*' -o -name '.slopuser.intent' \) | sort |
        tr '\n' ' '
}

# has_line FILE NAME: FILE has a line for NAME.
has_line() {
    grep -q "^$2:" "$ETC/$1"
}

# Write a valid shadow line of exactly $2 bytes (excluding the newline).
write_long_shadow() {
    path=$1
    length=$2
    prefix='longshadow:!'
    suffix=':19000:0:99999:7:::'
    fill=$((length - ${#prefix} - ${#suffix}))
    {
        printf '%s' "$prefix"
        printf '%*s' "$fill" '' | tr ' ' 'a'
        printf '%s\n' "$suffix"
    } >"$path"
}

if SLOPUSER_TEST_FAIL_CHOWN=1 run add orphan || [ -e "$ETC/home/orphan" ] ||
        grep -q '^orphan:' "$ETC/passwd"; then
    fail "a failed chown left a new account or home behind"
fi
mkdir "$ETC/home/adopted" || exit 1
if SLOPUSER_TEST_FAIL_CHOWN=1 run add adopted || [ ! -d "$ETC/home/adopted" ]; then
    fail "a failed chown did not preserve the pre-existing home"
fi
if ! run add alice; then
    fail "add alice"
fi
expect_ok grep -q '^alice:x:1000:1000:alice:' "$ETC/passwd"
expect_ok grep -q '^alice:x:1000:$' "$ETC/group"
expect_ok grep -q '^alice:!:19000:' "$ETC/shadow"
expect_ok test -d "$ETC/home/alice"
alice_home_mode=$(stat -c %a "$ETC/home/alice")
if [ "$alice_home_mode" != 700 ]; then
    fail "add created alice's home with mode $alice_home_mode, want 700"
fi

if run add alice; then
    fail "duplicate user was accepted"
fi

# Duplicate account and group ids are rejected, including a second uid/gid 0.
if ! run add donor 1200 1200; then
    fail "add donor"
fi
if run add dupeuid 1200 1300; then
    fail "duplicate uid was accepted"
fi
if run add dupegid 1300 1200; then
    fail "duplicate gid was accepted"
fi
if run add rootuid 0 4000; then
    fail "a second uid 0 was accepted"
fi
if run add rootgid 4000 0; then
    fail "a second gid 0 was accepted"
fi
if run groupadd donorcopy 1200; then
    fail "duplicate group gid was accepted"
fi
if run groupadd zerocopy 0; then
    fail "a second gid 0 group was accepted"
fi
if run del donor; then :; else fail "del donor"; fi
if run groupdel donor; then :; else fail "groupdel donor"; fi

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

# Issue #118 / D-194: a successful slopuser password change clears the account's
# shared failure record; malformed attempt state refuses the change untouched.
attempts=$ETC/.slopuser.attempts
printf 'slopuser-attempts 1\nalice 9 %s\n' "$(date +%s)" >"$attempts"
chmod 0600 "$attempts"
mkdir -p "$SNAP" || exit 1
cp "$attempts" "$SNAP/attempts"
cp "$ETC/shadow" "$SNAP/shadow"
printf 'other\nother\n' |
    SLOPUSER_TEST_KILL_AT=staged:shadow "$BIN" --root "$ETC" passwd alice >>"$log" 2>&1
if [ "$?" -ne 137 ] || ! cmp -s "$SNAP/attempts" "$attempts" ||
        ! cmp -s "$SNAP/shadow" "$ETC/shadow"; then
    fail "interrupted slopuser passwd did not preserve shadow and attempt state"
fi
if ! printf 'newpass\nnewpass\n' | run passwd alice; then
    fail "slopuser passwd failed with a valid attempt record"
fi
if [ "$(cat "$attempts")" != "slopuser-attempts 1" ] ||
        [ "$(stat -c %a "$attempts")" != 600 ]; then
    fail "slopuser passwd did not reset the attempt record: $(cat "$attempts")"
fi
printf 'garbage\n' >"$attempts"
chmod 0600 "$attempts"
mkdir -p "$SNAP" || exit 1
cp "$ETC/shadow" "$SNAP/shadow"
if printf 'other\nother\n' | run passwd alice; then
    fail "slopuser passwd accepted a malformed attempt state"
fi
if ! cmp -s "$SNAP/shadow" "$ETC/shadow" ||
        [ "$(cat "$attempts")" != "garbage" ]; then
    fail "slopuser passwd changed the shadow or state after a malformed attempt state"
fi
rm -f "$attempts"

if run groupadd staff 200; then
    expect_ok grep -q '^staff:x:200:$' "$ETC/group"
else
    fail "groupadd staff"
fi
if run groupadd staff 201; then
    fail "duplicate group was accepted"
fi
if run add staffuser 1400 200; then
    fail "a gid already used by a group was accepted for a new user"
fi
if run groupdel staff; then
    expect_ok test -z "$(grep '^staff:' "$ETC/group")"
else
    fail "groupdel staff"
fi

# A group that is a user's primary gid cannot be removed until the user is gone.
if ! run add primary 3100 3100; then
    fail "add primary"
fi
if run groupdel primary; then
    fail "deletion of a primary group was accepted"
fi
if run del primary; then :; else fail "del primary"; fi
if run groupdel primary; then :; else fail "groupdel primary after user deletion"; fi

# gid 0 is the root group even under another name.
printf 'zerogroup:x:0:\n' >>"$ETC/group"
if run groupdel zerogroup; then
    fail "deletion of a group with gid 0 was accepted"
fi
if ! grep -v '^zerogroup:' "$ETC/group" >"$ETC/group.new"; then
    fail "cannot remove the temporary gid 0 group"
elif ! mv "$ETC/group.new" "$ETC/group"; then
    fail "cannot restore the group file"
fi

# A second writer waits for the flock instead of editing concurrently.
LOCK_READY=$SCRATCH/lock.ready
rm -f "$LOCK_READY"
python3 - "$ETC/.slopuser.lock" "$LOCK_READY" <<'PY' &
import fcntl
import sys
import time

lock = open(sys.argv[1], "a+")
fcntl.flock(lock, fcntl.LOCK_EX)
open(sys.argv[2], "w").close()
time.sleep(2)
PY
holder=$!
tries=0
while [ ! -e "$LOCK_READY" ] && [ "$tries" -lt 100 ]; do
    sleep 0.05
    tries=$((tries + 1))
done
if [ ! -e "$LOCK_READY" ]; then
    fail "the lock-holder process did not start"
    kill "$holder" 2>/dev/null
    wait "$holder" 2>/dev/null
else
    timeout 0.5 "$BIN" --root "$ETC" groupadd lockprobe 700 >>"$log" 2>&1
    status=$?
    if [ "$status" -ne 124 ]; then
        fail "groupadd did not wait for a held lock (status $status)"
    fi
    wait "$holder"
    if ! run groupadd lockprobe 700; then
        fail "groupadd after the lock was released"
    fi
    if run groupdel lockprobe; then :; else fail "groupdel lockprobe"; fi
fi

# D-083: a lock that stays held makes an edit fail after the wait limit with a clear
# message instead of blocking forever, and slopuser passwd prompts before it locks.
if ! start_holder; then
    fail "the lock-holder process did not start"
else
    SLOPUSER_TEST_LOCK_WAIT=1 timeout "$STEP_LIMIT" "$BIN" --root "$ETC" groupadd busyprobe 710 \
        >"$SCRATCH/busy.out" 2>&1
    status=$?
    cat "$SCRATCH/busy.out" >>"$log"
    if [ "$status" -ne 1 ]; then
        fail "groupadd did not give up on a held lock (status $status)"
    fi
    if ! grep -qF 'slopuser: cannot lock the database: another passwd or slopuser has held the account database lock for 1 seconds' \
            "$SCRATCH/busy.out"; then
        fail "a lock timeout was not explained: $(cat "$SCRATCH/busy.out")"
    fi
    if grep -q '^busyprobe:' "$ETC/group"; then
        fail "groupadd wrote the group file without the lock"
    fi
    printf 'secret\nsecret\n' |
        SLOPUSER_TEST_LOCK_WAIT=1 timeout "$STEP_LIMIT" "$BIN" --root "$ETC" passwd alice \
            >"$SCRATCH/busy.out" 2>&1
    status=$?
    cat "$SCRATCH/busy.out" >>"$log"
    if [ "$status" -ne 1 ] || ! grep -qF 'Retype new password: ' "$SCRATCH/busy.out"; then
        fail "slopuser passwd did not read the password before waiting for the lock (status $status)"
    fi
    stop_holder
fi

# An injected write failure must restore every file already replaced.
# Writes 1-3 stage the three files, write 4 the intent record (D-083).
snapshot_db
for fail_at in 1 2 3 4; do
    if run_injected "$fail_at" add rollback 3400 3400; then
        fail "add with injected write $fail_at failure was accepted"
    fi
    if ! db_unchanged; then
        fail "add with injected write $fail_at failure was not rolled back"
    fi
    if [ -e "$ETC/home/rollback" ]; then
        fail "a failed add created the home directory"
    fi
    if [ -n "$(leftovers)" ]; then
        fail "add with injected write $fail_at failure left $(leftovers)"
    fi
done
if ! run add rollback 3400 3400; then
    fail "add rollback"
fi
snapshot_db
# For del, write 1 is the record of the used IDs (#586), which is written only if it changes.
for fail_at in 1 2 3 4 5; do
    rm -f "$ETC/.slopuser.ids"
    if run_injected "$fail_at" del rollback; then
        fail "del with injected write $fail_at failure was accepted"
    fi
    if ! db_unchanged; then
        fail "del with injected write $fail_at failure was not rolled back"
    fi
    if [ -n "$(leftovers)" ]; then
        fail "del with injected write $fail_at failure left $(leftovers)"
    fi
done
if run del rollback; then :; else fail "del rollback"; fi
if run groupdel rollback; then :; else fail "groupdel rollback"; fi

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

# A new user or group never gets the ID of a deleted one by itself: files of the old one may be left
# (#586). Root may name an old ID.
CHECK_OUT=$SCRATCH/check.out
WRITE_OUT=$SCRATCH/write.out
IDS=$SCRATCH/ids
mkdir -p "$IDS/home" || exit 1
printf 'root:x:0:0:root:/root:/bin/sh\n' >"$IDS/passwd"
printf 'root:x:0:\n' >"$IDS/group"
printf 'root:!:19000:0:99999:7:::\n' >"$IDS/shadow"
chmod 0600 "$IDS/shadow"

# says STATUS TEXT ARGUMENT...: slopuser ends with STATUS and prints TEXT.
says() {
    want=$1
    text=$2
    shift 2
    "$BIN" --root "$IDS" "$@" >"$WRITE_OUT" 2>&1
    status=$?
    cat "$WRITE_OUT" >>"$log"
    if [ "$status" -ne "$want" ] || ! grep -qF "$text" "$WRITE_OUT"; then
        fail "$*: status $status, not $want with '$text': $(cat "$WRITE_OUT")"
    fi
}

record_is() {
    if [ "$(cat "$IDS/.slopuser.ids")" != "slopuser-ids 1
$1" ] || [ "$(stat -c %a "$IDS/.slopuser.ids")" != 600 ]; then
        fail "the record of the used IDs is not '$1' with mode 600: $(cat "$IDS/.slopuser.ids")"
    fi
}

says 0 'added alice (uid 1000, gid 1000)' add alice
[ ! -e "$IDS/.slopuser.ids" ] || fail "there is a record of used IDs before anything was deleted"
says 0 'deleted alice' del alice
record_is '1000 999'
says 0 'deleted group alice' groupdel alice
record_is '1000 1000'
says 0 'added bob (uid 1001, gid 1001)' add bob
says 0 'deleted bob' del bob
says 0 'added carol (uid 1002, gid 1002)' add carol
says 0 'added alice (uid 1000, gid 1000)' add alice 1000 1000
says 0 'deleted alice' del alice
record_is '1001 1000'
says 0 'added group staff (gid 1003)' groupadd staff
says 0 'deleted group staff' groupdel staff
says 0 'added group staff (gid 1004)' groupadd staff
says 0 'are valid' check
# A record that slopuser did not write is refused, and nothing changes.
cp -p "$IDS/.slopuser.ids" "$SCRATCH/ids.good" || exit 1
cp "$IDS/passwd" "$SCRATCH/ids.passwd" && cp "$IDS/group" "$SCRATCH/ids.group" || exit 1
for text in '' 'garbage\n' 'slopuser-ids 1\n' 'slopuser-ids 2\n1000 1000\n' 'slopuser-ids 1\n1000\n' \
        'slopuser-ids 1\n1000 1000' 'slopuser-ids 1\n01000 1000\n' 'slopuser-ids 1\n1000 1000 \n' \
        'slopuser-ids 1\n 1000 1000\n' 'slopuser-ids 1\n1000 1000\nmore\n' \
        'slopuser-ids 1\n4294967295 1000\n' 'slopuser-ids 1\n5 1000\n' 'slopuser-ids 1\n1000 5\n' 'slopuser-ids 1\n1000 -1\n' \
        'slopuser-ids 1\n1000 1000\n\0'; do
    printf "$text" >"$IDS/.slopuser.ids"
    for command in 'add dave' 'groupadd dave' 'del carol' 'groupdel staff' check; do
        # shellcheck disable=SC2086
        says 1 "$IDS/.slopuser.ids: not as slopuser writes it" $command
    done
done
rm -f "$IDS/.slopuser.ids"
ln -s "$SCRATCH/ids.good" "$IDS/.slopuser.ids"
says 1 "$IDS/.slopuser.ids: " add dave
says 1 "$IDS/.slopuser.ids: " del carol
rm -f "$IDS/.slopuser.ids"
if ! cmp -s "$IDS/passwd" "$SCRATCH/ids.passwd" || ! cmp -s "$IDS/group" "$SCRATCH/ids.group"; then
    fail "a refused edit changed the database"
fi
# No ID is left after the highest one.
printf 'slopuser-ids 1\n4294967294 1000\n' >"$IDS/.slopuser.ids"
says 1 'cannot choose uid/gid' add dave
says 0 'added dave (uid 2000, gid 2000)' add dave 2000 2000
if run passwd ghost <<EOF
secret
secret
EOF
then
    fail "passwd for a missing user was accepted"
fi
if run lock ghost; then
    fail "lock for a missing user was accepted"
fi
if run unlock ghost; then
    fail "unlock for a missing user was accepted"
fi
if grep -q '^ghost:' "$ETC/passwd" "$ETC/shadow"; then
    fail "a missing-user command created an entry"
fi

# A line of exactly the 4 KiB limit is accepted; one byte more is rejected.
rm -rf "$LONG" || exit 1
mkdir -p "$LONG/home" || exit 1
printf 'root:x:0:0:root:/root:/bin/sh\n' >"$LONG/passwd"
printf 'root:x:0:\n' >"$LONG/group"
write_long_shadow "$LONG/shadow" 4096
if [ "$(stat -c %s "$LONG/shadow")" -ne 4097 ]; then
    fail "the exact 4 KiB line helper produced the wrong size"
fi
if ! "$BIN" --root "$LONG" add lineuser 3600 3600 >>"$log" 2>&1; then
    fail "an exact 4 KiB line was rejected"
fi
expect_ok grep -q '^lineuser:x:3600:3600:' "$LONG/passwd"
write_long_shadow "$LONG/shadow" 4097
if [ "$(stat -c %s "$LONG/shadow")" -ne 4098 ]; then
    fail "the over-long line helper produced the wrong size"
fi
if "$BIN" --root "$LONG" add toolong 3601 3601 >>"$log" 2>&1; then
    fail "a line over 4 KiB was accepted"
fi
if grep -q '^toolong:' "$LONG/passwd" "$LONG/group" "$LONG/shadow"; then
    fail "an over-long line rejection left partial entries"
fi

expect_ok test "$(stat -c %a "$ETC/passwd")" = 644
expect_ok test "$(stat -c %a "$ETC/group")" = 644
expect_ok test "$(stat -c %a "$ETC/shadow")" = 600
expect_ok test "$(stat -c %a "$ETC/.slopuser.lock")" = 600

# slopuser check: one line per problem as FILE:LINE: REASON, status 0 only when every
# lookup can read all three files (D-077).
if ! "$BIN" --root "$ETC" check >"$CHECK_OUT" 2>&1; then
    fail "check rejected a valid database: $(cat "$CHECK_OUT")"
fi
cat "$CHECK_OUT" >>"$log"
if ! grep -q '^slopuser: check: passwd, group and shadow are valid$' "$CHECK_OUT"; then
    fail "check did not report a valid database: $(cat "$CHECK_OUT")"
fi
if "$BIN" --root "$ETC" check extra >>"$log" 2>&1; then
    fail "check accepted an extra argument"
fi

# A malformed line (a truncated entry, as a crash mid-edit would leave) is reported
# with its line number, and every edit that would publish the damaged file is refused
# without touching any of the three files.
snapshot_db
printf 'mallory:x:1001\n' >>"$ETC/passwd"
bad_line=$(wc -l <"$ETC/passwd" | tr -d ' ')
printf 'ghost:!:x::::::\n' >>"$ETC/shadow"
bad_shadow=$(wc -l <"$ETC/shadow" | tr -d ' ')
cp "$ETC/passwd" "$SNAP/passwd" && cp "$ETC/shadow" "$SNAP/shadow" || exit 1
if "$BIN" --root "$ETC" check >"$CHECK_OUT" 2>&1; then
    fail "check accepted a malformed passwd line"
fi
cat "$CHECK_OUT" >>"$log"
if ! grep -qx "$ETC/passwd:$bad_line: expected 7 colon-separated fields" "$CHECK_OUT"; then
    fail "check did not report the passwd line as FILE:LINE: $(cat "$CHECK_OUT")"
fi
if ! grep -qx "$ETC/shadow:$bad_shadow: invalid last-change day" "$CHECK_OUT"; then
    fail "check did not report the shadow line as FILE:LINE: $(cat "$CHECK_OUT")"
fi
if [ "$(grep -c "^$ETC/" "$CHECK_OUT")" -ne 2 ]; then
    fail "check did not print exactly one line per problem: $(cat "$CHECK_OUT")"
fi
if ! grep -q '^slopuser: check: 2 problem(s) found$' "$CHECK_OUT"; then
    fail "check did not summarise the problems: $(cat "$CHECK_OUT")"
fi
if "$BIN" --root "$ETC" add newbie 4100 4100 >"$WRITE_OUT" 2>&1; then
    fail "add wrote a database with a malformed passwd line"
fi
cat "$WRITE_OUT" >>"$log"
if ! grep -q "refusing to write an invalid database: $ETC/passwd:$bad_line: expected 7 colon-separated fields" \
        "$WRITE_OUT"; then
    fail "the refused add did not name the bad line: $(cat "$WRITE_OUT")"
fi
if ! db_unchanged; then
    fail "a refused add changed the database"
fi
if [ -e "$ETC/home/newbie" ]; then
    fail "a refused add created the home directory"
fi
if "$BIN" --root "$ETC" groupadd refused 4200 >>"$log" 2>&1; then :; else
    fail "groupadd on an intact group file was refused"
fi
if run groupdel refused; then :; else fail "groupdel refused"; fi
snapshot_db
printf 'slopuser-attempts 1\nroot 5 %s\n' "$(date +%s)" >"$attempts"
chmod 0600 "$attempts"
cp "$attempts" "$SNAP/attempts"
if printf 'secret\nsecret\n' | "$BIN" --root "$ETC" passwd root >"$WRITE_OUT" 2>&1; then
    fail "passwd wrote a shadow file with a malformed line"
fi
cat "$WRITE_OUT" >>"$log"
if ! grep -q "refusing to write an invalid database: $ETC/shadow:$bad_shadow: invalid last-change day" \
        "$WRITE_OUT"; then
    fail "the refused passwd did not name the bad line: $(cat "$WRITE_OUT")"
fi
if ! db_unchanged; then
    fail "a refused shadow edit changed the database"
fi
if ! cmp -s "$attempts" "$SNAP/attempts"; then
    fail "a refused shadow edit changed the attempt record"
fi
rm -f "$attempts"
grep -v '^mallory:' "$ETC/passwd" >"$ETC/passwd.new" && mv "$ETC/passwd.new" "$ETC/passwd"
grep -v '^ghost:' "$ETC/shadow" >"$ETC/shadow.new" && mv "$ETC/shadow.new" "$ETC/shadow"
chmod 0644 "$ETC/passwd"
chmod 0600 "$ETC/shadow"
if ! "$BIN" --root "$ETC" check >"$CHECK_OUT" 2>&1; then
    fail "check still fails after the repair: $(cat "$CHECK_OUT")"
fi

# D-083: the next locked edit removes exactly the temporary files an edit killed
# earlier can leave (NAME.tmp.PID.16-hex-digits, regular files only); other names,
# symlinks and directories stay. `check` reports them first.
STALE="shadow.tmp.4242.0123456789abcdef passwd.tmp.1.fedcba9876543210 .slopuser.intent.tmp.77.00112233445566aa .slopuser.ids.tmp.8.00112233445566bb"
KEPT="shadow.tmp.4242.0123456789ABCDEF shadow.tmp.x.0123456789abcdef group.tmp.12.0123456789abcdef0 group.tmp.5.0123456789abcdef passwd.tmp.6.0123456789abcdef"
for name in $STALE shadow.tmp.4242.0123456789ABCDEF shadow.tmp.x.0123456789abcdef \
        group.tmp.12.0123456789abcdef0; do
    : >"$ETC/$name"
done
ln -s /nonexistent "$ETC/group.tmp.5.0123456789abcdef"
mkdir "$ETC/passwd.tmp.6.0123456789abcdef"
if "$BIN" --root "$ETC" check >"$CHECK_OUT" 2>&1; then
    fail "check passed with temporary files of an interrupted edit present"
fi
cat "$CHECK_OUT" >>"$log"
for name in $STALE; do
    if ! grep -qF "$ETC/$name: temporary file of an interrupted edit" "$CHECK_OUT"; then
        fail "check did not report $name: $(cat "$CHECK_OUT")"
    fi
done
if "$BIN" --root "$ETC" groupadd tempprobe 5200 >"$WRITE_OUT" 2>&1; then :; else
    fail "an edit with stale temporary files present failed: $(cat "$WRITE_OUT")"
fi
cat "$WRITE_OUT" >>"$log"
if ! grep -qF 'slopuser: removed 4 stale temporary file(s)' "$WRITE_OUT"; then
    fail "the edit did not report the removed files: $(cat "$WRITE_OUT")"
fi
for name in $STALE; do
    if [ -e "$ETC/$name" ]; then
        fail "the stale temporary file $name was not removed"
    fi
done
for name in $KEPT; do
    if [ ! -e "$ETC/$name" ] && [ ! -L "$ETC/$name" ]; then
        fail "$name, which is not a stale temporary file, was removed"
    fi
done
rm -f "$ETC/shadow.tmp.4242.0123456789ABCDEF" "$ETC/shadow.tmp.x.0123456789abcdef" \
    "$ETC/group.tmp.12.0123456789abcdef0" "$ETC/group.tmp.5.0123456789abcdef"
rmdir "$ETC/passwd.tmp.6.0123456789abcdef"
if run groupdel tempprobe; then :; else fail "groupdel tempprobe"; fi

# A SIGTERM between writing and renaming the new shadow file waits until the change is
# complete; SIGKILL there leaves a temporary file that `slopuser repair` removes.
snapshot_db
printf 'termed\ntermed\n' |
    SLOPUSER_TEST_TERM_AT=staged:shadow "$BIN" --root "$ETC" passwd root >>"$log" 2>&1
status=$?
if [ "$status" -ne 143 ]; then
    fail "a SIGTERM before the rename did not wait for the change (status $status)"
fi
if cmp -s "$SNAP/shadow" "$ETC/shadow"; then
    fail "the change interrupted by SIGTERM was not completed"
fi
if find "$ETC" -name '*.tmp.*' | grep -q .; then
    fail "a SIGTERM during the change left a temporary file"
fi
snapshot_db
printf 'killed\nkilled\n' |
    SLOPUSER_TEST_KILL_AT=staged:shadow "$BIN" --root "$ETC" passwd root >>"$log" 2>&1
status=$?
if [ "$status" -ne 137 ]; then
    fail "the test seam did not kill slopuser before the rename (status $status)"
fi
if ! db_unchanged; then
    fail "a slopuser killed before the rename changed the database"
fi
if "$BIN" --root "$ETC" repair >"$WRITE_OUT" 2>&1; then :; else
    fail "repair failed: $(cat "$WRITE_OUT")"
fi
cat "$WRITE_OUT" >>"$log"
if ! grep -qF 'slopuser: repair: removed 1 stale temporary file(s)' "$WRITE_OUT"; then
    fail "repair did not report the removed file: $(cat "$WRITE_OUT")"
fi
if find "$ETC" -name '*.tmp.*' | grep -q .; then
    fail "repair left a stale temporary file"
fi
if ! "$BIN" --root "$ETC" repair >"$WRITE_OUT" 2>&1 ||
        ! grep -qF 'slopuser: repair: nothing to repair' "$WRITE_OUT"; then
    fail "repair on a clean database did not report nothing to repair: $(cat "$WRITE_OUT")"
fi

# D-083: kill `add` and `del` at every step of the change. Each time the three files
# must parse, the account must be absent or complete (passwd line only together with a
# locked shadow entry and its group), `check` must report only the interrupted edit,
# and the next edit must finish a committed change or discard an uncommitted one.
crash_check() {
    label=$1
    "$BIN" --root "$ETC" check >"$CHECK_OUT" 2>&1
    status=$?
    cat "$CHECK_OUT" >>"$log"
    if grep -q "^$ETC/[a-z]*:[0-9]" "$CHECK_OUT"; then
        fail "$label: a database file does not parse: $(cat "$CHECK_OUT")"
    fi
    if [ "$status" -ne 1 ] || ! grep -q 'interrupted' "$CHECK_OUT"; then
        fail "$label: check did not report the interrupted edit (status $status): $(cat "$CHECK_OUT")"
    fi
    if has_line passwd crash; then
        if ! grep -q '^crash:!:' "$ETC/shadow" || ! has_line group crash; then
            fail "$label: the account exists but is not complete and locked"
        fi
    fi
}

crash_next_edit() {
    label=$1
    if ! run groupadd crashprobe 5300; then
        fail "$label: the next edit failed"
    fi
    if [ -n "$(leftovers)" ]; then
        fail "$label: the next edit left $(leftovers)"
    fi
    if ! run groupdel crashprobe; then
        fail "$label: groupdel crashprobe"
    fi
    if ! "$BIN" --root "$ETC" check >"$CHECK_OUT" 2>&1; then
        fail "$label: check still fails after the next edit: $(cat "$CHECK_OUT")"
    fi
}

snapshot_db
cp "$SNAP/passwd" "$SNAP/passwd.before" && cp "$SNAP/shadow" "$SNAP/shadow.before" &&
    cp "$SNAP/group" "$SNAP/group.before" || exit 1
for step in staged:group staged:shadow staged:passwd staged:.slopuser.intent \
        renamed:.slopuser.intent renamed:group renamed:shadow renamed:passwd; do
    label="add killed at $step"
    SLOPUSER_TEST_KILL_AT=$step "$BIN" --root "$ETC" add crash 3700 3700 >>"$log" 2>&1
    status=$?
    if [ "$status" -ne 137 ]; then
        fail "$label: the test seam did not kill slopuser (status $status)"
        continue
    fi
    crash_check "$label"
    case "$step" in
        staged:*)
            if ! db_unchanged; then
                fail "$label: an uncommitted add changed the database"
            fi
            crash_next_edit "$label"
            if ! db_unchanged; then
                fail "$label: the next edit did not discard the uncommitted add"
            fi
            ;;
        *)
            crash_next_edit "$label"
            if ! has_line passwd crash || ! grep -q '^crash:!:' "$ETC/shadow" ||
                    ! grep -q '^crash:x:3700:$' "$ETC/group"; then
                fail "$label: the next edit did not complete the committed add"
            fi
            # Back to the state before the add (the home directory stays).
            if ! run del crash || ! run groupdel crash; then
                fail "$label: cannot undo the add"
            fi
            if ! db_unchanged; then
                fail "$label: the database differs after del/groupdel"
            fi
            ;;
    esac
done

if ! run add crash 3700 3700; then
    fail "add crash"
fi
snapshot_db
for step in staged:.slopuser.ids staged:passwd staged:shadow staged:group staged:.slopuser.intent \
        renamed:.slopuser.intent renamed:passwd renamed:shadow renamed:group; do
    label="del killed at $step"
    rm -f "$ETC/.slopuser.ids"  # so that every del writes it
    SLOPUSER_TEST_KILL_AT=$step "$BIN" --root "$ETC" del crash >>"$log" 2>&1
    status=$?
    if [ "$status" -ne 137 ]; then
        fail "$label: the test seam did not kill slopuser (status $status)"
        continue
    fi
    crash_check "$label"
    case "$step" in
        staged:*)
            if ! db_unchanged; then
                fail "$label: an uncommitted del changed the database"
            fi
            crash_next_edit "$label"
            if ! db_unchanged; then
                fail "$label: the next edit did not discard the uncommitted del"
            fi
            ;;
        *)
            crash_next_edit "$label"
            if has_line passwd crash || has_line shadow crash; then
                fail "$label: the next edit did not complete the committed del"
            fi
            if ! run add crash 3700 3700; then
                fail "$label: cannot add crash again"
            fi
            ;;
    esac
done

# Killed after the record of the used IDs and before the rest: the account is there, and nothing is to be
# repaired.
snapshot_db
rm -f "$ETC/.slopuser.ids"
SLOPUSER_TEST_KILL_AT=renamed:.slopuser.ids "$BIN" --root "$ETC" del crash >>"$log" 2>&1
status=$?
if [ "$status" -ne 137 ] || ! db_unchanged || [ -n "$(leftovers)" ] || ! run check ||
        [ "$(tail -n 1 "$ETC/.slopuser.ids")" != "3700 999" ]; then
    fail "del killed at renamed:.slopuser.ids (status $status): $(cat "$ETC/.slopuser.ids")"
fi

# `slopuser repair` finishes a committed change without another edit (killed after
# the first of the three files was published).
SLOPUSER_TEST_KILL_AT=renamed:passwd "$BIN" --root "$ETC" del crash >>"$log" 2>&1
if "$BIN" --root "$ETC" repair >"$WRITE_OUT" 2>&1; then :; else
    fail "repair failed: $(cat "$WRITE_OUT")"
fi
cat "$WRITE_OUT" >>"$log"
if ! grep -qF 'slopuser: repair: completed an interrupted account change' "$WRITE_OUT"; then
    fail "repair did not report the completed change: $(cat "$WRITE_OUT")"
fi
if has_line passwd crash || [ -n "$(leftovers)" ]; then
    fail "repair did not complete the interrupted del"
fi
if ! run groupdel crash; then
    fail "groupdel crash"
fi

# The directory fsync after the intent record was renamed into place fails: the record
# is the commit point, so the change must be finished by the next edit. Before the
# PR #90 review fix the staged files were discarded while the record stayed, and the
# next edit reported a completed change that had never been applied (D-083).
SLOPUSER_TEST_FAIL_SYNC=.slopuser.intent "$BIN" --root "$ETC" add synced 3800 3800 \
    >"$WRITE_OUT" 2>&1
status=$?
cat "$WRITE_OUT" >>"$log"
if [ "$status" -eq 0 ]; then
    fail "add reported success although the intent record was not flushed"
fi
if ! grep -qF 'the change is committed but' "$WRITE_OUT"; then
    fail "a committed but unflushed add was not explained: $(cat "$WRITE_OUT")"
fi
if "$BIN" --root "$ETC" repair >"$WRITE_OUT" 2>&1; then :; else
    fail "repair after an unflushed commit failed: $(cat "$WRITE_OUT")"
fi
cat "$WRITE_OUT" >>"$log"
if ! grep -qF 'slopuser: repair: completed an interrupted account change' "$WRITE_OUT"; then
    fail "repair did not report finishing the unflushed add: $(cat "$WRITE_OUT")"
elif ! has_line passwd synced || ! grep -q '^synced:!:' "$ETC/shadow" ||
        ! grep -q '^synced:x:3800:$' "$ETC/group"; then
    fail "repair reported a completed add that was never applied"
fi
if [ -n "$(leftovers)" ]; then
    fail "repair after an unflushed commit left $(leftovers)"
fi
if ! run del synced || ! run groupdel synced; then
    fail "cannot remove the account of the unflushed add"
fi

# The directory fsync after staging fails: nothing is committed, so nothing changes
# and nothing is left behind.
snapshot_db
if SLOPUSER_TEST_FAIL_SYNC=staged "$BIN" --root "$ETC" add unsynced 3900 3900 \
        >>"$log" 2>&1; then
    fail "add reported success although its staged files were not flushed"
fi
if ! db_unchanged || [ -e "$ETC/home/unsynced" ] || [ -n "$(leftovers)" ]; then
    fail "an add whose staged files were not flushed changed the database or left $(leftovers)"
fi

# Killed after the last file was published, before the record was removed: the change
# is complete, and repair says it only removed the record.
if ! run add crash 3700 3700; then
    fail "add crash for the record-only repair"
fi
SLOPUSER_TEST_KILL_AT=renamed:group "$BIN" --root "$ETC" del crash >>"$log" 2>&1
if "$BIN" --root "$ETC" repair >"$WRITE_OUT" 2>&1; then :; else
    fail "repair of a record-only change failed: $(cat "$WRITE_OUT")"
fi
cat "$WRITE_OUT" >>"$log"
if ! grep -qF 'slopuser: repair: removed the record of an account change that was already complete' \
        "$WRITE_OUT"; then
    fail "repair did not report the record-only change truthfully: $(cat "$WRITE_OUT")"
fi
if has_line passwd crash || [ -n "$(leftovers)" ]; then
    fail "repair did not clear the record of the complete del"
fi
if ! run groupdel crash; then
    fail "groupdel crash after the record-only repair"
fi

# The usage text explains status 143: a SIGTERM deferred during a locked edit ends the
# process only after the change was made (D-083, review of PR #90).
"$BIN" >"$WRITE_OUT" 2>&1
status=$?
cat "$WRITE_OUT" >>"$log"
if [ "$status" -ne 2 ] ||
        ! grep -qF '143 (SIGTERM) when a SIGTERM' "$WRITE_OUT" ||
        ! grep -qF 'the edit was completed before slopuser ended' "$WRITE_OUT"; then
    fail "the usage text does not explain exit status 143 (status $status): $(cat "$WRITE_OUT")"
fi

# STATUS audit 2026-12-10: the test build must never fall back to the real /etc.
# `check` only reads, so the unfixed build read the host database instead.
"$BIN" check >"$WRITE_OUT" 2>&1
status=$?
cat "$WRITE_OUT" >>"$log"
if [ "$status" -ne 2 ] || ! grep -qF 'the test build requires --root DIR' "$WRITE_OUT"; then
    fail "the test build ran without --root (status $status): $(cat "$WRITE_OUT")"
fi

# A damaged intent record stops every edit until it is repaired by hand.
printf 'slopuser-intent 1\npasswd ../../escape\n' >"$ETC/.slopuser.intent"
chmod 0600 "$ETC/.slopuser.intent"
if "$BIN" --root "$ETC" groupadd badintent 5400 >"$WRITE_OUT" 2>&1; then
    fail "an edit ran with a damaged intent record"
fi
cat "$WRITE_OUT" >>"$log"
if ! grep -qF "$ETC/.slopuser.intent: unexpected file name" "$WRITE_OUT"; then
    fail "a damaged intent record was not explained: $(cat "$WRITE_OUT")"
fi
rm -f "$ETC/.slopuser.intent"
if ! "$BIN" --root "$ETC" check >"$CHECK_OUT" 2>&1; then
    fail "check fails after the crash tests: $(cat "$CHECK_OUT")"
fi

# A read-only /etc must fail without leaving a partial entry. Root (CAP_DAC_OVERRIDE)
# writes into a mode-0555 directory anyway, so the case runs only where a probe file
# cannot be created there.
chmod 0555 "$ETC"
if (: >"$ETC/.write-probe") 2>/dev/null; then
    rm -f "$ETC/.write-probe"
    chmod 0755 "$ETC"
    echo "slopuser-test: SKIP: read-only database (a mode-0555 directory is writable here; running as root?)"
    echo "SKIP: read-only database (a mode-0555 directory is writable here)" >>"$log"
else
    if run add charlie; then
        fail "add succeeded on a read-only database"
    fi
    chmod 0755 "$ETC"
    if grep -q '^charlie:' "$ETC/passwd"; then
        fail "read-only add left a passwd entry"
    fi
fi

# The production binary must refuse a non-root caller without touching /etc.
if [ ! -x "$PROD" ]; then
    fail "production slopuser is missing"
elif [ "$(id -u)" -ne 0 ]; then
    output=$("$PROD" add nobody 2>&1)
    status=$?
    if [ "$status" -eq 0 ]; then
        fail "production slopuser accepted a non-root caller"
    fi
    case "$output" in
        "slopuser: must be run as root") ;;
        *) fail "production slopuser did not report the exact root check: $output" ;;
    esac
else
    # As root the production binary would edit the host's /etc: never run it here.
    echo "slopuser-test: SKIP: production non-root check (running as root)"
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
    echo "checks: accounts, groups, locks, password hashes, crash-safe edits, lock waits, attempt-state reset and tamper refusal (D-194)"
    echo "timeout per password step: ${STEP_LIMIT}s"
    echo "result: $result"
    echo "log: $log"
} >"$report"

if [ "$failures" -ne 0 ]; then
    echo "slopuser-test: FAIL ($failures problem(s)); report: $report" >&2
    exit 1
fi
echo "slopuser-test: PASS; report: $report"
exit 0
