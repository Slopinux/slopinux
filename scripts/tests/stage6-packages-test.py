#!/usr/bin/env python3
"""The Stage 6 root image built from installed packages (D-237).

Packs the programs of the image into six packages, publishes them to a repository made
here with keys made here, installs them, builds the image from the installed profile and
requires it to be byte for byte the normal image (IMAGE). Then every missing package,
every installed program with a changed byte, a changed stored archive and a changed
archive in the repository must each stop the build, name the problem and leave the
previous image alone, although build/bin has every program. A valid package with another
program must end up in the image, which shows that the profile is what the build reads.

Everything is below BUILD/test/stage6-packages.
"""
import hashlib
import json
import os
from pathlib import Path
import shutil
import subprocess
import time

ROOT = Path(__file__).resolve().parents[2]
BUILD = Path(os.environ.get("BUILD", ROOT / "build")).resolve()
IMAGE = Path(os.environ.get("IMAGE", BUILD / "stage6-root.img")).resolve()
CONFIG = os.environ.get("CONFIG", "config/slop/services-stage6")
OVERLAY = os.environ.get("OVERLAY", "config/slop/stage6-overlay")
BIN = BUILD / "bin"
SPAM = BIN / "spam"
PACKAGES = {
    "slopinit": ("slopinit", "slopctl"),
    "sloplog": ("sloplogd", "sloplog"),
    "slopbox": ("slopbox",),
    "slopsh": ("slopsh",),
    "slopuser": ("getty", "login", "passwd", "slopuser"),
    "stage6-tests": ("stage6-journal-record", "stage6-crash-writer"),
}
METADATA = """[package]
name = "{name}"
version = "{version}"
description = "Stage 6 image test package"
license = "MIT"
maintainer = "The Slopinux contributors"
architecture = ["x86_64"]

[dependencies]
runtime = []
build = []
optional = []
"""
ROLES = ("root", "targets", "snapshot", "timestamp")
EXPIRES = time.strftime("%Y-%m-%dT%H:%M:%SZ", time.gmtime(time.time() + 30 * 86400))

scratch = BUILD / "test/stage6-packages"
keys = scratch / "keys"
packing = scratch / "packing"
repository = scratch / "repository"
image = scratch / "stage6-root.img"
checks = 0
# spam package refuses root (D-112), and CI also runs this suite as root: there only the
# packing runs as this user. Group 0 lets it pass a /root that others may not enter.
PACKER = {"user": 65534, "group": 0, "extra_groups": []} if os.geteuid() == 0 else {}


def check(ok, what):
    global checks
    checks += 1
    if not ok:
        raise AssertionError(what)


def run(command, *, fails=False, **options):
    result = subprocess.run([str(c) for c in command], cwd=ROOT, text=True, timeout=120,
                            env=dict(os.environ, HOME=str(scratch)), stdout=subprocess.PIPE,
                            stderr=subprocess.PIPE, **options)
    check((result.returncode != 0) == fails,
          f"{command}: exit {result.returncode}\n{result.stdout}{result.stderr}")
    return result.stderr if fails else result.stdout


def spam(*args, **options):
    return run([SPAM, *args], **options)


def own(path, uid):
    if PACKER:
        for item in (path, *path.rglob("*")):
            os.chown(item, uid, 0, follow_symlinks=False)


def pack(version, packages):
    """{name: {program: file}} as signed archives, made by an ordinary user."""
    for name, programs in packages.items():
        tree = packing / f"{name}-{version}"
        (tree / "payload/bin").mkdir(parents=True)
        (tree / "package.toml").write_text(METADATA.format(name=name, version=version))
        for program, source in programs.items():
            shutil.copyfile(source, tree / "payload/bin" / program)
            (tree / "payload/bin" / program).chmod(0o755)
    own(packing, 65534)
    if not (packing / "key").exists():
        spam("key", "generate", packing / "key", **PACKER)
    archives = [json.loads(spam("package", packing / f"{name}-{version}", "--sign-key",
                                packing / "key", "--output", packing, "--json",
                                **PACKER))["package"] for name in packages]
    own(packing, 0)
    return archives


