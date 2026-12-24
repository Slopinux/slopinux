"""The packages of the Stage 6 programs and a signed repository with keys made for one test
(stage6-packages-test.py, stage6-packages-boot-test.py)."""
import json
import os
from pathlib import Path
import shutil
import subprocess
import sys
import time

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "scripts"))
import release

PACKAGES = {
    "slopinit": ("slopinit", "slopctl"),
    "sloplog": ("sloplogd", "sloplog"),
    "slopbox": ("slopbox",),
    "slopsh": ("slopsh",),
    "slopuser": ("getty", "login", "login-verify", "passwd", "slopuser"),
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
# spam package refuses root (D-112), and CI also runs the suites as root: there only the
# packing runs as this user. Group 0 lets it pass a /root that others may not enter.
PACKER = {"user": 65534, "group": 0, "extra_groups": []} if os.geteuid() == 0 else {}


def place(program):
    """Where a program is in its package (D-243)."""
    return "libexec/passwd" if program == "passwd" else f"bin/{program}"


def write_package(tree, name, version, programs):
    """A tree for `spam package` with {program: file}."""
    release.write_tree(tree, METADATA.format(name=name, version=version),
                       {place(p): Path(file).read_bytes() for p, file in programs.items()}, {})


def run(command, home, *, fails=False, **options):
    """The command's output, or its error output if it should fail."""
    result = subprocess.run([str(c) for c in command], cwd=ROOT, text=True, timeout=120,
                            env=dict(os.environ, HOME=str(home)), stdout=subprocess.PIPE,
                            stderr=subprocess.PIPE, **options)
    if (result.returncode != 0) != fails:
        raise AssertionError(f"{command}: exit {result.returncode}\n"
                             f"{result.stdout}{result.stderr}")
    return result.stderr if fails else result.stdout


class Repository:
    """scratch/repository, with its keys and archives beside it in the empty scratch."""

    def __init__(self, scratch, spam, name):
        self.scratch, self.program = scratch, spam
        self.path = scratch / "repository"
        self.keys = scratch / "keys"
        self.packing = scratch / "packing"
        self.expires = time.strftime("%Y-%m-%dT%H:%M:%SZ", time.gmtime(time.time() + 30 * 86400))
        self.packing.mkdir()
        self.keys.mkdir(mode=0o700)
        command = ["repo", "create", self.path, "--name", name, "--json"]
        for role in ROLES:
            self.spam("key", "generate", self.keys / role)
            command += ["--role-key", f"{role}={self.keys / role}.pub", "--expires",
                        f"{role}={self.expires}", "--signing-key", self.keys / role]
        self.fingerprint = json.loads(self.spam(*command))["root_sha256"]

    def spam(self, *args, **options):
        return run([self.program, *args], self.scratch, **options)

    def own(self, uid):
        if PACKER:
            for item in (self.packing, *self.packing.rglob("*")):
                os.chown(item, uid, 0, follow_symlinks=False)

    def publish(self, *trees):
        """Sign the prepared trees as an ordinary user and publish them."""
        shutil.rmtree(self.packing / "trees", ignore_errors=True)
        copies = [shutil.copytree(tree, self.packing / "trees" / str(n))
                  for n, tree in enumerate(trees)]
        self.own(65534)
        key = self.packing / "key"
        if not key.exists():
            self.spam("key", "generate", key, **PACKER)
        archives = [json.loads(self.spam("package", tree, "--sign-key", key, "--output",
                                         self.packing, "--json", **PACKER))["package"]
                    for tree in copies]
        self.own(0)
        command = ["repo", "publish", self.path, *archives, "--root-sha256", self.fingerprint,
                   "--publisher-key", self.packing / "key.pub"]
        for role in ROLES[1:]:
            command += ["--expires", f"{role}={self.expires}", "--signing-key", self.keys / role]
        self.spam(*command)
