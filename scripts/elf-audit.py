#!/usr/bin/env python3
"""ELF dependency audit for Slopinux binaries.

Implements ARCHITECTURE.md §4.1. Every runtime binary must pass all seven checks;
the primary one is the linker map allowlist: every input object or archive must
live under build/, so no host CRT object, libc or libgcc can slip in unnoticed.
The one exception is the Rust toolchain's own core, alloc and compiler_builtins
libraries (D-003, D-065), and only when the caller names the toolchain's sysroot.

Usage:
    scripts/elf-audit.py [--rust-sysroot SYSROOT] --map BINARY.map BINARY

Exit status: 0 = PASS, 1 = FAIL, 2 = usage or host-tool error.
Only the standard library and binutils (readelf) are used; this is a build-time
tool and never ends up in an image.
"""

import argparse
import re
import subprocess
import sys
from pathlib import Path

REPO_ROOT = Path(__file__).resolve().parent.parent
BUILD_DIR = (REPO_ROOT / "build").resolve()

# Names that only host runtime code provides. A *defined* symbol with such a name is
# accepted when the map check proves it came from Slopinux code (ARCHITECTURE.md §4.1
# check 5); an undefined one is always a failure.
FOREIGN_SYMBOL_RE = re.compile(
    r"^(?:"
    r"__libc_\w+|__glibc_\w+|__libc_csu_\w+|__cxa_\w+|_ITM_\w+|_Jv_\w+"
    r"|__gmon_start__|__stack_chk_fail|__stack_chk_guard"
    r"|__\w*ti3|__multi3|__muloti4|__divmodti4"
    r")$"
)

FOREIGN_SECTIONS = {
    ".interp",
    ".gnu.version",
    ".gnu.version_d",
    ".gnu.version_r",
}

DYNAMIC_SECTIONS = {
    ".dynamic",
    ".dynsym",
    ".dynstr",
    ".hash",
    ".gnu.hash",
}
RELOCATION_PREFIXES = (".rel.", ".rela.", ".relr.")

FOREIGN_STRINGS = (b"ld-linux", b"ld-musl", b"libc.so")

# The Rust language runtime a Slopinux binary may link (D-003, D-065): the toolchain's
# prebuilt core, alloc and compiler_builtins, and nothing else from its library
# directory (std, libc, panic_unwind and the rest stay foreign). The directory is
# <sysroot>/lib/rustlib/<target>/lib and the file names carry the toolchain's hash.
RUST_TARGET = "x86_64-unknown-linux-gnu"
RUST_RUNTIME_RE = re.compile(r"^lib(core|alloc|compiler_builtins)-[0-9a-f]+\.rlib$")

# Functions the compiler emits calls to. Slopinux provides them itself (AGENTS.md §3);
# check 7 proves that from the linker map.
COMPILER_HELPERS = ("memcpy", "memmove", "memset", "memcmp", "bcmp", "strlen")

# GNU ld prints one "LOAD <path>" line per input object or archive, with the path
# running to the end of the line. These lines are authoritative and unambiguous: unlike
# section or archive-member lines, a path may contain spaces. Linker scripts, response
# files and version scripts never get a LOAD line; they are build-time inputs outside
# this check (ARCHITECTURE.md §4.1). A map without LOAD lines cannot be audited.
LOAD_LINE_RE = re.compile(r"^\s*LOAD(?:\s+(.*?))?\s*$")
LOAD_LIKE_RE = re.compile(r"^\s*LOAD\b")
MAX_FINDINGS_PER_CHECK = 10


class MapParseError(ValueError):
    """The linker map contains a line the audit cannot account for."""


