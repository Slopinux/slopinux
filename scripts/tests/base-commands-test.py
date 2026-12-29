#!/usr/bin/env python3
"""The packages of the base system fit the images, and none hides a command (D-243, D-245).

The images are the tree of the Stage 6 image, which make built just before, the disk, the
template of an installed disk, the installer (D-284) and Live. Those four are made here by
stage10.py, without the tools that make filesystems and from programs that contain only their own
name, so that a file shows which program it is.

Every program of the images must be in exactly one package of packages/base.toml, every
program of a package in an image, and a test-only package in none but Stage 6. slopbase must
install exactly the packages of the disk (D-284). What
`make packages` wrote must be the audited programs. The list BASE_COMMANDS, with which
release.py refuses to write a package that hides a command, must be /bin of the images without the
installer, where nobody installs a package for himself, and packages with a command in the wrong place must be refused.

Environment: BUILD, TREE (of the Stage 6 image), PACKAGES (written by `make packages`),
RUST_SYSROOT (for the audit).
"""
import os
from pathlib import Path
import re
import stat
import subprocess
import sys
import tempfile
import tomllib
from unittest.mock import patch

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "scripts"))
import base_packages
import image_report
import release
import stage10

BIN = Path(os.environ["BUILD"], "bin")
ELF = b"\x7fELF"


def fail(message):
    sys.exit(f"base-commands-test: FAIL: {message}")


def programs(top, known):
    """The programs below top, with known as {contents: name}, also those that a link into the
    packages of the system leads to."""
    found = set()
    for path in top.rglob("*"):
        if path.is_symlink() and os.readlink(path).startswith(stage10.PROFILE):
            found.add(Path(os.readlink(path)).name)
        if path.is_symlink() or not path.is_file():
            continue
        with open(path, "rb") as file:
            content = file.read(4)
            if content != ELF:
                continue
            content += file.read()
        if content not in known:
            fail(f"{path.relative_to(top)} of an image is a program of no package")
        found.add(known[content])
    return found


def without_tools(*command):
    """In place of stage10.run: only makes the file that the command would write."""
    if command[0] in ("env", "xorriso"):
        Path(command[-1 if "-extract" in command else -2]).touch()


def media(names):
    """{medium: (its programs, the names in its /bin)}."""
    result = {}
    with tempfile.TemporaryDirectory(dir=os.environ["BUILD"]) as directory:
        build = Path(directory, "build")
        for path in (build / "bin", build / "kmods-gpu", build / "media"):
            path.mkdir(parents=True)
        for path in ("kmods-gpu/load-order", "kernel", "loader"):
            (build / path).touch()
        for name in names:
            script = name in stage10.INSTALLER.scripts.split()
            (build / "bin" / name).write_bytes(b"#!/bin/slopsh\n" if script else ELF + name.encode())
            (build / "bin" / name).chmod(0o755)
        for medium, make in (("the disk", stage10.disk), ("the template", stage10.template),
                             ("the installer", stage10.iso), ("Live", stage10.live_iso)):
            work = Path(directory, make.__name__)
            work.mkdir()
            try:
                with patch.object(stage10, "run", without_tools), \
                        patch.object(image_report, "audit", lambda program: "-"):
                    make(work, build, build / "kernel", build / "loader", None)
            except FileNotFoundError as error:
                fail(f"{medium} has a program that is in no package: {error.filename}")
            result[medium] = (programs(work, {ELF + name.encode(): name for name in names}),
                              {path.name for path in work.glob("*/bin/*")})
    result["the installer"][0].update(stage10.INSTALLER.scripts.split())
    return result


def check_images(tree):
    """Compare the packages with the programs of the images; return {image: names in /bin}."""
    packages, test_only = {}, set()
    for package, definition in base_packages.EVERY.items():
        for name in (Path(place).name for place in definition["programs"]):
            if name in packages:
                fail(f"{name} is in the packages {packages[name]} and {package}")
            packages[name] = package
            if definition.get("test-only"):
                test_only.add(name)
    images = media(packages)
    here = [name for name, package in packages.items() if package in base_packages.PACKAGES]
    images["Stage 6"] = (programs(tree, {(BIN / name).read_bytes(): name for name in here}),
                         {path.name for path in (tree / "bin").iterdir()} - test_only)
    for image, (found, _) in images.items():
        if not found:
            fail(f"no program found in {image}")
        if image != "Stage 6" and found & test_only:
            fail(f"{image} has {sorted(found & test_only)} of a test-only package")
    for image in ("the disk", "the template"):
        disk = sorted({packages[name] for name in images[image][0]})
        if base_packages.PACKAGES["slopbase"]["runtime"] != disk:
            fail(f"slopbase in packages/base.toml must have the packages of {image}, {disk}")
    unused = packages.keys() - set.union(*(found for found, _ in images.values()))
    if unused:
        fail(f"{sorted(unused)}: in a package, but in no image")
    return {image: names for image, (_, names) in images.items() if image != "the installer"}


