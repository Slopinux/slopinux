#!/usr/bin/env python3
"""Check which SDK and libraries the released packages were built from (D-259).

released_inputs.py [LOCK...] [--sdk N] [--library NAME=VERSION]...
                   [--records FILE] [--repositories PREFIX]
released_inputs.py [LOCK...] --records-only [--records FILE]

LOCK          default packages/*.lock: the locks of the images (D-250), which name the archives of
              their packages
--sdk         the number of the SDK that every package should contain. Default: the one that
              scripts/sdk-version has now on the main branch of Slopinux/slopinux
--library     the release that packages should contain of a library that they pin themselves.
              Default: the newest one in its repository
FILE          default packages/released.txt: "NAME VERSION SHA256 REPOSITORY COMMIT" for each
              published archive, sorted. COMMIT of REPOSITORY is what it was made from.
PREFIX        default https://github.com/Slopinux: PREFIX/REPOSITORY is fetched

A program is static, so it keeps the library of its own release, whatever the lock on main
says by now. This looks up the commit of every archive in the image locks, and of the newest
release of each recorded package that is in no image, such as slopcc. It reports a package if

  - no record has the archive in the lock
  - it has a repository of its own, and COMMIT is not what the tag vVERSION there names, or a
    NAME.lock at COMMIT does not name the wanted release of the SDK or library
  - it was made in slopinux itself, and packages/base.toml at COMMIT does not have this version
    of it, or sloplibc/, slopcrypto/ or scripts/toolchain.mk there are not those of the SDK, or
    for spam sloptls/ is not the one of the main branch

--records-only needs no network and is part of `make check`: it checks
the form of the records and the first of these.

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
import tomllib

import locked_image

ROOT = locked_image.ROOT
RECORD = re.compile(r"([a-z0-9][a-z0-9-]*) ([0-9]+\.[0-9]+\.[0-9]+) ([0-9a-f]{64}) "
                    r"([a-z0-9][a-z0-9-]*) ([0-9a-f]{40})")
HERE = "slopinux"
# The starting package of slopcc is made in the release of slopcc, with a version of its own.
BOOTSTRAP = "slopcc-bootstrap"
# The SDK is made from these, so they are older than the SDK that has them.
IN_SDK = ("sloplibc", "slopcrypto")


def refuse(message):
    sys.exit(f"released_inputs: {message}")


def number(version):
    return [int(part) for part in version.split(".")]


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
    for (name, version, _), (repository, _) in records.items():
        own = "slopcc" if name == BOOTSTRAP else name
        if repository not in (own, HERE):
            refuse(f"{path}: {name} {version} cannot be from {repository}, only from {own} or "
                   f"{HERE}")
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

    def newest(self, repository):
        """The version of the newest release of a repository."""
        tags = git(self.directory, "ls-remote", "--tags", f"{self.prefix}/{repository}")
        versions = re.findall(r"\trefs/tags/v([0-9]+\.[0-9]+\.[0-9]+)$", tags or "", re.M)
        if not versions:
            refuse(f"{self.prefix}/{repository} has no release, or cannot be read")
        return max(versions, key=number)

    def show(self, commit, path):
        """The text of a file, or None."""
        return git(self.directory, "show", f"{commit}:{path}")

    def pins(self, commit):
        """{NAME: "SHA256 URL"} of each NAME.lock beside the Makefile."""
        names = [name for name in git(self.directory, "ls-tree", "--name-only",
                                      commit).splitlines() if name.endswith(".lock")]
        return {name.removesuffix(".lock"): self.show(commit, name) for name in names}

    def object(self, commit, path):
        """The ID of a file or directory, or None."""
        return git(self.directory, "rev-parse", "--verify", "--quiet", f"{commit}:{path}")


class Wanted:
    """The releases that the packages should contain."""
    def __init__(self, options, sources):
        self.sources, self.versions = sources, dict(options.library)
        self.main = sources.fetch(HERE, "HEAD")
        if self.main is None:
            refuse(f"cannot read {sources.prefix}/{HERE}")
        self.sdk = options.sdk or sources.show(self.main, "scripts/sdk-version")
        if not self.sdk:
            refuse(f"the main branch of {HERE} has no scripts/sdk-version: say which with --sdk")
        self.commit = sources.fetch(HERE, f"refs/tags/sdk-{self.sdk}")
        if self.commit is None:
            refuse(f"{HERE} has no tag sdk-{self.sdk}: this SDK is not published yet. "
                   "--sdk names an older one")
        self.pins = {}  # {NAME: (its lock, the first package that has it)}

    def url(self, name):
        if name == "sdk":
            place = f"{HERE}/releases/download/sdk-{self.sdk}/slopinux-sdk-{self.sdk}.tar.gz"
        else:
            if name not in self.versions:
                self.versions[name] = self.sources.newest(name)
            version = self.versions[name]
            place = f"{name}/releases/download/v{version}/{name}-{version}.tar.gz"
        return f"https://github.com/Slopinux/{place}"

    def problem(self, package, name, pin):
        """What is wrong with the NAME.lock of a package. Its SHA-256 was compared when the
        package was built, so all have the same one for the same release."""
        _, _, url = pin.partition(" ")
        if url != self.url(name):
            return f"built with {url}, not {self.url(name)}"
        first, other = self.pins.setdefault(name, (pin, package))
        return None if first == pin else f"{name}.lock has another SHA-256 than that of {other}"


def own_problems(name, version, commit, wanted, sources):
    """Those of a package made from Slopinux/slopinux, where the libraries lie beside it."""
    if sources.fetch(HERE, commit) != commit:
        return [f"{HERE} has no commit {commit}"]
    packages = tomllib.loads(sources.show(commit, "packages/base.toml") or "")
    found = []
    if packages.get(name, {}).get("version") != version:
        found.append(f"packages/base.toml of {HERE} does not have this version at {commit}")
    parts = [(path, wanted.commit, "the SDK") for path in (*IN_SDK, "scripts/toolchain.mk")]
    if name == "spam":  # sloptls is not in the SDK
        parts.append(("sloptls", wanted.main, f"the main branch of {HERE}"))
    return found + [f"{path} is not that of {what}" for path, right, what in parts
                    if (there := sources.object(commit, path)) is None
                    or there != sources.object(right, path)]


def problems(name, version, record, wanted, sources):
    repository, commit = record
    if repository == HERE:
        return own_problems(name, version, commit, wanted, sources)
    if name == BOOTSTRAP:
        text = sources.fetch(repository, commit) == commit and sources.show(
            commit, f"spam/recipes/{BOOTSTRAP}/package.toml")
        if not text or tomllib.loads(text)["package"]["version"] != version:
            return [f"{repository} does not have this version at {commit}"]
    else:
        tagged = sources.fetch(repository, f"refs/tags/v{version}")
        if tagged != commit:
            return [f"the record says commit {commit}, but the tag v{version} of {repository} is "
                    f"{tagged or 'missing'}"]
    if name in IN_SDK:
        newest = sources.newest(name)
        return [] if newest == version else [f"{newest} is released, but has no record"]
    pins = sources.pins(commit)
    found = [] if "sdk" in pins else ["its commit has no sdk.lock"]
    return found + [problem for library, pin in sorted(pins.items())
                    if (problem := wanted.problem(f"{name} {version}", library, pin))]


def report(found):
    if found:
        refuse("\n  ".join(["the images have to wait for these:", *found]))


def check(options):
    records = read_records(options.records)
    locked = {(key.split()[1], *value.split()) for path in options.locks
              for key, value in locked_image.read(path, path.stem).items()
              if key.startswith("package ")}
    report([f"{name} {version}: {options.records.name} has no record of the archive {digest}"
            for name, version, digest in sorted(locked) if (name, version, digest) not in records])
    if options.records_only:
        print(f"released_inputs: PASS ({len(locked)} packages in image locks have a record)")
        return
    if not locked:
        refuse("the locks name no package")
    newest = {}
    for key in sorted(records, key=lambda key: number(key[1])):
        newest[key[0]] = key
    others = sorted(newest[name] for name in newest.keys() - {name for name, _, _ in locked})
    with tempfile.TemporaryDirectory(prefix="released-inputs-") as directory:
        sources = Sources(directory, options.repositories)
        wanted = Wanted(options, sources)
        report([f"{key[0]} {key[1]}: {problem}" for key in [*sorted(locked), *others]
                for problem in problems(*key[:2], records[key], wanted, sources)])
    # A misspelt name would otherwise look like a library that everybody has.
    report([f"no package pins the library {name}"
            for name in sorted(options.library.keys() - wanted.pins.keys())])
    print(f"released_inputs: PASS ({len(locked)} packages in the images; in no image: "
          f"{', '.join(f'{name} {version}' for name, version, _ in others) or 'none recorded'})")
    print(f"  SDK {wanted.sdk}, commit {wanted.commit}")
    for name, (pin, _) in sorted(wanted.pins.items()):
        print(f"  {name}: {pin}")


def library(text):
    name, _, version = text.partition("=")
    if not re.fullmatch(r"[a-z0-9][a-z0-9-]*", name) or name == "sdk" \
            or not re.fullmatch(r"[0-9]+\.[0-9]+\.[0-9]+", version):
        raise argparse.ArgumentTypeError(f"not NAME=VERSION: {text}")
    return name, version


def sdk(text):
    if not re.fullmatch(r"[1-9][0-9]*", text):
        raise argparse.ArgumentTypeError(f"not the number of an SDK: {text}")
    return text


def main():
    parser = argparse.ArgumentParser(description=__doc__,
                                     formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("locks", metavar="LOCK", type=Path, nargs="*",
                        default=sorted((ROOT / "packages").glob("*.lock")))
    parser.add_argument("--sdk", type=sdk, metavar="N")
    parser.add_argument("--library", type=library, action="append", default=[],
                        metavar="NAME=VERSION")
    parser.add_argument("--records-only", action="store_true")
    parser.add_argument("--records", type=Path, default=ROOT / "packages/released.txt")
    parser.add_argument("--repositories", default="https://github.com/Slopinux")
    options = parser.parse_intermixed_args()
    options.library = dict(options.library)
    check(options)


if __name__ == "__main__":
    main()
