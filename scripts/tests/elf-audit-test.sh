#!/bin/sh
# Tests for scripts/elf-audit.py (ROADMAP Stage 0 #5, D-045).
#
# The audit must accept the clean toolchain probe, slophello, a probe whose input paths
# contain dots, repeated slashes or a space, and a probe whose memcpy has a section name
# long enough for GNU ld's two-line map entry. It must reject:
#   - an ordinary Rust program with std, linked dynamically by the host compiler driver,
#   - the same linked statically (host CRT objects, libc.a, libgcc, std, libc and
#     panic_unwind rlibs), each of those inputs on its own,
#   - a binary whose linker map is missing, unreadable or contains no LOAD lines,
#   - maps whose input paths contain dots, leading dots, repeated slashes, unknown
#     suffixes or spaces, and an empty or malformed LOAD line,
#   - a static ET_EXEC carrying relocation sections,
#   - a binary with a defined host-runtime symbol whose size readelf prints in hex,
#   - the toolchain's core, alloc and compiler_builtins without --rust-sysroot, or
#     anywhere but directly in <sysroot>/lib/rustlib/x86_64-unknown-linux-gnu/lib, and
#     every other library of that directory even with --rust-sysroot,
#   - a memory helper that the map attributes to a file outside build/, one the map
#     does not attribute, and a file-local helper; a probe without its memcpy must not
#     link at all.
#
# Environment (set by `make elf-audit-test`): BUILD, PYTHON, RUSTC, CC (the linker
# driver for the deliberately bad std programs: one command, no arguments),
# RUST_SYSROOT and PROBE_RUSTFLAGS (the probe's production flags, split on whitespace).
# All artifacts go under build/test/audit/. Failures print the audit log.
set -u

root=$(CDPATH= cd -- "$(dirname -- "$0")/../.." && pwd)
cd "$root" || exit 1

