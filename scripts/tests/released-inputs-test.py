#!/usr/bin/env python3
"""Tests for scripts/released_inputs.py (D-259), with small repositories made here.

usage: released-inputs-test.py

The two cases it is there for: only the lock on main has the new SDK while the image still
has the old program, and the SDK is new but the release pins an old sloptls. Each must be
reported although every sdk.lock on main is right. Then the packages that Slopinux/slopinux
itself releases, those in no image, the part that `make check` runs, and everything about the
records and arguments that must not pass.

Environment: BUILD. Everything is written below BUILD/test/released-inputs.
"""
import hashlib
import os
from pathlib import Path
import shutil
import subprocess
import sys

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "scripts"))
import locked_image

WORK = Path(os.environ.get("BUILD", ROOT / "build")).resolve() / "test/released-inputs"
ENV = {**os.environ, "GIT_CONFIG_GLOBAL": "/dev/null", "GIT_CONFIG_SYSTEM": "/dev/null",
       **{f"GIT_{who}_{what}": value for who in ("AUTHOR", "COMMITTER") for what, value in
          (("NAME", "Test"), ("EMAIL", "test@example.invalid"), ("DATE", "1700000000 +0000"))}}
checks = 0


def check(ok, what):
    global checks
    checks += 1
    if not ok:
        raise SystemExit(f"released-inputs-test: FAIL: {what}")


def digest(text):
    return hashlib.sha256(text.encode()).hexdigest()


SITE = "https://github.com/Slopinux"
OLD, NEW = (f"{digest(f'sdk {n}')} {SITE}/slopinux/releases/download/sdk-{n}/"
            f"slopinux-sdk-{n}.tar.gz" for n in (2, 3))
OLD_TLS, NEW_TLS = (f"{digest(version)} {SITE}/sloptls/releases/download/v{version}/"
                    f"sloptls-{version}.tar.gz" for version in ("0.1.0", "0.1.1"))


def git(repository, *args):
    return subprocess.run(["git", "-C", WORK / repository, *args], env=ENV, check=True,
                          capture_output=True, text=True).stdout.strip()


def commit(repository, files, *tag):
    """Commit files, {name: content}, and tag the commit."""
    if not (WORK / repository).exists():
        (WORK / repository).mkdir()
        git(repository, "init", "--quiet", "--initial-branch=main")
    for name, content in files.items():
        path = WORK / repository / name
        path.parent.mkdir(parents=True, exist_ok=True)
        path.write_text(content)
    git(repository, "add", "--all")
    git(repository, "commit", "--quiet", "--message", "test")
    for name in tag:
        git(repository, "tag", "--annotate", "--message", name, name)
    return git(repository, "rev-parse", "HEAD")


def pins(sdk, tls=None):
    return {"sdk.lock": f"{sdk}\n", **({"sloptls.lock": f"{tls}\n"} if tls else {})}


def here(files, versions, *tag):
    """A commit of Slopinux/slopinux with these versions in packages/base.toml."""
    return commit("slopinux", {**files, "packages/base.toml": "".join(
        f'[{name}]\nversion = "{version}"\n' for name, version in versions.items())}, *tag)


def archive(name, version):
    return digest(f"{name}-{version}.slpkg")


def run(versions, records, *more, program=ROOT / "scripts/released_inputs.py", default=False):
    """The check of an image that has these versions of the packages. default: the program finds
    the lock and the records itself."""
    lock, listed = (program.parents[1] / "packages" if default else WORK) / "disk.lock", \
        (program.parents[1] / "packages" if default else WORK) / "released.txt"
    lock.write_text(locked_image.render("disk", {
        "tool python": "3.14.0 -", "repository core": f"- {digest('root')}",
        **{f"package {name}": f"{version} {archive(name, version)}"
           for name, version in versions.items()}}))
    listed.write_text("# comment\n" + "".join(f"{line}\n" for line in records))
    result = subprocess.run(
        [sys.executable, "-B", program, *([] if default else [lock, "--records", listed]),
         "--repositories", WORK, *more],
        env=ENV, text=True, stdout=subprocess.PIPE, stderr=subprocess.STDOUT)
    return result.returncode, result.stdout


def passed(result, *texts):
    status, output = result
    check(status == 0 and all(text in output for text in ("PASS", *texts)), output)


def refused(result, *messages):
    """It must fail with exactly these lines after the first, in this order."""
    status, output = result
    lines = [line for line in output.splitlines() if line.startswith("  ")]
    check(status == 1 and len(lines) == len(messages)
          and all(message in line for message, line in zip(messages, lines)), output)


