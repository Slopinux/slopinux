#!/usr/bin/env python3
"""Build each component outside this repository, from its own directory and the SDK (D-238).

The SDK is taken from the archive of `make sdk-archive` (D-240), which must have the same
bytes when it is made again. For each component, BUILD/test/sdk/NAME gets a copy of its
directory and of the SDK, and nothing else. Its production programs are built there with the component's own vars.mk
and rules.mk and must pass the ELF audit and equal the ordinary build's, byte for byte.
No command and no source or header read may name a file of this repository outside that
directory. The test then adds hidden dependencies and must notice each.

spam links the library sloptls, which will have its own repository too, so its directory
gets a copy of sloptls/ as well.

sdk-boot-test.py uses repository() and make() of this file.

Environment: BUILD, ARCHIVE, MAKE, CC, LD, PYTHON, RUSTC.
"""
import hashlib
import os
from pathlib import Path
import re
import shutil
import subprocess
import sys
import tarfile

ROOT = Path(__file__).resolve().parents[2]
BUILD = Path(os.environ["BUILD"]).resolve()
ARCHIVE = Path(os.environ["ARCHIVE"])
WORK = BUILD / "test" / "sdk"
# What the SDK must have beside the headers and the Rust crate, and the modes.
SDK_FILES = {
    **dict.fromkeys(("bin/spam", "build-step.sh", "elf-audit.py", "run-qemu.sh", "qemu-accel.sh",
                     "kernel-version.py", "mkcpio.py", "release.py"), 0o755),
    **dict.fromkeys(("VERSION", "SHA256SUMS", "sdk.mk", "toolchain.mk", "image/base.cpio",
                     "lib/start.o", "lib/libsloplibc.a", "lib/libslopcrypto.a"), 0o644),
}
# Component: the components it is built from, and what is compared.
COMPONENTS = {
    "slophello": (["slophello"], ["bin/slophello"]),
    "slopfetch": (["slopfetch"], ["bin/slopfetch"]),
    "slopbox": (["slopbox"], ["bin/slopbox"]),
    "slopsh": (["slopsh"], ["bin/slopsh"]),
    "slopgfx": (["slopgfx"], ["bin/slopgfx"]),
    "slopcc": (["slopcc"], [f"bin/{t}" for t in ("slopcc", "slopas", "slopld", "sloparc", "cc")]),
    "sloptls": (["sloptls"], ["lib/libsloptls.rlib"]),
    "spam": (["sloptls", "spam"], ["bin/spam"]),
}


def environment():
    """Only what finds the tools; no variable of the make that runs this test."""
    names = ("PATH", "HOME", "TMPDIR", "RUSTUP_HOME", "CARGO_HOME", "RUSTUP_TOOLCHAIN")
    return {"LC_ALL": "C", **{n: os.environ[n] for n in names if n in os.environ}}


def make(directory, *args, **options):
    tools = [f"{n}={os.environ[n]}" for n in ("CC", "LD", "PYTHON", "RUSTC")]
    result = subprocess.run([os.environ["MAKE"], "--no-print-directory", *tools, *args],
                            cwd=directory, env=environment(), text=True, errors="replace",
                            stdout=subprocess.PIPE, stderr=subprocess.STDOUT, check=False,
                            **options)
    return result.returncode, result.stdout


def outside(directory, text):
    """The names in a command or dependency file that lead into this repository but not
    into directory."""
    found = set()
    for word in re.split(r"[\s\"'=:,;]+(?:-[IL])?", text.replace("\\\n", " ")):
        if word.startswith("/") or ".." in word.split("/"):
            path = Path(os.path.realpath(directory / word))
            if path.is_relative_to(ROOT) and not path.is_relative_to(directory):
                found.add(word)
    return found


def repository(directory, sources, rules=""):
    """Make directory what the repository of a component will be: the sources, the unpacked
    archive as sdk/ and a Makefile, to which rules is added."""
    shutil.rmtree(directory, ignore_errors=True)
    directory.mkdir(parents=True)
    for source in sources:
        shutil.copytree(ROOT / source, directory / source)
    with tarfile.open(ARCHIVE) as archive:
        archive.extractall(directory, filter="data")
    (directory / "Makefile").write_text("include sdk/sdk.mk\n" + "".join(
        f"include {source}/{part}.mk\n" for part in ("vars", "rules") for source in sources)
        + rules)


def build(name, sources, results, change=None):
    """Build a component; the problems found. change(directory) edits the copy first."""
    directory = WORK / name
    repository(directory, sources)
    if change:
        change(directory)
    programs = [Path(r).name for r in results if r.startswith("bin/")]
    targets = [f"{directory}/build/.audit-{p}" for p in programs] or \
              [f"{directory}/build/{r}" for r in results]
    status, commands = make(directory, "-n", *targets)
    if status != 0:
        return [commands]
    status, output = make(directory, "-j2", *targets)
    if status != 0:
        return [output]
    problems = [f"a command names {word}" for word in sorted(outside(directory, commands))]
    dependencies = list((directory / "build").rglob("*.d"))
    if not dependencies:
        problems.append("no dependency files")
    for path in dependencies:
        for word in sorted(outside(directory, path.read_text())):
            problems.append(f"{path.stem} was built from {word}")
    for program in programs:
        if "RESULT: PASS" not in (directory / f"build/logs/audit-{program}.log").read_text():
            problems.append(f"{program} was not audited")
    for result in results:
        if (directory / "build" / result).read_bytes() != (BUILD / result).read_bytes():
            problems.append(f"{result} differs from the ordinary build's")
    return problems


