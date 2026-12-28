#!/usr/bin/env python3
"""Build each component outside this repository, from its own directory and the SDK (D-238).

The SDK is taken from the archive of `make sdk-archive` (D-240), which must have the same
bytes when it is made again. For each component, BUILD/test/sdk/NAME gets a copy of its
directory and of the SDK, and nothing else. Its production programs are built there with the component's own vars.mk
and rules.mk and must pass the ELF audit and equal the ordinary build's, byte for byte.
No command and no source or header read may name a file of this repository outside that
directory, and no production build the test part of the SDK. The test programs in TESTS are
then built in the same way, after the component's directory in tests/ is added (D-248). At last
the test adds hidden dependencies and must notice each.

spam links the library sloptls, which will have its own repository too, so its directory
gets a copy of sloptls/ as well.

sdk-boot-test.py uses repository() and make() of this file.

Environment: BUILD, ARCHIVE, SDK_SPAM, MAKE, CC, LD, PYTHON, RUSTC.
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
# What the SDK must have beside the headers and the crate sloplibc, and the modes.
SDK_FILES = {
    **dict.fromkeys(("bin/spam", "build-step.sh", "elf-audit.py", "run-qemu.sh", "qemu-accel.sh",
                     "kernel-version.py", "make-initramfs.sh", "mkcpio.py", "release.py",
                     "analyze.sh", "ubsan-check.sh", "hostcaps.py", "slopcc-build.py",
                     "slopcc-record.sh", "slopcc-pin.py", "run-recipe.py"), 0o755),
    **dict.fromkeys(("VERSION", "SHA256SUMS", "sdk.mk", "component.mk", "toolchain.mk",
                     "kernel-module.py", "dnsserver.py", "slopcrypto/include/slopcrypto.h",
                     "slopcrypto/rust/lib.rs", "image/base.cpio",
                     "lib/start.o", "lib/libsloplibc.a", "lib/libslopcrypto.a",
                     "test/libsloplibc-ubsan.a", "test/libsloplibc-debug.a",
                     "test/libslopcrypto-ubsan.a", "test/rsa-test-entry.o"), 0o644),
}
# Component: the components it is built from, and what is compared.
COMPONENTS = {
    "slophello": (["slophello"], ["bin/slophello"]),
    "sloplibc": (["sloplibc"], ["lib/start.o", "lib/libsloplibc.a", "lib/libsloplibc-ubsan.a",
                                "lib/libsloplibc.rlib"]),
    "slopbox": (["slopbox"], ["bin/slopbox"]),
    "slopsh": (["slopsh"], ["bin/slopsh"]),
    "slopnet": (["slopnet"], ["bin/slopnet"]),
    "slopgfx": (["slopgfx"], ["bin/slopgfx"]),
    "slopcrypto": (["slopcrypto"], ["lib/libslopcrypto.a", "lib/libslopcrypto-ubsan.a",
                                    "lib/libslopcrypto.rlib"]),
    "sloptls": (["sloptls"], ["lib/libsloptls.rlib"]),
    "spam": (["sloptls", "spam"], ["bin/spam"]),
    "slopinit": (["slopinit", "sloplogd/include"], ["bin/slopinit"]),
    "slopctl": (["slopctl", "slopinit/include"], ["bin/slopctl"]),
    "sloplogd": (["sloplogd"], ["bin/sloplogd"]),
    "sloplog": (["sloplog", "sloplogd/include"], ["bin/sloplog"]),
    "test-journal-record": (["test-journal-record", "sloplogd/include"],
                              ["bin/test-journal-record"]),
    "test-crash-writer": (["test-crash-writer"], ["bin/test-crash-writer"]),
    "slopsetup": (["slopsetup"], ["bin/slopsetup"]),
    "slopinstall": (["slopinstall"], ["bin/slopinstall"]),
    "slopuser": (["slopauth", "slopuser", "sloplogd/include", "scripts/check-no-test-hooks.sh"],
                 ["bin/getty", "bin/login", "bin/login-verify", "bin/passwd", "bin/slopuser"]),
}
# Component: the directories its tests are in, and the programs that are compared: all those
# that link the SDK's test part, and the other test programs in C.
TESTS = {
    "slopbox": (["tests/slopbox"], ["slopbox-ubsan", "slopbox-guard-test",
                                    "slopbox-ps-race-test", "slopbox-find-race-test"]),
    "slopsh": (["tests/slopsh"], ["slopsh-ubsan", "slopsh-fault-test-ubsan",
                                  "slopsh-fault-test"]),
    "slopnet": (["tests/slopnet"], ["slopnet-parser-test"]),
    "slopgfx": (["tests/slopgfx"], ["slopgfx-ubsan", "slopgfx-test-ubsan", "slopgfx-test"]),
    "slopcrypto": (["tests/slopcrypto"], ["slopcrypto-test", "slopcrypto-test-ubsan",
                                          "slopcrypto-rust-test"]),
    "sloptls": (["tests/sloptls"], ["sloptls-test-ubsan", "sloptls-trace-ubsan",
                                    "sloptls-trace"]),
    "spam": (["tests/spam"], ["spam-https-test-ubsan", "sandbox-probe"]),
    "slopinit": (["tests/slopinit"], ["slopinit-ubsan", "slopinit-test", "logfwd-test",
                                      "slopinit-control-test"]),
    "slopctl": (["tests/slopctl"], ["slopctl-ubsan", "slopctl-at-path", "slopctl-at-path-ubsan"]),
    "sloplogd": (["tests/sloplogd"], ["sloplogd-ubsan", "journal-test", "ratelimit-test",
                                      "ratelimit-test-ubsan", "journal-fuzz",
                                      "journal-fuzz-ubsan", "journal-fuzz-debug"]),
    "test-journal-record": (["tests/test-journal-record"], ["test-journal-record-at-path"]),
    "slopsetup": (["tests/slopsetup"], ["slopsetup-steps"]),
    "slopinstall": (["tests/slopinstall"], ["slopinstall-steps"]),
    "slopuser": (["tests/slopuser"], ["slopuser-ubsan", "login-ubsan", "login-verify-ubsan",
                                      "passwd-ubsan", "slopuser-test", "slopuser-test-ubsan",
                                      "passwd-test", "passwd-test-ubsan", "slopuser-auth-test"]),
}


def environment():
    """Only what finds the tools; no variable of the make that runs this test."""
    names = ("PATH", "HOME", "TMPDIR", "RUSTUP_HOME", "CARGO_HOME", "RUSTUP_TOOLCHAIN")
    return {"LC_ALL": "C", **{n: os.environ[n] for n in names if n in os.environ}}


def make(directory, *args, variables=None, **options):
    """variables are more of the environment."""
    tools = [f"{n}={os.environ[n]}" for n in ("CC", "LD", "PYTHON", "RUSTC")]
    result = subprocess.run([os.environ["MAKE"], "--no-print-directory", *tools, *args],
                            cwd=directory, env={**environment(), **(variables or {})},
                            text=True, errors="replace", stdout=subprocess.PIPE,
                            stderr=subprocess.STDOUT, check=False, **options)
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
    archive as sdk/ and a Makefile, to which rules is added. A source without rules of its own is a
    header of another component, or a script."""
    shutil.rmtree(directory, ignore_errors=True)
    directory.mkdir(parents=True)
    for source in sources:
        if (ROOT / source).is_dir():
            shutil.copytree(ROOT / source, directory / source)
        else:
            (directory / source).parent.mkdir(exist_ok=True)
            shutil.copy2(ROOT / source, directory / source)
    with tarfile.open(ARCHIVE) as archive:
        archive.extractall(directory, filter="data")
    (directory / "Makefile").write_text("include sdk/sdk.mk\n" + "".join(
        f"include {source}/{part}.mk\n" for part in ("vars", "rules") for source in sources
        if (ROOT / source / f"{part}.mk").is_file())
        + rules)


