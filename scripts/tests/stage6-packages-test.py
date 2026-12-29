#!/usr/bin/env python3
"""The Stage 6 root image built from installed packages (D-237).

Packs all packages of packages/base.toml (D-245), publishes them to a repository made here
with keys made here, installs them, builds the image from the installed profile and
requires it to be byte for byte the normal image (IMAGE). Then, for the packages with
programs of the image, every missing package and every installed program with a changed
byte, and also a changed stored archive and a changed archive in the repository, must each
stop the build, name the problem and leave the previous image alone, although build/bin has
every program. A valid package with another program must end up in the image, which shows
that the profile is what the build reads. If the profile changes during the build, there is no
image, because its report could name another version than the one in the image (D-251).

Everything is below BUILD/test/stage6-packages.
"""
import hashlib
import json
import os
from pathlib import Path
import shutil
import sys
import time

from package_repository import PACKER, Repository, move_passwd, run

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "scripts"))
import base_packages

# Without slopbase, which needs the others and could not stay when one is removed (D-284).
PACKAGES = {name: package["programs"] for name, package in base_packages.EVERY.items()
            if package["programs"]}
IN_IMAGE = (  # the packages with programs of the Stage 6 image
    "slopinit", "slopctl", "sloplogd", "sloplog", "slopbox", "slopsh", "slopuser",
    "test-journal-record", "test-crash-writer")
BUILD = Path(os.environ.get("BUILD", ROOT / "build")).resolve()
IMAGE = Path(os.environ.get("IMAGE", BUILD / "stage6-root.img")).resolve()
BIN = BUILD / "bin"
SPAM = BIN / "spam"

scratch = BUILD / "test/stage6-packages"
image = scratch / "stage6-root.img"
checks = 0


def check(ok, what):
    global checks
    checks += 1
    if not ok:
        raise AssertionError(what)


def build(state, output=image, fails=False, spam=SPAM):
    return run([sys.executable, "scripts/stage10.py", "stage6", "--installed", spam, state,
                output, scratch / "tree"], scratch, fails=fails)


def digest(path):
    with open(path, "rb") as file:
        return hashlib.file_digest(file, "sha256").hexdigest()


def flip(path):
    """Change one byte in the middle of a file; returns what undoes it."""
    data = path.read_bytes()
    middle = len(data) // 2
    path.write_bytes(data[:middle] + bytes([data[middle] ^ 1]) + data[middle + 1:])
    return lambda: path.write_bytes(data)


def refused(state, *expected, spam=SPAM):
    """The build stops, says why, and the previous image is the same untouched file."""
    before = os.stat(image)
    error = build(state, fails=True, spam=spam)
    for text in expected:
        check(text in error, f"the error does not say {text!r}:\n{error}")
    after = os.stat(image)
    check((before.st_ino, before.st_mtime_ns, before.st_ctime_ns)
          == (after.st_ino, after.st_mtime_ns, after.st_ctime_ns), "the image was touched")
    check(digest(image) == normal, "the previous image changed")


