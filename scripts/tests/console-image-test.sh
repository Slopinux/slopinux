#!/bin/sh
# The console suites boot the image they claim to test (#101 review). Each of
# run-test-login, run-test-login-ubsan, run-test-login-termios and run-test-slopsh
# run through their real make targets and harnesses, which start QEMU through a
# nested make (run-login, run-login-ubsan, run-login-survivor, run); a fake
# qemu-system-x86_64 on PATH records its arguments and exits at once, so no guest
# boots. The -initrd argument QEMU really got must be the
# suite's own image, the UBSan login suite's image must differ from the normal one,
# and each harness report must record the booted image and pass its own check of it.
# The harness itself fails (there is no login prompt); only the image is checked here.
# A last case runs three of the suites together under make -j with output sync (D-189).
# Images must already be built (the Makefile target depends on them).
set -u

root=$(CDPATH= cd -- "$(dirname -- "$0")/../.." && pwd)
cd "$root" || exit 1

BUILD=${BUILD:-build}
case "$BUILD" in
    /*) ;;
    *) BUILD="$root/$BUILD" ;;
esac
MAKE=${MAKE:-make}
TMP=$BUILD/test/console-image
stamp=$(date -u +%Y%m%dT%H%M%SZ)-$$
report="$BUILD/reports/console-image-$stamp.txt"
log="$BUILD/logs/console-image-test-$stamp.log"
failures=0
cases=0

rm -rf "$TMP"
mkdir -p "$TMP/bin" "$BUILD/reports" "$BUILD/logs" || exit 1
: >"$log"

fail() {
    echo "console-image-test: FAIL: $*" >&2
    echo "FAIL: $*" >>"$log"
    failures=$((failures + 1))
}

cat >"$TMP/bin/qemu-system-x86_64" <<'FAKEQEMU'
#!/bin/sh
printf '%s\n' "$@" >"$FAKE_QEMU_ARGS"
[ -z "${FAKE_QEMU_HOLD:-}" ] || exec sleep "$FAKE_QEMU_HOLD"
exit 0
FAKEQEMU
chmod +x "$TMP/bin/qemu-system-x86_64"
kernel=$TMP/fake-kernel
: >"$kernel"

# check_target <make target> <expected image> <report prefix>
check_target() {
    target=$1
    want=$2
    prefix=$3
    cases=$((cases + 1))
    args=$TMP/$target.args
    out=$TMP/out-$target
    rm -f "$args"
    # QEMU_ACCEL=tcg: no KVM start probe, so the fake QEMU runs once, for the boot.
    env PATH="$TMP/bin:$PATH" FAKE_QEMU_ARGS="$args" CONSOLE_TEST_OUT="$out" \
        QEMU_ACCEL=tcg "$MAKE" --no-print-directory "$target" KERNEL="$kernel" RUN_INITRAMFS="$BUILD/slopsh-initramfs.cpio" \
        </dev/null >"$TMP/$target.out" 2>&1
    echo "$target: make exit $? (a failure is expected: no guest)" >>"$log"
    sed 's/^/    /' "$TMP/$target.out" >>"$log"
    if [ ! -f "$args" ]; then
        fail "$target: QEMU was not started"
        return
    fi
    got=$(awk 'prev == "-initrd" { print } { prev = $0 }' "$args")
    echo "$target: -initrd $got" >>"$log"
    [ "$got" = "$want" ] ||
        fail "$target: QEMU got -initrd '$got', expected '$want'"
    r=$(ls "$out"/reports/"$prefix"-*.txt 2>/dev/null | head -n 1)
    if [ -z "$r" ]; then
        fail "$target: the suite wrote no report"
        return
    fi
    grep -qxF "initramfs booted: $want" "$r" ||
        fail "$target: the report does not record the booted image $want"
    grep -q "PASS: make .* boots the requested image" "$TMP/$target.out" ||
        fail "$target: the harness did not pass its own booted-image check"
}

check_target run-test-login "$BUILD/login-initramfs.cpio" login-console
check_target run-test-login-ubsan "$BUILD/login-ubsan-initramfs.cpio" login-console
check_target run-test-login-termios "$BUILD/login-survivor-initramfs.cpio" login-termios
check_target run-test-slopsh "$BUILD/slopsh-initramfs.cpio" slopsh-console
check_target run-test-vga "$BUILD/vga-login-initramfs.cpio" vga-console
check_target run-test-vga-shell "$BUILD/vga-initramfs.cpio" vga-console
cases=$((cases + 1))
if [ -f "$TMP/run-test-login.args" ] && [ -f "$TMP/run-test-login-ubsan.args" ] &&
   cmp -s "$TMP/run-test-login.args" "$TMP/run-test-login-ubsan.args"; then
    fail "the normal and UBSan console-login suites started QEMU with the same arguments"
fi

# Under make -j with output sync the harnesses must still see their console while QEMU
# runs, not only after it has ended (D-189). The fake QEMU outlives the suites' limit, so
# a harness whose nested make holds its output back never sees the booted image.
parallel=$TMP/parallel.out
env PATH="$TMP/bin:$PATH" FAKE_QEMU_ARGS="$TMP/parallel.args" FAKE_QEMU_HOLD=40 \
    CONSOLE_TEST_OUT="$TMP/out-parallel" QEMU_ACCEL=tcg TIMEOUT=15 \
    "$MAKE" --no-print-directory -k -j3 -Otarget \
    run-test-login run-test-login-termios run-test-slopsh run-test-vga KERNEL="$kernel" \
    RUN_INITRAMFS="$BUILD/slopsh-initramfs.cpio" </dev/null >"$parallel" 2>&1
echo "parallel: make exit $? (a failure is expected: no guest)" >>"$log"
sed 's/^/    /' "$parallel" >>"$log"
for target in run-login run-login-survivor run run-vga-login; do
    cases=$((cases + 1))
    grep -q "PASS: make $target boots the requested image" "$parallel" ||
        fail "make -j -Otarget: the harness of make $target saw no console output while QEMU ran"
done

if [ "$failures" -eq 0 ]; then
    result=PASS
else
    result=FAIL
fi
{
    echo "test: console suites boot their own image (no guest; fake QEMU)"
    echo "when: $stamp"
    echo "checks: the -initrd argument QEMU got from make run-test-login, run-test-login-ubsan, run-test-login-termios, run-test-slopsh, run-test-vga and run-test-vga-shell; normal and UBSan login images differ; each report records the booted image and its booted-image check passes; under make -j3 -Otarget the login, slopsh and VGA harnesses see the console while QEMU still runs"
    echo "cases: $cases"
    echo "result: $result"
    echo "log: $log"
} >"$report"

if [ "$failures" -ne 0 ]; then
    echo "console-image-test: FAIL ($failures problem(s)); report: $report" >&2
    exit 1
fi
echo "console-image-test: PASS ($cases cases); report: $report"