def build(directory, results):
    """Build results in the repository made in directory; the commands, or None if a build
    failed, and the problems found."""
    programs = [Path(r).name for r in results if r.startswith("bin/")]
    targets = [f"{directory}/build/.audit-{p}" for p in programs] or \
              [f"{directory}/build/{r}" for r in results]
    status, commands = make(directory, "-n", *targets)
    if status != 0:
        return None, [commands]
    status, output = make(directory, "-j2", *targets)
    if status != 0:
        return None, [output]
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
    return commands, problems


def component(name, sources, results, tests=((), ()), change=None):
    """Build a component's production programs and then its test programs; the problems
    found. change(directory) edits the copy first."""
    directory = WORK / name
    repository(directory, sources)
    if change:
        change(directory)
    commands, problems = build(directory, results)
    if commands:
        used = commands + "".join(path.read_text() for path in (directory / "build").rglob("*.d"))
        for part in ("test", "source"):
            if f"sdk/{part}/" in used:
                problems.append(f"a production program uses the {part} part of the SDK")
    if tests[1] and not problems:
        for path in tests[0]:
            shutil.copytree(ROOT / path, directory / path)
        problems = build(directory, [f"bin/{program}" for program in tests[1]])[1]
    return problems


def of_sources(sums):
    """The SHA-256 of the lines of SHA256SUMS whose files are the same on every build host."""
    return hashlib.sha256("".join(
        line for line in sums.splitlines(keepends=True)
        if not re.search("  (bin|image|lib|test)/", line)).encode()).hexdigest()


