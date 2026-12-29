#!/usr/bin/env python3
"""Tests for scripts/released_inputs.py (D-259, D-267), with small repositories made here.

usage: released-inputs-test.py

The two cases it is there for: only the lock on main has the new SDK while the image still
has the old program, and the SDK is new but the release pins an old sloptls. Each must be
reported although every sdk.lock on main is right. Then the packages that Slopinux/slopinux
itself releases, those in no image, a fix that the SDK or the copy of a library here did not
get, a new SDK that changes nothing for a package, the part that `make check` runs, the locks
that the build and this check must both accept or both refuse, and everything about the records,
tags and arguments that must not pass.

Environment: BUILD, and SLOPCC_DOWNLOADS, where source-tree.py keeps the components' repositories. It
runs in the tree with the sources (D-287). Everything is written below BUILD/test/released-inputs.
"""
import hashlib
import importlib.util
import io
import os
from pathlib import Path
import shutil
import subprocess
import sys
import tarfile
import tomllib

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "scripts"))
import locked_image
import released_inputs

spec = importlib.util.spec_from_file_location("source_tree", ROOT / "scripts/source-tree.py")
source_tree = importlib.util.module_from_spec(spec)
spec.loader.exec_module(source_tree)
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
OLD, NEW, NEXT_SDK = (f"{digest(f'sdk {n}')} {SITE}/slopinux/releases/download/sdk-{n}/"
                      f"slopinux-sdk-{n}.tar.gz" for n in (2, 3, 4))
OLD_TLS, NEW_TLS = (f"{digest(version)} {SITE}/sloptls/releases/download/v{version}/"
                    f"sloptls-{version}.tar.gz" for version in ("0.1.9", "0.1.10"))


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


def tagged(*tags, more=()):
    """The check before signing."""
    result = subprocess.run(
        [sys.executable, "-B", ROOT / "scripts/released_inputs.py", "--repositories", WORK,
         *(f"--tag={tag}" for tag in tags), *more],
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
git("slopinux", "branch", "--move", "main", "other")
stopped(run({"slopinit": "0.1.0"}, [record("slopinit", "0.1.0", "0" * 40, "slopinux")]),
        "slopinux has no branch main")
git("slopinux", "branch", "--move", "other", "main")

# The first release: everything but slopfetch is made here, spam too (D-259).
FAULTY = {"sloplibc/a.c": "faulty\n", "slopcrypto/b.c": "good\n", "sloptls/c.rs": "faulty\n",
          "scripts/toolchain.mk": "CFLAGS := -O2\n", "scripts/sdk-version": "2\n"}
FIRST = {"slopinit": "0.1.0", "spam": "0.1.0"}
sdk_2 = here(FAULTY, FIRST, "sdk-2", "slopinit-v0.1.0", "spam-v0.1.0")
for name in ("sloplibc", "slopcrypto", "sloptls"):
    commit(name, {"README.md": "no release yet\n"})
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
       "PASS (3 packages in the images; newest records in no image: none)",
       f"the libraries of sdk-2, commit {sdk_2}", f"  {OLD}\n")

# After a fetch Git would tidy up in the background, and the next fetch could collide with that.
trace = WORK / "trace"
ENV["GIT_TRACE"] = str(trace)
passed(run(OLD_VERSIONS, OLD_RECORDS))
del ENV["GIT_TRACE"]
check("git fetch" in trace.read_text() and "maintenance run" not in trace.read_text(),
      "git still works on the repository after a fetch has returned")

# The part in `make check`: no lock, a lock with and without its records. No repository is read.
(WORK / "checkout/packages/disk.lock").unlink()
result = subprocess.run([sys.executable, "-B", copy, "--records-only"], env=ENV, text=True,
                        capture_output=True)
passed((result.returncode, result.stdout), "0 packages")
nowhere = ("--records-only", "--repositories", WORK / "nowhere")
passed(run(OLD_VERSIONS, OLD_RECORDS, *nowhere, program=copy, default=True), "3 packages")
refused(run(OLD_VERSIONS, OLD_RECORDS[1:], *nowhere, program=copy, default=True),
        "slopfetch 0.1.3: released.txt has no record")
stopped(run(OLD_VERSIONS, OLD_RECORDS, "--repositories", WORK / "nowhere"),
        f"cannot read {WORK}/nowhere/slopinux: fatal: ")

# A fix in sloptls, without a new SDK. The old spam must be released again.
tls = here({"sloptls/c.rs": "fixed\n", "sloptls/repository/settings.mk": "only here\n"},
           {"slopinit": "0.1.0", "spam": "0.1.1"}, "spam-v0.1.1")
refused(run(OLD_VERSIONS, OLD_RECORDS), "spam 0.1.0: sloptls is not that of the main branch")
SPAM_HERE = record("spam", "0.1.1", tls, "slopinux")
passed(run({"spam": "0.1.1"}, [SPAM_HERE]))

# sloptls moves and is fixed there. As long as its copy here is the old one, so is a spam made here.
commit("sloptls", {"sloptls/c.rs": "fixed\n"}, "v0.1.9")
passed(run({"spam": "0.1.1"}, [SPAM_HERE]))
commit("sloptls", {"sloptls/c.rs": "fixed again\n"}, "v0.1.10")
refused(run({"spam": "0.1.1"}, [SPAM_HERE]),
        "spam 0.1.1: sloptls is not that of its release 0.1.10")
passed(run({"spam": "0.1.1"}, [SPAM_HERE], "--library", "sloptls=0.1.9"))
git("sloptls", "tag", "--delete", "v0.1.10")