def stopped(result, message):
    """It must fail with this one line."""
    status, output = result
    check(status == 1 and message in output and output.count("\n") == 1, output)


def record(name, version, commit_id, repository=None):
    return f"{name} {version} {archive(name, version)} {repository or name} {commit_id}"


shutil.rmtree(WORK, ignore_errors=True)
WORK.mkdir(parents=True)

commit("slopinux", {"README.md": "before the first SDK\n"})
stopped(run({"slopinit": "0.1.0"}, [record("slopinit", "0.1.0", "0" * 40, "slopinux")]),
        "the main branch of slopinux has no scripts/sdk-version")

# The first release: everything but slopfetch is made here, spam too (D-259).
FAULTY = {"sloplibc/a.c": "faulty\n", "slopcrypto/b.c": "good\n", "sloptls/c.rs": "faulty\n",
          "scripts/toolchain.mk": "CFLAGS := -O2\n", "scripts/sdk-version": "2\n"}
FIRST = {"slopinit": "0.1.0", "spam": "0.1.0"}
sdk_2 = here(FAULTY, FIRST, "sdk-2")
fetch_old = commit("slopfetch", pins(OLD), "v0.1.3")
OLD_VERSIONS = {"slopfetch": "0.1.3", **FIRST}
FETCH_OLD = record("slopfetch", "0.1.3", fetch_old)
OLD_RECORDS = [FETCH_OLD, *(record(name, "0.1.0", sdk_2, "slopinux") for name in FIRST)]
# With no argument, as documented, but from a copy of the program beside a lock.
copy = WORK / "checkout/scripts/released_inputs.py"
shutil.copytree(ROOT / "scripts", copy.parent)
shutil.copytree(ROOT / "packages", WORK / "checkout/packages",
                ignore=shutil.ignore_patterns("*.lock"))
passed(run(OLD_VERSIONS, OLD_RECORDS, program=copy, default=True),
       "PASS (3 packages in the images; in no image: none recorded)", f"SDK 2, commit {sdk_2}",
       f"  sdk: {OLD}\n")

# The part in `make check`: no lock, a lock with and without its records. No repository is read.
(WORK / "checkout/packages/disk.lock").unlink()
result = subprocess.run([sys.executable, "-B", copy, "--records-only"], env=ENV, text=True,
                        capture_output=True)
passed((result.returncode, result.stdout), "0 packages")
nowhere = ("--records-only", "--repositories", WORK / "nowhere")
passed(run(OLD_VERSIONS, OLD_RECORDS, *nowhere, program=copy, default=True), "3 packages")
refused(run(OLD_VERSIONS, OLD_RECORDS[1:], *nowhere, program=copy, default=True),
        "slopfetch 0.1.3: released.txt has no record")
stopped(run(OLD_VERSIONS, OLD_RECORDS, "--repositories", WORK / "nowhere"), "cannot read")

# A fix in sloptls, without a new SDK. The old spam must be released again.
tls = here({"sloptls/c.rs": "fixed\n"}, {"slopinit": "0.1.0", "spam": "0.1.1"})
refused(run(OLD_VERSIONS, OLD_RECORDS), "spam 0.1.0: sloptls is not that of the main branch")
passed(run({"spam": "0.1.1"}, [record("spam", "0.1.1", tls, "slopinux")]))

# spam and sloptls get their own repositories.
commit("sloptls", {"a": "1\n"}, "v0.1.0")
spam_old = commit("spam", pins(OLD, OLD_TLS), "v0.1.2")
OLD_VERSIONS["spam"] = "0.1.2"
OLD_RECORDS[2] = record("spam", "0.1.2", spam_old)
passed(run(OLD_VERSIONS, OLD_RECORDS), f"  sloptls: {OLD_TLS}\n")

# The fix in sloplibc. A new SDK that is not published yet is no SDK to compare with.
NEXT = {"slopinit": "0.1.1", "slopsh": "0.1.0"}
early = here({"sloplibc/a.c": "fixed\n", "scripts/sdk-version": "3\n"}, NEXT)
stopped(run(OLD_VERSIONS, OLD_RECORDS), "slopinux has no tag sdk-3")
passed(run(OLD_VERSIONS, OLD_RECORDS, "--sdk", "2"), f"SDK 2, commit {sdk_2}")

