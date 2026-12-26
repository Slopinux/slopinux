#!/bin/sh
# Stage 1 #3 / Stage 2 #2: initramfs archives contain exactly /init, which must be
# byte-identical to the expected binary. Checks every archive the build produces.
set -u

root=$(CDPATH= cd -- "$(dirname -- "$0")/../.." && pwd)
cd "$root" || exit 1

BUILD=${BUILD:-build}
case "$BUILD" in
    /*) ;;
    *) BUILD="$root/$BUILD" ;;
esac

TMP=$BUILD/test/initramfs
REPORTS=$BUILD/reports
LOGS=$BUILD/logs
stamp=$(date -u +%Y%m%dT%H%M%SZ)-$$
report="$REPORTS/initramfs-$stamp.txt"
log="$LOGS/initramfs-test-$stamp.log"
failures=0
cases=0

mkdir -p "$TMP" "$REPORTS" "$LOGS" || exit 1
: >"$log"

fail() {
    echo "initramfs-test: FAIL: $*" >&2
    echo "FAIL: $*" >>"$log"
    failures=$((failures + 1))
}

# check_archive <name> <archive> <binary>
check_archive() {
    name=$1
    archive=$2
    binary=$3
    work=$TMP/$name
    list=$work.list
    extract=$work.root
    cases=$((cases + 1))

    if [ ! -f "$archive" ]; then
        fail "$name: $archive is missing; run make initramfs/libc-test-initramfs first"
        return
    fi
    if [ "$(head -c 6 "$archive")" != "070701" ]; then
        fail "$name: $archive does not start with the newc magic 070701"
    fi
    if ! entries=$(python3 scripts/mkcpio.py --list "$archive" 2>>"$log"); then
        fail "$name: cannot list $archive"
        return
    fi
    printf '%s\n' "$entries" | cut -f1 >"$list"

    if ! grep -qx '\.' "$list"; then
        fail "$name: archive has no root directory entry"
    fi
    if ! grep -qx 'init' "$list"; then
        fail "$name: archive has no /init"
    fi

    unexpected=$(grep -vxE '^\.$|^init$' "$list")
    if [ -n "$unexpected" ]; then
        fail "$name: unexpected archive members: $(echo "$unexpected" | tr '\n' ' ')"
    fi

    rm -rf "$extract"
    mkdir -p "$extract"
    if python3 scripts/mkcpio.py --extract "$archive" "$extract" 2>>"$log"; then
        if [ ! -f "$extract/init" ]; then
            fail "$name: extracted archive has no init file"
        elif [ ! -x "$extract/init" ]; then
            fail "$name: extracted /init is not executable"
        elif ! cmp -s "$extract/init" "$binary"; then
            fail "$name: archive /init differs from $binary"
        fi
    else
        fail "$name: cannot extract $archive"
    fi
}

check_archive slophello "$BUILD/slopinux-initramfs.cpio" "$BUILD/bin/slophello"
check_archive libc-test "$BUILD/sloplibc-test-initramfs.cpio" "$BUILD/bin/libc-test"
check_archive libc-test-ubsan "$BUILD/sloplibc-test-ubsan-initramfs.cpio" \
    "$BUILD/bin/libc-test-ubsan"

# Unsafe rootfs paths must be refused before anything is removed or written.
unsafe_archive="$TMP/unsafe.cpio"
rm -f "$unsafe_archive"
if scripts/make-initramfs.sh "$BUILD/bin/slophello" "$unsafe_archive" \
        /tmp/build/slopinux-unsafe >"$TMP/unsafe1.log" 2>&1; then
    fail "make-initramfs accepted an absolute rootfs outside the repository"
fi
if scripts/make-initramfs.sh "$BUILD/bin/slophello" "$unsafe_archive" \
        ../build/slopinux-unsafe >"$TMP/unsafe2.log" 2>&1; then
    fail "make-initramfs accepted a relative rootfs escaping the repository"
fi
if [ -e "$unsafe_archive" ]; then
    fail "make-initramfs wrote an archive for an unsafe rootfs"
fi

# build/ itself must be refused too: removing it would wipe every build output. The
# script resolves paths from its own location, so run a copy in a scratch tree; a
# regression then wipes only the scratch tree's build/, never the real one.
guard_tree=$TMP/guard-tree
rm -rf "$guard_tree"
mkdir -p "$guard_tree/scripts" "$guard_tree/sdk" "$guard_tree/build/sub" || exit 1
cp scripts/make-initramfs.sh "$guard_tree/scripts/" || exit 1
# In a component's repository the script is in sdk/ (D-260).
cp scripts/make-initramfs.sh "$guard_tree/sdk/" || exit 1
for place in scripts sdk; do
    for unsafe in build build/ build/. build/sub/.. "$guard_tree/build" ../outside; do
        : >"$guard_tree/build/marker"
        rm -f "$unsafe_archive"
        if "$guard_tree/$place/make-initramfs.sh" "$BUILD/bin/slophello" "$unsafe_archive" \
                "$unsafe" >"$TMP/unsafe-build.log" 2>&1; then
            fail "make-initramfs accepted the build directory itself as rootfs: '$unsafe'"
        elif ! grep -q 'rootfs must be under' "$TMP/unsafe-build.log"; then
            fail "make-initramfs refused '$unsafe' for the wrong reason: $(head -n 1 "$TMP/unsafe-build.log")"
        fi
        if [ ! -e "$guard_tree/build/marker" ]; then
            fail "make-initramfs removed the build directory for rootfs '$unsafe'"
        fi
        if [ -e "$unsafe_archive" ]; then
            fail "make-initramfs wrote an archive for rootfs '$unsafe'"
        fi
    done
done
rm -rf "$guard_tree"

if [ "$failures" -eq 0 ]; then
    result=PASS
else
    result=FAIL
fi

{
    echo "test: initramfs contents"
    echo "when: $stamp"
    echo "archives: slophello, libc-test, libc-test-ubsan"
    echo "checks: newc format, root and init entries, /init executable and byte-identical; unsafe rootfs paths (outside build/ or build/ itself) refused"
    echo "result: $result"
    echo "log: $log"
} >"$report"

if [ "$failures" -ne 0 ]; then
    echo "initramfs-test: FAIL ($failures problem(s) in $cases archive(s)); report: $report" >&2
    exit 1
fi
echo "initramfs-test: PASS ($cases archives: /init is the expected binary); report: $report"
exit 0
