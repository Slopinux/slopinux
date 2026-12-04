#!/usr/bin/env python3
"""Unit tests for the linker-map and symbol parsers in scripts/elf-audit.py.

Regression tests for review findings on PR #1: input paths were truncated or skipped
when they contained dots, leading dots, repeated slashes or whitespace, and symbols with
sizes of 100000 bytes or more (printed as hex by readelf) were silently skipped.

Also covers the two rules the Rust build added (D-033): which files of the toolchain
count as the Rust language runtime, and where the linker map says the compiler's
memory helpers come from (check 7).
"""

import importlib.util
import sys
from pathlib import Path, PurePosixPath

ROOT = Path(__file__).resolve().parents[2]
SPEC = importlib.util.spec_from_file_location(
    "elf_audit", ROOT / "scripts" / "elf-audit.py"
)
AUDIT = importlib.util.module_from_spec(SPEC)
SPEC.loader.exec_module(AUDIT)

failures = 0


def check(name, got, expected):
    global failures
    if got == expected:
        print(f"map-parser-test: PASS: {name}")
    else:
        failures += 1
        print(
            f"map-parser-test: FAIL: {name}: expected {expected!r}, got {got!r}",
            file=sys.stderr,
        )


MAP_CASES = [
    ("plain absolute object",
     "LOAD /home/u/slopinux/build/obj/start.o",
     ["/home/u/slopinux/build/obj/start.o"]),
    ("dotted directory",
     "LOAD /opt/cross-1.2/build/libgcc.a",
     ["/opt/cross-1.2/build/libgcc.a"]),
    ("dotted file name",
     "LOAD /usr/lib/foo.bar.o",
     ["/usr/lib/foo.bar.o"]),
    ("dotted repository path",
     "LOAD /home/u/v1.0/slopinux/build/obj/start.o",
     ["/home/u/v1.0/slopinux/build/obj/start.o"]),
    ("dotted libgcc path",
     "LOAD /usr/lib/gcc/x86_64-pc-linux-gnu/16.2.1/libgcc.a",
     ["/usr/lib/gcc/x86_64-pc-linux-gnu/16.2.1/libgcc.a"]),
    ("LOAD with a space in the path",
     "LOAD /opt/my build/libgcc.a",
     ["/opt/my build/libgcc.a"]),
    ("LOAD with a tab in the path",
     "LOAD /opt/my\tbuild/libgcc.a",
     ["/opt/my\tbuild/libgcc.a"]),
    ("LOAD with trailing spaces",
     "LOAD /usr/lib/libgcc   ",
     ["/usr/lib/libgcc"]),
    ("archive member line is ignored",
     "/usr/lib/libc.a(libc-start.o)",
     []),
    ("section line is ignored",
     " .text 0x401000 0x1f build/obj/start.o",
     []),
    ("section line with a space is ignored",
     " .text 0x0 0x0 /opt/my build/libgcc.a",
     []),
    ("linker script pattern",
     "*crtbegin.o(.ctors)",
     []),
    ("section name",
     " .text.a",
     []),
    ("dot-prefixed relative path",
     "LOAD .libs/libfoo.a",
     [".libs/libfoo.a"]),
    ("hidden relative directory",
     "LOAD .hidden/libc.a",
     [".hidden/libc.a"]),
    ("repeated slashes",
     "LOAD /usr//lib/libc.a",
     ["/usr/lib/libc.a"]),
    ("dot-relative with repeated slashes",
     "LOAD .//sub.dir//probe.o",
     ["./sub.dir/probe.o"]),
    ("archive member with .oS suffix is ignored",
     "/usr/lib/libc_nonshared.a(elf-init.oS)",
     []),
    ("object section pattern",
     "foo.o(.ctors)",
     []),
    ("LOAD with unknown suffix",
     "LOAD /usr/lib/libweird.lib",
     ["/usr/lib/libweird.lib"]),
    ("LOAD without suffix",
     "LOAD /usr/lib/libgcc",
     ["/usr/lib/libgcc"]),
    ("LOAD with uppercase suffix",
     "LOAD /usr/lib/crt1.O",
     ["/usr/lib/crt1.O"]),
    ("symbol assignment",
     "0x0000000000000000 PROVIDE (__executable_start = 0x400000)",
     []),
]

for case_name, text, expected_inputs in MAP_CASES:
    check(case_name, AUDIT.read_map_inputs(text), expected_inputs)

