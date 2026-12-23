#!/usr/bin/env python3
"""Check which SDK and libraries the packages in released images were built from (D-259).

released_inputs.py LOCK... --sdk SHA256 --sdk-commit COMMIT [--library NAME=SHA256]...
                   [--records FILE] [--repositories PREFIX]

LOCK          packages/IMAGE.lock of an image (D-250), which names the packages' archives
--sdk         the SHA-256 of the SDK archive that every package should contain
--sdk-commit  the commit of Slopinux/slopinux that this SDK was made from, its tag sdk-N
--library     the SHA-256 of the source archive of a library that packages pin themselves
FILE          default packages/released.txt: "NAME VERSION SHA256 REPOSITORY COMMIT" for each
              published archive, sorted. COMMIT of REPOSITORY is what it was made from.
PREFIX        default https://github.com/Slopinux: PREFIX/REPOSITORY is fetched

A program is static, so it keeps the library of its own release, whatever the lock on main
says by now. For every archive in the image locks this looks up its commit and reports it if

  - no record has this archive, or COMMIT is not what the tag vVERSION of its repository names
  - the sdk.lock of COMMIT names another SDK, or another NAME.lock there is not as --library
    says or was not asked for
  - it comes from slopinux itself, and sloplibc/ or slopcrypto/, for spam also sloptls/, is
    not the same there as in the SDK's commit

It only reads. A record is as good as the person who merged it: nobody can recompute the
archive, because it contains the owner's signature.
"""
import argparse
import os
from pathlib import Path
import re
import subprocess
import sys
import tempfile

import locked_image

ROOT = locked_image.ROOT
SHA256 = re.compile(r"[0-9a-f]{64}")
COMMIT = re.compile(r"[0-9a-f]{40}")
RECORD = re.compile(r"([a-z0-9][a-z0-9-]*) ([0-9]+\.[0-9]+\.[0-9]+) ([0-9a-f]{64}) "
                    r"([a-z0-9][a-z0-9-]*) ([0-9a-f]{40})")
HERE = "slopinux"


def refuse(message):
    sys.exit(f"released_inputs: {message}")


def read_records(path):
    """{(name, version, sha256): (repository, commit)}"""
    try:
        lines = [line for line in path.read_text().splitlines() if not line.startswith("#")]
    except (OSError, UnicodeDecodeError) as error:
        refuse(f"cannot read the records {path}: {error}")
    matches = [RECORD.fullmatch(line) for line in lines]
    if None in matches:
        refuse(f"{path}: not NAME VERSION SHA256 REPOSITORY COMMIT: {lines[matches.index(None)]}")
    records = {match.groups()[:3]: match.groups()[3:] for match in matches}
    # One archive for a version: a published number is never used again.
    if lines != sorted(lines) or len({key[:2] for key in records}) != len(lines):
        refuse(f"{path}: the lines are not sorted, or a version is there twice")
    return records


def git(directory, *args):
    """The output of git, or None if it fails."""
    result = subprocess.run(["git", "-C", directory, *args], capture_output=True, text=True,
                            env={**os.environ, "GIT_TERMINAL_PROMPT": "0"})
    return result.stdout.strip() if result.returncode == 0 else None


class Sources:
    """The commits, fetched without history into one repository."""
    def __init__(self, directory, prefix):
        self.directory, self.prefix = directory, prefix
        if git(directory, "init", "--quiet", "--bare") is None:
            refuse("git init failed")

    def fetch(self, repository, name):
        """The commit that `name`, a tag or commit of the repository, stands for, or None."""
        if git(self.directory, "fetch", "--quiet", "--depth=1", "--no-tags",
               f"{self.prefix}/{repository}", name) is None:
            return None
        return git(self.directory, "rev-parse", "--verify", "FETCH_HEAD^{commit}")

    def pins(self, commit):
        """{NAME: SHA-256} of each NAME.lock beside the Makefile."""
        names = [name for name in git(self.directory, "ls-tree", "--name-only",
                                      commit).splitlines() if name.endswith(".lock")]
        return {name.removesuffix(".lock"):
                git(self.directory, "show", f"{commit}:{name}").split(" ")[0] for name in names}

    def tree(self, commit, directory):
        return git(self.directory, "rev-parse", "--verify", "--quiet", f"{commit}:{directory}")