class Findings:
    """Findings for one binary, grouped by check."""

    def __init__(self, binary, map_path):
        self.binary = binary
        self.map_path = map_path
        self.map_inputs = None
        self.rust_runtime = None
        self.results = []  # (check name, ok, [(code, message)])

    def add(self, check, ok, findings):
        self.results.append((check, ok, findings))

    @property
    def failed(self):
        return any(not ok for _, ok, _ in self.results)

    def print_report(self):
        print(f"elf-audit: {self.binary}")
        print(f"  map:   {self.map_path}")
        if self.map_inputs is not None:
            print(f"  inputs: {len(self.map_inputs)} linker input(s)")
        if self.rust_runtime:
            print(f"  rust runtime: {', '.join(self.rust_runtime)}")
        for check, ok, findings in self.results:
            print(f"  [{'PASS' if ok else 'FAIL'}] {check}")
            for code, message in findings[:MAX_FINDINGS_PER_CHECK]:
                print(f"         {code}: {message}")
            if len(findings) > MAX_FINDINGS_PER_CHECK:
                rest = len(findings) - MAX_FINDINGS_PER_CHECK
                print(f"         ... and {rest} more finding(s) of this kind")
        passed = sum(1 for _, ok, _ in self.results if ok)
        print(f"  checks: {passed}/{len(self.results)} passed")
        print(f"RESULT: {'FAIL' if self.failed else 'PASS'}")


def run_readelf(*args):
    """Run readelf and return stdout. Raises RuntimeError on trouble."""
    try:
        proc = subprocess.run(
            ["readelf", *args],
            stdout=subprocess.PIPE,
            stderr=subprocess.PIPE,
            check=False,
        )
    except OSError as exc:
        raise RuntimeError(f"cannot run readelf: {exc}") from exc
    if proc.returncode != 0:
        err = proc.stderr.decode("utf-8", "replace").strip()
        raise RuntimeError(f"readelf {' '.join(args)} failed: {err}")
    return proc.stdout.decode("utf-8", "replace")


def read_map_inputs(text):
    """Return the input objects and archives listed on the LOAD lines of a map.

    GNU ld emits one LOAD line per input object or archive and the path runs to the
    end of the line, so spaces and any file suffix survive. Section and archive-member
    lines are not used: their whitespace-separated fields cannot represent paths
    containing whitespace, and every object/archive already has a LOAD line. Linker
    scripts, response files and version scripts have no LOAD line; they are build-time
    inputs outside this check. A malformed or empty LOAD line is an error, and a map
    without any LOAD line is rejected by check_map. Duplicates are removed.
    """
    inputs = []
    for line in text.splitlines():
        match = LOAD_LINE_RE.match(line)
        if not match:
            if LOAD_LIKE_RE.match(line):
                raise MapParseError(f"malformed LOAD line: {line.strip()}")
            continue
        raw_path = match.group(1)
        if raw_path is None:
            raise MapParseError("LOAD line without an input path")
        path = re.sub(r"/{2,}", "/", raw_path)
        if not path:
            raise MapParseError("LOAD line without an input path")
        if path not in inputs:
            inputs.append(path)
    return inputs


def rust_runtime_dir(sysroot):
    """Return the resolved directory holding the toolchain's target libraries, or None."""
    if not sysroot:
        return None
    try:
        return (Path(sysroot) / "lib" / "rustlib" / RUST_TARGET / "lib").resolve()
    except (OSError, RuntimeError, ValueError):
        return None


def rust_runtime_name(resolved, runtime_dir):
    """Return 'core', 'alloc' or 'compiler_builtins' if `resolved` is that toolchain
    library, located directly in the toolchain's library directory; otherwise None."""
    if runtime_dir is None or resolved.parent != runtime_dir:
        return None
    match = RUST_RUNTIME_RE.match(resolved.name)
    return match.group(1) if match else None


def is_build_path(entry):
    """True if a map path (absolute, or relative to the repository root) is in build/."""
    target = Path(entry) if entry.startswith("/") else REPO_ROOT / entry
    try:
        target.resolve().relative_to(BUILD_DIR)
    except (OSError, RuntimeError, ValueError):
        return False
    return True