BUILD=${BUILD:-build}
case "$BUILD" in
    /*) ;;
    *) BUILD="$root/$BUILD" ;;
esac

CC=${CC-gcc}
RUSTC=${RUSTC-rustc}
PYTHON=${PYTHON-python3}
RUST_SYSROOT=${RUST_SYSROOT-}
PROBE_RUSTFLAGS=${PROBE_RUSTFLAGS-}
TMP=$BUILD/test/audit
LOGS=$BUILD/logs
REPORTS=$BUILD/reports
GOOD=$BUILD/bin/toolchain-probe
HELLO=$BUILD/bin/slophello
RUNTIME_DIR=$RUST_SYSROOT/lib/rustlib/x86_64-unknown-linux-gnu/lib
stamp=$(date -u +%Y%m%dT%H%M%SZ)-$$
report="$REPORTS/elf-audit-$stamp.txt"
failures=0
cases=0

if [ -z "$RUST_SYSROOT" ] || [ -z "$PROBE_RUSTFLAGS" ]; then
    echo "elf-audit-test: RUST_SYSROOT and PROBE_RUSTFLAGS must be set; run 'make elf-audit-test'" >&2
    exit 2
fi

rm -rf "$TMP"
mkdir -p "$TMP" "$LOGS" "$REPORTS" || exit 1

fail() {
    echo "elf-audit-test: FAIL: $*" >&2
    failures=$((failures + 1))
}

# expect_audit <name> <expected-status> <map> <binary> [audit option...]
# Runs the audit with the given options, stores output in $TMP/<name>.log and checks
# the exit status.
expect_audit() {
    name=$1
    expected=$2
    map=$3
    binary=$4
    shift 4
    log="$TMP/$name.log"
    cases=$((cases + 1))

    # PYTHON may contain arguments; split it on purpose.
    # shellcheck disable=SC2086
    $PYTHON scripts/elf-audit.py "$@" --map "$map" "$binary" >"$log" 2>&1
    status=$?

    if [ "$status" -eq "$expected" ]; then
        echo "elf-audit-test: PASS: $name (exit $status)"
    else
        fail "$name: expected exit $expected, got $status; log $log"
        sed 's/^/    /' "$log" >&2
    fi
}

# The usual audit of a Slopinux binary: the toolchain's runtime libraries are allowed.
expect_sysroot() {
    expect_audit "$@" --rust-sysroot "$RUST_SYSROOT"
}

need_text() {
    if ! grep -qF -- "$2" "$TMP/$1.log"; then
        fail "$1: audit output does not mention '$2'; log $TMP/$1.log"
    fi
}

lacks_text() {
    if grep -qF -- "$2" "$TMP/$1.log"; then
        fail "$1: audit output mentions '$2'; log $TMP/$1.log"
    fi
}

# build_probe <name> <object dir> <binary> <map> [rustc option...]: the toolchain
# probe, built with the production flags plus the given options. Returns rustc's status.
build_probe() {
    name=$1
    objdir=$2
    binary=$3
    map=$4
    shift 4
    mkdir -p "$objdir" || return 1
    # PROBE_RUSTFLAGS is a list of options; split it on purpose.
    # shellcheck disable=SC2086
    "$RUSTC" $PROBE_RUSTFLAGS "$@" --out-dir "$objdir" \
        -C link-arg=-Map="$map" --emit=link="$binary" tests/toolchain/probe.rs \
        >"$LOGS/audit-case-$name-build.log" 2>&1
}

# build_host <name> <source> [rustc option...]: a deliberately bad Rust program with
# std, linked by the host compiler driver with GNU ld (whose map the audit reads; the
# toolchain's default linker writes another format) into $TMP/<name>.
build_host() {
    name=$1
    source=$2
    shift 2
    mkdir -p "$TMP/obj-$name" || return 1
    "$RUSTC" --edition 2021 -C linker="$CC" -C link-arg=-fuse-ld=bfd "$@" \
        -C link-arg=-Wl,-Map="$TMP/$name.map" --out-dir "$TMP/obj-$name" \
        -o "$TMP/$name" "$source" >"$LOGS/audit-case-$name-build.log" 2>&1
}

# with_load <name> <line...>: a copy of the probe's map with extra LOAD lines.
with_load() {
    name=$1
    shift
    cp "$GOOD.map" "$TMP/$name.map" || return 1
    for path in "$@"; do
        printf 'LOAD %s\n' "$path" >>"$TMP/$name.map"
    done
}

# runtime_lib <crate>: the toolchain's rlib of that crate (the first match).
runtime_lib() {
    for candidate in "$RUNTIME_DIR"/lib"$1"-*.rlib; do
        if [ -f "$candidate" ]; then
            echo "$candidate"
            return 0
        fi
    done
    return 1
}

# 0. Parser unit tests (dotted paths, repeated slashes, hex symbol sizes, fail-closed,
#    the Rust runtime names and the map's helper attribution).
# shellcheck disable=SC2086
if $PYTHON scripts/tests/map-parser-test.py >"$LOGS/map-parser-test.log" 2>&1; then
    echo "elf-audit-test: PASS: map/symbol parser unit tests"
else
    fail "map-parser-test.py reported problems; log $LOGS/map-parser-test.log"
    grep -v ': PASS: ' "$LOGS/map-parser-test.log" | sed 's/^/    /' >&2
fi

for binary in "$GOOD" "$HELLO"; do
    if [ ! -x "$binary" ] || [ ! -f "$binary.map" ]; then
        echo "elf-audit-test: $binary missing; run 'make toolchain-probe slophello' first" >&2
        exit 1
    fi
done
CORE=$(runtime_lib core) || fail "no libcore rlib in $RUNTIME_DIR"
ALLOC=$(runtime_lib alloc) || fail "no liballoc rlib in $RUNTIME_DIR"
STD=$(runtime_lib std) || fail "no libstd rlib in $RUNTIME_DIR"
LIBC=$(runtime_lib libc) || fail "no liblibc rlib in $RUNTIME_DIR"
UNWIND=$(runtime_lib panic_unwind) || fail "no libpanic_unwind rlib in $RUNTIME_DIR"
CORE_NAME=${CORE##*/}

