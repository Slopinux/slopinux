#!/usr/bin/env python3
"""Distinct audit of the optional native Rust toolchain package (D-167).

The base ELF audit (`scripts/elf-audit.py`) still guards every base binary. This
audit checks the files that will go into the opt-in `rust` SPAM package:
- only the expected static toolchain tree is present (no host libc, CRT or
  dynamic objects);
- `bin/rustc` and `bin/rust-slopld` are static ET_EXEC x86_64 ELFs with no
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
import filecmp
import gzip
import hashlib
from pathlib import Path
import re
import runpy
import stat
import struct
import subprocess
import sys

MAX_TREE_BYTES = 256 * 1024 * 1024
MAX_ENTRIES = 4096
TARGET = "x86_64-unknown-slopinux"
ABI_SELF = f"lib/rustlib/{TARGET}/lib/self-contained"
ABI_LIB = f"lib/rustlib/{TARGET}/lib"
TOOLS = ("rustc", "rust-slopld")
LICENSES = ("LICENSE-MIT", "LICENSE-APACHE", "LICENSE-Cranelift", "LLVM-exception.txt")
NOTICE_DIR = "share/licenses/rust"
STD_CRATES = (
    "addr2line", "adler2", "alloc", "cfg_if", "compiler_builtins", "core",
    "getopts", "gimli", "hashbrown", "libc", "memchr", "miniz_oxide",
    "object", "panic_abort", "panic_unwind", "proc_macro", "rustc_demangle",
    "rustc_literal_escaper", "rustc_std_workspace_alloc",
    "rustc_std_workspace_core", "rustc_std_workspace_std", "std",
    "std_detect", "sysroot", "test", "unwind",
)
EXPECTED_NATIVE = {"start.o", "platform.o", "libsloplibc.a"}
HOST_STRINGS = (b"ld-linux", b"ld-musl", b"libc.so")
# Rust 1.100.1's target compiler_builtins bundles these compiler-rt
# objects in addition to the codegen units listed by lib.rmeta-link.
BUILTINS_NATIVE = frozenset("""
    absvdi2 absvsi2 absvti2 addvdi3 addvsi3 addvti3 cmpdi2 cmpti2 ffsti2 int_util
    mulvdi3 mulvsi3 mulvti3 negdf2 negdi2 negsf2 negti2 negvdi2 negvsi2 negvti2
    paritydi2 paritysi2 parityti2 popcountdi2 popcountsi2 popcountti2
    subvdi3 subvsi3 subvti3 ucmpdi2 ucmpti2