# spam gets its own repository.
spam_old = commit("spam", pins(OLD, OLD_TLS), "v0.1.2")
OLD_VERSIONS["spam"] = "0.1.2"
OLD_RECORDS[2] = record("spam", "0.1.2", spam_old)
passed(run(OLD_VERSIONS, OLD_RECORDS), f"  {OLD_TLS}\n")

# The fix in sloplibc. A new SDK that is not published yet is no SDK to compare with.
NEXT = {"slopinit": "0.1.1", "slopsh": "0.1.0"}
here({"sloplibc/a.c": "fixed\n"}, NEXT)
stopped(run(OLD_VERSIONS, OLD_RECORDS),
        "has a newer sloplibc than sdk-2: raise scripts/sdk-version")
early = here({"scripts/sdk-version": "3\n"}, NEXT, "slopinit-v0.1.1")
stopped(run(OLD_VERSIONS, OLD_RECORDS), "slopinux has no tag sdk-3")
passed(run(OLD_VERSIONS, OLD_RECORDS, "--sdk", "2"), f"the libraries of sdk-2, commit {sdk_2}")

# Only the locks on main follow: what main says is right, and nothing is released.
git("slopinux", "tag", "sdk-3")
git("sloptls", "tag", "v0.1.10")
here({"sloptls/c.rs": "fixed again\n"}, NEXT)
commit("slopfetch", pins(NEW))
commit("spam", pins(NEW, NEW_TLS))
for name in ("slopfetch", "spam"):
    check(git(name, "show", "main:sdk.lock") == NEW, "main has the new SDK")
new_tls, old_tls = (pin.split()[1] for pin in (NEW_TLS, OLD_TLS))
STALE_SDK = "sloplibc of its sdk-2 is not that of sdk-3"
refused(run(OLD_VERSIONS, OLD_RECORDS), f"slopfetch 0.1.3: {STALE_SDK}",
        "slopinit 0.1.0: sloplibc is not that of sdk-3",
        f"spam 0.1.2: {STALE_SDK}",
        f"spam 0.1.2: built with {old_tls}, not {new_tls}")

# All are released again, spam from a commit that has the new SDK but the old sloptls.
fetch_new = commit("slopfetch", {"VERSION": "0.1.4\n"}, "v0.1.4")
spam_stale = commit("spam", pins(NEW, OLD_TLS), "v0.1.3")
VERSIONS = {"slopfetch": "0.1.4", "slopinit": "0.1.1", "spam": "0.1.3"}
FETCH = record("slopfetch", "0.1.4", fetch_new)
INIT = record("slopinit", "0.1.1", early, "slopinux")
STALE = record("spam", "0.1.3", spam_stale)
refused(run(VERSIONS, [FETCH, INIT, STALE]), f"spam 0.1.3: built with {old_tls}, not {new_tls}")
passed(run(VERSIONS, [FETCH, INIT, STALE], "--library", "sloptls=0.1.9"))

VERSIONS["spam"] = "0.1.4"
SPAM = record("spam", "0.1.4", commit("spam", pins(NEW, NEW_TLS), "v0.1.4"))
GOOD = [FETCH, INIT, SPAM]
passed(run(VERSIONS, GOOD), "PASS (3 packages", f"  {NEW}\n  {NEW_TLS}\n")
# A spam that pins no sloptls at all. A later one that does must not hide that.
(WORK / "spam/sloptls.lock").unlink()
UNPINNED = record("spam", "0.1.6", commit("spam", pins(NEW), "v0.1.6"))
PINNED = record("spam", "0.1.7", commit("spam", pins(NEW, NEW_TLS), "v0.1.7"))
for more in ((), ("--library", "sloptls=0.1.10")):
    for listed in ([UNPINNED], [UNPINNED, PINNED]):
        status, output = run({"spam": "0.1.6"}, listed, *more)
        check(status == 1 and "spam 0.1.6: its commit has no sloptls.lock" in output
              and "spam 0.1.7" not in output, output)
# Records of older releases stay, and a second image counts.
passed(run(VERSIONS, sorted([*OLD_RECORDS, STALE, *GOOD]), WORK / "disk.lock"))
# A newer release than the one in the image counts too: spam upgrade would install it.
LATER = record("slopfetch", "0.1.5", commit("slopfetch", pins(OLD), "v0.1.5"))
refused(run(VERSIONS, sorted([*GOOD, LATER])), f"slopfetch 0.1.5: {STALE_SDK}")
commit("slopfetch", pins(NEW))
git("slopfetch", "tag", "--delete", "v0.1.5")

# A package in no image counts with its newest release: slopcc, which carries the library into what
# users compile, and its starting package, which slopcc's repository releases too.
manifest = "spam/recipes/slopcc-bootstrap/package.toml"
cc_old = commit("slopcc", {**pins(OLD), manifest: '[package]\nversion = "0.1.1"\n'}, "v0.1.9")
cc_between = commit("slopcc", pins(NEW))
CC_OLD = [record("slopcc-bootstrap", "0.1.1", cc_old, "slopcc"), record("slopcc", "0.1.9", cc_old)]
CC_OLD.sort()
refused(run(VERSIONS, sorted([*GOOD, *CC_OLD])), f"slopcc 0.1.9: {STALE_SDK}",
        f"slopcc-bootstrap 0.1.1: {STALE_SDK}")
cc_new = commit("slopcc", {manifest: '[package]\nversion = "0.1.2"\n'}, "v0.1.10")
CC = sorted([*GOOD, *CC_OLD, record("slopcc", "0.1.10", cc_new),
             record("slopcc-bootstrap", "0.1.2", cc_new, "slopcc")])