# 1. The clean probe and slophello must pass, the helpers attributed to build/.
expect_sysroot good 0 "$GOOD.map" "$GOOD"
need_text good "RESULT: PASS"
need_text good "checks: 7/7 passed"
need_text good "inputs: 4 linker input(s)"
need_text good "rust runtime: core, compiler_builtins"
need_text good "[PASS] compiler helpers"

expect_sysroot slophello 0 "$HELLO.map" "$HELLO"
need_text slophello "RESULT: PASS"
need_text slophello "[PASS] compiler helpers"

# 2. A Rust program with std, linked dynamically by the host compiler driver.
if build_host host-dynamic tests/toolchain/audit/dynamic.rs; then
    expect_sysroot host-dynamic 1 "$TMP/host-dynamic.map" "$TMP/host-dynamic"
    need_text host-dynamic "RESULT: FAIL"
    need_text host-dynamic "E_INTERP"
    need_text host-dynamic "E_DYNAMIC_PHDR"
    need_text host-dynamic "E_MAP_FOREIGN"
    need_text host-dynamic "E_UNDEFINED"
    need_text host-dynamic "E_FOREIGN_STRING"
else
    fail "could not build the dynamic host test binary; log $LOGS/audit-case-host-dynamic-build.log"
fi

# 3. The same linked statically: host CRT objects, libc.a and libgcc, and std.
if build_host host-static tests/toolchain/audit/static-std.rs -C target-feature=+crt-static; then
    expect_sysroot host-static 1 "$TMP/host-static.map" "$TMP/host-static"
    need_text host-static "RESULT: FAIL"
    need_text host-static "E_MAP_FOREIGN"
    need_text host-static "crt1.o"
    need_text host-static "E_FOREIGN_SYMBOL"
    need_text host-static "E_FOREIGN_STRING"
    # The report shows ten findings per check, so each input of interest is also
    # audited on its own, beside the probe's clean inputs.
    for pattern in 'r\{0,1\}crt1\.o' 'crti\.o' 'libc\.a' 'libgcc\.a' 'libgcc_eh\.a' \
                   'libstd-[0-9a-f]*\.rlib' 'liblibc-[0-9a-f]*\.rlib' \
                   'libpanic_unwind-[0-9a-f]*\.rlib' 'libunwind-[0-9a-f]*\.rlib'; do
        path=$(sed -n "s|^LOAD \(.*/$pattern\)\$|\1|p" "$TMP/host-static.map" | head -n 1)
        name=host-static-$(echo "$pattern" | tr -cd 'a-z_')
        if [ -z "$path" ]; then
            fail "the static host link has no LOAD line matching $pattern"
            continue
        fi
        with_load "$name" "$path"
        expect_sysroot "$name" 1 "$TMP/$name.map" "$GOOD"
        need_text "$name" "E_MAP_FOREIGN: input outside build/: $path"
    done
else
    fail "could not build the static host test binary; log $LOGS/audit-case-host-static-build.log"
fi

# 4. A binary without a linker map must fail: the map is the primary check.
expect_sysroot missing-map 1 "$TMP/does-not-exist.map" "$GOOD"
need_text missing-map "E_MAP_MISSING"

# 5. A host library in a dotted directory must not be mistaken for build/input.
with_load dotted-foreign /opt/cross-1.2/build/libgcc.a
expect_sysroot dotted-foreign 1 "$TMP/dotted-foreign.map" "$GOOD"
need_text dotted-foreign "E_MAP_FOREIGN"
need_text dotted-foreign "/opt/cross-1.2/build/libgcc.a"

# 6. A host object with a dotted file name must be checked, not skipped.
with_load dotted-file /usr/lib/foo.bar.o
expect_sysroot dotted-file 1 "$TMP/dotted-file.map" "$GOOD"
need_text dotted-file "E_MAP_FOREIGN"
need_text dotted-file "/usr/lib/foo.bar.o"

