#!/usr/bin/env python3
"""Unit tests for the linker-map and symbol parsers in scripts/elf-audit.py.

Regression tests for review findings on PR #1: input paths were truncated or skipped
when they contained dots, leading dots, repeated slashes or whitespace, and symbols with
sizes of 100000 bytes or more (printed as hex by readelf) were silently skipped.
"""

import importlib.util
import sys
from pathlib import Path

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
    ("__libc_huge", "24", True),
)
check(
    "decimal symbol size",
    AUDIT.parse_symbol_line(
        "     1: 0000000000000000     0 NOTYPE  GLOBAL DEFAULT  UND foo@GLIBC_2.2.5 (2)"
    ),
    ("foo", "UND", False),
)
check(
    "absolute symbol",
    AUDIT.parse_symbol_line(
        "     5: 0000000000000000     0 FILE    LOCAL  DEFAULT  ABS foo.c"
    ),
    ("foo.c", "ABS", True),
)
check(
    "common symbol",
    AUDIT.parse_symbol_line(
        "     6: 0000000000000008     4 OBJECT  GLOBAL DEFAULT  COM common_sym"
    ),
    ("common_sym", "COM", True),
)
check(
    "weak undefined symbol with empty name",
    AUDIT.parse_symbol_line(
        "     7: 0000000000000000     0 NOTYPE  WEAK   DEFAULT  UND "
    ),
    ("", "UND", False),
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

if failures:
    print(f"map-parser-test: FAIL ({failures} problem(s))", file=sys.stderr)
    sys.exit(1)
print("map-parser-test: PASS")
