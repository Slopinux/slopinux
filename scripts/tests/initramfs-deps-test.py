#!/usr/bin/env python3
"""Check that every initramfs built from $(BIN) depends on the binaries it packs.

scripts/make-slopinit-initramfs.sh refuses to run unless each binary in its
required list (plus SLOPINIT_EXTRA_BINS) exists in the bin directory. A make
rule that forgets one of them works in a tree where something else built the
binary first and fails in a fresh tree. This test runs `make -n` for each image
against an empty build directory and requires the dry run to link every binary
the script will copy. A dry run builds nothing.

The package of sloplibc for the image slopcc-package has the files that RELEASE_PACKAGE names
(D-261). Each of them must be a prerequisite of the rule that puts them there: the object that
start.o is copied from is not enough.

scripts/make-spam-build-initramfs.py makes two images, chosen by its argument; any other
argument must be refused before anything is written (Stage 8 #14n).

Usage: initramfs-deps-test.py MAKE
"""

import os
import re
import shutil
import subprocess
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
SCRIPT = ROOT / "scripts" / "make-slopinit-initramfs.sh"
SPAM_BUILD_SCRIPT = ROOT / "scripts" / "make-spam-build-initramfs.py"
LIBRARY_SETTINGS = "sloplibc/repository/settings.mk"

# Images packed by make-slopinit-initramfs.sh from $(BIN). The UBSan images use
# $(UBSAN_BIN), whose stamp links every binary, and are not covered here.
TARGETS = [
    "slopinit-initramfs",
    "slopinit-reboot-initramfs",
    "slopinit-sigterm-initramfs",
    "slopinit-sigint-initramfs",
    "slopinit-nolog-initramfs",
    "slopsh-initramfs",
    "login-initramfs",
    "login-survivor-initramfs",
    "vga-login-initramfs",
    "slopnet-initramfs",
    "slopnet-dhcp-initramfs",
    "vga-initramfs",
    "gfx-initramfs",
    "{build}/run-initramfs.cpio",
]


def required_binaries():
    """The names in the script's first `for file in ...; do` list."""
    text = SCRIPT.read_text()
    match = re.search(r"^for file in (.*?); do", text, re.M | re.S)
    if match is None:
        sys.exit(f"initramfs-deps-test: no binary list found in {SCRIPT}")
    names = match.group(1).replace("\\\n", " ").split()
    if "getty" not in names or "slopinit" not in names:
        sys.exit(f"initramfs-deps-test: unexpected binary list: {names}")
    return names


def package_files(make, probe):
    """What sloplibc's package is made of, and the prerequisites of the rule that makes it."""
    listed = subprocess.run(
        [make, "--no-print-directory", "-s", "-f", "-", "list"], cwd=ROOT, text=True, check=True,
        input=f"include {LIBRARY_SETTINGS}\nlist:;@echo $(RELEASE_PACKAGE)\n",
        capture_output=True).stdout
    files = [re.sub("^build/", f"{probe}/", item.partition("=")[2]) for item in listed.split()]
    # The goal is a file that no rule makes, so this only prints the rules.
    rules = subprocess.run([make, "--no-print-directory", "-pn", f"BUILD={probe}", "Makefile"],
                           cwd=ROOT, capture_output=True, text=True, check=True).stdout
    rule = re.search(rf"^{re.escape(str(probe))}/sloplibc-package/slophello:(.*)$", rules, re.M)
    return files, rule.group(1).split() if rule else []


def main():
    if len(sys.argv) != 2:
        sys.exit("usage: initramfs-deps-test.py MAKE")
    make = sys.argv[1]
    probe = ROOT / "build" / f"deps-probe-{os.getpid()}"
    if probe.exists():
        sys.exit(f"initramfs-deps-test: {probe} already exists")
    base = required_binaries()
    failures = 0
    checks = 0
    try:
        for target in TARGETS:
            target = target.format(build=probe)
            name = os.path.basename(target)
            result = subprocess.run(
                [make, "--no-print-directory", "-n", f"BUILD={probe}", target],
                cwd=ROOT, capture_output=True, text=True, check=False)
            checks += 1
            if result.returncode != 0 or "make-slopinit-initramfs.sh" not in result.stdout:
                failures += 1
                print(f"initramfs-deps-test: FAIL: {name}: dry run did not reach "
                      f"the image recipe (exit {result.returncode})\n"
                      f"{result.stderr.strip()}")
                continue
            extra = re.search(r"SLOPINIT_EXTRA_BINS=(?:\"([^\"]*)\"|(\S+))", result.stdout)
            wanted = base + ((extra.group(1) or extra.group(2)).split() if extra else [])
            built = set(re.findall(
                rf"-o {re.escape(str(probe))}/bin/([A-Za-z0-9_-]+)(?=\s)",
                result.stdout))
            missing = [binary for binary in wanted if binary not in built]
            checks += 1
            if missing:
                failures += 1
                print(f"initramfs-deps-test: FAIL: {name} does not depend on "
                      f"{', '.join(missing)}")
            else:
                print(f"initramfs-deps-test: PASS: {name} builds all "
                      f"{len(wanted)} packed binaries")
        files, prerequisites = package_files(make, probe)
        missing = [file for file in files if file not in prerequisites]
        checks += 1
        if missing or f"{probe}/lib/start.o" not in files:
            failures += 1
            print(f"initramfs-deps-test: FAIL: the package of sloplibc does not depend on "
                  f"{', '.join(missing) or 'lib/start.o'}")
        else:
            print(f"initramfs-deps-test: PASS: the package of sloplibc depends on all "
                  f"{len(files)} files in it")
        for args in (["no-such-image"], ["slopcc-package", "more"]):
            result = subprocess.run(
                [sys.executable, str(SPAM_BUILD_SCRIPT), *args], capture_output=True,
                text=True, env={**os.environ, "BUILD": str(probe)})
            checks += 1
            if (result.returncode == 0 or args[-1] not in result.stderr
                    or "usage:" not in result.stderr or probe.exists()):
                failures += 1
                print(f"initramfs-deps-test: FAIL: {SPAM_BUILD_SCRIPT.name} "
                      f"{' '.join(args)} is not refused (exit {result.returncode})\n"
                      f"{result.stderr.strip()}")
            else:
                print(f"initramfs-deps-test: PASS: {SPAM_BUILD_SCRIPT.name} refuses "
                      f"'{' '.join(args)}'")
    finally:
        # A dry run should create nothing, but never leave the probe behind.
        if probe.exists():
            shutil.rmtree(probe)
    if failures:
        print(f"initramfs-deps-test: FAIL ({failures} of {checks} checks)")
        return 1
    print(f"initramfs-deps-test: PASS ({checks} checks)")
    return 0


if __name__ == "__main__":
    sys.exit(main())
