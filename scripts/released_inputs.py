#!/usr/bin/env python3
"""Check which SDK and libraries the released packages were built from (D-259).

released_inputs.py [LOCK...] [--sdk N] [--library NAME=VERSION]...
                   [--records FILE] [--repositories PREFIX]
released_inputs.py --tag NAME-vX.Y.Z... [--sdk N] [--library NAME=VERSION]...
                   [--repositories PREFIX]
released_inputs.py [LOCK...] --records-only [--records FILE]

LOCK          default packages/*.lock: the locks of the images (D-250), which name the archives of
              their packages
--sdk         the number of the SDK whose libraries every package should contain. Default: the
              one that scripts/sdk-version has now on the main branch of Slopinux/slopinux. Then
              it must also have the libraries of the main branch: a fix without a higher number
              would not be noticed otherwise.
--library     the release that packages should contain of a library with its own repository, which
              must have its tag. Default: the newest one there
FILE          default packages/released.txt: "NAME VERSION SHA256 REPOSITORY COMMIT" for each
              published archive, sorted. COMMIT of REPOSITORY is what it was made from.
--tag         check only this package, made in slopinux at the commit of this tag there. It needs
              no lock and no record, so an owner runs it before the package is signed (D-267)
PREFIX        default https://github.com/Slopinux: PREFIX/REPOSITORY is fetched

A program is static, so it keeps the library of its own release, whatever the lock on main
says by now. This looks up the commit of every archive in the image locks, and of the newest
recorded release of each package, also of those in no image, such as slopcc. A package that has
a new name (D-279) counts under the old one only until the new one has a record. It reports a
package if

  - no record has the archive in the lock
  - it has a repository of its own, and COMMIT is not what the tag vVERSION there names
    (for slopcc-bootstrap, the lowest release tag of slopcc that has its version) or is not in
    the history of the main branch there, or a NAME.lock at COMMIT does not name the wanted
    release of the library or, like that of sloptls for spam, is missing
  - it was made in slopinux itself, and COMMIT is not what the tag NAME-vVERSION there names or
    is not in the history of the main branch, or packages/base.toml at COMMIT does not have this
    version of it, or for spam sloptls/ is not that of the wanted release, or of the main branch as
    long as there is no release
  - a NAME.lock at COMMIT is not one line that the Makefile of a component's repository accepts, or
    two packages have another SHA-256 for the same URL
  - sloplibc/, scripts/toolchain.mk or, if it links it, slopcrypto/ are not those of the wanted
    SDK, in the SDK that it pins or at COMMIT in slopinux. Another number of the SDK alone is
    no reason to release a package again.

It also reports an SDK whose sloplibc/ or slopcrypto/ is not that of the wanted release of this
library. A library without a release is left out.

What slopinux has of a library at a commit is what releases/sources.lock pins there (D-287). Older
commits have no such file, but a copy of the library.

The commit of a wanted release of a library and of an SDK must be in the history of the main branch
of its repository too. Otherwise the check stops, or for the SDK of a package names that package.

--records-only needs no network and is part of `make check`: it checks
the form of the records and the first of these.

It only reads. A record is as good as the person who merged it: nobody can recompute the
archive, because it contains the owner's signature. So this shows what COMMIT contains, not that
the archive was made from it.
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
from release import PIN

ROOT = locked_image.ROOT
SITE = "https://github.com/Slopinux"
RECORD = re.compile(r"([a-z0-9][a-z0-9-]*) ([0-9]+\.[0-9]+\.[0-9]+) ([0-9a-f]{64}) "
                    r"([a-z0-9][a-z0-9-]*) ([0-9a-f]{40})")
HERE = "slopinux"
SOURCES = "releases/sources.lock"
# The starting package of slopcc is made in the release of slopcc, with a version of its own.
BOOTSTRAP = "slopcc-bootstrap"
# The SDK is made from these, so they are older than the SDK that has them.
IN_SDK = ("sloplibc", "slopcrypto")
TOOLCHAIN = "scripts/toolchain.mk"
BASE = "packages/base.toml"
# The library locks that a package made in its own repository must have, besides sdk.lock.
LIBRARIES_OF = {"spam": ("sloptls",)}
# The old name of a package and the new one (D-279). A record of the new name takes the place of the
# old one's newest record.
RENAMED = {"stage10-firstboot": "slopsetup", "stage10-install": "slopinstall"}
# These do not link slopcrypto. Any other package is compared, also one that is new.
WITHOUT_SLOPCRYPTO = {"sled", "slopbox", "slopcc", BOOTSTRAP, "slopctl", "slopfetch", "slopgfx",
                      "slophello", "slopinit", "sloplog", "sloplogd", "slopmatrix", "slopnet",
                      "slopsh", "slopsetup", "slopinstall", "test-crash-writer",
                      "test-journal-record", *RENAMED}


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


def run_git(directory, *args):
    # After a fetch Git tidies up in the background, and the next fetch can collide with that.
    return subprocess.run(["git", "-C", directory, "-c", "maintenance.auto=false", *args],
                          capture_output=True, text=True,
                          env={**os.environ, "GIT_TERMINAL_PROMPT": "0", "LC_ALL": "C"})


def git(directory, *args):
    """The output of git, or None if it fails."""
    result = run_git(directory, *args)
    return result.stdout.strip() if result.returncode == 0 else None


class Sources:
    """The commits, fetched without history into one repository."""
    def __init__(self, directory, prefix):
        self.directory, self.prefix, self.fetched, self.history = directory, prefix, {}, {}
        if git(directory, "init", "--quiet", "--bare") is None:
            refuse("git init failed")

    def fetch(self, repository, name):
        """The commit that `name`, a tag or commit of the repository, stands for, or None if the
        repository does not have it."""
        if (repository, name) not in self.fetched:
            missing = self.remote(repository, "fetch", "--quiet", "--depth=1", "--no-tags",
                                  name=name) is None
            self.fetched[repository, name] = None if missing else git(
                self.directory, "rev-parse", "--verify", "FETCH_HEAD^{commit}")
        return self.fetched[repository, name]

    def off_main(self, repository, commit):
        """What is wrong if a commit is not in the history of the repository's main branch."""
        if self.fetch(repository, "refs/heads/main") is None:
            return [f"{repository} has no branch main"]
        if repository not in self.history:
            # Of its own, because the history of the other one ends at each fetched commit. Without
            # --branch it would be that of whatever is checked out in a repository on this machine.
            into = f"history/{repository}"
            self.remote(repository, "clone", "--quiet", "--bare", "--single-branch",
                        "--branch=main", "--no-tags", "--filter=tree:0", into=into)
            commits = git(f"{self.directory}/{into}", "rev-list", "HEAD")
            if commits is None:
                refuse(f"cannot read the history of {repository}")
            self.history[repository] = set(commits.split())
        return [] if commit in self.history[repository] else [
            f"commit {commit} is not in the history of the main branch of {repository}"]

    def remote(self, repository, *command, name=None, into=None):
        """The output of a command that reads a repository, or None if that has no `name`. Any
        other failure stops the check: it says nothing about the repository. into: the new
        directory for a clone."""
        url = f"{self.prefix}/{repository}"
        result = run_git(self.directory, *command, url, *filter(None, (name, into)))
        if result.returncode == 0:
            return result.stdout.strip()
        if not name or not re.search("couldn't find remote ref|not our ref", result.stderr):
            refuse(f"cannot read {url}: {' '.join(result.stderr.split())}")
        return None

    def releases(self, repository):
        """The versions of the releases of a repository, the lowest first."""
        tags = self.remote(repository, "ls-remote", "--tags")
        return sorted(re.findall(r"\trefs/tags/v([0-9]+\.[0-9]+\.[0-9]+)$", tags, re.M), key=number)

    def newest(self, repository):
        """The version of the newest release of a repository, or None if it has none."""
        return next(reversed(self.releases(repository)), None)

    def show(self, commit, path):
        """The text of a file, or None."""
        return git(self.directory, "show", f"{commit}:{path}")

    def pins(self, commit):
        """{NAME: (SHA256, URL)} of each NAME.lock beside the Makefile, or None for one that is not
        such a line."""
        names = [name for name in git(self.directory, "ls-tree", "--name-only",
                                      commit).splitlines() if name.endswith(".lock")]
        return {name.removesuffix(".lock"): self.pin(commit, name) for name in names}

    def pin(self, commit, name):
        # The bytes, because show() leaves out what is around the text, and the build does not.
        text = subprocess.run(["git", "-C", self.directory, "cat-file", "blob", f"{commit}:{name}"],
                              capture_output=True).stdout
        match = PIN.fullmatch(text)
        return match and tuple(part.decode() for part in match.groups())

    def content(self, commit, path):
        """What stands for the content of a library's directory or of the build options, or None.
        Two things in them get into no program: PATH/repository/, which a repository of its own
        does not have (D-246), and the kernel that QEMU boots. Nor does a comment on a line of its
        own in the build options."""
        pinned = re.search(rf"(?m)^([0-9a-f]{{40}}) https://\S+/{re.escape(path)}\.git$",
                           self.show(commit, SOURCES) or "")
        if pinned:
            commit = self.fetch(path, pinned[1])
            if commit is None:
                return None
        if path == TOOLCHAIN:
            lines = (self.show(commit, path) or "").splitlines()
            return [line for line in lines if not line.startswith(("KERNEL", "#"))] or None
        lines = (git(self.directory, "ls-tree", commit, f"{path}/") or "").splitlines()
        return [line for line in lines if not line.endswith(f"\t{path}/repository")] or None


