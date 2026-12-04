#!/bin/sh
# Verify that the build host provides the tools Slopinux needs (ROADMAP Stage 0 #3).
#
# Checks presence, plus the Rust toolchain's target libraries and the static C runtime
# files that the audit self-test needs. Every tool that the current stage requires must
# be available. A missing required tool is named and the script exits non-zero.
# Optional tools are reported with their status but never fail the check. Versions are
# printed so that docs/DEPENDENCIES.md can record real values (Stage 0 #2).
#
# The build itself needs rustc, clippy-driver and GNU ld, and no C compiler (D-045).
# The C compiler driver is only the linker of the deliberately bad host programs that
# the ELF audit's self-test builds (tests/toolchain/audit/), which also need the host's
# static C runtime files and the toolchain's std libraries.
#
# Usage: scripts/check-env.sh [--no-optional]
#
# CC, RUSTC, CLIPPY, PYTHON and KERNEL are honored (PYTHON may include arguments) so
# that `make check RUSTC=… PYTHON=…` checks the same tools the build and tests will use.

set -u

CC=${CC-gcc}
RUSTC=${RUSTC-rustc}
CLIPPY=${CLIPPY-clippy-driver}
PYTHON=${PYTHON-python3}
KERNEL=${KERNEL-/boot/vmlinuz-linux-zen}
RUST_TARGET=x86_64-unknown-linux-gnu
show_optional=1
for arg in "$@"; do
    case "$arg" in
        --no-optional) show_optional=0 ;;
        -h|--help)
            echo "usage: $0 [--no-optional]"
            exit 0
            ;;
        *)
            echo "$0: unknown argument: $arg" >&2
            exit 2
            ;;
    esac
done

missing=""
found=0

version_of() {
    # $1 is a command line and is deliberately word-split: CC may be "ccache gcc".
    # shellcheck disable=SC2086
    $1 --version 2>/dev/null | head -n 1
}

report() {
    # report <command line> <required: yes|no> <note>
    cmdline="$1"; required="$2"; note="$3"
    cmd=${cmdline%%[[:space:]]*}
    path=$(command -v "$cmd" 2>/dev/null)
    if [ -n "$path" ]; then
        printf '  %-22s %s\n' "$cmdline" "$(version_of "$cmdline")"
        found=$((found + 1))
        return 0
    fi
    if [ "$required" = yes ]; then
        printf '  %-22s MISSING%s\n' "$cmdline" "${note:+ ($note)}" >&2
        missing="$missing $cmdline"
        return 1
    fi
    printf '  %-22s not found%s\n' "$cmdline" "${note:+ ($note)}"
    return 1
}

check_static_file() {
    # The audit self-test builds a known-bad static host program, which needs the host
    # static runtime files.
    file=$1
    path=$($CC -static -print-file-name="$file" 2>/dev/null)
    if [ -n "$path" ] && [ "$path" != "$file" ] && [ -f "$path" ]; then
        printf '  %-22s %s\n' "static $file" "$path"
        found=$((found + 1))
        return 0
    fi
    printf '  %-22s MISSING (needed by the audit self-test)\n' "static $file" >&2
    missing="$missing static-$file"
    return 1
}

check_rust_libs() {
    # check_rust_libs <purpose> <crate>...: the toolchain's prebuilt rlib of each crate
    # must be in its library directory for the target.
    purpose=$1
    shift
    sysroot=$("$RUSTC" --print sysroot 2>/dev/null)
    if [ -z "$sysroot" ]; then
        printf '  %-22s MISSING (%s --print sysroot failed)\n' "rust $purpose" "$RUSTC" >&2
        missing="$missing rust-sysroot"
        return 1
    fi
    dir=$sysroot/lib/rustlib/$RUST_TARGET/lib
    group_missing=""
    for crate in "$@"; do
        set -- "$dir"/lib"$crate"-*.rlib
        [ -f "$1" ] || group_missing="$group_missing lib$crate-*.rlib"
    done
    if [ -z "$group_missing" ]; then
        printf '  %-22s %s\n' "rust $purpose" "$dir"
        found=$((found + 1))
        return 0
    fi
    printf '  %-22s MISSING in %s:%s\n' "rust $purpose" "$dir" "$group_missing" >&2
    missing="$missing$group_missing"
    return 1
}

check_gnu_ld() {
    # The ELF audit reads GNU ld's map format; another linker's map cannot be audited.
    if ! command -v ld >/dev/null 2>&1; then
        printf '  %-22s MISSING (linker)\n' ld >&2
        missing="$missing ld"
        return 1
    fi
    version=$(ld --version 2>/dev/null | head -n 1)
    case "$version" in
        "GNU ld"*)
            printf '  %-22s %s\n' ld "$version"
            found=$((found + 1))
            return 0
            ;;
    esac
    printf '  %-22s NOT GNU ld (%s); the ELF audit needs its map format\n' ld "$version" >&2
    missing="$missing GNU-ld"
    return 1
}

check_group() {
    # check_group <label> <utility>...
    label=$1
    shift
    group_missing=""
    for util in "$@"; do
        command -v "$util" >/dev/null 2>&1 || group_missing="$group_missing $util"
    done
    if [ -z "$group_missing" ]; then
        printf '  %-22s %s\n' "$label" "ok"
        found=$((found + 1))
        return 0
    fi
    printf '  %-22s MISSING:%s\n' "$label" "$group_missing" >&2
    missing="$missing$group_missing"
    return 1
}

echo "Slopinux build environment check (host: $(uname -srm))"
echo
echo "Required:"
report "$RUSTC"  yes "Rust compiler"   || true
check_rust_libs runtime core alloc compiler_builtins || true
report "$CLIPPY" yes "static analysis" || true
check_gnu_ld                           || true
report make     yes "build driver"    || true
report "$PYTHON" yes "build scripts"  || true
report readelf  yes "ELF audit"       || true
report git      yes "version control" || true
report qemu-system-x86_64 yes "Stage 1 boot tests" || true
report cpio     yes "analyze-test tree copy"       || true
check_group "shell utilities" env grep timeout find sort cmp sed tee date cp chmod head \
    tail realpath wc tr od ln dirname || true
report "$CC"    yes "audit self-test: linker driver" || true
check_rust_libs "std (audit test)" std libc panic_unwind unwind || true
check_static_file rcrt1.o             || true
check_static_file crti.o              || true
check_static_file libc.a              || true
check_static_file libgcc.a            || true
check_static_file libgcc_eh.a         || true

if [ "$show_optional" = 1 ]; then
    echo
    echo "Optional (needed from a later stage or for debugging):"
    if [ -f "$KERNEL" ]; then
        printf '  %-22s %s\n' "kernel image" "$KERNEL"
    else
        printf '  %-22s not found: %s (QEMU boot tests; set KERNEL=...)\n' "kernel image" "$KERNEL"
    fi
    report nm      no "debugging"                       || true
    report objdump no "debugging"                       || true
    report gdb     no "debugging"                       || true
    report strace  no "debugging"                       || true
fi

echo
if [ -n "$missing" ]; then
    echo "check-env: FAIL - missing required tool(s):$missing" >&2
    exit 1
fi

echo "check-env: OK ($found tools found)"
exit 0