def check_written(out):
    """`make packages` wrote each package that is not test-only from the audited programs."""
    expected, programs = {}, 0
    for package, definition in base_packages.PACKAGES.items():
        if definition.get("test-only"):
            continue
        manifest = out / package / "package.toml"
        data = tomllib.loads(manifest.read_text())
        about = data["package"]
        for key, value in (("name", package), ("version", definition["version"]),
                           ("description", definition["description"])):
            if about[key] != value:
                fail(f"{manifest}: {key} is {about[key]!r}, not {value!r}")
        runtime = data["dependencies"]["runtime"]
        if runtime != definition.get("runtime", []) or bool(runtime) == bool(definition["programs"]):
            fail(f"{manifest}: a package has either programs or packages that it installs, as in "
                 "packages/base.toml")
        expected[f"{package}/package.toml"] = (0o644, manifest.read_bytes())
        expected[package] = (0o755, None)
        for place in definition["programs"]:
            program = BIN / Path(place).name
            path = Path(package, "payload", place)
            expected[str(path)] = (0o755, program.read_bytes())
            for parent in path.parents[:-1]:
                expected[str(parent)] = (0o755, None)
            audit = subprocess.run([sys.executable, ROOT / "scripts/elf-audit.py", "--map",
                                    f"{program}.map", "--rust-sysroot",
                                    os.environ["RUST_SYSROOT"], out / path],
                                   capture_output=True, text=True)
            if audit.returncode != 0:
                fail(f"{path} does not pass the ELF audit:\n{audit.stdout}{audit.stderr}")
            programs += 1
    expected["SHA256SUMS"] = (0o644, release.sums(out).encode())
    written = release.entries(out)
    for path in sorted(expected.keys() | written.keys()):
        if expected.get(path) != written.get(path):
            fail(f"{out / path} is missing, unexpected, or has the wrong contents or mode")
    return programs


def refused(package, *places):
    """The message with which a package with these files is refused, or None."""
    manifest = f'[package]\nname = "{package}"\nversion = "1.0.0"\n'
    with tempfile.TemporaryDirectory(dir=os.environ["BUILD"]) as directory:
        try:
            release.write_tree(Path(directory) / "tree", manifest, dict.fromkeys(places, b""), {})
        except SystemExit as error:
            if any(Path(directory).iterdir()):
                fail(f"{places} in {package} was refused, but something was written")
            return str(error)
    return None


def main():
    commands = release.BASE_COMMANDS
    tree = Path(os.environ["TREE"])
    stage6 = tree / "bin"
    images = check_images(tree)
    count = check_written(Path(os.environ["PACKAGES"]))
    for image, names in images.items():
        if names - commands.keys():
            fail(f"/bin of {image} has {sorted(names - commands.keys())}, BASE_COMMANDS has not")
    unused = commands.keys() - set.union(*images.values())
    if unused:
        fail(f"BASE_COMMANDS has {sorted(unused)}, no image has")
    links = {path.name for path in stage6.iterdir() if path.is_symlink()}
    if any(commands[name] != "slopbox" for name in links):
        fail("a link to slopbox belongs to another package")
    owners = {Path(place).name: package for package, definition in base_packages.PACKAGES.items()
              if not definition.get("test-only")
              for place in definition["programs"] if place.startswith("bin/")}
    if owners != {name: commands[name] for name in commands.keys() - links if commands[name]}:
        fail("BASE_COMMANDS and packages/base.toml give a command to different packages")
    for path in stage6.iterdir():
        if stat.S_IMODE(path.stat().st_mode) & 0o6000 and commands[path.name] is not None:
            fail(f"{path.name} is set-user-ID, so no package may have it in bin/")

    for package, place in (("slopuser", "bin/passwd"), ("slophello", "bin/ls"),
                           ("slophello", "bin/slopsh"), ("slopgfx", "bin/live-session")):
        message = refused(package, "bin/other", place) or ""
        if not re.search(f"{place} in the package {package} would hide .*/{place}", message):
            fail(f"{place} in the package {package}: {message or 'not refused'}")
    for package, *places in (("slopuser", "libexec/passwd", "bin/login"), ("slopsh", "bin/slopsh"),
                             ("slopcc", "bin/cc", "include/env", "share/bin/ls")):
        if refused(package, *places):
            fail(f"{places} in {package}: {refused(package, *places)}")
    print(f"base-commands-test: PASS ({len(commands)} commands in /bin of the images, "
          f"{count} programs in packages)")


if __name__ == "__main__":
    main()
