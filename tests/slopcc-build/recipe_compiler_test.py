#!/usr/bin/env python3
"""The recipes that take the C library from slopcc's package get one that has what they use (D-277).

The recipes are those of the releases that releases/programs.lock pins, if they name /deps/slopcc.
In a local repository that has only the slopcc of before that, 0.1.0 and 0.1.1, `spam build` must
refuse each before anything is fetched or run. With the package that slopcc-build/slopcc.lock pins
beside them, and a 0.2.0 without the library as D-261 plans it, SPAM must take that package, and the
recipe must build with the files that SPAM unpacked. A recipe that asks for slopcrypto gets a package
made here from slopcrypto's recipe. The build command is spam-build-fixture, SPAM
with a stand-in for the sandbox that runs no script; slopsh runs the script then, as in component-repository-test.py.
The packages 0.1.0, 0.1.1 and 0.2.0 are made here and have only a text in them.

As root only the last part runs, with the prepared package: `spam build` refuses root (D-112).

Environment: BUILD, MAKE, SLOPCC_DOWNLOADS, and ARCHIVE for component-repository-test.py.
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
ROLES = ("root", "targets", "snapshot", "timestamp")
OLD, WITHOUT_LIBRARY = ("0.1.0", "0.1.1"), "0.2.0"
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


def package(version):
    """A signed package slopcc: the prepared one, or a stand-in with another version."""
    tree = PREPARED
    if version:
        tree = WORK / "packages" / version
        (tree / "payload/bin").mkdir(parents=True)
        (tree / "payload/bin/slopcc").write_text(f"stands for slopcc {version}\n")
        text = (PREPARED / "package.toml").read_text()
        new, count = re.subn(r'(?m)^version = ".*"$', f'version = "{version}"', text)
        check(count == 1, f"the manifest of slopcc has {count} versions")
        (tree / "package.toml").write_text(new)
    out = WORK / "signed" / (version or "prepared")
    out.mkdir(parents=True)
    return Path(spam("package", tree, "--sign-key", WORK / "keys/package", "--output", out)["package"])


def crypto(files):
    """A signed package slopcrypto 0.1.0 with these files."""
    tree, out = WORK / "packages/slopcrypto", WORK / "signed/slopcrypto"
    shutil.copytree(files, tree / "payload")
    manifest = repositories.checkout("slopcrypto", WORK / "slopcrypto-repository") / \
        "recipe/package.toml.in"
    (tree / "package.toml").write_text(manifest.read_text().replace("@VERSION@", "0.1.0"))
    out.mkdir(parents=True)
    return Path(spam("package", tree, "--sign-key", WORK / "keys/package", "--output", out)["package"])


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
    """What `spam build` says, and the trees of slopcc's package that it showed to the build."""
    out = recipe.parent / "out"
    out.mkdir(exist_ok=True)
    status, output, errors = run(
        BUILD / "bin/spam-build-fixture", "build", recipe, "--sign-key", WORK / "keys/package",
        "--output", out, "--root", state)
    # The stand-in finds nothing to install in a real source, so no build may pass here.
    check(status == 1 and not any(out.iterdir()), f"{recipe}: status {status}: {output}{errors}")
    return output + errors, [Path(path) for path in re.findall(
        r"^.*stand-in: dependency slopcc at (.*)$", errors, re.M)]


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
    library = repositories.crypto_package(WORK)
    if not root:
        for key in ("package", *ROLES):
            spam("key", "generate", WORK / "keys" / key)
        old = [package(version) for version in OLD]
        current, signed = package(None), crypto(library)
        before = client("before", [*old, signed])
        after = client("after", [*old, current, package(WITHOUT_LIBRARY), signed])
        store = after / "store" / repositories.digest(current) / "root"
        library = after / "store" / repositories.digest(signed) / "root"

    for name, (recipe, places) in recipes.items():
        compiler = PREPARED / "payload"
        if not root:
            output, shown = build(recipe, before)
            check("the build dependencies cannot be resolved" in output and "slopcc@" in output
                  and not shown and not (before / "store").exists()
                  and not (before / "cache").exists(),
                  f"{name} is not refused with slopcc {' and '.join(OLD)}: {output}")
            output, shown = build(recipe, after)
            check(shown == [store], f"{name} does not get the pinned slopcc: {output}")
            compiler = store
        (WORK / name / "recipe/deps").mkdir(parents=True)
        (WORK / name / "recipe/deps/slopcc").symlink_to(compiler)
        if "/deps/slopcrypto/" in (recipe / "build.sh").read_text():
            (WORK / name / "recipe/deps/slopcrypto").symlink_to(library)
        repositories.run_recipe(WORK / name, recipe)
        built = repositories.modes(WORK / name / "recipe/build")
        check(built == dict.fromkeys(places, "0755"), f"the recipe of {name} installs {built}")

    if not root:  # Without the requirement the old one is taken, and this test would notice it.
        plain = shutil.copytree(recipes[names[0]][0], WORK / "plain/recipe")
        manifest = plain / "package.toml"
        text, count = re.subn(r'"slopcc@[^"]*"', '"slopcc"', manifest.read_text())
        check(count == 1, f"{names[0]} asks for {count} versions of slopcc")
        manifest.write_text(text)
        output, shown = build(plain, before)
        check(shown == [before / "store" / repositories.digest(old[-1]) / "root"],
              f"a recipe that asks for any slopcc does not get {OLD[-1]}: {output}")
    print(f"recipe-compiler-test: PASS ({len(names)} recipes, {checks} checks"
          + ("; as root without SPAM)" if root else ")"))


if __name__ == "__main__":
    main()