# Only the locks on main follow: what main says is right, and nothing is released.
git("slopinux", "tag", "sdk-3")
commit("sloptls", {"a": "2\n"}, "v0.1.1")
commit("slopfetch", pins(NEW))
commit("spam", pins(NEW, NEW_TLS))
for name in ("slopfetch", "spam"):
    check(git(name, "show", "main:sdk.lock") == NEW, "main has the new SDK")
new, old, new_tls, old_tls = (pin.split()[1] for pin in (NEW, OLD, NEW_TLS, OLD_TLS))
refused(run(OLD_VERSIONS, OLD_RECORDS), f"slopfetch 0.1.3: built with {old}, not {new}",
        "slopinit 0.1.0: sloplibc is not that of the SDK",
        f"spam 0.1.2: built with {old}, not {new}",
        f"spam 0.1.2: built with {old_tls}, not {new_tls}")

# All are released again, spam from a commit that has the new SDK but the old sloptls.
fetch_new = commit("slopfetch", {"VERSION": "0.1.4\n"}, "v0.1.4")
spam_stale = commit("spam", pins(NEW, OLD_TLS), "v0.1.3")
VERSIONS = {"slopfetch": "0.1.4", "slopinit": "0.1.1", "spam": "0.1.3"}
FETCH = record("slopfetch", "0.1.4", fetch_new)
INIT = record("slopinit", "0.1.1", early, "slopinux")
STALE = record("spam", "0.1.3", spam_stale)
refused(run(VERSIONS, [FETCH, INIT, STALE]), f"spam 0.1.3: built with {old_tls}, not {new_tls}")
passed(run(VERSIONS, [FETCH, INIT, STALE], "--library", "sloptls=0.1.0"))

VERSIONS["spam"] = "0.1.4"
SPAM = record("spam", "0.1.4", commit("spam", pins(NEW, NEW_TLS), "v0.1.4"))
GOOD = [FETCH, INIT, SPAM]
passed(run(VERSIONS, GOOD), "PASS (3 packages", f"  sdk: {NEW}\n  sloptls: {NEW_TLS}\n")
# Records of older releases stay, and a second image counts.
passed(run(VERSIONS, sorted([*OLD_RECORDS, STALE, *GOOD]), WORK / "disk.lock"))

# A package in no image counts with its newest release: slopcc, which carries the library into what
# users compile, and its starting package, which slopcc's repository releases too.
manifest = "spam/recipes/slopcc-bootstrap/package.toml"
cc_old = commit("slopcc", {**pins(OLD), manifest: '[package]\nversion = "0.1.1"\n'}, "v0.1.9")
commit("slopcc", pins(NEW))
CC_OLD = [record("slopcc-bootstrap", "0.1.1", cc_old, "slopcc"), record("slopcc", "0.1.9", cc_old)]
CC_OLD.sort()
refused(run(VERSIONS, sorted([*GOOD, *CC_OLD])), f"slopcc 0.1.9: built with {old}, not {new}",
        f"slopcc-bootstrap 0.1.1: built with {old}, not {new}")
cc_new = commit("slopcc", {manifest: '[package]\nversion = "0.1.2"\n'}, "v0.1.10")
CC = sorted([*GOOD, *CC_OLD, record("slopcc", "0.1.10", cc_new),
             record("slopcc-bootstrap", "0.1.2", cc_new, "slopcc")])
passed(run(VERSIONS, CC), "in no image: slopcc 0.1.10, slopcc-bootstrap 0.1.2)")
refused(run(VERSIONS, [line.replace(f"slopcc {cc_new}", f"slopcc {cc_old}")
                       if line.startswith("slopcc-bootstrap 0.1.2") else line for line in CC]),
        f"slopcc-bootstrap 0.1.2: slopcc does not have this version at {cc_old}")

# The package of sloplibc is older than the SDK that has it. It must be of the newest release.
libc_old = commit("sloplibc", pins(OLD), "v0.1.0")
LIBC = record("sloplibc", "0.1.0", libc_old)
passed(run(VERSIONS, sorted([*GOOD, LIBC])), "in no image: sloplibc 0.1.0)")
commit("sloplibc", {"a": "fixed\n"}, "v0.1.1")
refused(run(VERSIONS, sorted([*GOOD, LIBC])),
        "sloplibc 0.1.0: 0.1.1 is released, but has no record")

# Packages made here: a change in slopcrypto or the build options counts for all.
for path, part in (("slopcrypto/b.c", "slopcrypto"),
                   ("scripts/toolchain.mk", "scripts/toolchain.mk")):
    before = (WORK / "slopinux" / path).read_text()
    moved = commit("slopinux", {path: "changed later\n"})
    refused(run({"slopinit": "0.1.1"}, [record("slopinit", "0.1.1", moved, "slopinux")]),
            f"slopinit 0.1.1: {part} is not that of the SDK")
    commit("slopinux", {path: before})