check(
    "hex symbol size",
    AUDIT.parse_symbol_line(
        "    23: 0000000000004040 0x30d40 OBJECT  GLOBAL DEFAULT   24 __libc_huge"
    ),
    ("__libc_huge", "24", True, 0x4040),
)
check(
    "decimal symbol size",
    AUDIT.parse_symbol_line(
        "     1: 0000000000000000     0 NOTYPE  GLOBAL DEFAULT  UND foo@GLIBC_2.2.5 (2)"
    ),
    ("foo", "UND", False, 0),
)
check(
    "absolute symbol",
    AUDIT.parse_symbol_line(
        "     5: 0000000000000000     0 FILE    LOCAL  DEFAULT  ABS foo.c"
    ),
    ("foo.c", "ABS", True, 0),
)
check(
    "common symbol",
    AUDIT.parse_symbol_line(
        "     6: 0000000000000008     4 OBJECT  GLOBAL DEFAULT  COM common_sym"
    ),
    ("common_sym", "COM", True, 8),
)
check(
    "weak undefined symbol with empty name",
    AUDIT.parse_symbol_line(
        "     7: 0000000000000000     0 NOTYPE  WEAK   DEFAULT  UND "
    ),
    ("", "UND", False, 0),
)

try:
    AUDIT.parse_symbol_line(
        "    24: 0000000000000000 banana OBJECT GLOBAL DEFAULT 1 bad"
    )
except RuntimeError:
    check("malformed symbol line rejected", True, True)
else:
    check("malformed symbol line rejected", False, True)

try:
    AUDIT.parse_symbol_line(
        "    25: 00000000004010zz     4 OBJECT GLOBAL DEFAULT 1 bad"
    )
except RuntimeError:
    check("malformed symbol value rejected", True, True)
else:
    check("malformed symbol value rejected", False, True)

try:
    AUDIT.read_map_inputs("LOAD")
except AUDIT.MapParseError:
    check("empty LOAD rejected", True, True)
else:
    check("empty LOAD rejected", False, True)

try:
    AUDIT.read_map_inputs("LOAD/usr/lib/libc.a")
except AUDIT.MapParseError:
    check("malformed LOAD rejected", True, True)
else:
    check("malformed LOAD rejected", False, True)

# ---------------------------------------------------------------------------
# The Rust language runtime: core, alloc and compiler_builtins, directly in the
# toolchain's target library directory, and nothing else.

RUNTIME_DIR = PurePosixPath("/opt/rust/lib/rustlib/x86_64-unknown-linux-gnu/lib")

RUNTIME_CASES = [
    ("core is runtime", RUNTIME_DIR / "libcore-f074ee329d89b83a.rlib", "core"),
    ("alloc is runtime", RUNTIME_DIR / "liballoc-d42590b61a2f9035.rlib", "alloc"),
    ("compiler_builtins is runtime",
     RUNTIME_DIR / "libcompiler_builtins-c569b2f683f1eac9.rlib", "compiler_builtins"),
    ("std is not runtime", RUNTIME_DIR / "libstd-99d07e5a334280a9.rlib", None),
    ("libc is not runtime", RUNTIME_DIR / "liblibc-0123456789abcdef.rlib", None),
    ("panic_unwind is not runtime",
     RUNTIME_DIR / "libpanic_unwind-70f7d34cd4246854.rlib", None),
    ("unwind is not runtime", RUNTIME_DIR / "libunwind-ec105fdbc2c13be6.rlib", None),
    ("a name that only starts like core",
     RUNTIME_DIR / "libcore_extra-f074ee329d89b83a.rlib", None),
    ("a name that only ends like core",
     RUNTIME_DIR / "libnotcore-f074ee329d89b83a.rlib", None),
    ("core without a hash", RUNTIME_DIR / "libcore.rlib", None),
    ("core with an empty hash", RUNTIME_DIR / "libcore-.rlib", None),
    ("core with a hash that is not hexadecimal",
     RUNTIME_DIR / "libcore-evil.rlib", None),
    ("core with an upper-case hash", RUNTIME_DIR / "libcore-F074EE.rlib", None),
    ("core metadata file", RUNTIME_DIR / "libcore-f074ee329d89b83a.rmeta", None),
    ("core with a second suffix",
     RUNTIME_DIR / "libcore-f074ee329d89b83a.rlib.a", None),
    ("core as a static archive", RUNTIME_DIR / "libcore-f074ee329d89b83a.a", None),
    ("core in a subdirectory",
     RUNTIME_DIR / "self-contained" / "libcore-f074ee329d89b83a.rlib", None),
    ("core in the parent directory",
     RUNTIME_DIR.parent / "libcore-f074ee329d89b83a.rlib", None),
    ("core of another target",
     PurePosixPath("/opt/rust/lib/rustlib/x86_64-unknown-linux-musl/lib")
     / "libcore-f074ee329d89b83a.rlib", None),
    ("core in a look-alike directory",
     PurePosixPath("/tmp/lib/rustlib/x86_64-unknown-linux-gnu/lib")
     / "libcore-f074ee329d89b83a.rlib", None),
    ("core in /usr/lib", PurePosixPath("/usr/lib/libcore-f074ee329d89b83a.rlib"), None),
]

