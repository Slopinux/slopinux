#!/bin/sh
# Fail if an account tool that goes into an image, or the library libslopauth.a that the
# account tools link, contains a test-only hook (D-083).
#
# The test builds of slopuser and passwd (-DSLOPUSER_TEST, -DSLOPPASSWD_TEST) read
# fault-injection variables (SLOPUSER_TEST_KILL_AT, _TERM_AT, _LOCK_WAIT, _FAIL_WRITE,
# _FAIL_SYNC) and passwd-test accepts --euid and --fail-drop to simulate identities and
# failed privilege drops. None of that may reach an installed binary. The Makefile runs
# this on slopuser, passwd, login and login-verify (and their UBSan builds) as part of
# their audit step, and on the library in the rule that makes it, so a build that would
# ship a hook fails; the auth suite runs it on the test builds and on their objects of the
# library's sources and requires it to fail there. The function auth_test_fail_drop has no
# text of its own to find, so its name in an object's or archive's symbols is searched too.
#
# usage: check-no-test-hooks.sh BINARY...   exit 0 clean, 1 hook found, 2 usage/IO error
# (an unreadable file, or grep, sort or tr missing or failing: the check fails closed)
set -u

if [ "$#" -eq 0 ]; then
    echo "usage: check-no-test-hooks.sh BINARY..." >&2
    exit 2
fi
status=0
for binary in "$@"; do
    if [ ! -f "$binary" ] || [ ! -r "$binary" ]; then
        echo "check-no-test-hooks: $binary: not a readable file" >&2
        status=2
        continue
    fi
    # One stage at a time, without pipefail in POSIX sh: grep exits 0 on a match and
    # 1 on none; anything else (2, or 127 when it cannot be run) is an error, and so is
    # any failure of sort or tr, which run on every file. Never "no hooks" on an error.
    # grep reads an operand "-" as standard input even after "--", so a relative name
    # that starts with "-" is passed as ./NAME.
    case "$binary" in
        -*) operand=./$binary ;;
        *) operand=$binary ;;
    esac
    matches=$(LC_ALL=C grep -a -o -e 'SLOPUSER_TEST_[A-Z_]*' -e '--euid' -e '--fail-drop' -e '--interrupt-verify' \
        -e 'auth_test_fail_drop' -- "$operand")
    searched=$?
    if [ "$searched" -gt 1 ]; then
        echo "check-no-test-hooks: $binary: grep failed (status $searched)" >&2
        status=2
        continue
    fi
    sorted=$(printf '%s\n' "$matches" | LC_ALL=C sort -u)
    stage=$?
    if [ "$stage" -ne 0 ]; then
        echo "check-no-test-hooks: $binary: sort failed (status $stage)" >&2
        status=2
        continue
    fi
    found=$(printf '%s' "$sorted" | tr '\n' ' ')
    stage=$?
    if [ "$stage" -ne 0 ]; then
        echo "check-no-test-hooks: $binary: tr failed (status $stage)" >&2
        status=2
        continue
    fi
    if [ "$searched" -eq 0 ]; then
        echo "check-no-test-hooks: $binary contains test-only hooks: $found" >&2
        [ "$status" -eq 0 ] && status=1
    else
        echo "check-no-test-hooks: $binary: no test-only hooks"
    fi
done
exit "$status"
