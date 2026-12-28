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
skips=0

mkdir -p "$REPORTS" "$LOGS" || exit 1
: >"$log"

fail() {
    echo "slopuser-auth-test: FAIL: $*" >&2
    echo "FAIL: $*" >>"$log"
    failures=$((failures + 1))
}

skip() {
    echo "slopuser-auth-test: SKIP: $*"
    echo "SKIP: $*" >>"$log"
    skips=$((skips + 1))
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
case "$builds" in
    *[![:space:]]*) ;;
    *) fail "SLOPUSER_AUTH_TEST_BUILDS must name at least one build" ;;
esac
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
    check_wipes "$BUILD/bin/login$suffix" $AUTH_WIPES "login_verify:1" "main:1"
    # shellcheck disable=SC2086
    check_wipes "$BUILD/bin/login-verify$suffix" $AUTH_WIPES "login_verify:1" \
        "login_read_request:1" "main:1"
    # shellcheck disable=SC2086
    check_wipes "$BUILD/bin/passwd$suffix" $AUTH_WIPES "verify_old_password|main:1" \
        "main:1"
    # shellcheck disable=SC2086
    check_wipes "$BUILD/bin/slopuser$suffix" $AUTH_WIPES "command_passwd|main:1"
done

# D-239: without root login-verify checks nothing, answers nothing and is not setuid.
# Its answers as root are run-test-login's; it must never read this host's accounts.
for suffix in $suffixes; do
    [ "$suffix" = regular ] && suffix=
    if [ "$(id -u)" -eq 0 ]; then
        skip "login-verify$suffix without root: this suite runs as root (run-test-login checks it as alice)"
        continue
    fi
    out=$(printf 'root\000guess\000' | "$BUILD/bin/login-verify$suffix" 2>>"$log" | wc -c)
    printf 'root\000guess\000' | "$BUILD/bin/login-verify$suffix" >/dev/null 2>>"$log"
    status=$?
    if [ "$status" -ne 2 ] || [ "$out" -ne 0 ]; then
        fail "login-verify$suffix without root: status $status, $out byte(s) of answer"
    fi
    [ -u "$BUILD/bin/login-verify$suffix" ] && fail "login-verify$suffix is setuid"
done

# getty does nothing without a terminal; what it does with one is login-termios-test.py's. It has no
# UBSan build.
case " $suffixes " in
    *" regular "*)
        out=$("$BUILD/bin/getty" </dev/null 2>&1)
        status=$?
        if [ "$status" -ne 1 ] || [ "$out" != "getty: stdin is not a terminal" ]; then
            fail "getty without a terminal: status $status, '$out'"
        fi
        ;;
esac

# D-083: the installed account tools carry no test-only hook; the check the build runs
# on them must also find the hooks in the test builds, or it proves nothing.
for suffix in $suffixes; do
    [ "$suffix" = regular ] && suffix=
    for name in login$suffix login-verify$suffix passwd$suffix slopuser$suffix; do
        if ! scripts/check-no-test-hooks.sh "$BUILD/bin/$name" >>"$log" 2>&1; then
            fail "$name contains a test-only hook (or is missing)"
        fi
    done
    if ! scripts/check-no-test-hooks.sh "$BUILD/lib/libslopauth$suffix.a" >>"$log" 2>&1; then
        fail "libslopauth$suffix.a contains a test-only hook (or is missing)"
    fi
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
    # The objects that would bring a hook into the library: one for each kind of hook.
    objects=$BUILD/obj
    [ -n "$suffix" ] && objects=$BUILD/obj/ubsan
    for name in slopuser-test/slopauth/db.o slopuser-test/slopauth/attempts.o \
            passwd-test/slopauth/auth.o; do
        scripts/check-no-test-hooks.sh "$objects/$name" >>"$log" 2>&1
        status=$?
        if [ "$status" -ne 1 ]; then
            fail "the test-hook check did not find the hooks in $name$suffix (status $status)"
        fi
    done
done

# The check itself fails closed: a search tool that is missing or fails must not
# pass as "no test-only hooks". Small crafted files stand in for the binaries.
hooks=$BUILD/test/slopuser-auth/hooks
rm -rf "$hooks"
mkdir -p "$hooks/bin" || exit 1
printf 'plain\000binary\n' >"$hooks/clean"
printf 'x\000SLOPUSER_TEST_KILL_AT\000--fail-drop\000' >"$hooks/hooked"
printf 'x\000auth_drop_privileges\000auth_test_fail_drop\000' >"$hooks/hook-symbol"
cp "$hooks/clean" "$hooks/-clean name" && cp "$hooks/hooked" "$hooks/-hooked name" || exit 1
# A file named exactly "-", which grep reads as standard input even after "--".
mkdir -p "$hooks/dash-clean" || exit 1
cp "$hooks/hooked" "$hooks/-" && cp "$hooks/clean" "$hooks/dash-clean/-" || exit 1

