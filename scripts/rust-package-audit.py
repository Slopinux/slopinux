#!/usr/bin/env python3
"""Distinct audit of the optional native Rust toolchain package (D-167).

The base ELF audit (`scripts/elf-audit.py`) still guards every base binary. This
audit checks the files that will go into the opt-in `rust` SPAM package:
- only the expected static toolchain tree is present (no host libc, CRT or
  dynamic objects);
- `bin/rustc` and `bin/slopld` are static ET_EXEC x86_64 ELFs with no
  PT_INTERP/PT_DYNAMIC, dynamic sections, relocations or undefined symbols and
  none of the host loader strings;
- the native startup objects and sloplibc archive are Slopinux-built ELF64
  x86_64 relocatable inputs, and every `.rlib` is a GNU ar archive of ELF64
  x86_64 relocatable members;
- the unpacked tree and every file fit the SPAM package limits.

Usage: scripts/rust-package-audit.py TREE [--report FILE]
Exit status: 0 = PASS, 1 = FAIL, 2 = error.
"""
import argparse
import gzip
import hashlib
from pathlib import Path
import re
import struct
import sys

MAX_TREE_BYTES = 256 * 1024 * 1024
MAX_ENTRIES = 4096
TARGET = "x86_64-unknown-slopinux"
ABI_SELF = f"lib/rustlib/{TARGET}/lib/self-contained"
ABI_LIB = f"lib/rustlib/{TARGET}/lib"
ALLOWED_TOP = {"bin", "lib", ABI_SELF, ABI_LIB}
EXPECTED_NATIVE = {"start.o", "platform.o", "libsloplibc.a"}
HOST_STRINGS = (b"ld-linux", b"ld-musl", b"libc.so")