def test():
    repository = Repository(scratch, SPAM, "stage6")
    spam = repository.spam

    def client(name):
        state = scratch / name
        spam("repo", "add", "stage6", repository.path, "--root-sha256", repository.fingerprint,
             "--root", state)
        return state

    trees = []
    for name in PACKAGES:
        trees.append(scratch / "trees" / name)
        base_packages.write(trees[-1], name, BIN, "1.0.0")
    repository.publish(*trees)
    state = client("state")
    for name in PACKAGES:
        spam("install", name, "--root", state)
    installed = {p["name"] for p in json.loads(spam("list", "--json", "--root", state))}
    check(installed == set(PACKAGES), f"installed: {installed}")

    build(state)
    check(digest(image) == normal, f"the image from packages differs from {IMAGE}")

    active = state / "profiles/default/current/tree"
    for name in IN_IMAGE:
        places = PACKAGES[name]
        spam("remove", name, "--root", state)
        check(all((BIN / Path(p).name).is_file() for p in places),
              f"{BIN} lacks a program of {name}")
        refused(state, f"missing binary: {active.resolve() / places[0]}")
        spam("install", name, "--root", state)
    for name in IN_IMAGE:
        for place in PACKAGES[name]:
            stored = (active / place).resolve()
            restore = flip(stored)
            refused(state, str(stored), "are not intact")
            restore()
    archive = (active / "bin/slopsh").resolve().parents[2] / "package.slpkg"
    restore = flip(archive)
    refused(state, str(archive), "are not intact")
    restore()
    build(state)
    check(digest(image) == normal, "the image differs after everything was put back")

    # An archive changed in the repository is not installed, so its programs are missing.
    published = repository.path / "packages" / f"{digest(archive)}.slpkg"
    restore = flip(published)
    other = client("state-changed")
    for name in IN_IMAGE:
        spam("install", name, "--root", other, fails=name == "slopsh")
    tree = (other / "profiles/default/current/tree").resolve()
    refused(other, f"missing binary: {tree}/bin/slopsh")
    restore()

    # Another program in a valid package reaches the image.
    base_packages.write(scratch / "changed", "test-crash-writer", BIN, "2.0.0")
    shutil.copy(BIN / "slophello", scratch / "changed/payload/bin/test-crash-writer")
    repository.publish(scratch / "changed")
    spam("repo", "update", "--root", state)
    spam("install", "test-crash-writer@2.0.0", "--root", state)
    changed = scratch / "changed.img"
    build(state, changed)
    check(digest(changed) != normal, "the image ignores the installed programs")
    run(["debugfs", "-R", f"dump /bin/test-crash-writer {scratch / 'dumped'}", changed],
        scratch)
    check(digest(scratch / "dumped") == digest(BIN / "slophello"),
          "the image does not hold the installed program")

    # Another version of the package with this program becomes the default one during the build:
    # after `list` gave the versions, before it and back afterwards, or when the files are copied
    # already.
    name = next(name for name in PACKAGES if "bin/test-crash-writer" in PACKAGES[name])
    spam("install", f"{name}@1.0.0", "--root", state)
    spam("rollback", "--root", state)
    spam("rollback", "--root", state)  # 1.0.0 again
    wrapper = scratch / "spam"
    for when, before, after in (("list", "", f"install {name}@2.0.0"),
                                ("list", f"install {name}@2.0.0", "rollback"),
                                ("owns", "", f"install {name}@2.0.0"),
                                ("check", f"install {name}@2.0.0", "")):
        old, new = (f"'{SPAM}' {command} --root '{state}' >/dev/null || exit 9" if command else ":"
                    for command in (before, after))
        wrapper.write_text(f"#!/bin/sh\n[ $1 = {when} ] || exec '{SPAM}' \"$@\"\n{old}\n"
                           f"'{SPAM}' \"$@\" || exit\n{new}\n")
        wrapper.chmod(0o755)
        refused(state, f"the packages in {state} changed during the build", spam=wrapper)
        if after != "rollback":
            spam("rollback", "--root", state)
        version, = (p["version"] for p in json.loads(spam("list", "--json", "--root", state))
                    if p["name"] == name and p["default"])
        check(version == "1.0.0", f"the wrapper left {version}")
    build(state)
    check(digest(image) == normal, "the image differs after the changes of the profile")

    # Two valid packages, of which another one than packages/base.toml says has passwd, the program
    # that the image makes set-user-ID.
    repository.publish(*move_passwd(scratch / "moved", BIN, base_packages.write))
    moved = client("state-moved")
    for name in IN_IMAGE:
        spam("install", name, "--root", moved)
    spam("check", "--root", moved)
    check(json.loads(spam("owns", "libexec/passwd", "--json", "--root", moved)) == ["sloplog"],
          "passwd did not move")
    refused(moved, "libexec/passwd is from the package sloplog, but packages/base.toml has it in "
                   "slopuser")


if scratch.exists():
    shutil.rmtree(scratch)
os.umask(0o022)
scratch.mkdir(parents=True)
normal = digest(IMAGE)
reports = BUILD / "reports"
reports.mkdir(parents=True, exist_ok=True)
stamp = time.strftime("%Y%m%dT%H%M%SZ", time.gmtime())
report = reports / f"stage6-packages-{stamp}-{os.getpid()}.txt"
packer = "uid 65534 (this run is root)" if PACKER else "this user"
try:
    test()
except BaseException as error:
    report.write_text(f"test: stage6-packages\nresult: FAIL\nchecks: {checks}\nerror: {error}\n")
    raise
report.write_text(f"test: stage6-packages\nresult: PASS\nchecks: {checks}\n"
                  f"image sha256: {normal}\npacked by: {packer}\n")
for leftover in (image, scratch / "changed.img"):
    leftover.unlink()
print(f"stage6-packages-test: PASS ({checks} checks); packed by {packer}; report: {report}")