class Wanted:
    """The libraries that the packages should contain."""
    def __init__(self, options, sources):
        self.sources, self.versions, self.used = sources, dict(options.library), set()
        self.main = sources.fetch(HERE, "refs/heads/main")
        if self.main is None:
            refuse(f"{HERE} has no branch main")
        self.sdk = options.sdk or sources.show(self.main, "scripts/sdk-version")
        if not self.sdk:
            refuse(f"the main branch of {HERE} has no scripts/sdk-version: say which with --sdk")
        self.commit = sources.fetch(HERE, f"refs/tags/sdk-{self.sdk}")
        if self.commit is None:
            refuse(f"{HERE} has no tag sdk-{self.sdk}: this SDK is not published yet. "
                   "--sdk names an older one")
        for problem in sources.off_main(HERE, self.commit):
            refuse(f"sdk-{self.sdk}: {problem}")
        newer = [] if options.sdk else self.others(self.main, (*IN_SDK, TOOLCHAIN))
        if newer:
            refuse(f"the main branch of {HERE} has a newer {' and '.join(newer)} than sdk-"
                   f"{self.sdk}: raise scripts/sdk-version and publish the SDK. If no package "
                   f"needs the change: --sdk {self.sdk}")
        self.pins = {}  # {the URL in a lock: (its SHA-256, the first package that has it)}

    def others(self, commit, paths):
        """Those of the paths that are missing at the commit or are not those of the SDK."""
        return [path for path in paths
                if (content := self.sources.content(commit, path)) is None
                or content != self.sources.content(self.commit, path)]

    def version(self, name):
        """The wanted release of a library, or None if it has none."""
        self.used.add(name)
        if name not in self.versions:
            self.versions[name] = self.sources.newest(name)
        version = self.versions[name]
        # The newest one is from a tag. One that --library names can be anything.
        if version:
            released = self.sources.fetch(name, f"refs/tags/v{version}")
            if released is None:
                refuse(f"{name} has no tag v{version}: this version is not released. "
                       "--library names another one")
            for problem in self.sources.off_main(name, released):
                refuse(f"{name} v{version} is no release: {problem}. --library names another one")
        return version

    def is_release(self, name, commit):
        """Whether NAME/ here at a commit is that of the wanted release, or None without one."""
        version = self.version(name)
        if version is None:
            return None
        released = self.sources.fetch(name, f"refs/tags/v{version}")
        content = released and self.sources.content(released, name)
        return bool(content) and content == self.sources.content(commit, name)

    def problems(self, name, version, pins):
        """What is wrong with the NAME.lock files of a package."""
        found = []
        for library, pin in sorted(pins.items()):
            if pin is None:
                found.append(f"{library}.lock is not one line with a SHA-256 and an https address")
                continue
            digest, url = pin
            # Its SHA-256 was compared when the package was built, so all have the same one.
            first, other = self.pins.setdefault(url, (digest, f"{name} {version}"))
            if first != digest:
                found.append(f"{library}.lock has another SHA-256 than that of {other}")
            if library == "sdk":
                found += self.sdk_problems(name, url, pins)
            else:
                wanted = self.version(library)
                right = f"{SITE}/{library}/releases/download/v{wanted}/{library}-{wanted}.tar.gz"
                if url != right:
                    found.append(f"built with {url}, not {right}" if wanted else
                                 f"built with {url}, but {library} has no release")
        return found

    def sdk_problems(self, name, url, pins):
        match = re.fullmatch(re.escape(f"{SITE}/{HERE}/releases/download/")
                             + r"sdk-([1-9][0-9]*)/slopinux-sdk-\1\.tar\.gz", url)
        commit = match and self.sources.fetch(HERE, f"refs/tags/sdk-{match[1]}")
        if not commit:
            return [f"built with {url}, which is no published SDK"]
        found = [f"its sdk-{match[1]}: {problem}"
                 for problem in self.sources.off_main(HERE, commit)]
        # A library with a lock of its own is used instead of the SDK's (D-260).
        return found + [f"{path} of its sdk-{match[1]} is not that of sdk-{self.sdk}"
                        for path in self.others(commit, parts(name)) if path not in pins]