passed(run(VERSIONS, CC), "in no image: slopcc 0.1.10, slopcc-bootstrap 0.1.2)")
refused(run(VERSIONS, [line.replace(f"slopcc {cc_new}", f"slopcc {cc_old}")
                       if line.startswith("slopcc-bootstrap 0.1.2") else line for line in CC]),
        f"slopcc-bootstrap 0.1.2: the record says commit {cc_old}, but the lowest release of slopcc "
        f"with this version is v0.1.10, commit {cc_new}")
# Only slopcc was released again. The starting package is the old one, and a record of the commit
# between the releases, which has its version and the new SDK, must not hide that. Nor does
# another kind of tag make that commit a release.
def bootstrap(version, commit_id):
    return run({"slopinit": "0.1.1"}, [record("slopcc", "0.1.10", cc_new), record(
        "slopcc-bootstrap", version, commit_id, "slopcc"), INIT])


refused(bootstrap("0.1.1", cc_old), f"slopcc-bootstrap 0.1.1: {STALE_SDK}")
FIRST_CC = f"the lowest release of slopcc with this version is v0.1.9, commit {cc_old}: record that"
refused(bootstrap("0.1.1", cc_between), f"commit {cc_between}, but {FIRST_CC}")
git("slopcc", "tag", "v0.1.9-rc1", cc_between)
refused(bootstrap("0.1.1", cc_between), f"commit {cc_between}, but {FIRST_CC}")
# A release that did not raise the version: the starting package was signed before it.
cc_same = commit("slopcc", {"README.md": "the same starting package\n"}, "v0.1.11")
refused(bootstrap("0.1.2", cc_same), f"v0.1.10, commit {cc_new}: record that")
# The right one, also with a second release tag, and one whose tag is not annotated.
git("slopcc", "tag", "v0.1.12", cc_new)
passed(bootstrap("0.1.2", cc_new), "in no image: slopcc 0.1.10, slopcc-bootstrap 0.1.2)")
cc_next = commit("slopcc", {manifest: '[package]\nversion = "0.1.3"\n'})
refused(bootstrap("0.1.3", cc_next),
        "slopcc-bootstrap 0.1.3: no release of slopcc, a tag vX.Y.Z, has this version")
git("slopcc", "tag", "v0.1.13")
passed(bootstrap("0.1.3", cc_next), "slopcc-bootstrap 0.1.3)")

# The package of sloplibc is older than the SDK that has it. It must be of the newest release, and
# the SDK must have that release too, as long as it is made from the copy here.
libc_old = commit("sloplibc", {**pins(OLD), "sloplibc/a.c": "fixed\n"}, "v0.1.0")
LIBC = record("sloplibc", "0.1.0", libc_old)
passed(run(VERSIONS, sorted([*GOOD, LIBC])), "in no image: sloplibc 0.1.0)")
commit("sloplibc", {"sloplibc/a.c": "fixed again\n"}, "v0.1.1")
UNCOPIED = "sdk-3: sloplibc is not that of its release 0.1.1"
refused(run(VERSIONS, GOOD), UNCOPIED)
refused(tagged("slopinit-v0.1.1"), UNCOPIED)
refused(run(VERSIONS, sorted([*GOOD, LIBC])), UNCOPIED,
        "sloplibc 0.1.0: 0.1.1 is released, but has no record")
passed(run(VERSIONS, GOOD, "--library", "sloplibc=0.1.0"))
# A program that is built with the release itself does not contain the SDK's.
LIBC_LOCK = {"sloplibc.lock": f"{digest('libc')} {SITE}/sloplibc/releases/download/v0.1.1/"
                              "sloplibc-0.1.1.tar.gz\n"}
status, output = run({"slophello": "0.2.0"}, [record("slophello", "0.2.0", commit(
    "slophello", {**pins(OLD), **LIBC_LOCK}, "v0.2.0"))])
check(status == 1 and UNCOPIED in output and "slophello" not in output, output)
# A main branch that pins the library's commit (D-287). The copy beside the pin counts for nothing.
PINNED = f"{libc_old} {SITE}/sloplibc.git\n"
before = git("slopinux", "rev-parse", "HEAD")
here({"releases/sources.lock": PINNED, "sloplibc/a.c": "an old copy\n"}, NEXT)
passed(run(VERSIONS, GOOD, "--library", "sloplibc=0.1.0"))
git("slopinux", "rm", "--quiet", "-r", "sloplibc")
here({}, NEXT)
passed(run(VERSIONS, GOOD, "--library", "sloplibc=0.1.0"))
here({"releases/sources.lock": PINNED.replace(libc_old, git("sloplibc", "rev-parse", "HEAD"))}, NEXT)
stopped(run(VERSIONS, GOOD, "--library", "sloplibc=0.1.0"),
        "has a newer sloplibc than sdk-3: raise scripts/sdk-version")
here({"releases/sources.lock": PINNED.replace(libc_old, "0" * 40)}, NEXT)
stopped(run(VERSIONS, GOOD, "--library", "sloplibc=0.1.0"), "has a newer sloplibc than sdk-3")
git("slopinux", "reset", "--quiet", "--hard", before)
git("sloplibc", "tag", "--delete", "v0.1.1")
# The same for slopcrypto, which had no release until here.
commit("slopcrypto", {"slopcrypto/b.c": "good\n"}, "v0.1.0")
passed(run(VERSIONS, GOOD))
passed(tagged("slopinit-v0.1.1"))
commit("slopcrypto", {"slopcrypto/b.c": "better\n"}, "v0.1.1")
UNCOPIED_CRYPTO = "sdk-3: slopcrypto is not that of its release 0.1.1"
refused(run(VERSIONS, GOOD), UNCOPIED_CRYPTO)
refused(tagged("slopinit-v0.1.1"), UNCOPIED_CRYPTO)
passed(run(VERSIONS, GOOD, "--library", "slopcrypto=0.1.0"))
stopped(run(VERSIONS, GOOD, "--library", "slopcrypto=0.1.2"), "slopcrypto has no tag v0.1.2")
git("slopcrypto", "tag", "--delete", "v0.1.0", "v0.1.1")