def check_map(ctx):
    """Check 1: every linker input comes from build/, or is the Rust language runtime."""
    map_path = ctx["map_path"]
    if not map_path.is_file():
        return [("E_MAP_MISSING", f"linker map not found: {map_path}")]

    try:
        text = map_path.read_text(encoding="utf-8", errors="replace")
    except OSError as exc:
        return [("E_MAP_MISSING", f"cannot read linker map {map_path}: {exc}")]

    try:
        inputs = read_map_inputs(text)
    except MapParseError as exc:
        return [("E_MAP_MALFORMED", str(exc))]

    ctx["map_inputs"] = inputs
    ctx["map_ok"] = False

    if not inputs:
        return [("E_MAP_EMPTY", "linker map lists no LOAD lines")]

    findings = []
    runtime_dir = rust_runtime_dir(ctx.get("rust_sysroot"))
    runtime = []
    for entry in inputs:
        target = Path(entry) if entry.startswith("/") else REPO_ROOT / entry
        try:
            resolved = target.resolve()
        except (OSError, RuntimeError, ValueError) as exc:
            findings.append((
                "E_MAP_UNRESOLVABLE",
                f"cannot resolve {entry!r}: {exc}",
            ))
            continue
        try:
            parts = resolved.relative_to(BUILD_DIR).parts
            # Old R6 builds may still contain upstream objects. Reserve their
            # toolchain subtrees, while allowing ordinary BUILD=build/r6.
            legacy = any(a == "r6" and (b in {"src", "host-sysroot", "pkg", "test-sysroot"}
                                         or b.endswith(".rlib")) for a, b in zip(parts, parts[1:]))
            if not ctx.get("rust_std_guest") and (
                    "rust-port" in parts or "rust-native-toolchain" in parts or legacy):
                findings.append(("E_MAP_FOREIGN", f"optional Rust input in base: {entry}"))
        except ValueError:
            name = rust_runtime_name(resolved, runtime_dir)
            if name is not None:
                if name not in runtime:
                    runtime.append(name)
                continue
            findings.append((
                "E_MAP_FOREIGN",
                f"input outside build/: {entry}",
            ))
    ctx["rust_runtime"] = runtime
    ctx["map_ok"] = not findings
    return findings


def check_headers(ctx):
    """Check 2: x86_64 ET_EXEC, no PT_INTERP, no PT_DYNAMIC, and a file that is complete."""
    findings = []
    try:
        header = run_readelf("-hW", str(ctx["binary"]))
        program = run_readelf("-lW", str(ctx["binary"]))
    except RuntimeError as exc:
        return [("E_ELF", str(exc))]

    machine = re.search(r"^\s*Machine:\s+(.+)$", header, re.MULTILINE)
    etype = re.search(r"^\s*Type:\s+(\S+)", header, re.MULTILINE)
    eclass = re.search(r"^\s*Class:\s+(\S+)", header, re.MULTILINE)

    if not eclass or eclass.group(1) != "ELF64":
        findings.append(("E_ELF", "not an ELF64 file"))
    if not machine or "X86-64" not in machine.group(1):
        findings.append((
            "E_MACHINE",
            f"e_machine is not x86_64 ({machine.group(1) if machine else 'unknown'})",
        ))
    if not etype or etype.group(1) != "EXEC":
        findings.append((
            "E_TYPE",
            f"e_type is {etype.group(1) if etype else 'unknown'}, expected EXEC",
        ))

    size = ctx["binary"].stat().st_size
    phdr_types = set()
    for line in program.splitlines():
        match = re.match(r"^\s{2}([A-Z_]+)\s+(0x\w+)\s+0x\w+\s+0x\w+\s+(0x\w+)", line)
        if match:
            phdr_types.add(match.group(1))
            offset, length = int(match.group(2), 16), int(match.group(3), 16)
            if length and offset + length > size:
                findings.append(("E_TRUNCATED", f"a {match.group(1)} segment ends after "
                                 f"the {size} bytes of the file"))
    table = [int(number) for number in re.findall(
        r"^\s*(?:Start|Size|Number) of section headers:\s+(\d+)", header, re.MULTILINE)]
    if len(table) != 3 or table[0] + table[1] * table[2] > size:
        findings.append(("E_TRUNCATED",
                         f"the section headers end after the {size} bytes of the file"))
    if "INTERP" in phdr_types:
        findings.append(("E_INTERP", "PT_INTERP requests a dynamic loader"))
    if "DYNAMIC" in phdr_types:
        findings.append(("E_DYNAMIC_PHDR", "PT_DYNAMIC is present"))

    ctx["phdr_types"] = phdr_types
    return findings