""".split())


def audit_link(work, tool, binary):
    """Audit the unstripped executable and GNU ld LOAD records before packaging."""
    audit = Audit(binary.parent)
    audit.audit_static_exe(binary.name)
    symbols = audit.readelf("-SW", str(binary))
    audit.check(".symtab" in symbols, "E_STRIPPED", f"{tool} missing symbol table")
    parser = runpy.run_path(str(Path(__file__).with_name("elf-audit.py")))
    text = (work / f"{tool}.map").read_text()
    inputs = parser["read_map_inputs"](text)
    native = {work / "lib/libsloplibc.a", work / "obj/sloplibc/arch/x86_64/start.o",
              work / "rust-port/platform.o"}
    bootstrap = work / "src/build"
    cargo = bootstrap / "x86_64-unknown-linux-gnu/stage2-rustc" / TARGET / "release/build"
    allowed = set((work / "compiler-crates.txt").read_text().splitlines()) if tool == "rustc" else set()
    sysroots = {(bootstrap / TARGET / stage / ABI_LIB).resolve() for stage in ("stage1", "stage2")}
    sysroots.add((bootstrap / "x86_64-unknown-linux-gnu/stage1" / ABI_LIB).resolve())
    crates = set()
    objects = 0
    for entry in inputs:
        p = Path(entry).resolve()
        if p in native:
            native.remove(p)
            continue
        if p.name == "symbols.o" and re.fullmatch(r"rustc[\w.-]+", p.parent.name) and p.is_relative_to(work):
            continue
        if tool == "rustc" and p.is_relative_to(cargo):
            rel = p.relative_to(cargo).as_posix()
            if re.fullmatch(r"rustc-main/[0-9a-f]{16}/out/rustc_main-[\w.-]+\.rcgu\.o", rel):
                objects += 1
                continue
            match = re.fullmatch(r"([\w-]+)/([0-9a-f]{16})/out/lib(\w+)-\2\.rlib", rel)
            if match and f"{match[1]}/{match[3]}" in allowed:
                crates.add(match[3])
                continue
        if tool == "rust-slopld" and p.parent == binary.parent and re.fullmatch(
                r"rust[-_]slopld\.[\w.-]+\.rcgu\.o", p.name):
            objects += 1
            continue
        match = re.fullmatch(r"lib(\w+)-[0-9a-f]{16}\.rlib", p.name)
        if p.parent in sysroots and match and match[1] in STD_CRATES:
            crates.add(match[1])
            continue
        raise ValueError(f"{tool}: forbidden link input {entry}")
    required = {"std", "core", "compiler_builtins"}
    if tool == "rustc":
        required.update(("rustc_driver", "rustc_codegen_cranelift"))
    outputs = re.findall(r"^OUTPUT\((.+) elf64-x86-64\)$", text, re.MULTILINE)
    if len(outputs) != 1 or not Path(outputs[0]).resolve().is_relative_to(work) or not filecmp.cmp(
            outputs[0], binary, shallow=False):
        raise ValueError(f"{tool}: link map does not describe the packaged binary")
    if native or not objects or required - crates or audit.findings:
        raise ValueError(f"{tool}: missing {native}, {objects} objects, missing crates "
                         f"{required - crates}, ELF findings {audit.findings}")
    print(f"{tool}: unstripped ELF and {len(inputs)} link inputs verified")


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
        rlib = path.suffix == ".rlib"
        long_names = {}
        members = {}
        while off + 60 <= len(data):
            hdr = data[off:off + 60]
            if hdr[58:60] != b"`\n":
                self.check(False, "E_ARCHIVE", f"{rel}: bad ar header at {off}")
                return
            digits = hdr[48:58].strip()
            if not digits.isdigit():
                self.check(False, "E_ARCHIVE", f"{rel}: invalid member size")
                return
            size = int(digits)
            start = off + 60
            end = start + size
            if end > len(data):
                self.check(False, "E_ARCHIVE", f"{rel}: truncated member")
                return
            body = data[start:end]
            off = end + (end & 1)
            name = hdr[:16].rstrip()
            if name in (b"/", b"/SYM64/"):
                continue
            if name == b"//":
                index = 0
                for line in body.splitlines(keepends=True):
                    if line.endswith(b"/\n"):
                        long_names[str(index).encode()] = line[:-2]
                    index += len(line)
                continue
            if rlib:
                if name.startswith(b"/"):
                    name = long_names.get(name[1:], b"")
                else:
                    name = name.removesuffix(b"/")
                self.check(name and name not in members and body.startswith(b"\x7fELF"),
                           "E_RLIB_MEMBER", f"{rel}: invalid or duplicate member {name!r}")
                members[name] = body
            if body.startswith(b"\x7fELF"):
                count += 1
                self.check(len(body) >= 64 and body[4] == 2 and body[5] == 1 and
                           struct.unpack_from("<H", body, 16)[0] == 1 and
                           struct.unpack_from("<H", body, 18)[0] == 62,
                           "E_MEMBER", f"{rel}: ELF member is not ELF64 REL x86_64")
        self.check(off == len(data), "E_ARCHIVE", f"{rel}: malformed archive tail")
        self.check(count > 0, "E_ARCHIVE", f"{rel}: archive has no ELF objects")
        if rlib:
            self.audit_rlib_members(rel, path, members)

    def audit_rlib_members(self, rel, path, members):
        stem = path.stem[3:]
        crate = stem.rsplit("-", 1)[0]
        meta = members.pop(b"lib.rmeta", b"")
        links = members.pop(b"lib.rmeta-link", b"")
        self.check(b"rust\0\0\0" in meta and b".rmeta-link\0" in links, "E_RLIB_MEMBER",
                   f"{rel}: missing Rust archive metadata")
        unit = re.compile(rf"{re.escape(stem)}\.{re.escape(crate)}\.[0-9a-f]+-cgu\.\d+\.rcgu(\.asm)?\.o")
        expected = set(BUILTINS_NATIVE) if crate == "compiler_builtins" else set()
        definitions = {}
        if expected:
            # GNU nm -A -P prints "archive[member]: symbol type value size".
            # A renamed native object must still define the expected helper.
            proc = subprocess.run(["nm", "-A", "-P", "-g", "--defined-only", path],
                                  capture_output=True, text=True, errors="replace")
            self.check(proc.returncode == 0, "E_RLIB_MEMBER", f"{rel}: cannot read native symbols")
            for line in proc.stdout.splitlines():
                match = re.fullmatch(r"\[([^]]+)\]: (\S+) (\S) .*", line.removeprefix(str(path)))
                if match:
                    definitions.setdefault(match[1], []).append((match[2], match[3]))
        units = 0
        for raw, body in members.items():
            name = raw.decode("ascii", "replace")
            code = unit.fullmatch(name)
            native = re.fullmatch(r"[0-9a-f]{16}-(\w+)\.o", name)
            if code and raw in links:
                if code[1]:
                    ok = raw.removesuffix(b".asm.o") + b".o" in members
                else:
                    ok = b"rustc version 1.100.1" in body
                    units += 1
            elif native and native[1] in expected:
                expected.remove(native[1])
                symbol = "__compilerrt_abort_impl" if native[1] == "int_util" else f"__{native[1]}"
                ok = definitions.get(name) in ([(symbol, "T")], [(symbol, "W")])
            else:
                ok = False
            self.check(ok, "E_RLIB_MEMBER", f"{rel}: unexpected member {name!r}")
        self.check(units > 0 and not expected, "E_RLIB_MEMBER",
                   f"{rel}: {units} Rust units, missing native objects {sorted(expected)}")

    def run(self):
        self.check(self.tree.is_dir() and not self.tree.is_symlink(), "E_TREE", "tree is not a directory")
        total = 0
        entries = 0
        files = {f"bin/{tool}": 0o755 for tool in TOOLS}
        files.update({f"{ABI_SELF}/{name}": 0o644 for name in EXPECTED_NATIVE})
        files.update({f"{NOTICE_DIR}/{name}": 0o644 for name in LICENSES})
        dirs = {str(d) for name in files for d in Path(name).parents if str(d) != "."}
        libdir = self.tree / ABI_LIB
        for crate in STD_CRATES:
            matches = [p for p in libdir.glob(f"lib{crate}-*.rlib") if
                       re.fullmatch(rf"lib{crate}-[0-9a-f]{{16}}\.rlib", p.name)]
            self.check(len(matches) == 1, "E_CRATE", f"expected one {crate} archive")
            for lib in matches[:1]:
                for suffix in (".rlib", ".rmeta"):
                    files[f"{ABI_LIB}/{lib.with_suffix(suffix).name}"] = 0o644
        for path in sorted(self.tree.rglob("*")):
            rel = path.relative_to(self.tree).as_posix()
            entries += 1
            self.check(not path.is_symlink(), "E_SYMLINK", f"unexpected symlink {rel}")
            info = path.lstat()
            if stat.S_ISREG(info.st_mode):
                total += info.st_size
                mode = files.pop(rel, None)
                self.check(mode is not None, "E_PATH", f"unexpected file {rel}")
                self.check(stat.S_IMODE(info.st_mode) == mode, "E_MODE", f"wrong mode {rel}")
                if rel.startswith(NOTICE_DIR + "/"):
                    with path.open("rb") as f:
                        self.check(info.st_size > 0 and f.read(4) != b"\x7fELF", "E_NOTICE", rel)
            elif stat.S_ISDIR(info.st_mode):
                self.check(rel in dirs, "E_PATH", f"unexpected directory {rel}")
                self.check(stat.S_IMODE(info.st_mode) == 0o755, "E_MODE", f"wrong mode {rel}")
            else:
                self.check(False, "E_TYPE", f"unexpected file type {rel}")
        self.check(entries <= MAX_ENTRIES, "E_LIMIT", f"{entries} entries exceed {MAX_ENTRIES}")
        self.check(total <= MAX_TREE_BYTES, "E_LIMIT", f"{total} bytes exceed {MAX_TREE_BYTES}")
        self.check(not files, "E_MISSING", f"missing {sorted(files)}")
        if self.findings:
            return self.findings
        self.lines.append(f"tree: {self.tree}")
        self.lines.append(f"entries: {entries}, bytes: {total}")
        for name in ("bin/rustc", "bin/rust-slopld"):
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
    a = Audit(args.tree.absolute())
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