# A new SDK. If it changes nothing that a package contains, its number is no reason to release the
# package again. A fix in slopcrypto is one only for the packages that link it.
QEMU = "# The kernel that QEMU boots\nKERNEL ?= /boot/another\nKERNEL_SHA256 := 0\nCFLAGS := -O2\n"
here({"scripts/toolchain.mk": QEMU, "scripts/sdk-version": "4\n"}, NEXT, "sdk-4")
passed(run(VERSIONS, GOOD), "the libraries of sdk-4")
passed(run({**VERSIONS, "slopnet": "0.1.0"}, sorted([*GOOD, record(
    "slopnet", "0.1.0", commit("slopnet", pins(NEXT_SDK), "v0.1.0"))])))
crypto = here({"slopcrypto/b.c": "fixed\n", "scripts/sdk-version": "5\n"},
              {**NEXT, "slopuser": "0.1.1"}, "sdk-5")
USER = record("slopuser", "0.1.1", crypto, "slopinux")
USER_OLD = record("slopuser", "0.1.1", early, "slopinux")
git("slopinux", "tag", "slopuser-v0.1.1", early)
refused(run({"slopuser": "0.1.1"}, [USER_OLD]), "packages/base.toml of slopinux does not have",
        "slopuser 0.1.1: slopcrypto is not that of sdk-5")
git("slopinux", "tag", "--force", "slopuser-v0.1.1", crypto)
refused(run({**VERSIONS, "slopuser": "0.1.1"}, sorted([*GOOD, USER])),
        "spam 0.1.4: slopcrypto of its sdk-3 is not that of sdk-5")
SDK_5 = f"{digest('sdk 5')} {SITE}/slopinux/releases/download/sdk-5/slopinux-sdk-5.tar.gz"
VERSIONS = {**VERSIONS, "spam": "0.1.5"}
GOOD[2] = SPAM = record("spam", "0.1.5", commit("spam", pins(SDK_5, NEW_TLS), "v0.1.5"))
passed(run({**VERSIONS, "slopuser": "0.1.1"}, sorted([*GOOD, USER])), "the libraries of sdk-5")

# Packages that have a new name (D-279). The record of the old name stays. It counts until there is
# one of the new name, and an image that has the old package is checked as before.
RENAMED = {"stage10-firstboot": "slopsetup", "stage10-install": "slopinstall"}


def renamed(names, version, files):
    """Records of packages with these names, made from a commit with these older files."""
    made_from = here(files, {**NEXT, **dict.fromkeys(names, version)},
                     *(f"{name}-v{version}" for name in names))
    return [record(name, version, made_from, "slopinux") for name in names]


OLD_NAMES = renamed(RENAMED, "0.1.0", {"sloplibc/a.c": "faulty\n", "slopcrypto/b.c": "good\n"})
NO_CRYPTO = renamed(RENAMED, "0.2.0", {"sloplibc/a.c": "fixed\n"})
NEW_NAMES = renamed(RENAMED.values(), "0.1.0", {"slopcrypto/b.c": "fixed\n"})
STALE_NAMES = [f"{name} 0.1.0: sloplibc is not that of sdk-5" for name in RENAMED]
refused(run(VERSIONS, sorted([*GOOD, *OLD_NAMES])), *STALE_NAMES)
refused(run(VERSIONS, sorted([*GOOD, *OLD_NAMES, NEW_NAMES[0]])), STALE_NAMES[1])
ALL_NAMES = sorted([*GOOD, *OLD_NAMES, *NEW_NAMES])
passed(run(VERSIONS, ALL_NAMES), "in no image: slopinstall 0.1.0, slopsetup 0.1.0)")
passed(run({**VERSIONS, **dict.fromkeys(RENAMED.values(), "0.1.0")}, ALL_NAMES), "in no image: none)")
refused(run({**VERSIONS, **dict.fromkeys(RENAMED, "0.1.0")}, ALL_NAMES), *STALE_NAMES)
refused(run({**VERSIONS, "stage10-install": "0.1.1"}, ALL_NAMES),
        "stage10-install 0.1.1: released.txt has no record of the archive")
# The old packages do not link slopcrypto either: a fix in it alone is no reason to report them.
passed(run(VERSIONS, sorted([*GOOD, *NO_CRYPTO])),
       "in no image: stage10-firstboot 0.2.0, stage10-install 0.2.0)")
# Another compiler option changes every program, and nobody may forget the number.
here({"scripts/toolchain.mk": QEMU + "LDFLAGS := -s\n"}, NEXT)
stopped(run(VERSIONS, GOOD), "has a newer scripts/toolchain.mk than sdk-5")
refused(run({"slopinit": "0.1.2"}, [record("slopinit", "0.1.2", here({}, {
    **NEXT, "slopinit": "0.1.2"}, "slopinit-v0.1.2"), "slopinux")], "--sdk", "5"),
        "slopinit 0.1.2: scripts/toolchain.mk is not that of sdk-5")

# A package made here has the tag NAME-vX.Y.Z (D-267). Before it is signed, --tag checks the same
# without a record; a run of it prints the commit, which is what the record has to name.
BOX, SH_TAG = "slopbox-v0.1.0", "slopsh-v0.2.0"
made = here({"scripts/toolchain.mk": QEMU}, {**NEXT, "slopbox": "0.1.0", "slopsh": "0.2.0"})
BOX_HERE = [record("slopbox", "0.1.0", made, "slopinux")]


