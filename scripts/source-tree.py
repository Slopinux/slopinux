#!/usr/bin/env python3
"""Write the tree in which everything is built from the components' sources (D-287).

usage: source-tree.py LOCK DOWNLOADS OUT

LOCK is releases/sources.lock: on each line the commit and the https address of a component's
repository, the commit being that of its release. git keeps them in DOWNLOADS/sources.git and fetches
only a commit that is not there.

OUT is then a copy of this repository's files as they are now, changes that are not committed included,
with the files of the components beside them: all but those that every repository has for itself, which
are the ones at its top and in docs/, recipe/ and .github/. OUT/SOURCES names the components and their
commits. The Makefile looks for that file and builds from the sources where it is.

A file of a component that is here too comes from here if both are the same, and otherwise stops the
program: the same code is never in two places (D-266). A file that is right already keeps its time, so
make builds only what a change affects. What does not belong into OUT is removed, except OUT/build. An
OUT without SOURCES that is not empty was not made by this program and stays as it is.
"""
import io
import os
from pathlib import Path
import re
import stat
import subprocess
import sys
import tarfile
import tomllib

import file_set

ROOT = Path(__file__).resolve().parents[1]
MARK = "SOURCES"
LINK = "link"
LINE = re.compile(r"([0-9a-f]{40}) (https://[!-~]+/([a-z0-9-]+)\.git)")
OWN = ("docs/", "recipe/", ".github/")
# sloplibc 0.1.0 has the script that sdk-4 took over from it (D-280); its next release has not.
OLD = {"scripts/run-recipe.py"}


def refuse(message):
    sys.exit(f"source-tree: {message}")


def git(*args, text=True, **options):
    """Without the settings of the user or of a git that runs this.

    Git's automatic maintenance goes on in the background after a fetch or a commit. A fetch that has read
    the file `shallow` then fails with "shallow file has changed since we read it", and a program that walks
    through a new repository finds files that are gone a moment later. So it is off."""
    environment = {name: value for name, value in os.environ.items() if not name.startswith("GIT_")}
    environment |= {"GIT_CONFIG_GLOBAL": "/dev/null", "GIT_CONFIG_NOSYSTEM": "1",
                    "GIT_TERMINAL_PROMPT": "0"}
    return subprocess.run(["git", "-c", "maintenance.auto=false", *map(str, args)], env=environment,
                          check=False, text=text, stdout=subprocess.PIPE, **options)


def read(lock):
    """{name: (commit, address)}"""
    found = {}
    for number, line in enumerate(lock.read_text().splitlines(), 1):
        match = LINE.fullmatch(line)
        if not match or match[3] in found:
            refuse(f"{lock}, line {number}: not the commit and the https address of another repository")
        found[match[3]] = match[1], match[2]
    return found


def component(name, commit, url, store):
    """{path: (mode, content)} of the files of a component that go into the tree. The mode is LINK, with
    the target as the content, or 0o755 or 0o644."""
    if git("-C", store, "cat-file", "-e", f"{commit}^{{commit}}", stderr=subprocess.DEVNULL).returncode \
            and git("-C", store, "fetch", "--quiet", "--no-tags", "--depth", "1", url, commit).returncode:
        refuse(f"cannot fetch the commit {commit} of {url}")
    archive = git("-C", store, "archive", "--format=tar", commit, text=False)
    if archive.returncode:
        refuse(f"cannot read the commit {commit} of {url}")
    files = {}
    with tarfile.open(fileobj=io.BytesIO(archive.stdout), mode="r:") as tar:
        for member in tar:
            if member.isdir() or "/" not in member.name or member.name.startswith(OWN) \
                    or member.name in OLD:
                continue
            if member.issym():
                files[member.name] = LINK, os.fsencode(member.linkname)
            else:
                mode = 0o755 if member.mode & 0o100 else 0o644
                files[member.name] = mode, tar.extractfile(member).read()
    return files


def here():
    """The same for this repository, without the files that git ignores."""
    listed = git("-C", ROOT, "ls-files", "-z", "--cached", "--others", "--exclude-standard")
    if listed.returncode:
        refuse(f"{ROOT} is not a git checkout")
    copies = [f"{name}/" for path in ROOT.glob("*/repository/split.toml")
              for name in tomllib.loads(path.read_text())["moves"]]
    files = {}
    for name in listed.stdout.split("\0")[:-1]:
        path = ROOT / name
        if f"{name}/".startswith(tuple(copies)):
            continue  # an old copy of a component's file, which nothing here uses
        if path.is_symlink():
            files[name] = LINK, os.fsencode(os.readlink(path))
        elif path.is_file():  # not one that is deleted, and not the submodule
            files[name] = 0o755 if path.stat().st_mode & 0o100 else 0o644, path.read_bytes()
    return files


def right(path, mode, content):
    if path.is_symlink() or mode == LINK:
        return path.is_symlink() and mode == LINK and os.fsencode(os.readlink(path)) == content
    return path.is_file() and stat.S_IMODE(path.stat().st_mode) == mode and path.read_bytes() == content


def write(out, files):
    """Make the files below out, without build/, exactly these."""
    for directory, names, others in os.walk(out, topdown=False):
        directory = Path(directory)
        if directory == out / "build" or out / "build" in directory.parents:
            continue
        for name in others + names:
            path = directory / name
            if path.is_dir() and not path.is_symlink():
                if path != out / "build" and not any(path.iterdir()):
                    path.rmdir()
            elif path.relative_to(out).as_posix() not in files:
                path.unlink()
    for name, (mode, content) in files.items():
        path = out / name
        if right(path, mode, content):
            continue
        path.parent.mkdir(parents=True, exist_ok=True)
        path.unlink(missing_ok=True)
        if mode == LINK:
            path.symlink_to(os.fsdecode(content))
        else:
            path.write_bytes(content)
            path.chmod(mode)


def main():
    if len(sys.argv) != 4:
        sys.exit(__doc__.split("\n\n")[1])
    lock, downloads, out = map(Path, sys.argv[1:])
    os.umask(0o022)
    store = downloads.absolute() / "sources.git"
    out.parent.mkdir(parents=True, exist_ok=True)
    downloads.mkdir(parents=True, exist_ok=True)
    try:
        pins = read(lock)
    except OSError as error:
        refuse(f"{lock}: {error.strerror}")
    with file_set.alone():  # several runs may write the same tree and fetch into the same store
        if git("init", "--quiet", "--bare", store).returncode:
            refuse(f"cannot make {store}")
        files, owner = here(), {}
        for name, (commit, url) in pins.items():
            for path, file in component(name, commit, url, store).items():
                if files.setdefault(path, file) != file:
                    refuse(f"{path} of {name} is not the one of {owner.get(path, 'this repository')}")
                owner.setdefault(path, name)
        if out.is_dir() and any(path.name != "build" for path in out.iterdir()) \
                and not (out / MARK).is_file():
            refuse(f"{out} is not empty and was not made by this program: remove it")
        out.mkdir(exist_ok=True)
        # First, so that the next run completes the tree if this one is stopped.
        mark = "".join(f"{name} {commit}\n" for name, (commit, _) in pins.items())
        (out / MARK).write_text(mark)
        write(out, files | {MARK: (0o644, mark.encode())})


if __name__ == "__main__":
    main()