def parts(name):
    """What a package contains of the SDK, or of the same directories here."""
    return ("sloplibc", *(() if name in WITHOUT_SLOPCRYPTO else ("slopcrypto",)), TOOLCHAIN)


def tag_problems(repository, tag, commit, sources):
    """Whether the tag of the release names the recorded commit."""
    tagged = sources.fetch(repository, f"refs/tags/{tag}")
    return [] if tagged == commit else [
        f"the record says commit {commit}, but the tag {tag} of {repository} is "
        f"{tagged or 'missing'}"]


def own_problems(name, version, commit, wanted, sources):
    """Those of a package made from Slopinux/slopinux, where the libraries lie beside it."""
    if sources.fetch(HERE, commit) != commit:
        return [f"{HERE} has no commit {commit}"]
    found = tag_problems(HERE, f"{name}-v{version}", commit, sources)
    if found:
        return found
    found += sources.off_main(HERE, commit)
    packages = tomllib.loads(sources.show(commit, BASE) or "")
    if packages.get(name, {}).get("version") != version:
        found.append(f"{BASE} of {HERE} does not have this version at {commit}")
    found += [f"{path} is not that of sdk-{wanted.sdk}"
              for path in wanted.others(commit, parts(name))]
    if name == "spam":  # sloptls is not in the SDK
        content, right = sources.content(commit, "sloptls"), wanted.is_release("sloptls", commit)
        if right is None and (not content or content != sources.content(wanted.main, "sloptls")):
            found.append(f"sloptls is not that of the main branch of {HERE}")
        elif right is False:
            found.append(f"sloptls is not that of its release {wanted.version('sloptls')}")
    return found


