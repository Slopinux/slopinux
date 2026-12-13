#!/bin/sh
# ARCHITECTURE.md §8: two clean builds on the same host must be bit-identical.
# Builds twice into separate build directories and compares the runtime binary and
# the initramfs archive.
set -u

root=$(CDPATH= cd -- "$(dirname -- "$0")/../.." && pwd)
cd "$root" || exit 1

BUILD=${BUILD:-build}
case "$BUILD" in
    /*) ;;
    *) BUILD="$root/$BUILD" ;;
esac

TMP=$BUILD/test/repro
B1=$TMP/b1
B2=$TMP/b2
REPORTS=$BUILD/reports
LOGS=$BUILD/logs
NOTES=$TMP/failures
stamp=$(date -u +%Y%m%dT%H%M%SZ)-$$
report="$REPORTS/repro-$stamp.txt"
log1="$LOGS/repro-b1-$stamp.log"
log2="$LOGS/repro-b2-$stamp.log"
failures=0

mkdir -p "$REPORTS" "$LOGS" || exit 1
rm -rf "$TMP"
mkdir -p "$TMP" || exit 1
: >"$NOTES"

fail() {
    echo "repro-test: FAIL: $*" >&2
    echo "$*" >>"$NOTES"
    failures=$((failures + 1))
}

if ! make --no-print-directory BUILD="$B1" all initramfs libc-test-initramfs \
        malloc-debug libc-test-debug libc-test-ubsan libc-test-ubsan-debug \
        malloc-debug-ubsan malloc-test ubsan-trap libc-test-ubsan-initramfs \
        slopinit-test slopinit-selftest slopinit-test-service journal-fuzz \
        slopinit-initramfs slopinit-reboot-initramfs slopinit-sigterm-initramfs \
        slopinit-sigint-initramfs slopinit-nolog-initramfs slopsh-initramfs \
        login-initramfs slopsh-ubsan ubsan-components \
        stage6-disk-image stage6-root-image rust-test-initramfs spam-unit-initramfs spam-core-initramfs spam-repo-initramfs spam-publish-initramfs spam-http-initramfs spam-https-initramfs slopnet-parser-test resolv-test spam-sandbox-initramfs spam-build-initramfs \
        slopcc-libc slopcc-libc-initramfs slopcc-components-images \
        >"$log1" 2>&1; then
    fail "first build failed; log: $log1"
fi
if ! make --no-print-directory BUILD="$B2" all initramfs libc-test-initramfs \
        malloc-debug libc-test-debug libc-test-ubsan libc-test-ubsan-debug \
        malloc-debug-ubsan malloc-test ubsan-trap libc-test-ubsan-initramfs \
        slopinit-test slopinit-selftest slopinit-test-service journal-fuzz \
        slopinit-initramfs slopinit-reboot-initramfs slopinit-sigterm-initramfs \
        slopinit-sigint-initramfs slopinit-nolog-initramfs slopsh-initramfs \
        login-initramfs slopsh-ubsan ubsan-components \
        stage6-disk-image stage6-root-image rust-test-initramfs spam-unit-initramfs spam-core-initramfs spam-repo-initramfs spam-publish-initramfs spam-http-initramfs spam-https-initramfs slopnet-parser-test resolv-test spam-sandbox-initramfs spam-build-initramfs \
        slopcc-libc slopcc-libc-initramfs slopcc-components-images \
        >"$log2" 2>&1; then
    fail "second build failed; log: $log2"
fi

compare_pair() {
    name=$1
    first=$2
    second=$3
    if [ -f "$first" ] && [ -f "$second" ]; then
        if ! cmp -s "$first" "$second"; then
            fail "two clean builds produced different $name"
        fi
    else
        fail "a clean build did not produce $name"
    fi
}

compare_pair "slophello" "$B1/bin/slophello" "$B2/bin/slophello"
compare_pair "libc-test" "$B1/bin/libc-test" "$B2/bin/libc-test"
compare_pair "libc-test-debug" "$B1/bin/libc-test-debug" "$B2/bin/libc-test-debug"
compare_pair "malloc-debug" "$B1/bin/malloc-debug" "$B2/bin/malloc-debug"
compare_pair "libc-test-ubsan" "$B1/bin/libc-test-ubsan" "$B2/bin/libc-test-ubsan"
compare_pair "ubsan-trap" "$B1/bin/ubsan-trap" "$B2/bin/ubsan-trap"
compare_pair "libc-test-ubsan-debug" \
    "$B1/bin/libc-test-ubsan-debug" "$B2/bin/libc-test-ubsan-debug"
compare_pair "malloc-debug-ubsan" "$B1/bin/malloc-debug-ubsan" "$B2/bin/malloc-debug-ubsan"
for b in malloc-test malloc-test-debug malloc-test-ubsan malloc-test-ubsan-debug \
    malloc-scale-rust; do
    compare_pair "$b" "$B1/bin/$b" "$B2/bin/$b"
done
compare_pair "libc-test-ubsan initramfs" \
    "$B1/sloplibc-test-ubsan-initramfs.cpio" "$B2/sloplibc-test-ubsan-initramfs.cpio"
compare_pair "slophello initramfs" \
    "$B1/slopinux-initramfs.cpio" "$B2/slopinux-initramfs.cpio"
compare_pair "libc-test initramfs" \
    "$B1/sloplibc-test-initramfs.cpio" "$B2/sloplibc-test-initramfs.cpio"
compare_pair "slopinit" "$B1/bin/slopinit" "$B2/bin/slopinit"
compare_pair "slopctl" "$B1/bin/slopctl" "$B2/bin/slopctl"
compare_pair "sloplogd" "$B1/bin/sloplogd" "$B2/bin/sloplogd"
compare_pair "sloplog" "$B1/bin/sloplog" "$B2/bin/sloplog"
compare_pair "journal-test" "$B1/bin/journal-test" "$B2/bin/journal-test"
compare_pair "ratelimit-test" "$B1/bin/ratelimit-test" "$B2/bin/ratelimit-test"
compare_pair "ratelimit-test-ubsan" \
    "$B1/bin/ratelimit-test-ubsan" "$B2/bin/ratelimit-test-ubsan"
compare_pair "journal-fuzz" "$B1/bin/journal-fuzz" "$B2/bin/journal-fuzz"
compare_pair "journal-fuzz-debug" \
    "$B1/bin/journal-fuzz-debug" "$B2/bin/journal-fuzz-debug"
compare_pair "journal-fuzz-ubsan" \
    "$B1/bin/journal-fuzz-ubsan" "$B2/bin/journal-fuzz-ubsan"
compare_pair "slopinit-selftest" "$B1/bin/slopinit-selftest" "$B2/bin/slopinit-selftest"
compare_pair "slopinit-test-service" \
    "$B1/bin/slopinit-test-service" "$B2/bin/slopinit-test-service"
compare_pair "slopinit-test" "$B1/bin/slopinit-test" "$B2/bin/slopinit-test"
compare_pair "slopbox" "$B1/bin/slopbox" "$B2/bin/slopbox"
compare_pair "slopsh" "$B1/bin/slopsh" "$B2/bin/slopsh"
compare_pair "slopsh-ubsan" "$B1/bin/slopsh-ubsan" "$B2/bin/slopsh-ubsan"
compare_pair "stage6-disk-test" "$B1/bin/stage6-disk-test" "$B2/bin/stage6-disk-test"
compare_pair "stage6 disk image" "$B1/stage6-disk.img" "$B2/stage6-disk.img"
compare_pair "stage6-journal-record" "$B1/bin/stage6-journal-record" "$B2/bin/stage6-journal-record"
compare_pair "stage6-crash-writer" "$B1/bin/stage6-crash-writer" "$B2/bin/stage6-crash-writer"
compare_pair "stage6 root image" "$B1/stage6-root.img" "$B2/stage6-root.img"
compare_pair "slopcrypto-test" "$B1/bin/slopcrypto-test" "$B2/bin/slopcrypto-test"
compare_pair "slopcrypto-test-ubsan" "$B1/bin/slopcrypto-test-ubsan" "$B2/bin/slopcrypto-test-ubsan"
compare_pair "slopuser" "$B1/bin/slopuser" "$B2/bin/slopuser"
compare_pair "slopuser-test" "$B1/bin/slopuser-test" "$B2/bin/slopuser-test"
compare_pair "getty" "$B1/bin/getty" "$B2/bin/getty"
compare_pair "login" "$B1/bin/login" "$B2/bin/login"
compare_pair "passwd" "$B1/bin/passwd" "$B2/bin/passwd"
compare_pair "passwd-test" "$B1/bin/passwd-test" "$B2/bin/passwd-test"
compare_pair "slopuser-auth-test" \
    "$B1/bin/slopuser-auth-test" "$B2/bin/slopuser-auth-test"
compare_pair "slopinit-ubsan" "$B1/bin/slopinit-ubsan" "$B2/bin/slopinit-ubsan"
compare_pair "slopctl-ubsan" "$B1/bin/slopctl-ubsan" "$B2/bin/slopctl-ubsan"
compare_pair "sloplogd-ubsan" "$B1/bin/sloplogd-ubsan" "$B2/bin/sloplogd-ubsan"
compare_pair "slopbox-ubsan" "$B1/bin/slopbox-ubsan" "$B2/bin/slopbox-ubsan"
compare_pair "slopuser-ubsan" "$B1/bin/slopuser-ubsan" "$B2/bin/slopuser-ubsan"
compare_pair "slopuser-test-ubsan" \
    "$B1/bin/slopuser-test-ubsan" "$B2/bin/slopuser-test-ubsan"
compare_pair "login-ubsan" "$B1/bin/login-ubsan" "$B2/bin/login-ubsan"
compare_pair "passwd-ubsan" "$B1/bin/passwd-ubsan" "$B2/bin/passwd-ubsan"
compare_pair "passwd-test-ubsan" \
    "$B1/bin/passwd-test-ubsan" "$B2/bin/passwd-test-ubsan"
compare_pair "slopsh-fault-test-ubsan" "$B1/bin/slopsh-fault-test-ubsan" "$B2/bin/slopsh-fault-test-ubsan"
compare_pair "slopnet" "$B1/bin/slopnet" "$B2/bin/slopnet"
compare_pair "slopnet-parser-test" "$B1/bin/slopnet-parser-test" "$B2/bin/slopnet-parser-test"
compare_pair "resolv-test" "$B1/bin/resolv-test" "$B2/bin/resolv-test"
compare_pair "slopinit initramfs" \
    "$B1/slopinit-initramfs.cpio" "$B2/slopinit-initramfs.cpio"
compare_pair "slopinit reboot initramfs" \
    "$B1/slopinit-reboot-initramfs.cpio" "$B2/slopinit-reboot-initramfs.cpio"
compare_pair "slopinit SIGTERM initramfs" \
    "$B1/slopinit-sigterm-initramfs.cpio" "$B2/slopinit-sigterm-initramfs.cpio"
compare_pair "slopinit SIGINT initramfs" \
    "$B1/slopinit-sigint-initramfs.cpio" "$B2/slopinit-sigint-initramfs.cpio"
compare_pair "slopinit nolog initramfs" \
    "$B1/slopinit-nolog-initramfs.cpio" "$B2/slopinit-nolog-initramfs.cpio"
compare_pair "slopsh initramfs" \
    "$B1/slopsh-initramfs.cpio" "$B2/slopsh-initramfs.cpio"
compare_pair "login initramfs" \
    "$B1/login-initramfs.cpio" "$B2/login-initramfs.cpio"
compare_pair "rust-test" "$B1/bin/rust-test" "$B2/bin/rust-test"
compare_pair "slopcc" "$B1/bin/slopcc" "$B2/bin/slopcc"
compare_pair "slopcc-ubsan" "$B1/bin/slopcc-ubsan" "$B2/bin/slopcc-ubsan"
compare_pair "slopcc-pp-fuzz" "$B1/bin/slopcc-pp-fuzz" "$B2/bin/slopcc-pp-fuzz"
compare_pair "slopcc-parse-fuzz" "$B1/bin/slopcc-parse-fuzz" "$B2/bin/slopcc-parse-fuzz"
compare_pair "slopcc-sema-fuzz" "$B1/bin/slopcc-sema-fuzz" "$B2/bin/slopcc-sema-fuzz"
compare_pair "slopas" "$B1/bin/slopas" "$B2/bin/slopas"
compare_pair "slopas-ubsan" "$B1/bin/slopas-ubsan" "$B2/bin/slopas-ubsan"
compare_pair "slopas-fuzz" "$B1/bin/slopas-fuzz" "$B2/bin/slopas-fuzz"
compare_pair "slopld" "$B1/bin/slopld" "$B2/bin/slopld"
compare_pair "slopld-ubsan" "$B1/bin/slopld-ubsan" "$B2/bin/slopld-ubsan"
compare_pair "sloparc" "$B1/bin/sloparc" "$B2/bin/sloparc"
compare_pair "sloparc-ubsan" "$B1/bin/sloparc-ubsan" "$B2/bin/sloparc-ubsan"
compare_pair "slopld-fuzz" "$B1/bin/slopld-fuzz" "$B2/bin/slopld-fuzz"
# The slopcc build (Stage 8 #14i, D-145): sloplibc and libc-test built by slopcc,
# slopas, sloparc and slopld alone, in directories with different names.
for f in obj/sloplibc/arch/x86_64/start.o lib/libsloplibc.a lib/libsloplibc-debug.a \
         bin/libc-test bin/libc-test-debug; do
    compare_pair "slopcc build $f" "$B1/slop/$f" "$B2/slop/$f"
done
# Since 14j (D-147) the same build holds every other C component and the C test
# programs: libslopcrypto.a and every program of build/slop/bin (not the link maps,
# which name the build directory), and the images made from them.
compare_pair "slopcc build lib/libslopcrypto.a" "$B1/slop/lib/libslopcrypto.a" \
    "$B2/slop/lib/libslopcrypto.a"
slop_programs=0
for p in "$B1"/slop/bin/*; do
    f=bin/${p##*/}
    case "$f" in
        *.map|bin/libc-test|bin/libc-test-debug) continue ;;
    esac
    compare_pair "slopcc build $f" "$B1/slop/$f" "$B2/slop/$f"
    slop_programs=$((slop_programs + 1))
