#!/bin/sh
# ARCHITECTURE.md §8 for the slopcc build of sloplibc (Stage 8 #14i, D-145): two clean
# builds of `make slopcc-libc slopcc-libc-initramfs` in build directories with different
# names must give byte-identical start.o, libraries, programs and initramfs archives.
# Since Stage 8 #14j (D-149 choice 13) the same build holds every other C component and
# C test program: libslopcrypto.a, libslopauth.a, every program of slop/bin, which must be
# exactly those of the Makefile's SLOPB_ALL_PROGRAMS since 14k (not the link maps, which name the build
# directory) and the five images made from them
# (`slopcc-components-images`; the stage 6 root image needs fakeroot, like the default
# build's in repro-check). Since Stage 8 #14k (D-150) also the UBSan builds: their start.o
# and four archives, their programs (in slop/bin with the others) and the four UBSan
# images (`slopcc-components-ubsan-images`). Since Stage 8 #14n (D-219) also slophello's package
# and recipe, by their SHA256SUMS, which lists every file of theirs; the program in it must be
# that of the slopcc build, which has other rules. Both builds use the pinned slopcc (D-278).
# Kept apart from repro-test.sh (make repro-check) and run last in make check (D-145
# choice 13), so that a failure of the slopcc build cannot stop make check before a
# target of the default build.
set -u

root=$(CDPATH= cd -- "$(dirname -- "$0")/../.." && pwd)
cd "$root" || exit 1

BUILD=${BUILD:-build}
case "$BUILD" in
    /*) ;;
    *) BUILD="$root/$BUILD" ;;
esac

TMP=$BUILD/test/repro-slopcc
B1=$TMP/b1
# Exercise a deep checkout: repeating this prefix on each component input
# used to exceed Linux's per-argument limit for the outer shell command.
B2=$TMP/b2/long-build-directory-for-slopcc-component-input-lists-in-nested-worktrees
REPORTS=$BUILD/reports
LOGS=$BUILD/logs
NOTES=$TMP/failures
stamp=$(date -u +%Y%m%dT%H%M%SZ)-$$
report="$REPORTS/slopcc-repro-$stamp.txt"
log1="$LOGS/slopcc-repro-b1-$stamp.log"
log2="$LOGS/slopcc-repro-b2-$stamp.log"
failures=0

mkdir -p "$REPORTS" "$LOGS" || exit 1
rm -rf "$TMP"
mkdir -p "$TMP" || exit 1
: >"$NOTES"

fail() {
    echo "slopcc-libc-repro: FAIL: $*" >&2
    echo "$*" >>"$NOTES"
    failures=$((failures + 1))
}

# The drivers in some of the images are a stand-in's: make check fetches no kernel (D-283).
"${PYTHON:-python3}" -B scripts/tests/kernelfixture.py "$TMP/kernel" || exit 1
MODULES_ROOT=$TMP/kernel/modules
export MODULES_ROOT

if ! make --no-print-directory BUILD="$B1" KERNEL="$TMP/kernel/vmlinuz" slopcc-libc slopcc-libc-initramfs \
        slopcc-components-images slopcc-components-ubsan-images slophello-package >"$log1" 2>&1; then
    fail "first build failed; log: $log1"
fi
if ! make --no-print-directory BUILD="$B2" KERNEL="$TMP/kernel/vmlinuz" slopcc-libc slopcc-libc-initramfs \
        slopcc-components-images slopcc-components-ubsan-images slophello-package >"$log2" 2>&1; then
    fail "second build failed; log: $log2"
fi

for build in "$B1" "$B2"; do
    [ ! -e "$build/kernel" ] || fail "a clean build fetched the pinned kernel"
done

compare_pair() {
    if [ -f "$2" ] && [ -f "$3" ]; then
        if ! cmp -s "$2" "$3"; then
            fail "two clean builds produced different $1"
        fi
    else
        fail "a clean build did not produce $1"
    fi
}

for f in slop/obj/sloplibc/arch/x86_64/start.o slop/lib/libsloplibc.a \
         slop/lib/libsloplibc-debug.a slop/bin/libc-test slop/bin/libc-test-debug \
         slopcc-libc-test-initramfs.cpio slopcc-libc-test-debug-initramfs.cpio; do
    compare_pair "$f" "$B1/$f" "$B2/$f"
done
for f in slop/lib/libslopcrypto.a slop/lib/libslopauth.a \
         slop/obj/ubsan/sloplibc/arch/x86_64/start.o \
         slop/lib/libsloplibc-ubsan.a slop/lib/libsloplibc-ubsan-debug.a \
         slop/lib/libslopcrypto-ubsan.a slop/lib/libslopauth-ubsan.a; do
    compare_pair "$f" "$B1/$f" "$B2/$f"
done
# SLOPCC_REPRO_PROGRAMS (from the Makefile's SLOPB_ALL_PROGRAMS) names the programs of
# the components (D-149) and the UBSan programs (D-150); slop/bin must hold exactly
# those besides libc-test and libc-test-debug, each byte-identical in both builds.
slop_programs=0
for name in ${SLOPCC_REPRO_PROGRAMS:-}; do
    compare_pair "slop/bin/$name" "$B1/slop/bin/$name" "$B2/slop/bin/$name"
    slop_programs=$((slop_programs + 1))
done
# The 38 plain programs of the components and the 20 UBSan ones; fewer means the build lost some.
[ "$slop_programs" -ge 58 ] || fail "SLOPCC_REPRO_PROGRAMS names only $slop_programs programs"
for p in "$B1"/slop/bin/*; do
    name=${p##*/}
    case " $name " in
        *".map "|" libc-test "|" libc-test-debug ") continue ;;
    esac
    case " ${SLOPCC_REPRO_PROGRAMS:-} " in
        *" $name "*) ;;
        *) fail "slop/bin/$name is not one of SLOPCC_REPRO_PROGRAMS" ;;
    esac