# 7. Inputs inside build/ whose path contains dotted components and repeated slashes
#    must pass. (A repo cloned under a dotted directory must not break the allowlist.)
mkdir -p "$TMP/v1.0" || fail "could not create $TMP/v1.0"
if build_probe dotted "$TMP/v1.0/obj.d" "$TMP/v1.0/probe.v2" "$TMP/dotted-good.map.orig"; then
    sed "s|^LOAD $TMP/v1.0/|LOAD $TMP//v1.0//|" "$TMP/dotted-good.map.orig" >"$TMP/dotted-good.map"
    if ! grep -q "^LOAD $TMP//v1.0//obj.d/" "$TMP/dotted-good.map"; then
        fail "dotted-good: the probe's map has no input under $TMP/v1.0/obj.d"
    fi
    expect_sysroot dotted-good 0 "$TMP/dotted-good.map" "$TMP/v1.0/probe.v2"
    need_text dotted-good "RESULT: PASS"
    need_text dotted-good "inputs: 4 linker input(s)"
else
    fail "could not build the dotted-path probe; log $LOGS/audit-case-dotted-build.log"
fi

# 8. A legitimate input path containing a space must pass: the LOAD lines are
#    authoritative and section lines are not tokenised.
mkdir -p "$TMP/my dir" || fail "could not create $TMP/my dir"
if build_probe space "$TMP/my dir/obj" "$TMP/my dir/probe o" "$TMP/space.map"; then
    if ! grep -q "^LOAD $TMP/my dir/obj/" "$TMP/space.map"; then
        fail "space-path: the probe's map has no input under '$TMP/my dir/obj'"
    fi
    expect_sysroot space-path 0 "$TMP/space.map" "$TMP/my dir/probe o"
    need_text space-path "RESULT: PASS"
    need_text space-path "inputs: 4 linker input(s)"
    need_text space-path "[PASS] compiler helpers"
else
    fail "could not build the space-path probe; log $LOGS/audit-case-space-build.log"
fi

# 9. A dot-prefixed relative path is a path, not a section name.
with_load dot-relative .libs/libfoo.a
expect_sysroot dot-relative 1 "$TMP/dot-relative.map" "$GOOD"
need_text dot-relative "E_MAP_FOREIGN"
need_text dot-relative ".libs/libfoo.a"

# 10. Repeated slashes in a path must not hide an input.
with_load double-slash /opt//cross/libgcc.a
expect_sysroot double-slash 1 "$TMP/double-slash.map" "$GOOD"
need_text double-slash "E_MAP_FOREIGN"
need_text double-slash "/opt/cross/libgcc.a"

# 11. LOAD lines whose suffix the old parser did not know must be checked, and their
#     path is taken whole, including spaces.
with_load unrecognised-load /usr/lib/libweird.lib /usr/lib/libgcc /usr/lib/crt1.O \
    "/opt/my build/libgcc.a"
expect_sysroot unrecognised-load 1 "$TMP/unrecognised-load.map" "$GOOD"
need_text unrecognised-load "E_MAP_FOREIGN"
need_text unrecognised-load "/usr/lib/libweird.lib"
need_text unrecognised-load "/usr/lib/libgcc"
need_text unrecognised-load "/usr/lib/crt1.O"
need_text unrecognised-load "/opt/my build/libgcc.a"

# 12. Relative LOAD paths that escape build/ are rejected.
with_load load-traversal build/../../outside/x.o ../other/libc.a
expect_sysroot load-traversal 1 "$TMP/load-traversal.map" "$GOOD"
need_text load-traversal "E_MAP_FOREIGN"
need_text load-traversal "build/../../outside/x.o"
need_text load-traversal "../other/libc.a"

# 13. A LOAD line without a path is an error, not a silent skip.
cp "$GOOD.map" "$TMP/load-empty.map"
printf 'LOAD\n' >>"$TMP/load-empty.map"
expect_sysroot load-empty 1 "$TMP/load-empty.map" "$GOOD"
need_text load-empty "E_MAP_MALFORMED"

# 14. A malformed LOAD line is an error, not a silent skip.
cp "$GOOD.map" "$TMP/malformed-load.map"
printf 'LOAD/usr/lib/libc.a\n' >>"$TMP/malformed-load.map"
expect_sysroot malformed-load 1 "$TMP/malformed-load.map" "$GOOD"
need_text malformed-load "E_MAP_MALFORMED"