def own_problems(name, commit, options, sources):
    """Those of a package made from Slopinux/slopinux, where the libraries lie beside it."""
    if sources.fetch(HERE, commit) != commit:
        return [f"{HERE} has no commit {commit}"]
    return [f"{library}/ is not that of the SDK"
            for library in ("sloplibc", "slopcrypto", *(["sloptls"] if name == "spam" else []))
            if (tree := sources.tree(commit, library)) is None
            or tree != sources.tree(options.sdk_commit, library)]


def problems(name, version, record, options, sources):
    repository, commit = record
    if repository == HERE:
        return own_problems(name, commit, options, sources)
    tagged = sources.fetch(repository, f"refs/tags/v{version}")
    if tagged != commit:
        return [f"the record says commit {commit}, but the tag v{version} of {repository} is "
                f"{tagged or 'missing'}"]
    wanted = {"sdk": options.sdk, **options.library}
    pins = sources.pins(commit)
    found = [] if "sdk" in pins else ["its commit has no sdk.lock"]
    for library, digest in sorted(pins.items()):
        if library not in wanted:
            found.append(f"it pins {library}: say with --library which one it should have")
        elif digest != wanted[library]:
            found.append(f"built with {library} {digest}, not {wanted[library]}")
        options.used.add(library)
    return found


def check(options, directory):
    records = read_records(options.records)
    locked = {(key.split()[1], *value.split()) for path in options.locks
              for key, value in locked_image.read(path, path.stem).items()
              if key.startswith("package ")}
    if not locked:
        refuse("the locks name no package")
    sources = Sources(directory, options.repositories)
    if sources.fetch(HERE, options.sdk_commit) != options.sdk_commit:
        refuse(f"{HERE} has no commit {options.sdk_commit}")
    options.used = set()
    found = []
    for name, version, digest in sorted(locked):
        record = records.get((name, version, digest))
        found += [f"{name} {version}: {problem}" for problem in (
            problems(name, version, record, options, sources) if record else
            [f"{options.records.name} has no record of the archive {digest}"])]
    # A misspelt name would otherwise look like a library that everybody has.
    found += [f"no package pins the library {name}"
              for name in sorted(options.library.keys() - options.used)] if not found else []
    if found:
        refuse("\n  ".join(["the images have to wait for these:", *found]))
    print(f"released_inputs: PASS ({len(locked)} packages)")


def library(text):
    name, _, digest = text.partition("=")
    if not re.fullmatch(r"[a-z0-9][a-z0-9-]*", name) or name == "sdk":
        raise argparse.ArgumentTypeError(f"not NAME=SHA256: {text}")
    return name, sha256(digest)


def pattern(expression, what):
    def convert(text):
        if not expression.fullmatch(text):
            raise argparse.ArgumentTypeError(f"not {what}: {text}")
        return text
    return convert


sha256 = pattern(SHA256, "a SHA-256")


def main():
    parser = argparse.ArgumentParser(description=__doc__,
                                     formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("locks", metavar="LOCK", type=Path, nargs="+")
    parser.add_argument("--sdk", type=sha256, required=True)
    parser.add_argument("--sdk-commit", type=pattern(COMMIT, "a full commit ID"), required=True)
    parser.add_argument("--library", type=library, action="append", default=[])
    parser.add_argument("--records", type=Path, default=ROOT / "packages/released.txt")
    parser.add_argument("--repositories", default="https://github.com/Slopinux")
    options = parser.parse_intermixed_args()
    options.library = dict(options.library)
    with tempfile.TemporaryDirectory(prefix="released-inputs-") as directory:
        check(options, directory)


if __name__ == "__main__":
    main()