for case_name, path, expected_name in RUNTIME_CASES:
    check(case_name, AUDIT.rust_runtime_name(path, RUNTIME_DIR), expected_name)

check(
    "no runtime without a sysroot",
    AUDIT.rust_runtime_name(RUNTIME_DIR / "libcore-f074ee329d89b83a.rlib", None),
    None,
)
check("empty sysroot names no directory", AUDIT.rust_runtime_dir(""), None)
check(
    "runtime directory of a sysroot",
    AUDIT.rust_runtime_dir("/nonexistent-slopinux-sysroot"),
    Path("/nonexistent-slopinux-sysroot/lib/rustlib/x86_64-unknown-linux-gnu/lib"),
)

# ---------------------------------------------------------------------------
# Check 7: where the linker map says the memory helpers come from.

BUILD = str(AUDIT.BUILD_DIR)
RLIB = f"{BUILD}/lib/libsloplibc.rlib(sloplibc.sloplibc.e8f1fba5670ae98-cgu.0.rcgu.o)"
BUILTINS = (
    "/usr/lib/rustlib/x86_64-unknown-linux-gnu/lib/"
    "libcompiler_builtins-c569b2f683f1eac9.rlib"
    "(compiler_builtins-c569b2f683f1eac9.compiler_builtins.4a67cd4965a8b0d8-cgu.282.rcgu.o)"
)
HEADING = "Linker script and memory map\n\n"
ADDR = 0x401CA0
OTHER = 0x402000


def memory_map(*lines):
    return HEADING + "".join(line + "\n" for line in lines)


def section(name, origin, address=ADDR):
    """A section entry as GNU ld prints it: a name of 14 characters or more stands on
    a line of its own (checked against GNU ld's output)."""
    if len(name) >= 14:
        return f" {name}\n                {address:#018x}        0xe {origin}"
    return f" {name:<14} {address:#018x}        0xe {origin}"


def symbol(name, address=ADDR):
    return f"                {address:#018x}                {name}"