def check_archive():
    """The problems of the archive itself."""
    problems = []
    # Made again from a copy, whose files have other times and modes.
    shutil.copytree(BUILD / "sdk", WORK / "copy")
    for path in (WORK / "copy").rglob("*"):
        path.chmod(path.stat().st_mode & 0o700)
        os.utime(path)
    again = WORK / "again.tar.gz"
    subprocess.run([sys.executable, ROOT / "scripts/make-sdk-archive.py", WORK / "copy", again],
                   check=True, stdout=subprocess.DEVNULL)
    if again.read_bytes() != ARCHIVE.read_bytes():
        problems.append("the archive differs when it is made again")

    with tarfile.open(ARCHIVE) as archive:
        entries = {e.name: e for e in archive.getmembers()}
        files = {n.removeprefix("sdk/"): archive.extractfile(e).read()
                 for n, e in entries.items() if e.isfile()}
    for name, e in entries.items():
        if name != "sdk" and not name.startswith("sdk/"):
            problems.append(f"{name} is not in sdk/")
        if (e.uid, e.gid, e.uname, e.gname, e.mtime) != (0, 0, "", "", 0):
            problems.append(f"{name} has an owner or a time")
    for name, mode in SDK_FILES.items():
        if f"sdk/{name}" not in entries or entries[f"sdk/{name}"].mode != mode:
            problems.append(f"{name} is missing or its mode is not {mode:o}")
    if ARCHIVE.name != f"slopinux-sdk-{int(files['VERSION'])}.tar.gz":
        problems.append(f"{ARCHIVE.name} holds version {files['VERSION'].decode().strip()}")
    if files.get("bin/spam") != (BUILD / "bin/spam").read_bytes():
        problems.append("bin/spam is not the ordinary build's")
    sums = files.pop("SHA256SUMS").decode()
    if sums != "".join(f"{hashlib.sha256(files[n]).hexdigest()}  {n}\n" for n in sorted(files)):
        problems.append("SHA256SUMS does not list exactly the files of the SDK")
    problems += [f"{n} contains the path of this repository" for n in files
                 if os.fsencode(ROOT) in files[n]]
    return problems


def append(name, text):
    def change(directory):
        with open(directory / name, "a", encoding="utf-8") as f:
            f.write(text.replace("@ROOT@", os.path.relpath(ROOT, (directory / name).parent)))
    return change


# What must be noticed: component, sources, the change, a part of the message. The private
# headers are ones that the ordinary build's -I options find.
FETCH = (["slopfetch"], ["bin/slopfetch"])
HIDDEN = {
    "a private header of sloplibc":
        (*FETCH, append("slopfetch/main.c", '#include "slop_syscall.h"\n'),
         "slop_syscall.h: No such file"),
    "a header of another component":
        (*FETCH, append("slopfetch/main.c", '#include "logfwd.h"\n'),
         "logfwd.h: No such file"),
    "an object of another component":
        (*FETCH, append("slopfetch/vars.mk", "SLOPFETCH_OBJS += $(OBJ)/slopbox/common.o\n"),
         "No rule to make target"),
    "a header read through a path out of the directory":
        (*FETCH, append("slopfetch/main.c", '#include "@ROOT@/slopbox/proc.h"\n'),
         "slopbox/proc.h"),
    "a command that names a file outside the directory":
        (*FETCH, append("slopfetch/rules.mk",
                        f"$(SLOPFETCH): LDFLAGS += -L{ROOT}/slopbox\n"),
         "a command names"),
    "spam without sloptls":
        (["spam"], ["bin/spam"], None, "sloptls"),
    "a changed file of the SDK":
        (*FETCH, append("sdk/include/stdio.h", "\n"), "does not match sdk/SHA256SUMS"),
    "a program that differs":
        (*FETCH, append("slopfetch/main.c", "const int sdk_test = 1;\n"),
         "differs from the ordinary build's"),
}


def main():
    failed = False

    def report(name, problems):
        nonlocal failed
        for problem in problems:
            failed = True
            print(f"sdk-test: FAIL: {name}: {problem.rstrip()}", file=sys.stderr)

    shutil.rmtree(WORK, ignore_errors=True)
    WORK.mkdir(parents=True)
    report("the archive", check_archive())
    for name, (sources, results) in COMPONENTS.items():
        problems = build(name, sources, results)
        report(name, problems)
        if not problems:
            print(f"sdk-test: {name}: {', '.join(results)} identical to the ordinary build's, "
                  f"from {' + '.join(sources)} and the SDK")
    for header in ("sloplibc/arch/x86_64/slop_syscall.h", "slopinit/logfwd.h",
                   "slopbox/proc.h"):
        if not (ROOT / header).is_file():
            report("hidden dependencies", [f"{header} does not exist"])
    for name, (sources, results, change, message) in HIDDEN.items():
        problems = "\n".join(build("hidden", sources, results, change))
        if message not in problems:
            report("not noticed", [f"{name}: {problems or 'the build passed'}"])
    if failed:
        return 1
    print(f"sdk-test: PASS ({len(COMPONENTS)} components, {len(HIDDEN)} hidden dependencies "
          "and changes noticed)")
    return 0


if __name__ == "__main__":
    sys.exit(main())
