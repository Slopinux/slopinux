"""The report of an image: what is in it and where each file comes from (D-251).

stage10.py writes IMAGE.report beside every image, and beside the installer also
slopinux.iso.disk.report about the disk in it. It is a text table, sorted, the same for
the same image and inputs. The columns are explained at its top.
"""
import hashlib
import importlib.util
import json
from pathlib import Path
import stat
import subprocess
import sys

import base_packages

ROOT = Path(__file__).resolve().parents[1]
STAGE10 = "scripts/stage10.py"  # the source of what no other file is the source of
HEADER = """\
# Everything in the image {name} (D-251).
# image SHA-256: {digest}
# PATH: below esp/ (the FAT partition), iso/ (the ISO 9660 files), root/ (the root
#   filesystem) or initrd/ (the root filesystem in RAM).
# CONTENT: the SHA-256 of a file, the target of a link, the numbers of a device.
# PACKAGE, VERSION: "-" for what no installed package holds. A link into the packages of the
#   system on the disk has those, and AUDIT and SOURCE, of the program that it leads to.
# AUDIT, for programs: how many of the seven checks of scripts/elf-audit.py passed here. The
#   others need the linker map, which only the build of the program has. One failed check
#   stops the build of the image.
# SOURCE: the place in the package, or the file in the repository or build directory.
PATH\tTYPE\tMODE\tCONTENT\tPACKAGE\tVERSION\tAUDIT\tSOURCE
"""
OWNER = {place: name for name, package in base_packages.EVERY.items()
         for place in package["programs"]}
TYPES = ((stat.S_ISDIR, "directory"), (stat.S_ISREG, "file"), (stat.S_ISLNK, "link"),
         (stat.S_ISFIFO, "fifo"))

# elf-audit.py has a dash in its name, so it is loaded by path.
_spec = importlib.util.spec_from_file_location("elf_audit", ROOT / "scripts/elf-audit.py")
elf_audit = importlib.util.module_from_spec(_spec)
_spec.loader.exec_module(elf_audit)


class Profile:
    """The default profile of a SPAM state directory as it is now. Its files, their packages and
    the versions are those of one generation. A generation never changes, and every change of the
    profile makes a new one, also a rollback; SPAM answers about the current one."""

    def __init__(self, spam, state):
        self.spam, self.state = spam, state
        self.current = Path(state, "profiles/default/current")
        self.generation = self.current.resolve()
        self.tree = self.generation / "tree"
        self.versions = {package["name"]: package["version"]
                         for package in self.ask("list") if package["default"]}

    def same(self):
        if self.current.resolve() != self.generation:
            sys.exit(f"image_report: the packages in {self.state} changed during the build; "
                     "no image was built")

    def ask(self, *command):
        result = subprocess.run([self.spam, *command, "--json", "--root", self.state],
                                stdout=subprocess.PIPE)
        self.same()  # so the answer is about this generation
        if result.returncode:
            sys.exit(f"image_report: spam {' '.join(command)} failed")
        return json.loads(result.stdout)

    def package(self, place):
        """The package that has the program at this place in the profile. It must be the one that
        packages/base.toml names: another one could have taken the program over."""
        owners = self.ask("owns", place)
        if owners != [OWNER[place]]:
            sys.exit(f"image_report: {place} is from the package {' and '.join(owners)}, but "
                     f"packages/base.toml has it in {OWNER[place]}")
        return owners[0]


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


def renamed(report, sha256, name):
    """The text of a report under another name. It must be about the image with this SHA-256."""
    first, rest = Path(report).read_text().split("\n", 1)
    if not rest.startswith(f"# image SHA-256: {sha256}\n"):
        sys.exit(f"image_report: {report} is not about the image with the SHA-256 {sha256}")
    return f"{HEADER.splitlines()[0].format(name=name)}\n{rest}"


class Report:
    def __init__(self, build, profile=None):
        self.build, self.profile, self.rows = build, profile, {}

    def add(self, path, kind, mode, content="-", *, package="-", version="-", result="-",
            source=STAGE10):
        """mode: None where the filesystem has none."""
        self.rows[path] = (kind, "-" if mode is None else f"{mode:04o}", content, package,
                           version, result, source)

    def tree(self, prefix, top, sources, *, programs=(), texts=(), modes=True):
        """Every entry of the directory `top`. sources: {path: its source}, a file or, for
        what is no file of the repository or build, a text. programs: the paths that have to
        be programs, whatever is there, or links to one, whose source is the program that the
        link will lead to. texts: the paths where text follows after the source."""
        for path in [top, *top.rglob("*")]:
            name = path.relative_to(top).as_posix()
            status = path.lstat()
            kind = next(kind for test, kind in TYPES if test(status.st_mode))
            row = {}
            if kind == "file":
                row = self.origin(path, sources.get(name), name in programs, name in texts)
            elif kind == "link":
                if name in programs:
                    row = self.origin(sources[name], sources[name], True, False)
                row["content"] = str(path.readlink())
            self.add(prefix if name == "." else f"{prefix}/{name}", kind,
                     stat.S_IMODE(status.st_mode) if modes else None, **row)

    def origin(self, path, source, program, text):
        row = {"content": digest(path)}
        with open(path, "rb") as file:
            if program or file.read(4) == b"\x7fELF" and path.suffix != ".ko":
                row["result"] = audit(path)
        if isinstance(source, Path):
            if self.profile and source.is_relative_to(self.profile.tree):
                row["source"] = source.relative_to(self.profile.tree).as_posix()
                row["package"] = self.profile.package(row["source"])
                row["version"] = self.profile.versions[row["package"]]
            else:
                top = self.build if source.is_relative_to(self.build) else ROOT
                row["source"] = source.relative_to(top).as_posix()
            if text:
                row["source"] += f" with text of {STAGE10}"
        elif source:
            row["source"] = source
        return row

    def write(self, image, name):
        """Write NAME.report beside `image`, the finished image, which will be called NAME. Both
        are in a private directory: this would write through a link."""
        text = HEADER.format(name=name, digest=digest(image)) + "".join(
            "\t".join((path, *row)) + "\n" for path, row in sorted(self.rows.items()))
        image.with_name(f"{name}.report").write_text(text)