def create():
    keys.mkdir(mode=0o700)
    command = ["repo", "create", repository, "--name", "stage6", "--json"]
    for role in ROLES:
        spam("key", "generate", keys / role)
        command += ["--role-key", f"{role}={keys / role}.pub", "--expires",
                    f"{role}={EXPIRES}", "--signing-key", keys / role]
    return json.loads(spam(*command))["root_sha256"]


def publish(fingerprint, archives):
    command = ["repo", "publish", repository, *archives, "--root-sha256", fingerprint,
               "--publisher-key", packing / "key.pub"]
    for role in ROLES[1:]:
        command += ["--expires", f"{role}={EXPIRES}", "--signing-key", keys / role]
    spam(*command)


def client(name, fingerprint):
    state = scratch / name
    spam("repo", "add", "stage6", repository, "--root-sha256", fingerprint, "--root", state)
    return state


def build(state, output=image, **options):
    return run(["scripts/make-stage6-root-image.sh", "--installed", SPAM, state, CONFIG,
                OVERLAY, output, scratch / "tree"], **options)


def digest(path):
    with open(path, "rb") as file:
        return hashlib.file_digest(file, "sha256").hexdigest()


def flip(path):
    """Change one byte in the middle of a file; returns what undoes it."""
    data = path.read_bytes()
    middle = len(data) // 2
    path.write_bytes(data[:middle] + bytes([data[middle] ^ 1]) + data[middle + 1:])
    return lambda: path.write_bytes(data)


def refused(state, *expected):
    """The build stops, says why, and the previous image is the same untouched file."""
    before = os.stat(image)
    error = build(state, fails=True)
    for text in expected:
        check(text in error, f"the error does not say {text!r}:\n{error}")
    after = os.stat(image)
    check((before.st_ino, before.st_mtime_ns, before.st_ctime_ns)
          == (after.st_ino, after.st_mtime_ns, after.st_ctime_ns), "the image was touched")
    check(digest(image) == normal, "the previous image changed")


def test():
    fingerprint = create()
    programs = {name: {p: BIN / p for p in names} for name, names in PACKAGES.items()}
    publish(fingerprint, pack("1.0.0", programs))
    state = client("state", fingerprint)
    for name in PACKAGES:
        spam("install", name, "--root", state)
    installed = {p["name"] for p in json.loads(spam("list", "--json", "--root", state))}
    check(installed == set(PACKAGES), f"installed: {installed}")

    build(state)
    check(digest(image) == normal, f"the image from packages differs from {IMAGE}")

    active = state / "profiles/default/current/tree/bin"
    for name, names in PACKAGES.items():
        spam("remove", name, "--root", state)
        check(all((BIN / p).is_file() for p in names), f"{BIN} lacks a program of {name}")
        refused(state, f"missing binary: {active / names[0]}")
        spam("install", name, "--root", state)
    for name, names in PACKAGES.items():
        for program in names:
            stored = (active / program).resolve()
            restore = flip(stored)
            refused(state, str(stored), "are not intact")
            restore()
    archive = (active / "slopsh").resolve().parents[2] / "package.slpkg"
    restore = flip(archive)
    refused(state, str(archive), "are not intact")
    restore()
    build(state)
    check(digest(image) == normal, "the image differs after everything was put back")

    # An archive changed in the repository is not installed, so its programs are missing.
    published = repository / "packages" / f"{digest(archive)}.slpkg"
    restore = flip(published)
    other = client("state-changed", fingerprint)
    for name in PACKAGES:
        spam("install", name, "--root", other, fails=name == "slopsh")
    refused(other, f"missing binary: {other}/profiles/default/current/tree/bin/slopsh")
    restore()

    # Another program in a valid package reaches the image.
    publish(fingerprint, pack("2.0.0", {"stage6-tests": {
        "stage6-journal-record": BIN / "stage6-journal-record",
        "stage6-crash-writer": BIN / "slophello"}}))
    spam("repo", "update", "--root", state)
    spam("install", "stage6-tests@2.0.0", "--root", state)
    changed = scratch / "changed.img"
    build(state, changed)
    check(digest(changed) != normal, "the image ignores the installed programs")
    run(["debugfs", "-R", f"dump /bin/stage6-crash-writer {scratch / 'dumped'}", changed])
    check(digest(scratch / "dumped") == digest(BIN / "slophello"),
          "the image does not hold the installed program")


if scratch.exists():
    shutil.rmtree(scratch)
os.umask(0o022)
packing.mkdir(parents=True)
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
