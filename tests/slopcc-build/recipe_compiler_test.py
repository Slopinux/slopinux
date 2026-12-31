#!/usr/bin/env python3
"""The recipes work with every slopcc from 0.1.2 on, with the C library from the package sloplibc (D-261).

The recipes are those of the releases that releases/programs.lock pins, if they name /deps/slopcc.
In a local repository that has only the slopcc of before that, 0.1.0 and 0.1.1, `spam build` must
refuse each before anything is fetched or run. With the slopcc that slopcc-build/slopcc.lock pins beside
them, which has no library, SPAM must take that one and the pinned package of sloplibc, and the recipe must
build with the files that SPAM unpacked. With a slopcc that has the library too, as before 0.2.0, it must
give the same programs. A recipe that asks for slopcrypto gets a package made here from slopcrypto's recipe.
The build command is spam-build-fixture, SPAM with a stand-in for the sandbox that runs no script; slopsh runs
the script then, as in component-repository-test.py. The packages 0.1.0 and 0.1.1 are made here and have only
a text in them.

As root only the last part runs, with the prepared package: `spam build` refuses root (D-112).

Environment: BUILD, MAKE, SLOPCC_DOWNLOADS, SLOPLIBC_TREE, the tree of its package, and ARCHIVE for
component-repository-test.py.
"""
import importlib.util
import io
import json
import os
from pathlib import Path
import re
import shutil
import subprocess
import sys
import tarfile
import time
import tomllib

ROOT = Path(__file__).resolve().parents[2]
spec = importlib.util.spec_from_file_location(
    "repositories", ROOT / "scripts/tests/component-repository-test.py")
repositories = importlib.util.module_from_spec(spec)
spec.loader.exec_module(repositories)
BUILD = repositories.BUILD
WORK = BUILD / "test/slopcc/recipe-compiler"
PREPARED = BUILD / "slopcc-packages/packages/slopcc"
SLOPLIBC = Path(os.environ["SLOPLIBC_TREE"])
ROLES = ("root", "targets", "snapshot", "timestamp")
OLD = ("0.1.0", "0.1.1")
checks = 0


def check(ok, what):
    global checks
    checks += 1
    if not ok:
        raise SystemExit(f"recipe-compiler-test: FAIL: {what}")


def run(*command, **options):
    result = subprocess.run([*map(str, command)], text=True, stdin=subprocess.DEVNULL,
                            capture_output=True, timeout=120, **options)
    return result.returncode, result.stdout, result.stderr


def spam(*command):
    status, output, errors = run(BUILD / "bin/spam", *command, "--json")
    check(status == 0, f"spam {command[0]}: {output}{errors}")
    return json.loads(output)


def released():
    """{name: (the directory of its recipe, the places of its programs)} of the releases that
    releases/programs.lock pins and that are built with slopcc."""
    found = {}
    for line in (ROOT / "releases/programs.lock").read_text().splitlines():
        sha256, url = line.split()
        content = repositories.slopcc_pin.fetch(sha256, url, repositories.DOWNLOADS)
        with tarfile.open(fileobj=io.BytesIO(content)) as archive:
            text = archive.extractfile("release/tree/package.toml").read().decode()
            name = tomllib.loads(text)["package"]["name"]
            files = [member for member in archive if member.name.startswith("release/recipe/")]
            script = [member for member in files if member.name == "release/recipe/build.sh"]
            if not script or b"/deps/slopcc/" not in archive.extractfile(script[0]).read():
                continue
            archive.extractall(WORK / name, files, filter="data")
            places = [member.name.removeprefix("release/tree/payload/") for member in archive
                      if member.isfile() and member.name.startswith("release/tree/payload/")]
        found[name] = WORK / name / "release/recipe", places
    return found


def older(version):
    """The tree of slopcc's package with another version and a text in the place of the programs."""
    tree = WORK / "packages" / version
    (tree / "payload").mkdir(parents=True)
    text = (PREPARED / "package.toml").read_text()
    new, count = re.subn(r'(?m)^version = ".*"$', f'version = "{version}"', text)
    check(count == 1, f"the manifest of slopcc has {count} versions")
    new, count = re.subn(r'(?m)^runtime = \["sloplibc"\]$', "runtime = []", new)
    check(count == 1, "the manifest of slopcc has other dependencies than sloplibc")
    (tree / "payload/bin").mkdir()
    (tree / "payload/bin/slopcc").write_text(f"stands for slopcc {version}\n")
    (tree / "package.toml").write_text(new)
    return tree


def with_library():
    """The files of the pinned slopcc and of sloplibc together, as in slopcc's package before 0.2.0."""
    both = WORK / "with-library/payload"
    shutil.copytree(PREPARED / "payload", both)
    check([path.name for path in both.iterdir()] == ["bin"], "slopcc's package has more than programs")
    shutil.copytree(SLOPLIBC / "payload", both, dirs_exist_ok=True)
    return both


def package(tree):
    """The signed package of a tree."""
    out = WORK / "signed" / tree.name
    out.mkdir(parents=True)
    return Path(spam("package", tree, "--sign-key", WORK / "keys/package", "--output", out)["package"])