def bootstrap_problems(version, repository, commit, sources):
    """Whether the commit is that of the release which the starting package is from. Many commits
    have its version, and so can later releases of slopcc, but it is signed only with the first."""
    for release in sources.releases(repository):
        tagged = sources.fetch(repository, f"refs/tags/v{release}")
        text = tagged and sources.show(tagged, f"spam/recipes/{BOOTSTRAP}/package.toml")
        if text and tomllib.loads(text)["package"]["version"] == version:
            return [] if tagged == commit else [
                f"the record says commit {commit}, but the lowest release of {repository} with "
                f"this version is v{release}, commit {tagged}: record that. If the archive is not "
                f"from there, release {BOOTSTRAP} with a higher version"]
    return [f"no release of {repository}, a tag vX.Y.Z, has this version: record the commit of the "
            "release that the archive is from, with the version it has there"]


def problems(name, version, record, wanted, sources):
    repository, commit = record
    if repository == HERE:
        return own_problems(name, version, commit, wanted, sources)
    if name == BOOTSTRAP:
        found = bootstrap_problems(version, repository, commit, sources)
        if found:
            return found
    else:
        found = tag_problems(repository, f"v{version}", commit, sources)
        if found:
            return found
    found = sources.off_main(repository, commit)
    if name in IN_SDK:
        newest = sources.newest(name)
        return found if newest == version else [*found, f"{newest} is released, but has no record"]
    pins = sources.pins(commit)
    missing = [library for library in ("sdk", *LIBRARIES_OF.get(name, ())) if library not in pins]
    return found + [f"its commit has no {library}.lock" for library in missing] + \
        wanted.problems(name, version, pins)


def report(found):
    if found:
        refuse("\n  ".join(["the images have to wait for these:", *found]))


