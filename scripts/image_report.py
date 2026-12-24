"""The report of an image: what is in it and where each file comes from (D-251).

stage10.py writes IMAGE.report beside every image. It is a text table, sorted, the same for
the same image and inputs. The columns are explained at its top.
"""
import hashlib
import importlib.util
from pathlib import Path
import stat
import sys
from typing import NamedTuple

import base_packages

ROOT = Path(__file__).resolve().parents[1]
STAGE10 = "scripts/stage10.py"  # the source of what no other file is the source of
HEADER = """\
# Everything in the image {name} (D-251).
# image SHA-256: {digest}
# PATH: below esp/ (the FAT partition), iso/ (the ISO 9660 files), root/ (the root
#   filesystem) or initrd/ (the root filesystem in RAM).
# CONTENT: the SHA-256 of a file, the target of a link, the numbers of a device.
# PACKAGE, VERSION: "-" for what no installed package holds.
# AUDIT, for programs: how many of the seven checks of scripts/elf-audit.py passed here. The
#   others need the linker map, which only the build of the program has. One failed check
#   stops the build of the image.
# SOURCE: the place in the package, or the file in the repository or build directory.
PATH\tTYPE\tMODE\tCONTENT\tPACKAGE\tVERSION\tAUDIT\tSOURCE
"""
OWNER = {place: name for name, package in base_packages.PACKAGES.items()
         for place in package["programs"]}
TYPES = ((stat.S_ISDIR, "directory"), (stat.S_ISREG, "file"), (stat.S_ISLNK, "link"),
         (stat.S_ISFIFO, "fifo"))

# elf-audit.py has a dash in its name, so it is loaded by path.
_spec = importlib.util.spec_from_file_location("elf_audit", ROOT / "scripts/elf-audit.py")
elf_audit = importlib.util.module_from_spec(_spec)
_spec.loader.exec_module(elf_audit)


class Profile(NamedTuple):
    """An installed SPAM profile."""
    tree: Path
    versions: dict  # {package: version}


def digest(path):
    with open(path, "rb") as file:
        return hashlib.file_digest(file, "sha256").hexdigest()


def audit(program):
    """The column AUDIT of a program; a finding stops the build."""
    checks, findings = elf_audit.audit_without_map(program)
    if findings:
        sys.exit("\n".join([f"image_report: {program} does not pass the ELF audit",
                            *(f"  {code}: {text}" for code, text in findings)]))
    return f"{checks}/{len(elf_audit.CHECKS)}"


class Report:
    def __init__(self, build, profile=None):
        self.build, self.profile, self.rows = build, profile, {}

    def add(self, path, kind, mode, content="-", *, package="-", version="-", result="-",
            source=STAGE10):
        """mode: None where the filesystem has none."""
        self.rows[path] = (kind, "-" if mode is None else f"{mode:04o}", content, package,
                           version, result, source)

    def tree(self, prefix, top, sources, *, programs=(), modes=True):
        """Every entry of the directory `top`. sources: {path: its source}, a file or, for
        what is no file of the repository or build, a text. programs: the paths that have to
        be programs, whatever is there."""
        for path in [top, *top.rglob("*")]:
            name = path.relative_to(top).as_posix()
            status = path.lstat()
            kind = next(kind for test, kind in TYPES if test(status.st_mode))
            row = {}
            if kind == "file":
                row = self.origin(path, sources.get(name), name in programs)
            elif kind == "link":
                row = {"content": str(path.readlink())}
            self.add(prefix if name == "." else f"{prefix}/{name}", kind,
                     stat.S_IMODE(status.st_mode) if modes else None, **row)

    def origin(self, path, source, program):
        row = {"content": digest(path)}
        with open(path, "rb") as file:
            if program or file.read(4) == b"\x7fELF" and path.suffix != ".ko":
                row["result"] = audit(path)
        if isinstance(source, Path):
            if self.profile and source.is_relative_to(self.profile.tree):
                row["source"] = source.relative_to(self.profile.tree).as_posix()
                row["package"] = OWNER[row["source"]]
                row["version"] = self.profile.versions[row["package"]]
            else:
                top = self.build if source.is_relative_to(self.build) else ROOT
                row["source"] = source.relative_to(top).as_posix()
            if digest(source) != row["content"]:
                row["source"] += f" with text of {STAGE10}"
        elif source:
            row["source"] = source
        return row

    def write(self, image, name):
        """Write NAME.report beside `image`, the finished image, which will be called NAME."""
        text = HEADER.format(name=name, digest=digest(image)) + "".join(
            "\t".join((path, *row)) + "\n" for path, row in sorted(self.rows.items()))
        image.with_name(f"{name}.report").write_text(text)
