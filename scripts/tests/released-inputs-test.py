#!/usr/bin/env python3
"""Tests for scripts/released_inputs.py (D-259), with small repositories made here.

usage: released-inputs-test.py

The two cases it is there for: only the lock on main has the new SDK while the image still
has the old program, and the SDK is new but the release pins an old sloptls. Each must be
reported although every sdk.lock on main is right. Then the packages that Slopinux/slopinux
itself releases, and everything about the records and arguments that must not pass.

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


OLD, NEW = digest("sdk 2"), digest("sdk 3")
OLD_TLS, NEW_TLS = digest("sloptls 0.1.0"), digest("sloptls 0.1.1")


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
    site = "https://sdk.invalid"
    return {"sdk.lock": f"{sdk} {site}/sdk.tar.gz\n",
            **({"sloptls.lock": f"{tls} {site}/sloptls.tar.gz\n"} if tls else {})}


def archive(name, version):
    return digest(f"{name}-{version}.slpkg")


def run(versions, records, *more, sdk=NEW, libraries=(f"sloptls={NEW_TLS}",)):
    """The check of an image that has these versions of the packages."""
    lock, listed = WORK / "disk.lock", WORK / "released.txt"
    lock.write_text(locked_image.render("disk", {
        "tool python": "3.14.0 -", "repository core": f"- {digest('root')}",
        **{f"package {name}": f"{version} {archive(name, version)}"
           for name, version in versions.items()}}))
    listed.write_text("# comment\n" + "".join(f"{line}\n" for line in records))
    result = subprocess.run(
        [sys.executable, "-B", ROOT / "scripts/released_inputs.py", lock, "--sdk", sdk,
         "--sdk-commit", SDK_COMMIT, "--records", listed, "--repositories", WORK,
         *(word for text in libraries for word in ("--library", text)), *more],
        env=ENV, text=True, stdout=subprocess.PIPE, stderr=subprocess.STDOUT)
    return result.returncode, result.stdout


def refused(result, *messages):
    """It must fail with exactly these lines after the first, in this order."""
    status, output = result
    lines = [line for line in output.splitlines() if line.startswith("  ")]
    check(status == 1 and len(lines) == len(messages)
          and all(message in line for message, line in zip(messages, lines)), output)


def record(name, version, commit_id, repository=None):
    return f"{name} {version} {archive(name, version)} {repository or name} {commit_id}"


shutil.rmtree(WORK, ignore_errors=True)
WORK.mkdir(parents=True)

# Before the fix in sloplibc everything is released once, with the old SDK and sloptls.
here_old = commit("slopinux", {"sloplibc/a.c": "faulty\n", "slopcrypto/b.c": "good\n",
                               "sloptls/c.rs": "faulty\n"})
fetch_old = commit("slopfetch", pins(OLD), "v0.1.3")
spam_old = commit("spam", pins(OLD, OLD_TLS), "v0.1.0")
SDK_COMMIT = here_old
OLD_VERSIONS = {"slopfetch": "0.1.3", "slopinit": "0.1.0", "spam": "0.1.0"}
OLD_RECORDS = [record("slopfetch", "0.1.3", fetch_old),
               record("slopinit", "0.1.0", here_old, "slopinux"),
               record("spam", "0.1.0", spam_old)]
status, output = run(OLD_VERSIONS, OLD_RECORDS, sdk=OLD, libraries=[f"sloptls={OLD_TLS}"])
check(status == 0 and "PASS (3 packages)" in output, output)

# The fix. Only the locks on main follow: what main says is right, and nothing is released.
SDK_COMMIT = commit("slopinux", {"sloplibc/a.c": "fixed\n"})
commit("slopfetch", pins(NEW))
commit("spam", pins(NEW, NEW_TLS))
for name in ("slopfetch", "spam"):
    check(git(name, "show", "main:sdk.lock").startswith(NEW), "main has the new SDK")
refused(run(OLD_VERSIONS, OLD_RECORDS), f"slopfetch 0.1.3: built with sdk {OLD}, not {NEW}",
        "slopinit 0.1.0: sloplibc/ is not that of the SDK",
        f"spam 0.1.0: built with sdk {OLD}, not {NEW}",
        f"spam 0.1.0: built with sloptls {OLD_TLS}, not {NEW_TLS}")

# All are released again, spam from a commit that has the new SDK but the old sloptls.
fetch_new = commit("slopfetch", {"VERSION": "0.1.4\n"}, "v0.1.4")
spam_stale = commit("spam", pins(NEW, OLD_TLS), "v0.1.1")
VERSIONS = {"slopfetch": "0.1.4", "slopinit": "0.1.1", "spam": "0.1.1"}
FETCH = record("slopfetch", "0.1.4", fetch_new)
INIT = record("slopinit", "0.1.1", SDK_COMMIT, "slopinux")
STALE = record("spam", "0.1.1", spam_stale)
refused(run(VERSIONS, [FETCH, INIT, STALE]),
        f"spam 0.1.1: built with sloptls {OLD_TLS}, not {NEW_TLS}")

VERSIONS["spam"] = "0.1.2"
SPAM = record("spam", "0.1.2", commit("spam", pins(NEW, NEW_TLS), "v0.1.2"))
GOOD = [FETCH, INIT, SPAM]
status, output = run(VERSIONS, GOOD)
check(status == 0 and "PASS (3 packages)" in output, output)
# Records of older releases stay, and a second image counts.
status, output = run(VERSIONS, sorted([*OLD_RECORDS, STALE, *GOOD]), WORK / "disk.lock")
check(status == 0, output)

# spam and sloptls as long as both are in Slopinux/slopinux. A change in slopcrypto counts for all.
moved = commit("slopinux", {"sloptls/c.rs": "changed later\n"})
refused(run({"slopinit": "0.1.1", "spam": "0.1.2"},
            [record("slopinit", "0.1.1", moved, "slopinux"),
             record("spam", "0.1.2", moved, "slopinux")], libraries=[]),
        "spam 0.1.2: sloptls/ is not that of the SDK")
moved = commit("slopinux", {"slopcrypto/b.c": "changed later\n"})
refused(run({"slopinit": "0.1.1"}, [record("slopinit", "0.1.1", moved, "slopinux")], libraries=[]),
        "slopinit 0.1.1: slopcrypto/ is not that of the SDK")

# A record that is missing, of another archive or of another commit.
refused(run(VERSIONS, [FETCH, SPAM]), "slopinit 0.1.1: released.txt has no record")
refused(run(VERSIONS, [FETCH.replace(archive("slopfetch", "0.1.4"), digest("another")), INIT, SPAM]),
        f"slopfetch 0.1.4: released.txt has no record of the archive {archive('slopfetch', '0.1.4')}")
refused(run(VERSIONS, [FETCH.replace(fetch_new, fetch_old), INIT, SPAM]),
        f"says commit {fetch_old}, but the tag v0.1.4 of slopfetch is {fetch_new}")
refused(run({"slopfetch": "0.1.5"}, [record("slopfetch", "0.1.5", fetch_new)], libraries=[]),
        "the tag v0.1.5 of slopfetch is missing")
refused(run({"slopbox": "0.1.0"}, [record("slopbox", "0.1.0", fetch_new)], libraries=[]),
        "the tag v0.1.0 of slopbox is missing")
refused(run({"slopinit": "0.1.1"}, [record("slopinit", "0.1.1", "0" * 40, "slopinux")],
            libraries=[]), f"slopinit 0.1.1: slopinux has no commit {'0' * 40}")
other = commit("slophello", {"README.md": "no locks\n"}, "v0.1.0")
refused(run({"slophello": "0.1.0"}, [record("slophello", "0.1.0", other)], libraries=[]),
        "slophello 0.1.0: its commit has no sdk.lock")

# A library that nobody said the right version of, and one that nobody has.
refused(run(VERSIONS, GOOD, libraries=[]), "spam 0.1.2: it pins sloptls: say with --library")
refused(run(VERSIONS, GOOD, libraries=[f"sloptls={NEW_TLS}", f"slopssl={NEW_TLS}"]),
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
for more in (["--library", "sloptls"], ["--library", f"sdk={NEW}"], ["--sdk", "3"],
             ["--sdk-commit", "main"]):
    status, output = run(VERSIONS, GOOD, *more)
    check(status == 2 and "error: argument" in output, output)
(WORK / "released.txt").unlink()
status, output = subprocess.getstatusoutput(
    f"{sys.executable} -B {ROOT}/scripts/released_inputs.py {WORK}/disk.lock --sdk {NEW} "
    f"--sdk-commit {SDK_COMMIT} --records {WORK}/released.txt --repositories {WORK}")
check(status == 1 and "cannot read the records" in output, output)
print(f"released-inputs-test: PASS ({checks} checks)")
