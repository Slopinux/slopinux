#!/usr/bin/env python3
"""ELF dependency audit for Slopinux binaries.

Implements ARCHITECTURE.md §4.1. Every runtime binary must pass all six checks;
the primary one is the linker map allowlist: every input object or archive must
live under build/, so no host CRT object, libc or libgcc can slip in unnoticed.

Usage:
    scripts/elf-audit.py --map BINARY.map BINARY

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


def check_map(ctx):
    """Check 1: every linker input comes from build/."""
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
            resolved.relative_to(BUILD_DIR)
        except ValueError:
            findings.append((
                "E_MAP_FOREIGN",
                f"input outside build/: {entry}",
            ))
    ctx["map_ok"] = not findings
    return findings


def check_headers(ctx):
    """Check 2: x86_64 ET_EXEC, no PT_INTERP and no PT_DYNAMIC."""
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

    phdr_types = set()
    for line in program.splitlines():
        match = re.match(r"^\s{2}([A-Z_]+)\s+0x", line)
        if match:
            phdr_types.add(match.group(1))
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
    """Parse one `readelf -sW` symbol line into (name, ndx, defined).

    Raises RuntimeError when a symbol-like line does not parse, so the audit fails
    closed instead of silently skipping a symbol. readelf prints sizes of 100000 bytes
    and more in hex, so both decimal and 0x forms are accepted.
    """
    match = SYMBOL_LINE_RE.match(line)
    if not match:
        raise RuntimeError(f"cannot parse readelf symbol line: {line.strip()}")
    try:
        int(match.group(2), 0)
    except ValueError as exc:
        raise RuntimeError(
            f"cannot parse symbol size in readelf line: {line.strip()}"
        ) from exc
    ndx = match.group(6)
    name = (match.group(7) or "").strip().split("@", 1)[0]
    return name, ndx, ndx != "UND"


def read_symbols(ctx):
    """Return [(name, ndx, defined)] for every symbol in the symbol tables."""
    if "symbols" in ctx:
        return ctx["symbols"]
    text = run_readelf("-sW", str(ctx["binary"]))
    symbols = []
    seen = set()
    for line in text.splitlines():
        if not SYMBOL_LIKE_RE.match(line):
            continue
        name, ndx, defined = parse_symbol_line(line)
        if not name:
            continue
        key = (name, ndx)
        if key in seen:
            continue
        seen.add(key)
        symbols.append((name, ndx, defined))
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
        for name, _, defined in symbols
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
        for name, _, defined in symbols:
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


CHECKS = [
    ("linker map allowlist", check_map),
    ("program headers", check_headers),
    ("dynamic sections", check_dynamic),
    ("symbols", check_symbols),
    ("foreign runtime names", check_foreign),
    ("embedded paths", check_strings),
]


def main(argv):
    parser = argparse.ArgumentParser(
        description="Audit a Slopinux binary for external runtime dependencies.",
    )
    parser.add_argument("--map", required=True, help="linker map produced by -Wl,-Map=")
    parser.add_argument("binary", help="ELF file to audit")
    args = parser.parse_args(argv)

    binary = Path(args.binary)
    if not binary.is_file():
        print(f"elf-audit: binary not found: {binary}", file=sys.stderr)
        return 2

    report = Findings(binary, Path(args.map))
    ctx = {
        "binary": binary,
        "map_path": Path(args.map).resolve(),
    }

    for name, check in CHECKS:
        findings = check(ctx)
        report.add(name, not findings, findings)

    report.map_inputs = ctx.get("map_inputs")
    report.print_report()
    return 1 if report.failed else 0


if __name__ == "__main__":
    try:
        sys.exit(main(sys.argv[1:]))
    except RuntimeError as exc:
        print(f"elf-audit: error: {exc}", file=sys.stderr)
        sys.exit(2)