def both(message):
    """The check of the record and the one before signing must refuse it with this alone."""
    refused(run({"slopbox": "0.1.0"}, BOX_HERE), f"slopbox 0.1.0: {message}")
    refused(tagged(BOX), f"slopbox 0.1.0: {message}")


# No tag, those of another package, of another version and in the form of another repository.
MISSING = f"slopbox 0.1.0: the record says commit {made}, but the tag {BOX} of slopinux is missing"
refused(run({"slopbox": "0.1.0"}, BOX_HERE), MISSING)
for name in ("slopsh-v0.1.0", "slopbox-v0.1.1", "v0.1.0", "slopbox-0.1.0"):
    git("slopinux", "tag", name, made)
    refused(run({"slopbox": "0.1.0"}, BOX_HERE), MISSING)
stopped(tagged(BOX), f"slopinux has no tag {BOX}")
# A light tag, then an annotated one.
for kind in ([], ["--annotate", "--message", "test"]):
    git("slopinux", "tag", "--force", *kind, BOX, made)
    passed(run({"slopbox": "0.1.0"}, BOX_HERE))
    passed(tagged(BOX), f"  {BOX} {made}\n", "the libraries of sdk-5")
# The tag on another commit of main, which has the same version and libraries.
later = here({"README.md": "a later commit\n"}, {**NEXT, "slopbox": "0.1.0"})
git("slopinux", "tag", "--force", BOX, later)
refused(run({"slopbox": "0.1.0"}, BOX_HERE),
        f"says commit {made}, but the tag {BOX} of slopinux is {later}")
# Another version at the commit than in the tag.
refused(run({"slopbox": "0.1.1"}, [record("slopbox", "0.1.1", made, "slopinux")]),
        f"slopbox 0.1.1: packages/base.toml of slopinux does not have this version at {made}")
refused(tagged("slopbox-v0.1.1"), "slopbox 0.1.1: packages/base.toml of slopinux does not have")
# A commit that was never merged, then the same one merged.
git("slopinux", "checkout", "--quiet", "-b", "side")
side = here({"README.md": "not merged\n"}, {**NEXT, "slopbox": "0.1.0"})
git("slopinux", "checkout", "--quiet", "main")
git("slopinux", "tag", "--force", BOX, side)
BOX_HERE = [record("slopbox", "0.1.0", side, "slopinux")]
both(f"commit {side} is not in the history of the main branch of slopinux")
git("slopinux", "merge", "--quiet", "--no-ff", "--message", "test", "side")
passed(run({"slopbox": "0.1.0"}, BOX_HERE))
# Only `main` counts, whatever branch or commit is checked out in the repository. The other branch
# has a tag that is not on main, lacks one that is, and has another SDK number.
git("slopinux", "checkout", "--quiet", "-b", "candidate")
ahead = here({"scripts/sdk-version": "6\n"}, {**NEXT, "slopbox": "0.1.2"}, "slopbox-v0.1.2")
git("slopinux", "checkout", "--quiet", "main")
behind = here({"README.md": "main goes on\n"}, {**NEXT, "slopbox": "0.1.3"}, "slopbox-v0.1.3")
AHEAD = [record("slopbox", "0.1.2", ahead, "slopinux")]
BEHIND = [record("slopbox", "0.1.3", behind, "slopinux")]
NOT_MERGED = f"slopbox 0.1.2: commit {ahead} is not in the history of the main branch of slopinux"
for checkout in (["main"], ["candidate"], ["--detach", "candidate"]):
    git("slopinux", "checkout", "--quiet", *checkout)
    refused(tagged("slopbox-v0.1.2"), NOT_MERGED)
    refused(run({"slopbox": "0.1.2"}, AHEAD), NOT_MERGED)
    passed(tagged("slopbox-v0.1.3"), f"  slopbox-v0.1.3 {behind}\n", "the libraries of sdk-5")
    passed(run({"slopbox": "0.1.3"}, BEHIND), "the libraries of sdk-5")
git("slopinux", "checkout", "--quiet", "main")
git("slopinux", "tag", "--delete", "slopbox-v0.1.2", "slopbox-v0.1.3")
git("slopinux", "branch", "--quiet", "--delete", "--force", "candidate")
here({}, {**NEXT, "slopbox": "0.1.0"})
# A second package made here, which is in no image.
SH_HERE = record("slopsh", "0.2.0", made, "slopinux")
refused(run({"slopbox": "0.1.0"}, [*BOX_HERE, SH_HERE]),
        f"slopsh 0.2.0: the record says commit {made}, but the tag {SH_TAG} of slopinux is "
        "missing")
git("slopinux", "tag", SH_TAG, made)
passed(run({"slopbox": "0.1.0"}, [*BOX_HERE, SH_HERE]), "in no image: slopsh 0.2.0)")
passed(tagged(BOX, SH_TAG), f"  {BOX} {side}\n  {SH_TAG} {made}\n")
# slopcc is not made here any more (D-278).
git("slopinux", "tag", "slopcc-v9.0.0", made)
refused(tagged("slopcc-v9.0.0"),
        "slopcc 9.0.0: packages/base.toml of slopinux does not have this version")