# 15. A path the OS cannot resolve is a finding, not a traceback.
cp "$GOOD.map" "$TMP/load-nul.map"
printf 'LOAD /tmp/evil\000.o\n' >>"$TMP/load-nul.map"
expect_sysroot load-nul 1 "$TMP/load-nul.map" "$GOOD"
need_text load-nul "E_MAP_UNRESOLVABLE"

# 16. An unreadable map is a clean finding, not a traceback.
cp "$GOOD.map" "$TMP/unreadable.map"
chmod 000 "$TMP/unreadable.map"
if [ -r "$TMP/unreadable.map" ]; then
    echo "elf-audit-test: SKIP: unreadable-map (still readable, running as root?)"
else
    expect_sysroot unreadable-map 1 "$TMP/unreadable.map" "$GOOD"
    need_text unreadable-map "E_MAP_MISSING"
fi
chmod 644 "$TMP/unreadable.map" 2>/dev/null || true

# 17. A map without LOAD lines cannot be audited, even when section lines look valid.
if ! grep -v '^LOAD ' "$GOOD.map" >"$TMP/no-load.map"; then
    fail "could not strip LOAD lines from $GOOD.map"
fi
printf ' .text 0x0 0x0 build/obj/toolchain-probe/start.o\n' >>"$TMP/no-load.map"
expect_sysroot no-load 1 "$TMP/no-load.map" "$GOOD"
need_text no-load "E_MAP_EMPTY"

# 18. A defined host symbol whose size readelf prints in hex must not be skipped.
if build_host large-symbol tests/toolchain/audit/large-symbol.rs; then
    expect_sysroot large-symbol 1 "$TMP/large-symbol.map" "$TMP/large-symbol"
    need_text large-symbol "RESULT: FAIL"
    need_text large-symbol "E_FOREIGN_SYMBOL"
    need_text large-symbol "__libc_huge"
else
    fail "could not build the large-symbol test binary; log $LOGS/audit-case-large-symbol-build.log"
fi

# 19. Relocation sections are rejected even in a static ET_EXEC.
if build_probe relocs "$TMP/obj-relocs" "$TMP/relocs" "$TMP/relocs.map" \
        -C link-arg=--emit-relocs; then
    expect_sysroot relocs 1 "$TMP/relocs.map" "$TMP/relocs"
    need_text relocs "RESULT: FAIL"
    need_text relocs "E_DYNAMIC_SECTION"
    need_text relocs ".rela.text"
else
    fail "could not build the relocation test binary; log $LOGS/audit-case-relocs-build.log"
fi

# 20. The Rust language runtime is core, alloc and compiler_builtins, accepted only
#     with --rust-sysroot and only directly in the toolchain's target library directory.
expect_audit no-sysroot 1 "$GOOD.map" "$GOOD"
need_text no-sysroot "E_MAP_FOREIGN: input outside build/: $CORE"
need_text no-sysroot "E_MAP_FOREIGN: input outside build/: $RUNTIME_DIR/libcompiler_builtins-"
lacks_text no-sysroot "rust runtime:"

expect_audit empty-sysroot 1 "$GOOD.map" "$GOOD" --rust-sysroot ""
need_text empty-sysroot "E_MAP_FOREIGN: input outside build/: $CORE"

mkdir -p "$TMP/other-sysroot/lib/rustlib/x86_64-unknown-linux-gnu/lib"
expect_audit other-sysroot 1 "$GOOD.map" "$GOOD" --rust-sysroot "$TMP/other-sysroot"
need_text other-sysroot "E_MAP_FOREIGN: input outside build/: $CORE"

with_load runtime-alloc "$ALLOC"
expect_sysroot runtime-alloc 0 "$TMP/runtime-alloc.map" "$GOOD"
need_text runtime-alloc "rust runtime: core, compiler_builtins, alloc"
expect_audit runtime-alloc-no-sysroot 1 "$TMP/runtime-alloc.map" "$GOOD"
need_text runtime-alloc-no-sysroot "E_MAP_FOREIGN: input outside build/: $ALLOC"