def crypto(files):
    """The tree of a package slopcrypto 0.1.0 with these files."""
    tree = WORK / "packages/slopcrypto"
    shutil.copytree(files, tree / "payload")
    manifest = repositories.checkout("slopcrypto", WORK / "slopcrypto-repository") / \
        "recipe/package.toml.in"
    (tree / "package.toml").write_text(manifest.read_text().replace("@VERSION@", "0.1.0"))
    return tree


def client(name, archives):
    """The state directory of a user with a repository that has these packages."""
    expires = time.strftime("%Y-%m-%dT%H:%M:%SZ", time.gmtime(time.time() + 86400))
    signing = {role: ("--expires", f"{role}={expires}", "--signing-key", WORK / "keys" / role)
               for role in ROLES}
    repository, state = WORK / name / "repository", WORK / name / "state"
    repository.parent.mkdir()
    anchor = ("--root-sha256", spam(
        "repo", "create", repository, "--name", "dev",
        *(word for role in ROLES for word in (
            "--role-key", f"{role}={WORK / 'keys' / role}.pub", *signing[role])))["root_sha256"])
    spam("repo", "publish", repository, *archives, *anchor,
         "--publisher-key", WORK / "keys/package.pub",
         *(word for role in ROLES[1:] for word in signing[role]))
    spam("repo", "add", "dev", repository, *anchor, "--root", state)
    return state


def build(recipe, state):
    """What `spam build` says, and {name: tree} of the packages that it showed to the build."""
    out = recipe.parent / "out"
    out.mkdir(exist_ok=True)
    status, output, errors = run(
        BUILD / "bin/spam-build-fixture", "build", recipe, "--sign-key", WORK / "keys/package",
        "--output", out, "--root", state)
    # The stand-in finds nothing to install in a real source, so no build may pass here.
    check(status == 1 and not any(out.iterdir()), f"{recipe}: status {status}: {output}{errors}")
    return output + errors, {name: Path(path) for name, path in re.findall(
        r"^.*stand-in: dependency (\S+) at (.*)$", errors, re.M)}


def main():
    # A run that was stopped during `spam build` leaves directories that nobody may write to.
    for top, directories, _ in os.walk(WORK):
        for name in directories:
            if not os.path.islink(os.path.join(top, name)):
                os.chmod(os.path.join(top, name), 0o700)
    if WORK.exists():
        shutil.rmtree(WORK)
    os.umask(0o022)
    (WORK / "keys").mkdir(parents=True, mode=0o700)
    recipes = released()
    names = sorted(recipes)
    check(len(names) >= 13, f"only {names} are built with slopcc")
    root = os.geteuid() == 0
    packages = {"slopcc": PREPARED, "sloplibc": SLOPLIBC,
                "slopcrypto": crypto(repositories.crypto_package(WORK))}
    shown = {name: tree / "payload" for name, tree in packages.items()}
    if not root:
        for key in ("package", *ROLES):
            spam("key", "generate", WORK / "keys" / key)
        old = [package(older(version)) for version in OLD]
        signed = {name: package(tree) for name, tree in packages.items()}
        before = client("before", [*old, signed["sloplibc"], signed["slopcrypto"]])
        after = client("after", [*old, *signed.values()])
        shown = {name: after / "store" / repositories.digest(path) / "root" for name, path in signed.items()}

    both = with_library()
    for name, (recipe, places) in recipes.items():
        asks = {ask.partition("@")[0] for ask in
                tomllib.loads((recipe / "package.toml").read_text())["dependencies"]["build"]}
        if not root:
            output, found = build(recipe, before)
            check("the build dependencies cannot be resolved" in output and "slopcc@" in output
                  and not found and not (before / "store").exists()
                  and not (before / "cache").exists(),
                  f"{name} is not refused with slopcc {' and '.join(OLD)}: {output}")
            output, found = build(recipe, after)
            check(found == {ask: shown[ask] for ask in asks}, f"{name} gets {found}: {output}")
        for compilers in (shown["slopcc"], both):
            work = WORK / name / compilers.parent.name
            (work / "recipe/deps").mkdir(parents=True)
            for ask in asks:
                (work / "recipe/deps" / ask).symlink_to(compilers if ask == "slopcc" else shown[ask])
            repositories.run_recipe(work, recipe)
            built = repositories.contents(work / "recipe/build")
            check(repositories.modes(work / "recipe/build") == dict.fromkeys(places, "0755"),
                  f"the recipe of {name} installs {sorted(built)}")
            check(built == repositories.contents(WORK / name / shown["slopcc"].parent.name / "recipe/build"),
                  f"{name} is another program with a slopcc that has the library")

    if not root:  # Without the requirement the old one is taken, and this test would notice it.
        plain = shutil.copytree(recipes[names[0]][0], WORK / "plain/recipe")
        manifest = plain / "package.toml"
        text, count = re.subn(r'"slopcc@[^"]*"', '"slopcc"', manifest.read_text())
        check(count == 1, f"{names[0]} asks for {count} versions of slopcc")
        manifest.write_text(text)
        output, found = build(plain, before)
        check(found["slopcc"] == before / "store" / repositories.digest(old[-1]) / "root",
              f"a recipe that asks for any slopcc does not get {OLD[-1]}: {output}")
    print(f"recipe-compiler-test: PASS ({len(names)} recipes, {checks} checks"
          + ("; as root without SPAM)" if root else ")"))


if __name__ == "__main__":
    main()
