#!/bin/sh
# Stage 2 #7 (D-010): the QEMU runner's kernel handling, without booting anything.
# - A missing or unset KERNEL fails in both modes with a message that names KERNEL=.
#   The same holds on a host without QEMU: the kernel is checked first.
# - kernel-version.py reads the version from a bzImage header and rejects bad headers;
#   its exit status tells "not a readable bzImage" (2) from "malformed bzImage" (1).
# - If the default kernel is a readable bzImage, its version can be read. A kernel that
#   is unreadable (root-only /boot/vmlinuz-*) or not a bzImage (ELF vmlinux) is skipped,
#   because make check must not need it.
# - D-081: the accelerator choice (scripts/qemu-accel.sh) with a fake KVM device
#   path: KVM for a readable and writable character device, TCG for a missing device,
#   a regular file or a device without access, QEMU_ACCEL=tcg|kvm forcing, a refused
#   QEMU_ACCEL=kvm without a usable device or an unknown value, the choice in the
#   report and in run mode, the "qemu-timing:" line (accelerator, duration, deadline)
#   in the report and on the console, and identical QEMU arguments apart from the
#   accelerator.
#   The fake QEMU also answers the KVM start probe ("-machine none -accel kvm"): a
#   usable device whose probe fails gives TCG with QEMU's message, and a forced
#   QEMU_ACCEL=kvm is refused; TCG choices run no probe.
# - D-240: the runner works from a directory of another name with only qemu-accel.sh and
#   kernel-version.py beside it, as in a component's sdk/.
# The runner's own reports go to a scratch BUILD so they do not mix with real QEMU runs.
set -u
# The caller's accelerator settings must not change the cases below.
unset QEMU_ACCEL QEMU_KVM_DEVICE QEMU_SMP

root=$(CDPATH= cd -- "$(dirname -- "$0")/../.." && pwd)
cd "$root" || exit 1