for lib in "$STD" "$LIBC" "$UNWIND"; do
    name=runtime-$(basename "$lib" .rlib | sed 's/-[0-9a-f]*$//')
    with_load "$name" "$lib"
    expect_sysroot "$name" 1 "$TMP/$name.map" "$GOOD"
    need_text "$name" "E_MAP_FOREIGN: input outside build/: $lib"
done

# Look-alike names outside the directory, including paths through `..`: each one is a
# copy of the real core library's name, and none of these files needs to exist.
with_load runtime-lookalike \
    "$RUST_SYSROOT/lib/$CORE_NAME" \
    "$RUST_SYSROOT/lib/rustlib/x86_64-unknown-none/lib/$CORE_NAME" \
    "$RUNTIME_DIR/self-contained/$CORE_NAME" \
    "/opt/slopinux-lookalike/lib/rustlib/x86_64-unknown-linux-gnu/lib/$CORE_NAME" \
    "$RUNTIME_DIR/../../x86_64-unknown-linux-musl/lib/$CORE_NAME" \
    "$RUNTIME_DIR/../$CORE_NAME"
expect_sysroot runtime-lookalike 1 "$TMP/runtime-lookalike.map" "$GOOD"
need_text runtime-lookalike "$RUST_SYSROOT/lib/$CORE_NAME"
need_text runtime-lookalike "$RUST_SYSROOT/lib/rustlib/x86_64-unknown-none/lib/$CORE_NAME"
need_text runtime-lookalike "$RUNTIME_DIR/self-contained/$CORE_NAME"
need_text runtime-lookalike "/opt/slopinux-lookalike/lib/rustlib/x86_64-unknown-linux-gnu/lib/$CORE_NAME"
need_text runtime-lookalike "$RUNTIME_DIR/../../x86_64-unknown-linux-musl/lib/$CORE_NAME"
need_text runtime-lookalike "$RUNTIME_DIR/../$CORE_NAME"

# A `..` that leads back into the directory names the real file and is accepted:
# the audit judges the resolved path, not the spelling.
with_load runtime-dotdot-back "$RUNTIME_DIR/../lib/$CORE_NAME"
expect_sysroot runtime-dotdot-back 0 "$TMP/runtime-dotdot-back.map" "$GOOD"

# Symlink tricks: a core-like name in build/ that points at std, and a fake sysroot
# in build/ whose "core" points outside it.
mkdir -p "$TMP/links" "$TMP/fake-sysroot/lib/rustlib/x86_64-unknown-linux-gnu/lib"
ln -s "$STD" "$TMP/links/$CORE_NAME"
with_load runtime-symlink "$TMP/links/$CORE_NAME"
expect_sysroot runtime-symlink 1 "$TMP/runtime-symlink.map" "$GOOD"
need_text runtime-symlink "E_MAP_FOREIGN: input outside build/: $TMP/links/$CORE_NAME"

FAKE_RUNTIME=$TMP/fake-sysroot/lib/rustlib/x86_64-unknown-linux-gnu/lib
ln -s "$UNWIND" "$FAKE_RUNTIME/$CORE_NAME"
sed "s|^LOAD $RUNTIME_DIR/|LOAD $FAKE_RUNTIME/|" "$GOOD.map" >"$TMP/runtime-fake-sysroot.map"
expect_audit runtime-fake-sysroot 1 "$TMP/runtime-fake-sysroot.map" "$GOOD" \
    --rust-sysroot "$TMP/fake-sysroot"
need_text runtime-fake-sysroot "E_MAP_FOREIGN: input outside build/: $FAKE_RUNTIME/$CORE_NAME"