def read_sections(ctx):
    if "sections" in ctx:
        return ctx["sections"]
    text = run_readelf("-SW", str(ctx["binary"]))
    sections = []
    for line in text.splitlines():
        match = re.match(r"^\s*\[\s*\d+\]\s+(\S+)", line)
        if match and match.group(1) != "":
            sections.append(match.group(1))
    ctx["sections"] = sections
    return sections


def check_dynamic(ctx):
    """Check 3: no dynamic-linking or relocation sections."""
    try:
        sections = read_sections(ctx)
    except RuntimeError as exc:
        return [("E_ELF", str(exc))]
    return [
        ("E_DYNAMIC_SECTION", f"dynamic-linking section {name} is present")
        for name in sections
        if name in DYNAMIC_SECTIONS or name.startswith(RELOCATION_PREFIXES)
    ]


SYMBOL_LINE_RE = re.compile(
    r"^\s*\d+:\s+(\S+)\s+(\S+)\s+(\S+)\s+(\S+)\s+(\S+)\s+(\S+)(?:\s+(.*?))?\s*$"
)
SYMBOL_LIKE_RE = re.compile(r"^\s*\d+:\s")


def parse_symbol_line(line):
    """Parse one `readelf -sW` symbol line into (name, ndx, defined, value).

    Raises RuntimeError when a symbol-like line does not parse, so the audit fails
    closed instead of silently skipping a symbol. readelf prints sizes of 100000 bytes
    and more in hex, so both decimal and 0x forms are accepted; the value is always
    hexadecimal.
    """
    match = SYMBOL_LINE_RE.match(line)
    if not match:
        raise RuntimeError(f"cannot parse readelf symbol line: {line.strip()}")
    try:
        value = int(match.group(1), 16)
        int(match.group(2), 0)
    except ValueError as exc:
        raise RuntimeError(
            f"cannot parse symbol value or size in readelf line: {line.strip()}"
        ) from exc
    ndx = match.group(6)
    name = (match.group(7) or "").strip().split("@", 1)[0]
    return name, ndx, ndx != "UND", value


def read_symbols(ctx):
    """Return [(name, ndx, defined, value)] for every symbol in the symbol tables."""
    if "symbols" in ctx:
        return ctx["symbols"]
    text = run_readelf("-sW", str(ctx["binary"]))
    symbols = []
    seen = set()
    for line in text.splitlines():
        if not SYMBOL_LIKE_RE.match(line):
            continue
        symbol = parse_symbol_line(line)
        if not symbol[0]:
            continue
        if symbol in seen:
            continue
        seen.add(symbol)
        symbols.append(symbol)
    ctx["symbols"] = symbols
    return symbols


def check_symbols(ctx):
    """Check 4: no undefined symbols, weak or strong."""
    try:
        symbols = read_symbols(ctx)
    except RuntimeError as exc:
        return [("E_ELF", str(exc))]
    return [
        ("E_UNDEFINED", f"undefined symbol {name}")
        for name, _, defined, _ in symbols
        if not defined
    ]


def check_foreign(ctx):
    """Check 5: no host runtime symbols or versioning/interpreter sections.

    A defined symbol with a foreign name is accepted when the linker map proves every
    input came from Slopinux code; otherwise it is reported. Undefined foreign names
    are already caught by check 4, so they are not repeated here.
    """
    findings = []
    try:
        symbols = read_symbols(ctx)
        sections = read_sections(ctx)
    except RuntimeError as exc:
        return [("E_ELF", str(exc))]

    if not ctx.get("map_ok", False):
        for name, _, defined, _ in symbols:
            if defined and FOREIGN_SYMBOL_RE.match(name):
                findings.append((
                    "E_FOREIGN_SYMBOL",
                    f"defined host-runtime symbol {name} (map does not attribute it to build/)",
                ))

    for name in sections:
        if name in FOREIGN_SECTIONS:
            findings.append((
                "E_FOREIGN_SECTION",
                f"host-runtime section {name} is present",
            ))
    return findings


def check_strings(ctx):
    """Check 6: no embedded host loader or libc paths."""
    try:
        data = ctx["binary"].read_bytes()
    except OSError as exc:
        return [("E_ELF", f"cannot read binary: {exc}")]
    return [
        ("E_FOREIGN_STRING", f"embedded host string {needle.decode()}")
        for needle in FOREIGN_STRINGS
        if needle in data
    ]


