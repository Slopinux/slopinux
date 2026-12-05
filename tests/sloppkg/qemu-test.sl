#!/bin/slopsh
# slopsh-version: 1
# sloppkg inside the booted system (Stage 8 #7, criterion 6), run by the pkgtest unit of
# the image that scripts/make-sloppkg-initramfs.sh builds. The image trusts only the test
# key and has these repositories, all named "main" in repos.conf:
#   /srv/repo1  serial 2: hello 1.0 and hellodata 1.0
#   /srv/repo2  serial 3: also hello 2.0
#   /srv/repo3  serial 4: the same with one byte of the index flipped
# /pkgs holds a package with a damaged payload byte and one with a zero signature.
# Prints "sloppkg-qemu: PASS" or "sloppkg-qemu: FAIL ..." and powers off.

failures=0
pass() { printf 'ok: %s\n' "$1"; }
fail() {
    printf 'sloppkg-qemu: FAIL: %s\n' "$1"
    failures=$((failures + 1))
}
# expect DESCRIPTION WANTED-OUTPUT COMMAND...: the command succeeds and prints WANTED.
expect() {
    what=$1
    want=$2
    shift 2
    got=$("$@" 2>/tmp/err)
    status=$?
    if [ "$status" -eq 0 ] && [ "$got" = "$want" ]; then
        pass "$what"
    else
        fail "$what (status $status, output [$got], error [$(cat /tmp/err)])"
    fi
}
# refuse DESCRIPTION NEEDLE COMMAND...: the command fails with NEEDLE in its message and
# changes neither the installed packages nor the stored index.
refuse() {
    what=$1
    needle=$2
    shift 2
    before="$(sloppkg list)|$(sloppkg available)"
    "$@" >/tmp/out 2>/tmp/err
    status=$?
    after="$(sloppkg list)|$(sloppkg available)"
    if [ "$status" -ne 0 ] && grep -q "$needle" /tmp/err && [ "$before" = "$after" ]; then
        pass "$what"
    else
        fail "$what (status $status, error [$(cat /tmp/err)])"
    fi
}
use_repo() {
    printf 'repo = main file:///srv/%s\n' "$1" >/etc/slop/pkg/repos.conf
}

use_repo repo1
expect "update stores the signed index" "main: serial 2, 2 packages" sloppkg update
expect "install by name, dependency first" "installed hellodata 1.0
installed hello 1.0" sloppkg install hello
expect "the installed program runs" "Slopinux slophello: boot ok" /opt/hello/bin/hello
expect "the installed data file" "greeting from hellodata" cat /opt/hello/share/greeting
expect "list" "hello 1.0
hellodata 1.0" sloppkg list
expect "owner of the program" "hello" sloppkg owner /opt/hello/bin/hello

printf 'greeting = edited by the administrator\n' >/etc/hello.conf
use_repo repo2
expect "update to a newer index" "main: serial 3, 3 packages" sloppkg update
expect "upgrade everything" "upgraded hello 1.0 -> 2.0" sloppkg upgrade
expect "the modified config file is kept" "greeting = edited by the administrator" \
    cat /etc/hello.conf
expect "the new config file is beside it" "greeting = hello 2" cat /etc/hello.conf.slpkgnew
expect "the upgraded package's new file" "new in 2.0" cat /opt/hello/share/news

use_repo repo1
refuse "an older index (rollback)" "rollback refused" sloppkg update
use_repo repo3
refuse "a tampered index" "bad index signature" sloppkg update
use_repo repo2
refuse "a tampered package" "SHA-256 mismatch" sloppkg install /pkgs/tampered.slpkg
refuse "an unsigned package" "bad signature" sloppkg install /pkgs/unsigned.slpkg
refuse "removing a dependency" "depends on hellodata" sloppkg remove hellodata

expect "remove the package" "removed hello 2.0" sloppkg remove hello
expect "remove its dependency" "removed hellodata 1.0" sloppkg remove hellodata
expect "nothing is installed" "" sloppkg list
if [ -e /opt ]; then
    fail "the package directories are removed"
else
    pass "the package directories are removed"
fi
expect "the modified config file outlives the package" \
    "greeting = edited by the administrator" cat /etc/hello.conf

if [ "$failures" -eq 0 ]; then
    printf 'sloppkg-qemu: PASS\n'
else
    printf 'sloppkg-qemu: FAIL (%d checks)\n' "$failures"
fi
slopctl poweroff