# A library that none of these packages contains, as a misspelt name would be.
refused(tagged(BOX, more=("--library", "slopssl=0.1.1")), "no package contains the library slopssl")
# The libraries are compared before signing too.
git("slopinux", "tag", "--force", "slopinit-v0.1.0", sdk_2)
refused(tagged("slopinit-v0.1.0"), "slopinit 0.1.0: sloplibc is not that of sdk-5")
# A repository of its own has vX.Y.Z, and the other form does not replace it.
own = commit("slopfetch", {"VERSION": "0.1.6\n"}, "slopfetch-v0.1.6")
OWN = [record("slopfetch", "0.1.6", own)]
refused(run({"slopfetch": "0.1.6"}, OWN), "but the tag v0.1.6 of slopfetch is missing")
git("slopfetch", "tag", "v0.1.6")
passed(run({"slopfetch": "0.1.6"}, OWN))
for more, message in ((["--tag", "slopbox"], "not NAME-vX.Y.Z: slopbox"),
                      (["--tag", BOX, "--records-only"], "not allowed with"),
                      (["--tag", BOX, WORK / "disk.lock"], "--tag takes no LOCK")):
    result = subprocess.run([sys.executable, "-B", ROOT / "scripts/released_inputs.py", *more],
                            env=ENV, text=True, capture_output=True)
    check(result.returncode == 2 and message in result.stderr, result.stderr)
git("slopinux", "tag", "--delete", BOX, "slopbox-v0.1.1")
here({}, NEXT)

# The same in a repository of its own (#553), also for the starting package, which has another rule
# for its tag, and for the package of a library: the same tagged commit before and after the merge,
# whatever is checked out there, and without a branch `main`.
SDK_5_LOCK = pins(SDK_5)
MERGED = {"slopinit": "0.1.1"}
for name, repository, version, files in (
        ("slopfetch", "slopfetch", "0.1.7", SDK_5_LOCK), ("slopcc", "slopcc", "0.2.0", SDK_5_LOCK),
        ("slopcc-bootstrap", "slopcc", "0.2.1", {
            **SDK_5_LOCK, manifest: '[package]\nversion = "0.2.1"\n'}),
        ("sloplibc", "sloplibc", "0.1.0", None)):
    git(repository, "checkout", "--quiet", "-b", "side")
    if files is None:  # The release that is there, which is not on main any more.
        unmerged = libc_old
        git(repository, "branch", "--force", "main", f"{libc_old}^")
    else:
        unmerged = commit(repository, {**files, "README.md": f"{name}, not merged\n"},
                          f"v{version}")
    records = sorted([INIT, record(name, version, unmerged, repository)])
    OFF = f"commit {unmerged} is not in the history of the main branch of {repository}"
    for checkout in (["main"], ["side"], ["--detach", "side"]):
        git(repository, "checkout", "--quiet", *checkout)
        if name == "sloplibc":
            for result in (run(MERGED, records), run(MERGED, [INIT]), tagged("slopinit-v0.1.1")):
                stopped(result, f"sloplibc v0.1.0 is no release: {OFF}")
        else:
            refused(run(MERGED, records), f"{name} {version}: {OFF}")
    git(repository, "branch", "--move", "main", "other")
    if name == "sloplibc":
        stopped(run(MERGED, records), "sloplibc v0.1.0 is no release: sloplibc has no branch main")
    else:
        refused(run(MERGED, records), f"{name} {version}: {repository} has no branch main")
    git(repository, "branch", "--move", "other", "main")
    git(repository, "branch", "--force", "main", "side")
    for checkout in (["main"], ["--detach", f"{unmerged}^"]):
        git(repository, "checkout", "--quiet", *checkout)
        passed(run(MERGED, records), f"{name} {version}")
    git(repository, "checkout", "--quiet", "main")
    git(repository, "branch", "--delete", "side")
# A library that a package pins, and with --library another one that is on main.
git("sloptls", "checkout", "--quiet", "-b", "side")
unmerged = commit("sloptls", {"README.md": "not merged\n"}, "v0.1.11")
git("sloptls", "checkout", "--quiet", "main")
stopped(run({"spam": "0.1.5"}, [SPAM]), f"sloptls v0.1.11 is no release: commit {unmerged} is not")
passed(run({"spam": "0.1.5"}, [SPAM], "--library", "sloptls=0.1.10"))
git("sloptls", "merge", "--quiet", "side")
refused(run({"spam": "0.1.5"}, [SPAM]), f"spam 0.1.5: built with {new_tls}, not ")
git("sloptls", "tag", "--delete", "v0.1.11")
# An SDK: the one to compare with, and the one that a package pins.
git("slopinux", "checkout", "--quiet", "-b", "candidate", "sdk-5")
unmerged = here({"README.md": "an SDK that is not merged\n"}, NEXT, "sdk-7")
git("slopinux", "checkout", "--quiet", "main")
SDK_7 = f"{digest('sdk 7')} {SITE}/slopinux/releases/download/sdk-7/slopinux-sdk-7.tar.gz"
SEVEN = record("slopfetch", "0.1.8", commit("slopfetch", pins(SDK_7), "v0.1.8"))
OFF = f"sdk-7: commit {unmerged} is not in the history of the main branch of slopinux"
stopped(run(MERGED, [INIT], "--sdk", "7"), OFF)
refused(run({"slopfetch": "0.1.8"}, [SEVEN]), f"slopfetch 0.1.8: its {OFF}")
git("slopinux", "merge", "--quiet", "--no-ff", "--strategy=ours", "--message", "test", "candidate")
passed(run(MERGED, [INIT], "--sdk", "7"))
passed(run({"slopfetch": "0.1.8"}, [SEVEN]))

# The packages that are not compared with slopcrypto: the build rules here do not link it to them.
# Those of slopcc link it only to the programs of its tests.
components = source_tree.read(ROOT / "releases/sources.lock")
for name in released_inputs.WITHOUT_SLOPCRYPTO & components.keys():
    rules = [ROOT / name / file for file in ("vars.mk", "rules.mk")]
    check(not any("SLOPCRYPTO" in path.read_text() for path in rules), f"{name} links slopcrypto")