BUILD=${BUILD:-build}
case "$BUILD" in
    /*) ;;
    *) BUILD="$root/$BUILD" ;;
esac

# PYTHON may contain arguments (e.g. "python3 -X dev"); it is split on purpose
# (shellcheck SC2086) wherever it is run.
PYTHON=${PYTHON-python3}
KERNEL_DEFAULT=${KERNEL_DEFAULT:-}
TMP=$BUILD/test/run-qemu
REPORTS=$BUILD/reports
LOGS=$BUILD/logs
stamp=$(date -u +%Y%m%dT%H%M%SZ)-$$
report="$REPORTS/run-qemu-$stamp.txt"
log="$LOGS/run-qemu-test-$stamp.log"
failures=0
cases=0

rm -rf "$TMP"
mkdir -p "$TMP" "$REPORTS" "$LOGS" || exit 1
: >"$log"

fail() {
    echo "run-qemu-test: FAIL: $*" >&2
    echo "FAIL: $*" >>"$log"
    failures=$((failures + 1))
}

# An initramfs file that exists, so a failure can only come from KERNEL.
initramfs=$TMP/present.cpio
: >"$initramfs" || exit 1
missing=$TMP/no-such-vmlinuz

# A PATH with only the tools run-qemu.sh needs before its kernel check, and no QEMU.
noqemu=$TMP/noqemu-bin
mkdir -p "$noqemu" || exit 1
for tool in dirname date mkdir; do
    p=$(command -v "$tool") || { echo "run-qemu-test: $tool not found" >&2; exit 1; }
    ln -sf "$p" "$noqemu/$tool" || exit 1
done

# expect_refusal <name> <mode> <kernel> <text that must appear in stderr> [PATH]
expect_refusal() {
    name=$1
    mode=$2
    kernel=$3
    want=$4
    path=${5:-$PATH}
    cases=$((cases + 1))
    env PATH="$path" BUILD="$TMP/build-$name" KERNEL="$kernel" INITRAMFS="$initramfs" \
        TIMEOUT=5 PYTHON="$PYTHON" scripts/run-qemu.sh "$mode" \
        </dev/null >"$TMP/$name.out" 2>"$TMP/$name.err"
    status=$?
    echo "$name: exit $status" >>"$log"
    sed 's/^/    /' "$TMP/$name.err" >>"$log"
    if [ "$status" -eq 0 ]; then
        fail "$name: runner exited 0"
    fi
    if ! grep -qF -- "$want" "$TMP/$name.err"; then
        fail "$name: stderr does not say '$want'"
    fi
    if ! grep -qF -- 'KERNEL=' "$TMP/$name.err"; then
        fail "$name: stderr does not tell the user to set KERNEL="
    fi
}

expect_refusal test-missing test "$missing" "kernel not found: $missing"
expect_refusal test-unset test "" "KERNEL is not set"
expect_refusal run-missing run "$missing" "kernel not found: $missing"
expect_refusal run-unset run "" "KERNEL is not set"
expect_refusal test-missing-noqemu test "$missing" "kernel not found: $missing" "$noqemu"
expect_refusal test-unset-noqemu test "" "KERNEL is not set" "$noqemu"

# The test-mode report must record the failure and an unknown version.
cases=$((cases + 1))
r=$(ls "$TMP"/build-test-missing/reports/qemu-test-*.txt 2>/dev/null | head -n 1)
if [ -z "$r" ]; then
    fail "test mode wrote no report for a missing kernel"
else
    grep -qx 'result: FAIL' "$r" || fail "missing-kernel report does not say FAIL"
    grep -qx 'kernel version: unknown' "$r" ||
        fail "missing-kernel report does not record an unknown kernel version"
fi

# Header parser unit tests.
cases=$((cases + 1))
# shellcheck disable=SC2086
if $PYTHON -I scripts/tests/kernel-version-test.py >>"$log" 2>&1; then
    echo "kernel-version-test: PASS" >>"$log"
else
    fail "kernel-version-test.py reported problems (see $log)"
fi

# kernel_version_status <file>: runs the reader, sets KV_STATUS and KV_OUT.
kernel_version_status() {
    # shellcheck disable=SC2086
    KV_OUT=$($PYTHON -I scripts/kernel-version.py "$1" 2>&1)
    KV_STATUS=$?
    echo "kernel-version.py $1: exit $KV_STATUS: $KV_OUT" >>"$log"
}

# expect_kv_status <name> <file> <status>
expect_kv_status() {
    cases=$((cases + 1))
    kernel_version_status "$2"
    if [ "$KV_STATUS" -ne "$3" ]; then
        fail "$1: kernel-version.py exited $KV_STATUS, expected $3"
    fi
}

# Command-line exit status. A synthetic bzImage header: HdrS at 0x202, protocol 2.0f,
# kernel_version 0x0e00 -> string at 0x1000.
# shellcheck disable=SC2086
$PYTHON -I - "$TMP" <<'PYEOF' 2>>"$log" || fail "cannot write synthetic kernel headers"
import sys
tmp = sys.argv[1]
def write(name, version, pointer=0x0E00):
    d = bytearray(0x2000)
    d[0x202:0x206] = b"HdrS"
    d[0x206:0x208] = (0x20F).to_bytes(2, "little")
    d[0x20E:0x210] = pointer.to_bytes(2, "little")
    d[0x1000:0x1000 + len(version)] = version
    with open(f"{tmp}/{name}", "wb") as f:
        f.write(d)
write("good.bzimage", b"6.1.0-test #1\0")
write("bad.bzimage", b"6.1\x07\0")
PYEOF
expect_kv_status "valid bzImage" "$TMP/good.bzimage" 0
expect_kv_status "malformed bzImage" "$TMP/bad.bzimage" 1
expect_kv_status "not a bzImage" "$initramfs" 2
expect_kv_status "missing file" "$missing" 2
cp "$TMP/good.bzimage" "$TMP/unreadable.bzimage" && chmod 000 "$TMP/unreadable.bzimage"
if [ -r "$TMP/unreadable.bzimage" ]; then
    echo "SKIP: unreadable-file case (running with privileges that ignore modes)" >>"$log"
else
    expect_kv_status "unreadable file" "$TMP/unreadable.bzimage" 2
fi
chmod 600 "$TMP/unreadable.bzimage"

# The test-mode evaluator must reject a serial log with a final selftest FAIL even
# when one passing check line contains the banner text (Stage 3 #7 review fix).
fake_bin=$TMP/fake-bin
mkdir -p "$fake_bin" || exit 1
cat >"$fake_bin/qemu-system-x86_64" <<'FAKEQEMU'
#!/bin/sh
# The KVM start probe of qemu-accel.sh: FAKE_KVM_PROBE=fail makes KVM fail to start.
case " $* " in
    *" -machine none "*)
        if [ -n "${FAKE_QEMU_PROBES:-}" ]; then
            printf '%s\n' "$*" >>"$FAKE_QEMU_PROBES"
        fi
        cat >/dev/null
        if [ "${FAKE_KVM_PROBE:-ok}" = fail ]; then
            echo "qemu-system-x86_64: -accel kvm: failed to initialize kvm: No such device" >&2
            exit 1
        fi
        exit 0
        ;;
esac
if [ -n "${FAKE_QEMU_ARGS:-}" ]; then
    printf '%s\n' "$@" >"$FAKE_QEMU_ARGS"
fi
# With -nographic a BIOS writes to the serial console, and its last line may stay open.
case " $* " in
    *" -nographic "*) [ -z "${FAKE_QEMU_BIOS:-}" ] || printf 'Booting from ROM..\033c\033[2J' ;;
esac
cat "$FAKE_QEMU_LOG"
exit 0
FAKEQEMU
chmod +x "$fake_bin/qemu-system-x86_64"
fake_kernel=$TMP/fake-kernel
: >"$fake_kernel"
fake_fail=$TMP/fake-fail.log
{
    echo "[selftest] slopinit-selftest: PASS: a passing check"
    echo "[selftest] slopinit-selftest: FAIL: a failing check"
    echo "[selftest] slopinit-selftest: FAIL (1 checks)"
    echo "reboot: Power down"
} >"$fake_fail"
fake_pass=$TMP/fake-pass.log
{
    echo "[selftest] slopinit-selftest: PASS: a passing check"
    echo "[selftest] slopinit-selftest: PASS"
    echo "reboot: Power down"
} >"$fake_pass"

# run_fake_qemu <name> <log> [expected status]
run_fake_qemu() {
    name=$1
    fake_log=$2
    expected_status=$3
    cases=$((cases + 1))
    env PATH="$fake_bin:$PATH" FAKE_QEMU_LOG="$fake_log" \
        BUILD="$TMP/fake-build-$name" KERNEL="$fake_kernel" INITRAMFS="$initramfs" \
        TIMEOUT=5 PYTHON="$PYTHON" BANNER="slopinit-selftest: PASS" \
        BANNER_PREFIX="[selftest] " BANNER_WHOLE=1 \
        FAIL_PATTERN="slopinit-selftest: FAIL" \
        UNEXPECTED_PATTERN="slopinit: umount " EXPECT=poweroff \
        scripts/run-qemu.sh test >>"$log" 2>&1
    status=$?
    echo "fake-qemu $name: exit $status" >>"$log"
    if [ "$status" -ne "$expected_status" ]; then
        fail "fake-qemu $name: exit $status, expected $expected_status"
    fi
    r=$(ls "$TMP/fake-build-$name"/reports/qemu-test-*.txt 2>/dev/null | head -n 1)
    if [ -z "$r" ]; then
        fail "fake-qemu $name: no report"
    else
        grep -qx 'unexpected lines: 0' "$r" ||
            fail "fake-qemu $name: report counts unexpected lines"
        if [ "$expected_status" -eq 0 ]; then
            grep -qx 'result: PASS' "$r" || fail "fake-qemu $name: report is not PASS"
        else
            grep -qx 'result: FAIL' "$r" || fail "fake-qemu $name: report is not FAIL"
            grep -qx 'failure lines: 2' "$r" ||
                fail "fake-qemu $name: FAIL line count is not 2"
        fi
    fi
}

run_fake_qemu fail "$fake_fail" 1
run_fake_qemu pass "$fake_pass" 0

# The banner may be the first line of all, when the kernel prints nothing before it.
fake_first=$TMP/fake-first.log
{
    echo "[selftest] slopinit-selftest: PASS"
    echo "reboot: Power down"
} >"$fake_first"
export FAKE_QEMU_BIOS=1
run_fake_qemu first-line "$fake_first" 0
unset FAKE_QEMU_BIOS

# An unexpected log line fails even when the banner and poweroff are present.
fake_unexpected=$TMP/fake-unexpected.log
{
    echo "[selftest] slopinit-selftest: PASS"
    echo "slopinit: umount /dev failed: errno 16"
    echo "reboot: Power down"
} >"$fake_unexpected"
cases=$((cases + 1))
env PATH="$fake_bin:$PATH" FAKE_QEMU_LOG="$fake_unexpected" \
    BUILD="$TMP/fake-build-unexpected" KERNEL="$fake_kernel" \
    INITRAMFS="$initramfs" TIMEOUT=5 PYTHON="$PYTHON" \
    BANNER="slopinit-selftest: PASS" BANNER_PREFIX="[selftest] " \
    BANNER_WHOLE=1 FAIL_PATTERN="slopinit-selftest: FAIL" \
    UNEXPECTED_PATTERN="slopinit: umount " EXPECT=poweroff \
    scripts/run-qemu.sh test >>"$log" 2>&1
status=$?
echo "fake-qemu unexpected: exit $status" >>"$log"
if [ "$status" -ne 1 ]; then
    fail "fake-qemu unexpected: exit $status, expected 1"
fi
r=$(ls "$TMP/fake-build-unexpected"/reports/qemu-test-*.txt 2>/dev/null | head -n 1)
if [ -z "$r" ]; then
    fail "fake-qemu unexpected: no report"
else
    grep -qx 'result: FAIL' "$r" ||
        fail "fake-qemu unexpected: report is not FAIL"
    grep -qx 'unexpected pattern: slopinit: umount ' "$r" ||
        fail "fake-qemu unexpected: report does not name the pattern"
    grep -qx 'unexpected lines: 1' "$r" ||
        fail "fake-qemu unexpected: report does not count 1 unexpected line"
    grep -qx 'reason: serial log contains an unexpected line' "$r" ||
        fail "fake-qemu unexpected: report does not give the unexpected-line reason"
fi

# Accelerator selection (D-081). This host may have no KVM, so QEMU_KVM_DEVICE
# points the selection at stand-ins: /dev/null is a character device everyone may
# read and write (usable), a missing path and a regular file are not.
fake_kvm_file=$TMP/kvm-regular-file
: >"$fake_kvm_file"
chmod 666 "$fake_kvm_file"

# run_accel <name> <device> <QEMU_ACCEL> <expected accel|refuse> [mode] [probe]
# probe: ok (default) or fail, the fake KVM start probe's outcome.
run_accel() {
    name=$1
    device=$2
    forced=$3
    want=$4
    mode=${5:-test}
    probe=${6:-ok}
    cases=$((cases + 1))
    args=$TMP/accel-$name.args
    probes=$TMP/accel-$name.probes
    out=$TMP/accel-$name.out
    rm -f "$args" "$probes"
    env PATH="$fake_bin:$PATH" FAKE_QEMU_LOG="$fake_pass" FAKE_QEMU_ARGS="$args" \
        FAKE_QEMU_PROBES="$probes" FAKE_KVM_PROBE="$probe" \
        QEMU_KVM_DEVICE="$device" QEMU_ACCEL="$forced" \
        BUILD="$TMP/accel-build-$name" KERNEL="$fake_kernel" INITRAMFS="$initramfs" \
        TIMEOUT=5 PYTHON="$PYTHON" BANNER="slopinit-selftest: PASS" \
        BANNER_PREFIX="[selftest] " BANNER_WHOLE=1 EXPECT=poweroff \
        scripts/run-qemu.sh "$mode" </dev/null >"$out" 2>&1
    status=$?
    echo "accel $name ($mode, device $device, QEMU_ACCEL='$forced', probe $probe): exit $status" >>"$log"
    sed 's/^/    /' "$out" >>"$log"
    r=$(ls "$TMP/accel-build-$name"/reports/qemu-test-*.txt 2>/dev/null | head -n 1)
    # The probe runs exactly when KVM is a candidate (QEMU_ACCEL empty or kvm) and the
    # device is usable, and it asks for the same accelerator option the boot would get.
    if { [ -z "$forced" ] || [ "$forced" = kvm ]; } &&
       [ -c "$device" ] && [ -r "$device" ] && [ -w "$device" ]; then
        if [ ! -f "$probes" ] || [ "$(wc -l <"$probes")" -ne 1 ]; then
            fail "accel $name: expected one KVM start probe"
        elif ! grep -q -- '-machine none -accel kvm ' "$probes"; then
            fail "accel $name: the probe is not '-machine none -accel kvm': $(cat "$probes")"
        fi
    elif [ -e "$probes" ]; then
        fail "accel $name: a KVM start probe ran although KVM was not a candidate"
    fi
    if [ "$want" = refuse ]; then
        [ "$status" -ne 0 ] || fail "accel $name: runner exited 0"
        [ ! -e "$args" ] || fail "accel $name: QEMU was started"
        grep -q 'QEMU_ACCEL' "$out" ${r:+"$r"} ||
            fail "accel $name: the refusal does not name QEMU_ACCEL"
        if [ "$probe" = fail ]; then
            grep -q 'failed to initialize kvm' "$out" ${r:+"$r"} ||
                fail "accel $name: the refusal does not quote QEMU's KVM error"
        fi
        return
    fi
    [ "$status" -eq 0 ] || fail "accel $name: exit $status, expected 0"
    if [ ! -f "$args" ]; then
        fail "accel $name: QEMU was not started"
        return
    fi
    accel_args=$(awk 'prev == "-accel" { print } { prev = $0 }' "$args")
    [ "$accel_args" = "$want" ] ||
        fail "accel $name: QEMU got '-accel $accel_args', expected '-accel $want'"
    if grep -qx -- '-cpu' "$args"; then
        fail "accel $name: the runner passes -cpu"
    fi
    if [ "$mode" = run ]; then
        grep -q "^run: accelerator: $want (" "$out" ||
            fail "accel $name: run mode does not print the accelerator"
    elif [ -z "$r" ]; then
        fail "accel $name: no report"
    else
        grep -q "^accelerator: $want (" "$r" ||
            fail "accel $name: the report does not record accelerator $want"
        # One timing line per boot, in the report and on the console (D-081).
        timing="^qemu-timing: accel=$want duration=[0-9][0-9]*s deadline=5s QEMU boot\$"
        grep -q "$timing" "$r" ||
            fail "accel $name: the report has no qemu-timing line for accelerator $want"
        [ "$(grep -c "$timing" "$out")" -eq 1 ] ||
            fail "accel $name: the console does not show exactly one qemu-timing line"
        if [ "$probe" = fail ]; then
            grep -q "^accelerator: tcg (.*cannot start KVM: .*failed to initialize kvm" "$r" ||
                fail "accel $name: the report does not say why KVM was not used"
        fi
    fi
}

run_accel kvm-usable /dev/null "" kvm
run_accel kvm-absent "$TMP/no-such-kvm" "" tcg
run_accel kvm-regular-file "$fake_kvm_file" "" tcg
run_accel forced-tcg /dev/null tcg tcg
run_accel forced-kvm /dev/null kvm kvm
run_accel forced-kvm-unusable "$TMP/no-such-kvm" kvm refuse
run_accel unknown-accel /dev/null hvf refuse
run_accel run-mode-kvm /dev/null "" kvm run
run_accel run-mode-tcg "$TMP/no-such-kvm" "" tcg run
# /dev/kvm usable by its mode, but KVM does not start (no VT-x/AMD-V, no nesting).
run_accel kvm-probe-fails /dev/null "" tcg test fail
run_accel run-mode-kvm-probe-fails /dev/null "" tcg run fail
run_accel forced-kvm-probe-fails /dev/null kvm refuse test fail
# A character device this user cannot write (e.g. /dev/kmsg, root-writable only).
noaccess=""
for candidate in /dev/kmsg /dev/mem /dev/port; do
    if [ -c "$candidate" ] && { [ ! -r "$candidate" ] || [ ! -w "$candidate" ]; }; then
        noaccess=$candidate
        break
    fi
done
if [ -n "$noaccess" ]; then
    run_accel kvm-no-access "$noaccess" "" tcg
elif [ "$(id -u)" -eq 0 ]; then
    # Root's access checks succeed on every device, so the case cannot be built (D-087).
    echo "run-qemu-test: SKIP: accel kvm-no-access: root can read and write every device (running as root)"
    echo "SKIP: accel kvm-no-access: root can read and write every device (running as root)" >>"$log"
else
    echo "run-qemu-test: SKIP: no character device without read/write access on this host (all present ones are accessible or none exist)" >&2
    echo "SKIP: accel kvm-no-access: no character device without read/write access" >>"$log"
fi
# Apart from the accelerator, KVM and TCG boots get the same QEMU arguments.
cases=$((cases + 1))
if [ -f "$TMP/accel-kvm-usable.args" ] && [ -f "$TMP/accel-kvm-absent.args" ]; then
    sed 's/^kvm$/ACCEL/' "$TMP/accel-kvm-usable.args" >"$TMP/accel-kvm.norm"
    sed 's/^tcg$/ACCEL/' "$TMP/accel-kvm-absent.args" >"$TMP/accel-tcg.norm"
    cmp -s "$TMP/accel-kvm.norm" "$TMP/accel-tcg.norm" ||
        fail "KVM and TCG boots differ in more than the accelerator"
else
    fail "the KVM/TCG argument comparison has no argument files"
fi

# QEMU_SMP: a positive count is passed as -smp N and recorded; invalid values are
# refused before QEMU starts.
cases=$((cases + 1))
smp_args=$TMP/smp-test.args
smp_out=$TMP/smp-test.out
rm -f "$smp_args"
env PATH="$fake_bin:$PATH" FAKE_QEMU_LOG="$fake_pass" FAKE_QEMU_ARGS="$smp_args" \
    QEMU_ACCEL=tcg QEMU_SMP=2 \
    BUILD="$TMP/smp-build" KERNEL="$fake_kernel" INITRAMFS="$initramfs" \
    TIMEOUT=5 PYTHON="$PYTHON" BANNER="slopinit-selftest: PASS" \
    BANNER_PREFIX="[selftest] " BANNER_WHOLE=1 EXPECT=poweroff \
    scripts/run-qemu.sh test >"$smp_out" 2>&1
status=$?
echo "smp test: exit $status" >>"$log"
sed 's/^/    /' "$smp_out" >>"$log"
if [ "$status" -ne 0 ] || [ ! -f "$smp_args" ]; then
    fail "smp test: exit $status or no QEMU arguments"
else
    smp_count=$(awk 'prev == "-smp" { print; exit } { prev = $0 }' "$smp_args")
    [ "$smp_count" = "2" ] || fail "smp test: QEMU got -smp '$smp_count', expected 2"
fi
r=$(ls "$TMP/smp-build"/reports/qemu-test-*.txt 2>/dev/null | head -n 1)
if [ -z "$r" ]; then
    fail "smp test: no report"
else
    grep -qx 'smp: 2' "$r" || fail "smp test: report does not record smp: 2"
fi
for bad in 0 x -1 1.5; do
    cases=$((cases + 1))
    smp_args=$TMP/smp-bad-$bad.args
    smp_out=$TMP/smp-bad-$bad.out
    rm -f "$smp_args"
    env PATH="$fake_bin:$PATH" FAKE_QEMU_LOG="$fake_pass" FAKE_QEMU_ARGS="$smp_args" \
        QEMU_ACCEL=tcg QEMU_SMP="$bad" \
        BUILD="$TMP/smp-bad-$bad-build" KERNEL="$fake_kernel" INITRAMFS="$initramfs" \
        TIMEOUT=5 PYTHON="$PYTHON" BANNER="slopinit-selftest: PASS" \
        BANNER_PREFIX="[selftest] " BANNER_WHOLE=1 EXPECT=poweroff \
        scripts/run-qemu.sh test >"$smp_out" 2>&1
    status=$?
    echo "smp bad '$bad': exit $status" >>"$log"
    sed 's/^/    /' "$smp_out" >>"$log"
    if [ "$status" -ne 2 ]; then
        fail "smp bad '$bad': exit $status, expected 2"
    fi
    if [ -e "$smp_args" ]; then
        fail "smp bad '$bad': QEMU was started"
    fi
    if ! grep -q 'QEMU_SMP' "$smp_out"; then
        fail "smp bad '$bad': refusal does not name QEMU_SMP"
    fi
done

# In a component's repository the runner is in sdk/ and there is no scripts/ (D-240). A
# relative BUILD is then below that repository.
cases=$((cases + 1))
component=$TMP/component
mkdir -p "$component/sdk" || exit 1
cp scripts/run-qemu.sh scripts/qemu-accel.sh scripts/kernel-version.py "$component/sdk/"
(cd / && env PATH="$fake_bin:$PATH" FAKE_QEMU_LOG="$fake_pass" QEMU_KVM_DEVICE=/dev/null \
    BUILD=build KERNEL="$TMP/good.bzimage" INITRAMFS="$initramfs" \
    TIMEOUT=5 PYTHON="$PYTHON" BANNER="slopinit-selftest: PASS" \
    BANNER_PREFIX="[selftest] " BANNER_WHOLE=1 \
    "$component/sdk/run-qemu.sh" test) >"$TMP/component.out" 2>&1
status=$?
echo "in a component's sdk/: exit $status" >>"$log"
sed 's/^/    /' "$TMP/component.out" >>"$log"
[ "$status" -eq 0 ] || fail "in a component's sdk/: exit $status, expected 0"
r=$(ls "$component"/build/reports/qemu-test-*.txt 2>/dev/null | head -n 1)
if [ -z "$r" ]; then
    fail "in a component's sdk/: no report in its build/"
else
    grep -q '^accelerator: kvm (' "$r" ||
        fail "in a component's sdk/: qemu-accel.sh did not choose the accelerator"
    grep -qx 'kernel version: 6.1.0-test #1' "$r" ||
        fail "in a component's sdk/: kernel-version.py did not read the version"
fi

# The default kernel is fetched only for what boots it (D-283). make check must not need it: a
# missing, unreadable or non-bzImage kernel is skipped; a malformed bzImage fails. It would also
# stop every suite with a network image, because kernel-module.py reads the version there.
if [ -n "$KERNEL_DEFAULT" ] && [ -f "$KERNEL_DEFAULT" ]; then
    kernel_version_status "$KERNEL_DEFAULT"
    case $KV_STATUS in
        0)
            cases=$((cases + 1))
            echo "default kernel $KERNEL_DEFAULT: $KV_OUT" >>"$log" ;;
        2)
            echo "run-qemu-test: SKIP: default kernel: $KV_OUT" >&2
            echo "SKIP: default kernel: $KV_OUT" >>"$log" ;;
        *)
            cases=$((cases + 1))
            fail "default kernel $KERNEL_DEFAULT has a malformed boot header: $KV_OUT" ;;
    esac
else
    echo "run-qemu-test: SKIP: default kernel '$KERNEL_DEFAULT' not present" >&2
    echo "SKIP: default kernel '$KERNEL_DEFAULT' not present" >>"$log"
fi

if [ "$failures" -eq 0 ]; then
    result=PASS
else
    result=FAIL
fi

{
    echo "test: QEMU runner kernel handling (no boot)"
    echo "when: $stamp"
    echo "checks: missing and unset KERNEL refused in run and test mode (also without QEMU), naming KERNEL=; report records FAIL and an unknown version; fake-QEMU logs reject a final selftest FAIL, accept a final PASS, and reject an UNEXPECTED_PATTERN line while recording zero unexpected lines otherwise; accelerator selection with a usable, missing, regular-file and no-access KVM device, a usable device whose KVM start probe fails, QEMU_ACCEL=tcg|kvm forcing and refusals, the choice in the report and run-mode output, the qemu-timing line in the report and on the console, no -cpu and otherwise identical QEMU arguments; QEMU_SMP=2 passed as -smp 2 and recorded, invalid QEMU_SMP refused before QEMU starts; bzImage version parser unit tests and exit status 0/1/2; default kernel version readable when it is a readable bzImage, skipped otherwise"
    echo "result: $result"
    echo "log: $log"
} >"$report"

if [ "$failures" -ne 0 ]; then
    echo "run-qemu-test: FAIL ($failures problem(s)); report: $report" >&2
    exit 1
fi
echo "run-qemu-test: PASS ($cases cases); report: $report"
exit 0