# A record that is missing, of another archive or of another commit.
refused(run(VERSIONS, [FETCH, SPAM]), "slopinit 0.1.1: released.txt has no record")
refused(run(VERSIONS, [FETCH.replace(archive("slopfetch", "0.1.4"), digest("another")), INIT, SPAM]),
        f"slopfetch 0.1.4: released.txt has no record of the archive {archive('slopfetch', '0.1.4')}")
refused(run(VERSIONS, [FETCH.replace(fetch_new, fetch_old), INIT, SPAM]),
        f"says commit {fetch_old}, but the tag v0.1.4 of slopfetch is {fetch_new}")
refused(run({"slopfetch": "0.1.5"}, [record("slopfetch", "0.1.5", fetch_new)]),
        "the tag v0.1.5 of slopfetch is missing")
refused(run({"slopbox": "0.1.0"}, [record("slopbox", "0.1.0", fetch_new)]),
        "the tag v0.1.0 of slopbox is missing")
refused(run({"slopinit": "0.1.1"}, [record("slopinit", "0.1.1", "0" * 40, "slopinux")]),
        f"slopinit 0.1.1: slopinux has no commit {'0' * 40}")
other = commit("slophello", {"README.md": "no locks\n"}, "v0.1.0")
refused(run({"slophello": "0.1.0"}, [record("slophello", "0.1.0", other)]),
        "slophello 0.1.0: its commit has no sdk.lock")
# A stale slopbox whose line names a good release of another repository, or a commit here.
good = commit("slopsh", pins(NEW), "v0.1.0")
commit("slopbox", pins(OLD), "v0.1.0")
stopped(run({"slopbox": "0.1.0"}, [record("slopbox", "0.1.0", good, "slopsh")]),
        "slopbox 0.1.0 cannot be from slopsh, only from slopbox or slopinux")
refused(run({"slopbox": "0.1.0"}, [record("slopbox", "0.1.0", early, "slopinux")]),
        "slopbox 0.1.0: packages/base.toml of slopinux does not have this version")
refused(run({"slopinit": "0.1.2"}, [record("slopinit", "0.1.2", early, "slopinux")]),
        "slopinit 0.1.2: packages/base.toml of slopinux does not have this version")
# The right address with a SHA-256 that no build could have accepted.
commit("slopbox", pins(NEW.replace(digest("sdk 3"), digest("sdk 2"))), "v0.1.1")
box = record("slopbox", "0.1.1", git("slopbox", "rev-parse", "HEAD"))
refused(run({"slopbox": "0.1.1", "slopfetch": "0.1.4"}, [box, FETCH]),
        "slopfetch 0.1.4: sdk.lock has another SHA-256 than that of slopbox 0.1.1")

# A library that has no release, and one that nobody has.
git("sloptls", "tag", "--delete", "v0.1.0", "v0.1.1")
stopped(run(VERSIONS, GOOD), "sloptls has no release")
refused(run(VERSIONS, GOOD, "--library", "sloptls=0.1.1", "--library", "slopssl=0.1.1"),
        "no package pins the library slopssl")

for lines, message in (([*GOOD, "slopnet 0.1.0"], "not NAME VERSION SHA256 REPOSITORY COMMIT"),
                       ([FETCH.replace(" slopfetch ", " ../slopfetch "), INIT, SPAM],
                        "not NAME VERSION SHA256 REPOSITORY COMMIT"),
                       ([SPAM, INIT, FETCH], "not sorted"),
                       ([FETCH, FETCH.replace(archive("slopfetch", "0.1.4"), "f" * 64), INIT, SPAM],
                        "a version is there twice")):
    status, output = run(VERSIONS, lines)
    check(status == 1 and message in output, output)
status, output = run({}, GOOD)
check(status == 1 and "name no package" in output, output)
for more in (["--library", "sloptls"], ["--library", "sdk=0.1.0"], ["--library", f"sloptls={NEW}"],
             ["--sdk", "sdk-3"], ["--sdk", NEW.split()[0]]):
    status, output = run(VERSIONS, GOOD, *more)
    check(status == 2 and "error: argument" in output, output)
status, output = run(VERSIONS, GOOD, "--records", WORK / "missing.txt")
check(status == 1 and "cannot read the records" in output, output)
print(f"released-inputs-test: PASS ({checks} checks)")