MAP_ADDRESS = r"0x[0-9a-fA-F]+"
# The memory map part of a GNU ld map lists every input section that went into the
# output, followed by the symbols of the linker's global table (global, weak and
# hidden ones; never file-local ones) that the section defines:
#
#      .text.memset   0x0000000000401ca0        0xe build/lib/libsloplibc.rlib(a.o)
#                     0x0000000000401ca0                memset
#
# The file runs to the end of the line (it may contain spaces) and has the form
# `archive(member)` for an archive member. A section name of 14 characters or more
# stands on a line of its own and the entry continues on the next line (checked
# against GNU ld 2.47). Wildcard patterns of the linker script (` *(.text .text.*)`)
# and padding (` *fill*`) start with `*` and are not input sections.
MAP_SECTION_NAME = r"[^\s*()][^\s()]*"
MAP_SECTION_RE = re.compile(
    rf"^ {MAP_SECTION_NAME}\s+{MAP_ADDRESS}\s+{MAP_ADDRESS}\s+(\S.*?)\s*$"
)
MAP_SECTION_NAME_RE = re.compile(rf"^ {MAP_SECTION_NAME}\s*$")
MAP_SECTION_REST_RE = re.compile(rf"^\s+{MAP_ADDRESS}\s+{MAP_ADDRESS}\s+(\S.*?)\s*$")
# A symbol defined in the input section above: an address and one name, nothing else.
MAP_SYMBOL_RE = re.compile(rf"^\s+({MAP_ADDRESS})\s+(\S+)\s*$")
# Printed between a section line and its symbols when the linker shrank the section.
MAP_RELAX_RE = re.compile(rf"^\s+{MAP_ADDRESS} \(size before relaxing\)\s*$")
# A member name never contains a slash; a path that merely ends in parentheses is
# taken whole, so that it cannot hide where the file really is.
ARCHIVE_MEMBER_RE = re.compile(r"^(.*)\(([^()/]*)\)$")
MEMORY_MAP_HEADING = "Linker script and memory map"


def read_helper_origins(text):
    """Return {helper name: [(address, input file or None), ...]} from a linker map.

    Each symbol is listed directly under the input section that defines it, and the
    section line names the object file, or `archive(member)` for an archive. A symbol
    line counts only while it follows such a section line without interruption: any
    line the parser does not recognise ends the section, so a symbol can never be
    credited to an earlier section by mistake. A helper listed outside any input
    section is recorded with the file None. Only the names in COMPILER_HELPERS are
    collected, and only from the memory map (not from the discarded sections).
    """
    origins = {}
    current = None      # file of the input section whose symbols are being listed
    name_line = False   # the previous line was the name line of a two-line entry
    in_memory_map = False
    for line in text.splitlines():
        if not in_memory_map:
            in_memory_map = line.startswith(MEMORY_MAP_HEADING)
            continue
        after_name_line, name_line = name_line, False
        section = MAP_SECTION_RE.match(line)
        if section is None and after_name_line:
            section = MAP_SECTION_REST_RE.match(line)
        if section:
            current = section.group(1)
            continue
        if MAP_SECTION_NAME_RE.match(line):
            current = None
            name_line = True
            continue
        if current is not None and MAP_RELAX_RE.match(line):
            continue
        symbol = MAP_SYMBOL_RE.match(line)
        if symbol:
            if symbol.group(2) in COMPILER_HELPERS:
                entry = (int(symbol.group(1), 16), current)
                entries = origins.setdefault(symbol.group(2), [])
                if entry not in entries:
                    entries.append(entry)
            continue
        current = None
    return origins