def sdk_stale(wanted):
    """The SDK itself, if its copy of a library is not the released one."""
    return [f"sdk-{wanted.sdk}: {name} is not that of its release {wanted.version(name)}"
            for name in IN_SDK if wanted.is_release(name, wanted.commit) is False]


def unused(options, wanted):
    """A misspelt name would otherwise look like a library that everybody has."""
    return [f"no package contains the library {name}"
            for name in sorted(options.library.keys() - wanted.used)]


def check_tags(options):
    """The packages of these tags, before they are signed."""
    with tempfile.TemporaryDirectory(prefix="released-inputs-") as directory:
        sources = Sources(directory, options.repositories)
        commits = {tag: sources.fetch(HERE, f"refs/tags/{'-v'.join(tag)}") for tag in options.tag}
        missing = ["-v".join(tag) for tag, commit in commits.items() if commit is None]
        if missing:
            refuse(f"{HERE} has no tag {', '.join(missing)}")
        wanted = Wanted(options, sources)
        found = sdk_stale(wanted) + [
            f"{name} {version}: {problem}" for (name, version), commit in commits.items()
            for problem in own_problems(name, version, commit, wanted, sources)]
    found = found or unused(options, wanted)
    if found:
        refuse("\n  ".join(["do not sign these:", *found]))
    print(f"released_inputs: PASS (tags, with the libraries of sdk-{wanted.sdk})")
    for tag, commit in commits.items():
        print(f"  {'-v'.join(tag)} {commit}")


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
    for old, new in RENAMED.items():  # an image that has the old package is checked all the same
        if new in newest:
            newest.pop(old, None)
    others = sorted(set(newest.values()) - locked)
    with tempfile.TemporaryDirectory(prefix="released-inputs-") as directory:
        sources = Sources(directory, options.repositories)
        wanted = Wanted(options, sources)
        report(sdk_stale(wanted) + [
            f"{key[0]} {key[1]}: {problem}" for key in [*sorted(locked), *others]
            for problem in problems(*key[:2], records[key], wanted, sources)])
    report(unused(options, wanted))
    print(f"released_inputs: PASS ({len(locked)} packages in the images; newest records in no "
          f"image: {', '.join(f'{name} {version}' for name, version, _ in others) or 'none'})")
    print(f"  the libraries of sdk-{wanted.sdk}, commit {wanted.commit}")
    for url, (digest, _) in sorted(wanted.pins.items()):
        print(f"  {digest} {url}")


def library(text):
    name, _, version = text.partition("=")
    if not re.fullmatch(r"[a-z0-9][a-z0-9-]*", name) or name == "sdk" \
            or not re.fullmatch(r"[0-9]+\.[0-9]+\.[0-9]+", version):
        raise argparse.ArgumentTypeError(f"not NAME=VERSION: {text}")
    return name, version


def release_tag(text):
    match = re.fullmatch(r"([a-z0-9][a-z0-9-]*)-v([0-9]+\.[0-9]+\.[0-9]+)", text)
    if not match:
        raise argparse.ArgumentTypeError(f"not NAME-vX.Y.Z: {text}")
    return match.groups()


def sdk(text):
    if not re.fullmatch(r"[1-9][0-9]*", text):
        raise argparse.ArgumentTypeError(f"not the number of an SDK: {text}")
    return text


def main():
    parser = argparse.ArgumentParser(description=__doc__,
                                     formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("locks", metavar="LOCK", type=Path, nargs="*")
    parser.add_argument("--sdk", type=sdk, metavar="N")
    parser.add_argument("--library", type=library, action="append", default=[],
                        metavar="NAME=VERSION")
    only = parser.add_mutually_exclusive_group()
    only.add_argument("--tag", type=release_tag, action="append", metavar="NAME-vX.Y.Z")
    only.add_argument("--records-only", action="store_true")
    parser.add_argument("--records", type=Path, default=ROOT / "packages/released.txt")
    parser.add_argument("--repositories", default=SITE)
    options = parser.parse_intermixed_args()
    options.library = dict(options.library)
    if options.tag:
        if options.locks:
            parser.error("--tag takes no LOCK; repeat --tag for each package")
        check_tags(options)
        return
    options.locks = options.locks or sorted((ROOT / "packages").glob("*.lock"))
    check(options)


if __name__ == "__main__":
    main()