done
[ "$slop_programs" -ge 34 ] || fail "only $slop_programs programs in $B1/slop/bin"
for f in slopcc-initramfs.cpio slopcc-slopinit-initramfs.cpio slopcc-login-initramfs.cpio \
         slopcc-slopnet-initramfs.cpio slopcc-stage6-root.img; do
    compare_pair "$f" "$B1/$f" "$B2/$f"
done
compare_pair "slopcc-libc-test-initramfs.cpio" "$B1/slopcc-libc-test-initramfs.cpio" \
    "$B2/slopcc-libc-test-initramfs.cpio"
compare_pair "slopcc-libc-test-debug-initramfs.cpio" \
    "$B1/slopcc-libc-test-debug-initramfs.cpio" "$B2/slopcc-libc-test-debug-initramfs.cpio"
compare_pair "spam-unit" "$B1/bin/spam-unit" "$B2/bin/spam-unit"
compare_pair "spam-fuzz" "$B1/bin/spam-fuzz" "$B2/bin/spam-fuzz"
compare_pair "spam-codec" "$B1/bin/spam-codec" "$B2/bin/spam-codec"
compare_pair "spam-package" "$B1/bin/spam-package" "$B2/bin/spam-package"
compare_pair "spam" "$B1/bin/spam" "$B2/bin/spam"
compare_pair "spam-fault" "$B1/bin/spam-fault" "$B2/bin/spam-fault"
compare_pair "spam-core-fixture" "$B1/bin/spam-core-fixture" "$B2/bin/spam-core-fixture"
compare_pair "spam-repo-fixture" "$B1/bin/spam-repo-fixture" "$B2/bin/spam-repo-fixture"
compare_pair "spam-core-selftest" "$B1/bin/spam-core-selftest" "$B2/bin/spam-core-selftest"
compare_pair "sloptls-test" "$B1/bin/sloptls-test" "$B2/bin/sloptls-test"
compare_pair "sloptls-test-ubsan" "$B1/bin/sloptls-test-ubsan" "$B2/bin/sloptls-test-ubsan"
compare_pair "sloptls-fuzz" "$B1/bin/sloptls-fuzz" "$B2/bin/sloptls-fuzz"
compare_pair "sloptls-trace" "$B1/bin/sloptls-trace" "$B2/bin/sloptls-trace"
compare_pair "sloptls-trace-ubsan" "$B1/bin/sloptls-trace-ubsan" "$B2/bin/sloptls-trace-ubsan"
compare_pair "sloptls-loopback" "$B1/bin/sloptls-loopback" "$B2/bin/sloptls-loopback"
compare_pair "spam-http-test" "$B1/bin/spam-http-test" "$B2/bin/spam-http-test"
compare_pair "spam-archive" "$B1/bin/spam-archive" "$B2/bin/spam-archive"
compare_pair "spam-build-fixture" "$B1/bin/spam-build-fixture" "$B2/bin/spam-build-fixture"
compare_pair "spam-https-test" "$B1/bin/spam-https-test" "$B2/bin/spam-https-test"
compare_pair "spam-https-test-ubsan" "$B1/bin/spam-https-test-ubsan" "$B2/bin/spam-https-test-ubsan"
compare_pair "spam-core initramfs" "$B1/spam-core-initramfs.cpio" "$B2/spam-core-initramfs.cpio"
compare_pair "spam-sandbox-test" "$B1/bin/spam-sandbox-test" "$B2/bin/spam-sandbox-test"
compare_pair "spam-sandbox-selftest" "$B1/bin/spam-sandbox-selftest" "$B2/bin/spam-sandbox-selftest"
compare_pair "sandbox-probe" "$B1/bin/sandbox-probe" "$B2/bin/sandbox-probe"
compare_pair "spam-sandbox initramfs" "$B1/spam-sandbox-initramfs.cpio" "$B2/spam-sandbox-initramfs.cpio"
compare_pair "spam-build-selftest" "$B1/bin/spam-build-selftest" "$B2/bin/spam-build-selftest"
compare_pair "spam-build initramfs" "$B1/spam-build-initramfs.cpio" "$B2/spam-build-initramfs.cpio"
compare_pair "spam-repo-selftest" "$B1/bin/spam-repo-selftest" "$B2/bin/spam-repo-selftest"
compare_pair "spam-repo initramfs" "$B1/spam-repo-initramfs.cpio" "$B2/spam-repo-initramfs.cpio"
compare_pair "spam-publish-selftest" "$B1/bin/spam-publish-selftest" "$B2/bin/spam-publish-selftest"
compare_pair "spam-publish initramfs" "$B1/spam-publish-initramfs.cpio" "$B2/spam-publish-initramfs.cpio"
compare_pair "spam-http-selftest" "$B1/bin/spam-http-selftest" "$B2/bin/spam-http-selftest"
compare_pair "spam-http initramfs" "$B1/spam-http-initramfs.cpio" "$B2/spam-http-initramfs.cpio"
compare_pair "spam-https-selftest" "$B1/bin/spam-https-selftest" "$B2/bin/spam-https-selftest"
compare_pair "spam-https initramfs" "$B1/spam-https-initramfs.cpio" "$B2/spam-https-initramfs.cpio"
compare_pair "spam-unit initramfs" \
    "$B1/spam-unit-initramfs.cpio" "$B2/spam-unit-initramfs.cpio"