def helper_findings(definitions, text):
    """Findings of check 7, given the helper definitions of a binary and its map.

    `definitions` holds one (name, address) pair for every symbol of the binary that
    defines a helper, whatever its binding. Two rules, both needed:

    - every helper the memory map lists must come from an input under build/, whether
      or not the binary's symbol table still names it;
    - every helper definition in the symbol table must be listed by the map at the
      same address. A file-local symbol (which the map never lists) or an absolute
      one set by the linker script is therefore reported, and so is a second,
      unlisted copy beside one that the map does attribute to build/.
    """
    origins = read_helper_origins(text)
    findings = []
    for name in sorted(origins):
        for address, entry in origins[name]:
            if entry is None:
                findings.append((
                    "E_HELPER_UNKNOWN",
                    f"the linker map lists {name} at {address:#x} outside any input section",
                ))
                continue
            member = ARCHIVE_MEMBER_RE.match(entry)
            path = member.group(1) if member else entry
            if not is_build_path(path):
                findings.append((
                    "E_HELPER_FOREIGN",
                    f"{name} comes from outside build/: {entry}",
                ))
    for name, address in sorted(set(definitions)):
        if not any(listed == address for listed, _ in origins.get(name, [])):
            findings.append((
                "E_HELPER_UNKNOWN",
                f"the linker map does not say where {name} at {address:#x} comes from",
            ))
    return findings


def check_helpers(ctx):
    """Check 7: the compiler's memory helpers are Slopinux code.

    Every helper the binary defines, and every helper its linker map lists, must be
    attributed by the map to an input under build/ (see helper_findings). A helper
    taken from the toolchain's libraries, or one the map does not account for, is a
    finding.
    """
    try:
        symbols = read_symbols(ctx)
    except RuntimeError as exc:
        return [("E_ELF", str(exc))]
    definitions = [(name, value) for name, _, is_defined, value in symbols
                   if is_defined and name in COMPILER_HELPERS]
    try:
        text = ctx["map_path"].read_text(encoding="utf-8", errors="replace")
    except OSError:
        # Check 1 has already reported the missing or unreadable map.
        return [("E_HELPER_UNKNOWN", f"no linker map to attribute {name} to")
                for name in sorted({name for name, _ in definitions})]
    return helper_findings(definitions, text)


CHECKS = [
    ("linker map allowlist", check_map),
    ("program headers", check_headers),
    ("dynamic sections", check_dynamic),
    ("symbols", check_symbols),
    ("foreign runtime names", check_foreign),
    ("embedded paths", check_strings),
    ("compiler helpers", check_helpers),
]


def audit_without_map(binary):
    """For the report of an image (D-251): the number of checks that need no linker map, and
    their findings. A program from a package has no map any more. This is not the audit,
    which is all of CHECKS and which the build of every program has to pass."""
    ctx = {"binary": Path(binary)}
    checks = (check_headers, check_dynamic, check_symbols, check_strings)
    return len(checks), [finding for check in checks for finding in check(ctx)]


def main(argv):
    parser = argparse.ArgumentParser(
        description="Audit a Slopinux binary for external runtime dependencies.",
    )
    parser.add_argument("--map", required=True, help="linker map produced by -Map=")
    parser.add_argument(
        "--rust-sysroot",
        default="",
        help="the Rust toolchain's sysroot (rustc --print sysroot); its core, alloc "
             "and compiler_builtins libraries are then accepted as linker inputs",
    )
    parser.add_argument("--rust-std-guest", action="store_true", help="audit the R5 guest only")
    parser.add_argument("binary", help="ELF file to audit")
    args = parser.parse_args(argv)

    binary = Path(args.binary)
    if args.rust_std_guest and binary.resolve().parts[-2:] != ("rust-port", "guest"):
        parser.error("--rust-std-guest requires rust-port/guest")
    if not binary.is_file():
        print(f"elf-audit: binary not found: {binary}", file=sys.stderr)
        return 2

    report = Findings(binary, Path(args.map))
    ctx = {
        "binary": binary,
        "map_path": Path(args.map).resolve(),
        "rust_sysroot": args.rust_sysroot,
        "rust_std_guest": args.rust_std_guest,
    }

    for name, check in CHECKS:
        findings = check(ctx)
        report.add(name, not findings, findings)

    report.map_inputs = ctx.get("map_inputs")
    report.rust_runtime = ctx.get("rust_runtime")
    report.print_report()
    return 1 if report.failed else 0


if __name__ == "__main__":
    try:
        sys.exit(main(sys.argv[1:]))
    except RuntimeError as exc:
        print(f"elf-audit: error: {exc}", file=sys.stderr)
        sys.exit(2)
