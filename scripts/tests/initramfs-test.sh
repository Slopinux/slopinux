#!/bin/sh
# Stage 1 #3: the initramfs contains exactly /. and /init, and /init is slophello.
set -u

root=$(CDPATH= cd -- "$(dirname -- "$0")/../.." && pwd)
cd "$root" || exit 1

BUILD=${BUILD:-build}
case "$BUILD" in
    /*) ;;
    *) BUILD="$root/$BUILD" ;;
esac

ARCHIVE=$BUILD/slopinux-initramfs.cpio
BIN=$BUILD/bin/slophello
TMP=$BUILD/test/initramfs
REPORTS=$BUILD/reports
LOGS=$BUILD/logs
stamp=$(date -u +%Y%m%dT%H%M%SZ)-$$
report="$REPORTS/initramfs-$stamp.txt"
log="$LOGS/initramfs-test-$stamp.log"
failures=0

mkdir -p "$TMP" "$REPORTS" "$LOGS" || exit 1
: >"$log"

fail() {
    echo "initramfs-test: FAIL: $*" >&2
    echo "FAIL: $*" >>"$log"
    failures=$((failures + 1))
}

if [ ! -f "$ARCHIVE" ]; then
    fail "$ARCHIVE is missing; run make initramfs first"
else
    if [ "$(head -c 6 "$ARCHIVE")" != "070701" ]; then
        fail "$ARCHIVE does not start with the newc magic 070701"
    fi

    if cpio -it --quiet <"$ARCHIVE" >"$TMP/list" 2>>"$log"; then
        echo "contents:" >>"$log"
        sed 's/^/    /' "$TMP/list" >>"$log"
    else
        fail "cannot list $ARCHIVE"
    fi

    if ! grep -qx '\./init' "$TMP/list" && ! grep -qx 'init' "$TMP/list"; then
        fail "archive has no /init"
    fi

    unexpected=$(grep -vE '^(\.|\./init|init)$' "$TMP/list")
    if [ -n "$unexpected" ]; then
        fail "unexpected archive members: $(echo "$unexpected" | tr '\n' ' ')"
    fi

    rm -rf "$TMP/root"
    mkdir -p "$TMP/root"
    if (cd "$TMP/root" && cpio -id --quiet <"$ARCHIVE") 2>>"$log"; then
        if [ ! -f "$TMP/root/init" ]; then
            fail "extracted archive has no init file"
        elif [ ! -x "$TMP/root/init" ]; then
            fail "extracted /init is not executable"
        elif ! cmp -s "$TMP/root/init" "$BIN"; then
            fail "archive /init differs from $BIN"
        fi
    else
        fail "cannot extract $ARCHIVE"
    fi
fi

if [ "$failures" -eq 0 ]; then
    result=PASS
else
    result=FAIL
fi

{
    echo "test: initramfs contents"
    echo "when: $stamp"
    echo "archive: $ARCHIVE"
    echo "checks: newc format, only . and ./init, /init executable and byte-identical to $BIN"
    echo "result: $result"
    echo "log: $log"
} >"$report"

if [ "$failures" -ne 0 ]; then
    echo "initramfs-test: FAIL ($failures problem(s)); report: $report" >&2
    exit 1
fi
echo "initramfs-test: PASS (/init is slophello, no extra files); report: $report"
exit 0