ORIGIN_CASES = [
    ("helper under a one-line section",
     memory_map(section(".text.memset", RLIB), symbol("memset")),
     {"memset": [(ADDR, RLIB)]}),
    ("helper under a two-line section",
     memory_map(section(".text.a_section_with_a_long_name", RLIB), symbol("memcpy")),
     {"memcpy": [(ADDR, RLIB)]}),
    ("helper under a section name of exactly 14 characters",
     memory_map(section(".text.memmove", RLIB), symbol("memmove")),
     {"memmove": [(ADDR, RLIB)]}),
    ("two-line entry copied from a real map",
     HEADING
     + " .text.rust_eh_personality\n"
     + f"                0x0000000000401260       0x14 {BUILD}/obj/p/p.rcgu.o\n"
     + "                0x0000000000401260                rust_eh_personality\n"
     + "                0x0000000000401270                strlen\n",
     {"strlen": [(0x401270, f"{BUILD}/obj/p/p.rcgu.o")]}),
    ("several helpers in one section",
     memory_map(section(".text", RLIB), symbol("memcmp"), symbol("other"),
                symbol("bcmp", OTHER)),
     {"memcmp": [(ADDR, RLIB)], "bcmp": [(OTHER, RLIB)]}),
    ("other symbols are not collected",
     memory_map(section(".text.memcpy_fast", RLIB), symbol("memcpy_fast"),
                symbol("my_memcpy"), symbol("memcpy.cold")),
     {}),
    ("origin with a space",
     memory_map(section(".text.memset", f"{BUILD}/my dir/obj/probe o.o"), symbol("memset")),
     {"memset": [(ADDR, f"{BUILD}/my dir/obj/probe o.o")]}),
    ("archive member with a space in the archive path",
     memory_map(section(".text.memset", f"{BUILD}/my dir/lib x.a(m.o)"), symbol("memset")),
     {"memset": [(ADDR, f"{BUILD}/my dir/lib x.a(m.o)")]}),
    ("helper from the toolchain's compiler_builtins",
     memory_map(section(".text.memcpy", BUILTINS), symbol("memcpy")),
     {"memcpy": [(ADDR, BUILTINS)]}),
    ("size-before-relaxing line between section and symbol",
     memory_map(section(".text.memset", RLIB),
                "                                         0x30 (size before relaxing)",
                symbol("memset")),
     {"memset": [(ADDR, RLIB)]}),
    ("the section after a foreign one starts afresh",
     memory_map(section(".text.memcpy", BUILTINS), symbol("memcpy"),
                section(".text.memset", RLIB, OTHER), symbol("memset", OTHER)),
     {"memcpy": [(ADDR, BUILTINS)], "memset": [(OTHER, RLIB)]}),
    ("padding ends the section",
     memory_map(section(".text.memset", RLIB), symbol("memset"),
                f" *fill*         {ADDR:#018x}        0x2 ", symbol("memcpy")),
     {"memset": [(ADDR, RLIB)], "memcpy": [(ADDR, None)]}),
    ("padding with a fill pattern is not a section",
     memory_map(f" *fill*         {ADDR:#018x}        0x2 {BUILD}/obj/x.o", symbol("memcpy")),
     {"memcpy": [(ADDR, None)]}),
    ("a linker script pattern ends the section",
     memory_map(section(".text.memset", RLIB), " *(.gnu.warning)", symbol("memcpy")),
     {"memcpy": [(ADDR, None)]}),
    ("an output section line ends the section",
     memory_map(section(".text.memset", RLIB),
                f".fini           {ADDR:#018x}        0x4", symbol("memcpy")),
     {"memcpy": [(ADDR, None)]}),
    ("an unreadable section line is not skipped over",
     memory_map(section(".text.memset", RLIB), symbol("memset"),
                f" .text.memcpy   {ADDR:#018x}        banana /usr/lib/libc.a(memcpy.o)",
                symbol("memcpy")),
     {"memset": [(ADDR, RLIB)], "memcpy": [(ADDR, None)]}),
    ("a section name without its second line is not a section",
     memory_map(section(".text.memset", RLIB), " .text.memcpy", symbol("memcpy")),
     {"memcpy": [(ADDR, None)]}),
    ("a nameless entry without a name line is not a section",
     memory_map(f"                {ADDR:#018x}        0xe {RLIB}", symbol("memcpy")),
     {"memcpy": [(ADDR, None)]}),
    ("a symbol line is never read as a section line",
     memory_map(section(".text.memset", RLIB),
                f"                {ADDR:#018x}        0x0 /usr/lib/libc.a(memcpy.o)",
                symbol("memcpy")),
     {"memcpy": [(ADDR, None)]}),
    ("a data statement is not a section",
     memory_map(section(".text.memset", RLIB),
                f"                {ADDR:#018x}        0x4 LONG 0x0", symbol("memcpy")),
     {"memcpy": [(ADDR, None)]}),
    ("a symbol assignment is not a symbol line",
     memory_map(section(".text.memset", RLIB),
                f"                {ADDR:#018x}                memcpy = .",
                f"                {ADDR:#018x}                PROVIDE (memmove = .)"),
     {}),
    ("helper listed twice",
     memory_map(section(".text.memset", RLIB), symbol("memset"),
                section(".text.memset", BUILTINS, OTHER), symbol("memset", OTHER)),
     {"memset": [(ADDR, RLIB), (OTHER, BUILTINS)]}),
    ("discarded sections before the memory map are ignored",
     "Discarded input sections\n\n"
     + section(".text.memcpy", BUILTINS) + "\n" + symbol("memcpy") + "\n\n"
     + memory_map(section(".text.memset", RLIB), symbol("memset")),
     {"memset": [(ADDR, RLIB)]}),
    ("no memory map at all",
     section(".text.memset", RLIB) + "\n" + symbol("memset") + "\n",
     {}),
]

for case_name, text, expected_origins in ORIGIN_CASES:
    check(case_name, AUDIT.read_helper_origins(text), expected_origins)


def finding_codes(definitions, text):
    return [code for code, _ in AUDIT.helper_findings(definitions, text)]