def published():
    """{number: of_sources} of the SDKs that are published."""
    lines = (ROOT / "scripts/sdk-published").read_text().splitlines()
    return dict(line.split() for line in lines if not line.startswith("#"))


def reused(number, sums, known=None):
    """The problems of an SDK that has the number of a published one, but not its files (D-280), or
    a number after one whose files nobody can compare. sdk-2 was the first that was published."""
    known = published() if known is None else known
    problems = [f"scripts/sdk-published has no line for sdk-{n}, which is before sdk-{number}"
                for n in range(2, int(number)) if str(n) not in known]
    if int(number) < 2 or known.get(number, of_sources(sums)) != of_sources(sums):
        problems.append(f"sdk-{number} is published with other files: raise scripts/sdk-version")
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
    if files.get("bin/spam") != Path(os.environ["SDK_SPAM"]).read_bytes():
        problems.append("bin/spam is not the program that SDK_SPAM names")
    sums = files.pop("SHA256SUMS").decode()
    if sums != "".join(f"{hashlib.sha256(files[n]).hexdigest()}  {n}\n" for n in sorted(files)):
        problems.append("SHA256SUMS does not list exactly the files of the SDK")
    problems += reused(files["VERSION"].decode().strip(), sums)
    problems += [f"{n} contains the path of this repository" for n in files
                 if os.fsencode(ROOT) in files[n]]
    return problems


def without(name, tests):
    """Take a file out of the SDK as if it had never been in it, and add the directory tests."""
    def change(directory):
        shutil.copytree(ROOT / tests, directory / tests)
        (directory / "sdk" / name).unlink()
        sums = directory / "sdk/SHA256SUMS"
        lines = sums.read_text().splitlines(keepends=True)
        sums.write_text("".join(line for line in lines if not line.endswith(f"  {name}\n")))
    return change


def append(name, text):
    def change(directory):
        with open(directory / name, "a", encoding="utf-8") as f:
            f.write(text.replace("@ROOT@", os.path.relpath(ROOT, (directory / name).parent)))
    return change