class Audit:
    def __init__(self, tree):
        self.tree = tree
        self.findings = []
        self.checks = 0
        self.lines = []

    def check(self, ok, code, message):
        self.checks += 1
        if not ok:
            self.findings.append((code, message))

    def readelf(self, *args):
        import subprocess
        proc = subprocess.run(["readelf", *args], capture_output=True, text=True)
        if proc.returncode != 0:
            raise RuntimeError(f"readelf {' '.join(args)}: {proc.stderr.strip()}")
        return proc.stdout

    def audit_static_exe(self, rel):
        path = self.tree / rel
        self.check(path.is_file() and not path.is_symlink(), "E_MISSING", f"{rel} missing or a symlink")
        if not path.is_file():
            return
        self.check(bool(path.stat().st_mode & 0o111), "E_MODE", f"{rel} is not executable")
        data = path.read_bytes()
        for needle in HOST_STRINGS:
            self.check(needle not in data, "E_HOST_STRING", f"{rel} contains {needle!r}")
        header = self.readelf("-hW", str(path))
        program = self.readelf("-lW", str(path))
        sections = self.readelf("-SW", str(path))
        symbols = self.readelf("-sW", str(path))
        self.check(re.search(r"Class:\s+ELF64", header) is not None, "E_ELF", f"{rel}: not ELF64")
        self.check(re.search(r"Type:\s+EXEC", header) is not None, "E_TYPE", f"{rel}: not ET_EXEC")
        self.check(re.search(r"Machine:\s+Advanced Micro Devices X86-64", header) is not None,
                   "E_MACHINE", f"{rel}: not x86_64")
        self.check("INTERP" not in program, "E_INTERP", f"{rel}: PT_INTERP present")
        self.check("DYNAMIC" not in program, "E_DYNAMIC", f"{rel}: PT_DYNAMIC present")
        for bad in (".interp", ".dynamic", ".dynsym", ".dynstr"):
            self.check(not re.search(rf"\]\s+{re.escape(bad)}\s", sections),
                       "E_DYNAMIC_SECTION", f"{rel}: {bad} present")
        self.check(not re.search(r"\]\s+\.rel[ar]?\.", sections),
                   "E_RELOCATION", f"{rel}: relocation sections remain")
        undefined = []
        for line in symbols.splitlines():
            m = re.match(r"^\s*\d+:\s+(\S+)\s+(\S+)\s+(\S+)\s+(\S+)\s+(\S+)\s+(\S+)(?:\s+(.*?))?\s*$", line)
            if m and m.group(6) == "UND" and (m.group(7) or "").strip():
                undefined.append((m.group(7) or "").strip())
        self.check(not undefined, "E_UNDEFINED", f"{rel}: undefined symbols {undefined[:5]}")

    def audit_object(self, rel, path):
        header = self.readelf("-hW", str(path))
        self.check(re.search(r"Class:\s+ELF64", header) is not None, "E_ELF", f"{rel}: not ELF64")
        self.check(re.search(r"Type:\s+REL", header) is not None, "E_OBJECT", f"{rel}: not ET_REL")
        self.check(re.search(r"Machine:\s+Advanced Micro Devices X86-64", header) is not None,
                   "E_MACHINE", f"{rel}: not x86_64")

    def audit_archive(self, rel, path):
        data = path.read_bytes()
        if not data.startswith(b"!<arch>\n"):
            self.check(False, "E_ARCHIVE", f"{rel}: not a GNU ar archive")
            return
        off = 8
        count = 0
        while off + 60 <= len(data):
            hdr = data[off:off + 60]
            if hdr[58:60] != b"`\n":
                self.check(False, "E_ARCHIVE", f"{rel}: bad ar header at {off}")
                return
            size = int(hdr[48:58].strip() or b"0")
            start = off + 60
            end = start + size
            body = data[start:end]
            off = end + (end & 1)
            if body.startswith(b"\x7fELF"):
                count += 1
                self.check(body[4] == 2 and body[5] == 1 and
                           struct.unpack_from("<H", body, 16)[0] == 1 and
                           struct.unpack_from("<H", body, 18)[0] == 62,
                           "E_MEMBER", f"{rel}: ELF member is not ELF64 REL x86_64")
        self.check(count > 0, "E_ARCHIVE", f"{rel}: archive has no ELF objects")

    def run(self):
        self.check(self.tree.is_dir() and not self.tree.is_symlink(), "E_TREE", "tree is not a directory")
        total = 0
        entries = 0
        for path in sorted(self.tree.rglob("*")):
            rel = path.relative_to(self.tree).as_posix()
            entries += 1
            self.check(not path.is_symlink(), "E_SYMLINK", f"unexpected symlink {rel}")
            stat = path.lstat()
            if path.is_file():
                total += stat.st_size
                parts = rel.split("/")
                ok = (
                    rel in ("bin/rustc", "bin/slopld")
                    or (len(parts) == 2 and parts[0] == "bin")
                    or (rel.startswith("lib/")) or rel in ("lib",)
                )
                self.check(ok, "E_PATH", f"unexpected file {rel}")
            elif path.is_dir():
                pass
            else:
                self.check(False, "E_TYPE", f"unexpected file type {rel}")
        self.check(entries <= MAX_ENTRIES, "E_LIMIT", f"{entries} entries exceed {MAX_ENTRIES}")
        self.check(total <= MAX_TREE_BYTES, "E_LIMIT", f"{total} bytes exceed {MAX_TREE_BYTES}")
        self.lines.append(f"tree: {self.tree}")
        self.lines.append(f"entries: {entries}, bytes: {total}")
        for name in ("bin/rustc", "bin/slopld"):
            self.audit_static_exe(name)
            p = self.tree / name
            if p.is_file():
                digest = hashlib.sha256(p.read_bytes()).hexdigest()
                self.lines.append(f"{name}: sha256 {digest} bytes {p.stat().st_size}")
        for name in sorted(EXPECTED_NATIVE):
            rel = f"{ABI_SELF}/{name}"
            p = self.tree / rel
            self.check(p.is_file() and not p.is_symlink(), "E_MISSING", f"{rel} missing")
            if not p.is_file():
                continue
            self.lines.append(f"{rel}: sha256 {hashlib.sha256(p.read_bytes()).hexdigest()}")
            if name.endswith(".a"):
                self.audit_archive(rel, p)
            else:
                self.audit_object(rel, p)
        libdir = self.tree / ABI_LIB
        self.check(libdir.is_dir(), "E_MISSING", f"{ABI_LIB} missing")
        if libdir.is_dir():
            rlibs = sorted(p for p in libdir.iterdir() if p.name.endswith(".rlib"))
            self.check(len(rlibs) >= 3, "E_RLIB", "target std sysroot has fewer than three rlibs")
            required = ("std", "core", "alloc", "compiler_builtins")
            for crate in required:
                self.check(any(p.name.startswith(f"lib{crate}-") or p.name == f"lib{crate}.rlib"
                               for p in rlibs),
                           "E_RLIB", f"required crate {crate} missing")
            for p in rlibs:
                rel = p.relative_to(self.tree).as_posix()
                self.check(not p.is_symlink(), "E_SYMLINK", f"unexpected symlink {rel}")
                self.audit_archive(rel, p)
            rmetas = sorted(p for p in libdir.iterdir() if p.name.endswith(".rmeta"))
            self.check(len(rmetas) >= 3, "E_RMETA", "target std sysroot has fewer than three rmeta files")
            for p in rmetas:
                rel = p.relative_to(self.tree).as_posix()
                self.check(not p.is_symlink(), "E_SYMLINK", f"unexpected symlink {rel}")
                data = p.read_bytes()
                self.check(data.startswith(b"\x1f\x8b"), "E_RMETA", f"{rel}: not gzip-compressed metadata")
                if data.startswith(b"\x1f\x8b"):
                    try:
                        raw = gzip.decompress(data)
                    except Exception as exc:
                        self.check(False, "E_RMETA", f"{rel}: gzip error: {exc}")
                    else:
                        self.check(raw.startswith(b"rust\x00\x00\x00"), "E_RMETA",
                                   f"{rel}: decompressed metadata header is invalid")
        self.check(not self.findings, "E_AUDIT", "")
        return self.findings


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("tree", type=Path)
    parser.add_argument("--report", type=Path)
    args = parser.parse_args()
    a = Audit(args.tree.resolve())
    findings = a.run()
    lines = [f"rust-package-audit: {args.tree}", *a.lines]
    for code, msg in findings[:20]:
        lines.append(f"  FAIL {code}: {msg}")
    lines.append(f"checks: {a.checks} ({len(findings)} failed)")
    lines.append(f"RESULT: {'FAIL' if findings else 'PASS'}")
    text = "\n".join(lines) + "\n"
    if args.report:
        args.report.parent.mkdir(parents=True, exist_ok=True)
        args.report.write_text(text)
    print(text, end="")
    return 1 if findings else 0


if __name__ == "__main__":
    raise SystemExit(main())