FINDING_CASES = [
    ("helper from build/ is accepted",
     [("memset", ADDR)], memory_map(section(".text.memset", RLIB), symbol("memset")), []),
    ("helper from a dotted build/ path with a repeated slash is accepted",
     [("memcpy", ADDR)],
     memory_map(section(".text.memcpy", f"{BUILD}//v1.0/obj.d/probe.o"), symbol("memcpy")),
     []),
    ("helper from a path with spaces in build/ is accepted",
     [("memcpy", ADDR)],
     memory_map(section(".text.memcpy", f"{BUILD}/my dir/lib x.a(m.o)"), symbol("memcpy")),
     []),
    ("helper under a two-line section from build/ is accepted",
     [("memcpy", ADDR)],
     memory_map(section(".text.a_section_with_a_long_name", RLIB), symbol("memcpy")),
     []),
    ("helper from compiler_builtins is foreign",
     [("memcpy", ADDR)], memory_map(section(".text.memcpy", BUILTINS), symbol("memcpy")),
     ["E_HELPER_FOREIGN"]),
    ("helper from a host object is foreign",
     [("strlen", ADDR)],
     memory_map(section(".text.strlen", "/usr/lib/foo.o"), symbol("strlen")),
     ["E_HELPER_FOREIGN"]),
    ("helper from a host archive is foreign",
     [("memcpy", ADDR)],
     memory_map(section(".text.memcpy", "/usr/lib/libc.a(memcpy.o)"), symbol("memcpy")),
     ["E_HELPER_FOREIGN"]),
    ("helper from a relative path outside build/ is foreign",
     [("memcpy", ADDR)],
     memory_map(section(".text.memcpy", "build/../../outside/x.o"), symbol("memcpy")),
     ["E_HELPER_FOREIGN"]),
    ("a path ending in parentheses cannot hide a traversal",
     [("memcpy", ADDR)],
     memory_map(section(".text.memcpy", f"{BUILD}/x(/../../../usr/lib/libc.a)"),
                symbol("memcpy")),
     ["E_HELPER_FOREIGN"]),
    ("each helper is judged on its own",
     [("memcpy", ADDR), ("memset", OTHER)],
     memory_map(section(".text.memcpy", BUILTINS), symbol("memcpy"),
                section(".text.memset", RLIB, OTHER), symbol("memset", OTHER)),
     ["E_HELPER_FOREIGN"]),
    ("a second, foreign origin is a finding",
     [("memset", ADDR)],
     memory_map(section(".text.memset", RLIB), symbol("memset"),
                section(".text.memset", BUILTINS, OTHER), symbol("memset", OTHER)),
     ["E_HELPER_FOREIGN"]),
    ("a foreign helper the symbol table does not name is still a finding",
     [],
     memory_map(section(".text.memcpy", BUILTINS), symbol("memcpy")),
     ["E_HELPER_FOREIGN"]),
    ("helper the map does not mention",
     [("memmove", ADDR)], memory_map(section(".text.memset", RLIB), symbol("memset")),
     ["E_HELPER_UNKNOWN"]),
    ("a file-local copy beside the attributed one is a finding",
     [("memcpy", ADDR), ("memcpy", OTHER)],
     memory_map(section(".text.memcpy", RLIB), symbol("memcpy")),
     ["E_HELPER_UNKNOWN"]),
    ("an attribution at another address does not count",
     [("memcpy", OTHER)],
     memory_map(section(".text.memcpy", RLIB), symbol("memcpy")),
     ["E_HELPER_UNKNOWN"]),
    ("helper only in the discarded sections",
     [("memcpy", ADDR)],
     "Discarded input sections\n\n" + section(".text.memcpy", RLIB) + "\n"
     + symbol("memcpy") + "\n\n" + memory_map(),
     ["E_HELPER_UNKNOWN"]),
    ("helper listed outside any input section",
     [("memcpy", ADDR)],
     memory_map(section(".text.memset", RLIB), " *(.gnu.warning)", symbol("memcpy")),
     ["E_HELPER_UNKNOWN"]),
    ("helper after an unreadable section line is not credited to the one before",
     [("memcpy", ADDR)],
     memory_map(section(".text.memset", RLIB), symbol("memset", OTHER),
                f" .text.memcpy   {ADDR:#018x}        banana /usr/lib/libc.a(memcpy.o)",
                symbol("memcpy")),
     ["E_HELPER_UNKNOWN"]),
    ("helper in a map without a memory map",
     [("bcmp", ADDR)], "LOAD " + BUILD + "/obj/x.o\n", ["E_HELPER_UNKNOWN"]),
    ("no helper defined or listed, nothing to find", [], memory_map(), []),
]

for case_name, definitions, text, expected_codes in FINDING_CASES:
    check(case_name, finding_codes(definitions, text), expected_codes)

if failures:
    print(f"map-parser-test: FAIL ({failures} problem(s))", file=sys.stderr)
    sys.exit(1)
print("map-parser-test: PASS")