# What must be noticed: component, sources, the change, a part of the message. The private
# headers are ones that the ordinary build's -I options find.
BOX = (["slopbox"], ["bin/slopbox"])
HIDDEN = {
    "a private header of sloplibc":
        (*BOX, append("slopbox/main.c", '#include "slop_syscall.h"\n'),
         "slop_syscall.h: No such file"),
    "a header of another component":
        (*BOX, append("slopbox/main.c", '#include "logfwd.h"\n'),
         "logfwd.h: No such file"),
    "an object of another component":
        (*BOX, append("slopbox/vars.mk", "SLOPBOX_OBJS += $(OBJ)/slopnet/util.o\n"),
         "No rule to make target"),
    "a header read through a path out of the directory":
        (*BOX, append("slopbox/main.c", '#include "@ROOT@/slopnet/netlink.h"\n'),
         "slopnet/netlink.h"),
    "a command that names a file outside the directory":
        (*BOX, append("slopbox/rules.mk",
                      f"$(SLOPBOX): LDFLAGS += -L{ROOT}/slopnet\n"),
         "a command names"),
    "spam without sloptls":
        (["spam"], ["bin/spam"], None, "sloptls"),
    "a production program that links a UBSan library":
        (*BOX, append("slopbox/vars.mk", "SLOPLIBC_LIB := $(SLOPLIBC_UBSAN_LIB)\n"),
         "uses the test part"),
    "a private header of sloplibc from the SDK's source part":
        (*BOX, append("slopbox/vars.mk", "CFLAGS += -Isdk/source/sloplibc/arch/x86_64\n"),
         "uses the source part"),
    "a private header of sloplibc included by its path in the SDK's source part":
        (*BOX, append("slopbox/main.c",
                      '#include "../sdk/source/sloplibc/arch/x86_64/slop_syscall.h"\n'),
         "uses the source part"),
    **{f"an SDK without {part}":
        (["sloptls"], ["bin/sloptls-trace-ubsan"], without(part, "tests/sloptls"), f"{part}'")
       for part in ("test/libsloplibc-ubsan.a", "test/libslopcrypto-ubsan.a",
                    "test/rsa-test-entry.o")},
    "a changed file of the SDK":
        (*BOX, append("sdk/include/stdio.h", "\n"), "does not match sdk/SHA256SUMS"),
    "a program that differs":
        (*BOX, append("slopbox/main.c", "const int sdk_test = 1;\n"),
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
        tests = TESTS.get(name, ((), ()))
        problems = component(name, sources, results, tests)
        report(name, problems)
        if not problems:
            print(f"sdk-test: {name}: {', '.join(results)} identical to the ordinary build's, "
                  f"from {' + '.join(sources)} and the SDK")
            if tests[1]:
                print(f"sdk-test: {name}: {', '.join(tests[1])} too, with {' + '.join(tests[0])}")
    for header in ("sloplibc/arch/x86_64/slop_syscall.h", "slopinit/logfwd.h",
                   "slopnet/netlink.h"):
        if not (ROOT / header).is_file():
            report("hidden dependencies", [f"{header} does not exist"])
    for name, (sources, results, change, message) in HIDDEN.items():
        problems = "\n".join(component("hidden", sources, results, change=change))
        if message not in problems:
            report("not noticed", [f"{name}: {problems or 'the build passed'}"])
    sums = (BUILD / "sdk/SHA256SUMS").read_text()
    for number in published():
        if not reused(number, f"{sums}{'0' * 64}  another-file\n"):
            report("not noticed", [f"other files with the number of sdk-{number}"])
    for lines, number, missing in (({}, "2", []), ({}, "3", ["2"]), ({"2": ""}, "4", ["3"]),
                                   ({"3": ""}, "4", ["2"]), ({"2": "", "3": ""}, "4", [])):
        if reused(number, sums, lines) != [f"scripts/sdk-published has no line for sdk-{n}, which is "
                                           f"before sdk-{number}" for n in missing]:
            report("not noticed", [f"sdk-{number} with the lines {list(lines)}"])
    number = (BUILD / "sdk/VERSION").read_text().strip()
    if failed:
        return 1
    if number not in published():
        print("sdk-test: the line for scripts/sdk-published, if this SDK is released:\n"
              f"{number} {of_sources(sums)}")
    print(f"sdk-test: PASS ({len(COMPONENTS)} components, {len(HIDDEN)} hidden dependencies "
          "and changes noticed)")
    return 0


if __name__ == "__main__":
    sys.exit(main())