# 21. Check 7: the compiler's memory helpers must come from build/.
# A map that attributes the probe's memcpy, or slophello's memset, to a foreign file.
foreign_helper() {
    name=$1
    binary=$2
    section=$3
    origin=$4
    sed "s|^\( $section  *0x[0-9a-f]*  *0x[0-9a-f]*\) .*\$|\1 $origin|" \
        "$binary.map" >"$TMP/$name.map"
    if ! grep -qF " $origin" "$TMP/$name.map"; then
        fail "$name: could not rewrite the $section entry of $binary.map"
    fi
    expect_sysroot "$name" 1 "$TMP/$name.map" "$binary"
    need_text "$name" "[PASS] linker map allowlist"
    need_text "$name" "E_HELPER_FOREIGN"
    need_text "$name" "$origin"
}
foreign_helper helper-host-archive "$GOOD" '\.text\.memcpy' '/usr/lib/libc.a(memcpy.o)'
foreign_helper helper-host-object "$GOOD" '\.text\.memcpy' '/usr/lib/memcpy.o'
foreign_helper helper-builtins "$GOOD" '\.text\.memcpy' \
    "$RUNTIME_DIR/libcompiler_builtins-0123456789abcdef.rlib(mem.o)"
foreign_helper helper-slophello "$HELLO" '\.text\.memset' '/usr/lib/libc.a(memset.o)'

# A map that does not attribute the helper at all.
grep -v '^  *0x[0-9a-f]*  *memcpy$' "$GOOD.map" >"$TMP/helper-unlisted.map"
expect_sysroot helper-unlisted 1 "$TMP/helper-unlisted.map" "$GOOD"
need_text helper-unlisted "E_HELPER_UNKNOWN"
need_text helper-unlisted "memcpy"

# A file-local helper, which the linker never lists in the map.
if build_probe local-helper "$TMP/obj-local-helper" "$TMP/local-helper" "$TMP/local-helper.map" \
        --cfg probe_local_helper; then
    expect_sysroot local-helper 1 "$TMP/local-helper.map" "$TMP/local-helper"
    need_text local-helper "E_HELPER_UNKNOWN"
    need_text local-helper "strlen"
else
    fail "could not build the local-helper probe; log $LOGS/audit-case-local-helper-build.log"
fi

# A helper whose section name puts GNU ld's map entry on two lines.
if build_probe long-section "$TMP/obj-long-section" "$TMP/long-section" "$TMP/long-section.map" \
        --cfg probe_long_section; then
    if ! grep -A1 '^ \.text\.slopinux_probe_long_section_memcpy$' "$TMP/long-section.map" |
            grep -q '^  *0x[0-9a-f]*  *0x[0-9a-f]*  *.*'; then
        fail "long-section: the map does not show the two-line entry"
    fi
    expect_sysroot long-section 0 "$TMP/long-section.map" "$TMP/long-section"
    need_text long-section "[PASS] compiler helpers"
else
    fail "could not build the long-section probe; log $LOGS/audit-case-long-section-build.log"
fi

# Without its memcpy the probe must not link: nothing in the toolchain may supply it.
if build_probe no-helpers "$TMP/obj-no-helpers" "$TMP/no-helpers" "$TMP/no-helpers.map" \
        --cfg probe_without_helpers; then
    fail "the probe linked without its memcpy; something in the toolchain supplies it"
    expect_sysroot no-helpers 1 "$TMP/no-helpers.map" "$TMP/no-helpers"
elif grep -q "undefined reference to .memcpy'" "$LOGS/audit-case-no-helpers-build.log"; then
    echo "elf-audit-test: PASS: no-helpers (link fails: undefined reference to memcpy)"
else
    fail "the probe without memcpy failed for another reason; log $LOGS/audit-case-no-helpers-build.log"
fi

echo
if [ "$failures" -ne 0 ]; then
    result=FAIL
else
    result=PASS
fi

{
    echo "test: ELF audit self-tests"
    echo "when: $stamp"
    echo "audit cases: $cases"
    echo "result: $result"
    echo "logs and maps: $TMP"
} >"$report"

if [ "$failures" -ne 0 ]; then
    echo "elf-audit-test: FAIL ($failures problem(s) in $cases audit run(s)); report: $report" >&2
    exit 1
fi
echo "elf-audit-test: PASS ($cases audit runs plus parser unit tests); report: $report"
exit 0