compare_pair "rust-test initramfs" \
    "$B1/rust-test-initramfs.cpio" "$B2/rust-test-initramfs.cpio"

if [ "$failures" -eq 0 ]; then
    result=PASS
else
    result=FAIL
fi

{
    echo "test: build reproducibility"
    echo "when: $stamp"
    echo "builds: $B1, $B2"
    echo "checks: slophello, libc-test, libc-test-debug, libc-test-ubsan, libc-test-ubsan-debug, malloc-debug, malloc-debug-ubsan, the malloc-test programs (four allocator builds and malloc-scale-rust), ubsan-trap, slopinit, slopctl, sloplogd, sloplog, journal-test, ratelimit-test (default/UBSan), journal-fuzz (default/debug/UBSan), the slopinit test binaries, slopbox, slopsh, slopcrypto-test, slopcrypto-test-ubsan, slopuser, slopuser-test, getty, login, passwd, passwd-test, slopuser-auth-test, slopinit/slopctl/sloplogd/slopbox/slopuser/login/passwd and the slopuser/passwd test builds with UBSan traps, stage6-disk-test, stage6-journal-record, stage6-crash-writer, slopnet, slopnet-parser-test, resolv-test, the Stage 6 disk and root images (the root image with its ext4 journal), rust-test (Stage 8 #1), spam-unit, spam-fuzz, spam-codec and spam-package (Stage 8 #3/#4), the spam CLI/core test programs, spam-http-test (Stage 8 #10), spam-http-selftest (Stage 8 #10 part 2), spam-https-selftest (Stage 8 #13 part 6), spam-https-test and spam-https-test-ubsan (Stage 8 #13 part 5), sloptls-test, sloptls-test-ubsan and sloptls-fuzz (Stage 8 #13 part 3), sloptls-trace, sloptls-trace-ubsan and sloptls-loopback (part 4), spam-archive (Stage 8 #11 part 2), spam-build-fixture and spam-build-selftest (part 3), slopcc, slopcc-ubsan, slopcc-pp-fuzz, slopcc-parse-fuzz, slopcc-sema-fuzz, slopas, slopas-ubsan, slopas-fuzz, slopld, slopld-ubsan, sloparc, sloparc-ubsan and slopld-fuzz (Stage 8 #14), the slopcc build of sloplibc (start.o, libsloplibc.a, libsloplibc-debug.a) and of libc-test and libc-test-debug (Stage 8 #14i), of libslopcrypto.a and every other program of build/slop/bin (Stage 8 #14j) and all nineteen initramfs archives, the six of the slopcc build and its Stage 6 root image are byte-identical"
    echo "result: $result"
    if [ -s "$NOTES" ]; then
        sed 's/^/failure: /' "$NOTES"
    fi
    echo "logs: $log1, $log2"
} >"$report"

if [ "$failures" -ne 0 ]; then
    echo "repro-test: FAIL ($failures problem(s)); report: $report" >&2
    exit 1
fi
echo "repro-test: PASS (two clean builds are byte-identical); report: $report"
exit 0
