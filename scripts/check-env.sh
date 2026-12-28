#!/bin/sh
# Verify that the build host provides the tools Slopinux needs (ROADMAP Stage 0 #3).
#
# Checks presence, plus the static C runtime files that the audit self-test needs.
# Every tool that the current stage requires must be available. A missing required tool
# is named and the script exits non-zero. Optional tools are reported with their status
# but never fail the check. Versions are printed so that docs/DEPENDENCIES.md can record
# real values (Stage 0 #2).
#
# Usage: scripts/check-env.sh [--no-optional]
#
# CC and PYTHON are honored (including arguments such as CC="ccache gcc") so that
# `make check CC=… PYTHON=…` checks the same tools the build and tests will use.

set -u

CC=${CC-gcc}
PYTHON=${PYTHON-python3}
RUSTC=${RUSTC-rustc}
CLIPPY=${CLIPPY-clippy-driver}
RUST_VERSION=${RUST_VERSION-1.96.0}
RUST_TARGET=${RUST_TARGET-x86_64-unknown-linux-gnu}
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
    case "$1" in
        mke2fs|mke2fs\ *) mke2fs -V 2>&1 | head -n 1 ;;
        debugfs) debugfs -V 2>&1 | head -n 1 ;;
        openssl) openssl version 2>/dev/null | head -n 1 ;;
        # shellcheck disable=SC2086
        *) $1 --version 2>/dev/null | head -n 1 ;;
    esac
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
    # The audit self-test builds a known-bad static host binary, which needs the host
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

check_rust() {
    # D-099: a stable rustc at least RUST_VERSION, its matching Clippy, and prebuilt core,
    # alloc and compiler_builtins (the only Rust libraries a Slopinux binary may link).
    if ! command -v "$RUSTC" >/dev/null 2>&1; then
        printf '  %-22s MISSING (Rust %s; rustup toolchain install %s --component clippy)\n' \
            "$RUSTC" "$RUST_VERSION" "$RUST_VERSION" >&2
        missing="$missing $RUSTC"
        return 1
    fi
    version=$("$RUSTC" --version 2>/dev/null)
    rust_release=$(printf '%s\n' "$version" | awk '
        $1 == "rustc" && $2 ~ /^[0-9]+\.[0-9]+\.[0-9]+$/ { print $2 }')
    if ! awk -v actual="$rust_release" -v minimum="$RUST_VERSION" 'BEGIN {
        if (actual !~ /^[0-9]+\.[0-9]+\.[0-9]+$/ ||
            minimum !~ /^[0-9]+\.[0-9]+\.[0-9]+$/) exit 1
        split(actual, a, "."); split(minimum, m, ".")
        for (i = 1; i <= 3; i++) {
            if (a[i] + 0 > m[i] + 0) exit 0
            if (a[i] + 0 < m[i] + 0) exit 1
        }
        exit 0
    }'; then
        printf '  %-22s WRONG VERSION: %s (need stable rustc >= %s, D-099)\n' \
            "$RUSTC" "$version" "$RUST_VERSION" >&2
        missing="$missing rustc->=$RUST_VERSION"
        return 1
    fi
    printf '  %-22s %s\n' "$RUSTC" "$version"
    found=$((found + 1))
    # Rustup includes build metadata; Arch can print just "clippy 0.1.MINOR".
    clippy_series=${rust_release%.*}
    version=$("$CLIPPY" --version 2>/dev/null)
    case "$version" in
        "clippy 0.$clippy_series"|"clippy 0.$clippy_series "*)
            printf '  %-22s %s\n' "$CLIPPY" "$version"
            found=$((found + 1))
            ;;
        *)
            printf '  %-22s MISSING or WRONG VERSION: %s (need the Clippy of rustc %s)\n' \
                "$CLIPPY" "${version:-not found}" "$rust_release" >&2
            missing="$missing $CLIPPY"
            ;;
    esac
    libdir="$("$RUSTC" --print sysroot)/lib/rustlib/$RUST_TARGET/lib"
    for crate in core alloc compiler_builtins; do
        set -- "$libdir"/lib"$crate"-*.rlib
        if [ -f "$1" ]; then
            printf '  %-22s %s\n' "rust $crate" "$1"
            found=$((found + 1))
        else
            printf '  %-22s MISSING in %s (rustup target add %s)\n' \
                "rust $crate" "$libdir" "$RUST_TARGET" >&2
            missing="$missing rust-$crate"
        fi
    done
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

# passwd-test checks that passwd keeps the shadow file's group. That needs a group
# other than the caller's primary one, or the check could not tell a writer that
# copies the group from one that does not (D-083). Root can use any gid.
check_test_groups() {
    user=$(id -un 2>/dev/null || id -u)
    if [ "$(id -u)" -eq 0 ]; then
        printf '  %-22s %s\n' "test user groups" "root (passwd-test may use any gid)"
        found=$((found + 1))
        return 0
    fi
    extra=$(id -G | tr ' ' '\n' | awk -v primary="$(id -g)" '$1 != primary { print; exit }')
    if [ -n "$extra" ]; then
        printf '  %-22s %s\n' "test user groups" "supplementary group $extra"
        found=$((found + 1))
        return 0
    fi
    printf '  %-22s %s\n' "test user groups" \
        "MISSING: $user has only its primary group $(id -g); passwd-test needs one more (add one with: usermod -aG GROUP $user, then log in again)" >&2
    missing="$missing supplementary-group"
    return 1
}

echo "Slopinux build environment check (host: $(uname -srm))"
echo
echo "Required:"
report "$CC"    yes "C compiler"      || true
report ld       yes "linker"          || true
report ar       yes "static archives" || true
report make     yes "build driver"    || true
report "$PYTHON" yes "build scripts"  || true
report readelf  yes "ELF audit"       || true
report objdump  yes "ELF audit"       || true
report nm       yes "ELF audit"       || true
report git      yes "version control" || true
report qemu-system-x86_64 yes "Stage 1 boot tests" || true
report cpio     yes "analyze-test tree copy"       || true
report mke2fs   yes "Stage 6 disk images"          || true
report fakeroot yes "Stage 6 /dev/console in disk images" || true
report debugfs  yes "Stage 6 image shadow check"   || true
report openssl  yes "sloptls loopback test peer, D-117" || true
report curl     yes "fetches the pinned slopcc and kernel, D-278, D-283"  || true
check_test_groups                     || true
check_group "shell utilities" env grep timeout find sort cmp sed tee date cp chmod head realpath truncate awk mknod mkfifo sha256sum || true
check_static_file crt1.o              || true
check_static_file libgcc.a            || true
check_static_file libc.a              || true
check_rust                            || true

if [ "$show_optional" = 1 ]; then
    echo
    echo "Optional (needed from a later stage or for debugging):"
    report gdb     no "debugging"                       || true
    report strace  no "debugging"                       || true
    report cppcheck no "static analysis"                || true
    # Informational only: QEMU suites use KVM when it is usable, TCG otherwise.
    if accel=$("$(dirname -- "$0")/qemu-accel.sh" 2>&1); then
        printf '  %-22s %s\n' "QEMU accelerator" "$accel"
    else
        printf '  %-22s %s\n' "QEMU accelerator" "not chosen: $accel"
    fi
fi

echo
if [ -n "$missing" ]; then
    echo "check-env: FAIL - missing required tool(s) or setup:$missing" >&2
    exit 1
fi

echo "check-env: OK ($found tools found)"
exit 0