# expect_hooks STATUS LABEL FILE...: run the check in $hooks_dir (default $hooks), so
# that a relative name can start with "-", with standard input from $hooks_input
# (default /dev/null); STATUS is its expected exit status. Only a status of 0 may print
# "no test-only hooks".
hooks_dir=$hooks
hooks_input=/dev/null
expect_hooks() {
    want=$1
    label=$2
    shift 2
    out=$(cd "$hooks_dir" && "$root/scripts/check-no-test-hooks.sh" "$@" <"$hooks_input" 2>&1)
    got=$?
    printf '%s (status %s):\n%s\n' "$label" "$got" "$out" >>"$log"
    if [ "$got" -ne "$want" ]; then
        fail "test-hook check, $label: status $got, expected $want"
    elif [ "$want" -ne 0 ] && printf '%s\n' "$out" | grep -q 'no test-only hooks'; then
        fail "test-hook check, $label: reported no test-only hooks"
    fi
}

expect_hooks 0 "a clean file" "$hooks/clean"
expect_hooks 1 "a file with hooks" "$hooks/hooked"
expect_hooks 1 "a symbol table with only the hook of the privilege drop" "$hooks/hook-symbol"
expect_hooks 0 "a clean file named with a leading dash and a space" "-clean name"
expect_hooks 1 "a file with hooks named with a leading dash and a space" "-hooked name"
expect_hooks 1 "a file with hooks named -" "-"
# A clean file named "-" while standard input carries hooks: the file is checked.
hooks_dir=$hooks/dash-clean
hooks_input=$hooks/hooked
expect_hooks 0 "a clean file named - with hooks on standard input" "-"
hooks_dir=$hooks
hooks_input=/dev/null
expect_hooks 2 "a missing file" "$hooks/missing"
# Root, and a filesystem that does not enforce modes (the Docker Desktop bind mount),
# can still read the file after chmod 000; only then is the case skipped.
cp "$hooks/clean" "$hooks/unreadable" && chmod 000 "$hooks/unreadable" || exit 1
if [ -r "$hooks/unreadable" ]; then
    skip "test-hook check, an unreadable file: still readable after chmod 000 (root, or a filesystem that does not enforce file modes)"
else
    expect_hooks 2 "an unreadable file" "$hooks/unreadable"
fi

# Each case gets a PATH with only the search tools it names, as links to the real ones
# or as a stand-in that fails with status 2.
real_grep=$(command -v grep) && real_sort=$(command -v sort) && real_tr=$(command -v tr) || {
    fail "test-hook check: grep, sort or tr is not on PATH"
    real_grep=
}
if [ -n "$real_grep" ]; then
    for case in no-grep failing-grep no-sort failing-sort no-tr failing-tr; do
        dir=$hooks/bin/$case
        mkdir -p "$dir" || exit 1
        for tool in grep sort tr; do
            case "$case" in
                no-$tool) ;;
                failing-$tool) printf '#!/bin/sh\nexit 2\n' >"$dir/$tool" && chmod 755 "$dir/$tool" || exit 1 ;;
                *)
                    case "$tool" in
                        grep) real=$real_grep ;;
                        sort) real=$real_sort ;;
                        *) real=$real_tr ;;
                    esac
                    ln -s "$real" "$dir/$tool" || exit 1
                    ;;
            esac
        done
        for file in clean hooked; do
            out=$(PATH=$dir scripts/check-no-test-hooks.sh "$hooks/$file" </dev/null 2>&1)
            got=$?
            printf '%s, %s file (status %s):\n%s\n' "$case" "$file" "$got" "$out" >>"$log"
            if [ "$got" -ne 2 ]; then
                fail "test-hook check with $case, $file file: status $got, expected 2"
            fi
            case "$out" in
                *"no test-only hooks"*) fail "test-hook check with $case, $file file: reported no test-only hooks" ;;
            esac
        done
    done
fi

if [ "$failures" -eq 0 ]; then
    result=PASS
else
    result=FAIL
fi

{
    echo "test: password hash and lock convention (Stage 6 #5b)"
    echo "when: $stamp"
    echo "binary: $BIN"
    echo "checks: fixed PBKDF2 vector, malformed hashes, lock prefixes, hash round trip, line reader, wiped output buffers, shared attempt-policy schedule/parallel/reset/expiry/tamper cases (D-194), slop_wipe calls in login/login-verify/passwd/slopuser (builds: $builds), the login-verify request, getty without a terminal, no test-only hooks in login/login-verify/passwd/slopuser and libslopauth.a, and the hooks found in the test builds and their objects of the library, the test-hook check failing closed when grep, sort or tr is missing or fails"
    echo "result: $result"
    echo "skipped: $skips"
    echo "log: $log"
} >"$report"

if [ "$failures" -ne 0 ]; then
    echo "slopuser-auth-test: FAIL ($failures problem(s)); report: $report" >&2
    exit 1
fi
echo "slopuser-auth-test: PASS ($skips skipped); report: $report"
exit 0