# Those that must pin a library: the ones that do.
for name, (pinned, _) in components.items():
    listed = source_tree.git("-C", Path(os.environ["SLOPCC_DOWNLOADS"]) / "sources.git", "ls-tree",
                             "--name-only", pinned).stdout.split()
    libraries = tuple(sorted(file.removesuffix(".lock") for file in listed
                             if file.endswith(".lock") and file != "sdk.lock"))
    check("sdk.lock" in listed and released_inputs.LIBRARIES_OF.get(name, ()) == libraries,
          f"{name} needs the locks of {libraries}")
base = tomllib.loads((ROOT / "packages/base.toml").read_text())
published = {line.split()[0] for line in (ROOT / "packages/released.txt").read_text().splitlines() if line}
check(released_inputs.RENAMED == RENAMED and RENAMED.keys() <= published - base.keys()
      and set(RENAMED.values()) <= base.keys(), "the packages that have a new name")
check({"spam", "slopuser"} <= base.keys() - released_inputs.WITHOUT_SLOPCRYPTO, "spam, slopuser")

# A record that is missing, of another archive or of another commit.
refused(run(VERSIONS, [FETCH, SPAM]), "slopinit 0.1.1: released.txt has no record")
refused(run(VERSIONS, [FETCH.replace(archive("slopfetch", "0.1.4"), digest("another")), INIT, SPAM]),
        f"slopfetch 0.1.4: released.txt has no record of the archive {archive('slopfetch', '0.1.4')}")
refused(run(VERSIONS, [FETCH.replace(fetch_new, fetch_old), INIT, SPAM]),
        f"says commit {fetch_old}, but the tag v0.1.4 of slopfetch is {fetch_new}")
refused(run({"slopfetch": "0.1.5"}, [record("slopfetch", "0.1.5", fetch_new)]),
        "the tag v0.1.5 of slopfetch is missing")
# Any other failure of a fetch is not taken for a missing tag. Here there is no such repository.
stopped(run({"slopbox": "0.1.0"}, [record("slopbox", "0.1.0", fetch_new)]),
        f"cannot read {WORK}/slopbox: fatal: ")
refused(run({"slopinit": "0.1.1"}, [record("slopinit", "0.1.1", "0" * 40, "slopinux")]),
        f"slopinit 0.1.1: slopinux has no commit {'0' * 40}")
other = commit("slopgfx", {"README.md": "no locks\n"}, "v0.1.0")
refused(run({"slopgfx": "0.1.0"}, [record("slopgfx", "0.1.0", other)]),
        "slopgfx 0.1.0: its commit has no sdk.lock")
# A stale slopbox whose line names a good release of another repository, or a commit here.
good = commit("slopsh", pins(NEW), "v0.1.0")
commit("slopbox", pins(OLD), "v0.1.0")
stopped(run({"slopbox": "0.1.0"}, [record("slopbox", "0.1.0", good, "slopsh")]),
        "slopbox 0.1.0 cannot be from slopsh, only from slopbox or slopinux")
git("slopinux", "tag", "slopbox-v0.1.0", early)
git("slopinux", "tag", "--force", "slopinit-v0.1.2", early)
refused(run({"slopbox": "0.1.0"}, [record("slopbox", "0.1.0", early, "slopinux")]),
        "slopbox 0.1.0: packages/base.toml of slopinux does not have this version")
refused(run({"slopinit": "0.1.2"}, [record("slopinit", "0.1.2", early, "slopinux")]),
        "slopinit 0.1.2: packages/base.toml of slopinux does not have this version")
# The right address with a SHA-256 that no build could have accepted.
commit("slopbox", pins(NEW.replace(digest("sdk 3"), digest("sdk 2"))), "v0.1.1")
box = record("slopbox", "0.1.1", git("slopbox", "rev-parse", "HEAD"))
refused(run({"slopbox": "0.1.1", "slopfetch": "0.1.4"}, [box, FETCH]),
        "slopfetch 0.1.4: sdk.lock has another SHA-256 than that of slopbox 0.1.1")

# A lock is read the same way here and by the Makefile of a component's repository (#551), which
# gets an archive that lies in build/ under the name that it would look for.
COMPONENT_MK = b"all release:\n\t@echo built $@\n"
with tarfile.open(WORK / "sdk.tar.gz", "w:gz") as made_sdk:
    member = tarfile.TarInfo("sdk/component.mk")
    member.size = len(COMPONENT_MK)
    made_sdk.addfile(member, io.BytesIO(COMPONENT_MK))
SDK_SUM = hashlib.sha256((WORK / "sdk.tar.gz").read_bytes()).hexdigest()
SDK_URL = f"{SITE}/slopinux/releases/download/sdk-5/slopinux-sdk-5.tar.gz"
MAKEFILE = (ROOT / "scripts/component-repository/Makefile").read_text()
MAKE_ENV = {name: value for name, value in ENV.items()
            if name not in ("BUILD", "MAKEFLAGS", "MFLAGS", "MAKELEVEL")}


def run_make(directory, *arguments):
    result = subprocess.run(["make", *arguments], cwd=directory, env=MAKE_ENV, text=True,
                            errors="replace", stdout=subprocess.PIPE, stderr=subprocess.STDOUT)
    return result.returncode == 0, result.stdout