done
for f in slopcc-initramfs.cpio slopcc-slopinit-initramfs.cpio slopcc-login-initramfs.cpio \
         slopcc-slopnet-initramfs.cpio slopcc-stage6-root.img \
         slopcc-libc-test-ubsan-initramfs.cpio slopcc-slopinit-ubsan-initramfs.cpio \
         slopcc-login-ubsan-initramfs.cpio slopcc-stage6-root-ubsan.img \
         slophello-package/build/release/SHA256SUMS; do
    compare_pair "$f" "$B1/$f" "$B2/$f"
done

# The two commands of slophello's recipe give the slopcc build's slophello. The one in its package has the
# library that the pinned slopcc brings, which can be older than sloplibc/ here (until D-261 step 4).
tools=$B1/slopcc-packages/packages/slopcc/payload/bin
if ! "$tools/slopcc" -c -Isloplibc/include -o "$TMP/slophello.o" slophello/slophello.c ||
        ! "$tools/slopld" -static -o "$TMP/slophello" "$TMP/slophello.o" \
            "$B1/slop/obj/sloplibc/arch/x86_64/start.o" "$B1/slop/lib/libsloplibc.a" ||
        ! cmp -s "$B1/slop/bin/slophello" "$TMP/slophello"; then
    fail "the commands of slophello's recipe do not give the slopcc build's slophello"
fi

if [ "$failures" -eq 0 ]; then
    result=PASS
else
    result=FAIL
fi
{
    echo "test: reproducibility of the slopcc build of sloplibc"
    echo "when: $stamp"
    echo "builds: $B1, $B2"
    echo "checks: slop/ start.o, libsloplibc.a, libsloplibc-debug.a, libc-test, libc-test-debug and the two slopcc-libc-test initramfs archives; since 14j libslopcrypto.a, libslopauth.a, the $slop_programs component programs of slop/bin and the five slopcc component images; since 14k the UBSan start.o, the four UBSan archives and the four UBSan images; since 14n the SHA256SUMS of slophello's package are byte-identical; the commands of its recipe give the slopcc build's slophello"
    echo "result: $result"
    if [ -s "$NOTES" ]; then
        sed 's/^/failure: /' "$NOTES"
    fi
    echo "logs: $log1, $log2"
} >"$report"

if [ "$failures" -ne 0 ]; then
    echo "slopcc-libc-repro: FAIL ($failures problem(s)); report: $report" >&2
    exit 1
fi
echo "slopcc-libc-repro: PASS (two clean builds of the slopcc build are byte-identical); report: $report"
exit 0