def builds(text):
    """(whether make unpacks the SDK that this sdk.lock pins, its output). It must say the same
    about an SDK that is unpacked already, by a Makefile that did not look at the form."""
    directory = WORK / "component"
    shutil.rmtree(directory, ignore_errors=True)
    (directory / "build").mkdir(parents=True)
    (directory / "Makefile").write_text(MAKEFILE.replace("@COMPONENT@", "slopnet").replace(
        "@GENERATED@", "").replace("@PINS@", " sdk.lock"))
    (directory / "sdk.lock").write_bytes(text)
    # What the shell's read makes of the first line, also if there is more in it than a URL.
    fields = text.split(b"\n")[0].replace(b"\0", b"").split(None, 1)
    name = os.fsdecode(fields[1].strip(b" \t").rpartition(b"/")[2]) if len(fields) == 2 else ""
    shutil.copy(WORK / "sdk.tar.gz", directory / "build" / (name or "none"))
    good, output = run_make(directory, "sdk/component.mk")
    unpacked = (directory / "sdk/component.mk").exists()
    check(unpacked == good, output)
    (directory / "sdk").mkdir(exist_ok=True)
    (directory / "sdk/component.mk").write_bytes(COMPONENT_MK)
    (directory / "sdk/.unpacked").write_bytes(text)
    for target in ("all", "release"):
        used, again = run_make(directory, target)
        check(used == good and (f"built {target}" if good else ONE_LINE) in again,
              f"make {target} with the lock {text!r} and an unpacked SDK: {again}")
        check((directory / "sdk/.unpacked").read_bytes() == text, "make changed the unpacked SDK")
    # -n only prints: whoever has such a lock must still be able to clean.
    usable, again = run_make(directory, "-n", "clean")
    check(usable, f"make clean with the lock {text!r}: {again}")
    return unpacked, output


def locked_with(number_of_case, text):
    """The check of a slopnet that was released with this sdk.lock."""
    (WORK / "slopnet/sdk.lock").write_bytes(text)
    git("slopnet", "add", "--all")
    git("slopnet", "commit", "--quiet", "--allow-empty", "--message", "test")
    version = f"0.2.{number_of_case}"
    git("slopnet", "tag", f"v{version}")
    return version, run({"slopnet": version}, [record(
        "slopnet", version, git("slopnet", "rev-parse", "HEAD"))])


ONE_LINE = "sdk.lock is not one line with a SHA-256 and an https address"
GOOD_LOCKS = [f"{SDK_SUM}{between}{SDK_URL}{end}" for between, end in (
    (" ", "\n"), ("  ", "\n"), ("\t", "\n"), (" \t ", "\n"), (" ", ""))]
BAD_LOCKS = [f"{SDK_SUM} {SDK_URL} extra\n", f"{SDK_SUM} {SDK_URL}\textra\n",
             f"{SDK_SUM} {SDK_URL}\n{SDK_SUM} {SDK_URL}\n", f"{SDK_SUM} {SDK_URL}\n# comment\n",
             f"{SDK_SUM} {SDK_URL}\n\n", f"\n{SDK_SUM} {SDK_URL}\n",
             f" {SDK_SUM} {SDK_URL}\n", f"{SDK_SUM} {SDK_URL} \n", f"{SDK_SUM} {SDK_URL}\r\n",
             f"{SDK_SUM} {SDK_URL}\0\n", f"{SDK_SUM} {SDK_URL}\0extra\n",
             f"{SDK_SUM.upper()} {SDK_URL}\n", f"{SDK_SUM[:63]} {SDK_URL}\n",
             f"{SDK_SUM}0 {SDK_URL}\n", f"{'g' * 64} {SDK_URL}\n",
             f"{SDK_SUM} {SDK_URL.replace('https', 'http')}\n",
             f"{SDK_SUM} {SDK_URL.replace('slopinux/', 'slopin\u00fcx/')}\n",
             f"{SDK_SUM}{SDK_URL}\n", f"{SDK_SUM}\n", ""]
check(SDK_SUM.upper() != SDK_SUM, "a digest with a letter")
for case, text in enumerate((*GOOD_LOCKS, *BAD_LOCKS)):
    unpacked, output = builds(text.encode())
    version, result = locked_with(case, text.encode())
    if text in GOOD_LOCKS:
        check(unpacked, f"make refuses the lock {text!r}: {output}")
        passed(result, f"  {SDK_SUM} {SDK_URL}\n")
    else:
        check(not unpacked and ONE_LINE in output, f"make accepts the lock {text!r}: {output}")
        refused(result, f"slopnet {version}: {ONE_LINE}")
# The same URL with two digests, whatever is between the two. The same digest is no difference.
two = commit("slopgfx", {"sdk.lock": f"{SDK_SUM}\t{SDK_URL}\n"}, "v0.2.0")
three = commit("slopgfx", {"sdk.lock": f"{digest('another')}  {SDK_URL}\n"}, "v0.3.0")
NET = record("slopnet", "0.2.0", git("slopnet", "rev-parse", "v0.2.0"))
passed(run({"slopgfx": "0.2.0", "slopnet": "0.2.0"}, [record("slopgfx", "0.2.0", two), NET]))
refused(run({"slopgfx": "0.3.0", "slopnet": "0.2.0"}, [record("slopgfx", "0.3.0", three), NET]),
        "slopnet 0.2.0: sdk.lock has another SHA-256 than that of slopgfx 0.3.0")

# A library that has no release, and one that nobody has.
refused(run(VERSIONS, GOOD, "--library", "slopssl=0.1.1"), "no package contains the library slopssl")
git("sloptls", "tag", "--delete", "v0.1.9", "v0.1.10")
refused(run(VERSIONS, GOOD), f"spam 0.1.5: built with {new_tls}, but sloptls has no release")
# Nor is one that --library names, also for a spam made here. It passed, because the address in
# sloptls.lock is the right one.
for records in (GOOD, [FETCH, INIT, SPAM_HERE]):
    stopped(run({key.split()[0]: key.split()[1] for key in records}, records,
                "--library", "sloptls=0.1.10"), "sloptls has no tag v0.1.10")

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
