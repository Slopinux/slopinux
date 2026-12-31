#!/usr/bin/env python3
"""The tree with the components' sources (make source-tree-test, D-287): what source-tree.py writes,
keeps, removes and refuses, in a small repository with two components and without a network. Last,
releases/sources.lock must have the commits of the releases that releases/programs.lock names, or
ones that differ from them only in tests, documents and scripts/, which has what makes the test images
and never a part of a program: a corrected test needs no release.

Environment: BUILD.
"""
import importlib.util
import os
from pathlib import Path
import re
import shutil
import subprocess
import sys

ROOT = Path(__file__).resolve().parents[2]
WORK = Path(os.environ["BUILD"]).resolve() / "test/source-tree"
HERE, DOWNLOADS, OUT = WORK / "here", WORK / "downloads", WORK / "here/build/source"
LOCK = HERE / "releases/sources.lock"
checks = 0

sys.path.insert(1, str(ROOT / "scripts"))
_spec = importlib.util.spec_from_file_location("source_tree", ROOT / "scripts/source-tree.py")
source_tree = importlib.util.module_from_spec(_spec)
_spec.loader.exec_module(source_tree)


def check(ok, what):
    global checks
    checks += 1
    if not ok:
        raise SystemExit(f"source-tree-test: FAIL: {what}")


def git(directory, *args):
    environment = {name: value for name, value in os.environ.items() if not name.startswith("GIT_")}
    who = ["-c", "user.name=test", "-c", "user.email=test@release.invalid"]
    return subprocess.run(["git", "-C", directory, *who, *args], capture_output=True, text=True, check=True,
                          env=environment | {"GIT_CONFIG_GLOBAL": "/dev/null"}).stdout.strip()


def commit(directory, files):
    """A commit with these files added; {path: content}, a link being "-> TARGET"."""
    if not (directory / ".git").exists():
        directory.mkdir(parents=True, exist_ok=True)
        git(directory, "init", "--quiet")
    for name, content in files.items():
        path = directory / name
        path.parent.mkdir(parents=True, exist_ok=True)
        path.unlink(missing_ok=True)
        if content.startswith("-> "):
            path.symlink_to(content[3:])
        else:
            path.write_text(content)
            path.chmod(0o755 if content.startswith("#!") else 0o644)
    git(directory, "add", "--all")
    git(directory, "commit", "--quiet", "--message", "test")
    return git(directory, "rev-parse", "HEAD")


def run():
    """source-tree.py of the small repository. Its git takes https://release.invalid/ from WORK."""
    return subprocess.run([sys.executable, "-B", HERE / "scripts/source-tree.py", LOCK, DOWNLOADS, OUT],
                          env=dict(os.environ, PATH=f"{WORK / 'bin'}:{os.environ['PATH']}"),
                          capture_output=True, text=True, timeout=60, check=False)


def state():
    """What is in OUT, with the time of each file."""
    found = {}
    for path in OUT.rglob("*") if OUT.exists() else ():
        name = path.relative_to(OUT).as_posix()
        if path.is_symlink():
            found[name] = f"-> {os.readlink(path)}"
        elif path.is_file():
            found[name] = path.read_text(), path.stat().st_mode & 0o777, path.stat().st_mtime_ns
    return found


def made(what, expected):
    result = run()
    check(result.returncode == 0, f"{what}: {result.stderr}")
    found = {name: value if isinstance(value, str) else value[0] for name, value in state().items()
             if name != "SOURCES" and not name.startswith("scripts/")}
    check(found == expected, f"{what}: {found}")


def refused(what, reason):
    before = state()
    result = run()
    messages = [line for line in result.stderr.splitlines() if line.startswith("source-tree: ")]
    check(result.returncode == 1 and len(messages) == 1 and reason in messages[0],
          f"{what}: status {result.returncode}: {result.stderr}")
    check(state() == before, f"{what} changed files")


def pin(**commits):
    LOCK.write_text("".join(f"{number} https://release.invalid/{name}.git\n"
                            for name, number in commits.items()))


def small_repository():
    shutil.rmtree(WORK, ignore_errors=True)
    real = shutil.which("git")
    (WORK / "bin").mkdir(parents=True)
    (WORK / "bin/git").write_text(f"""#!/bin/sh
case " $* " in *" fetch "*) echo fetched >>"{WORK}/calls" ;; esac
# git's other half may still write when the program has ended.
case " $* " in *" fetch "*" {'0' * 40} "*) (sleep 1; echo "fatal: a late line" >&2) >/dev/null & ;; esac
export GIT_TRACE="{WORK}/trace"
exec "{real}" -c "url.file://{WORK}/.insteadOf=https://release.invalid/" "$@"
""")
    (WORK / "bin/git").chmod(0o755)
    (WORK / "calls").write_text("")
    for name in ("one.git", "two.git"):  # as GitHub, which gives any commit that a branch has
        (WORK / name).mkdir()
        git(WORK / name, "init", "--quiet")
        git(WORK / name, "config", "uploadpack.allowAnySHA1InWant", "true")
    scripts = {f"scripts/{name}.py": (ROOT / f"scripts/{name}.py").read_text()
               for name in ("source-tree", "file_set")}
    commit(HERE, scripts | {".gitignore": "/build/\n", "Makefile": "all:\n", "config/unit": "a unit\n",
                            "config/enabled": "-> unit", "releases/sources.lock": ""})
    return {".gitignore": "/build/\n", "Makefile": "all:\n", "config/unit": "a unit\n",
            "config/enabled": "-> unit"}


def beyond_tests(store, url, released, commit):
    """The files that differ between two commits of a repository and could change its programs."""
    with source_tree.file_set.alone():
        for number in released, commit:
            source_tree.component("", number, url, store)  # fetches it
    names = source_tree.git("-C", store, "diff", "--name-only", "-z", released, commit).stdout
    return [name for name in names.split("\0")[:-1]
            if not name.startswith(("tests/", "scripts/", "docs/")) and not name.endswith(".md")]


def main():
    own = small_repository()
    one = commit(WORK / "one.git", {
        "one/main.c": "one\n", "tests/one/run": "#!/bin/sh\n", "tests/one/link": "-> run", "LICENSE": "MIT\n",
        "Makefile": "component:\n", "docs/one/STATUS.md": "\n", "recipe/build.sh": "\n",
        ".github/workflows/component.yml": "\n"})
    two = commit(WORK / "two.git", {"two/two.h": "two\n"})
    first = {"one/main.c": "one\n", "tests/one/run": "#!/bin/sh\n", "tests/one/link": "-> run",
             "recipes/one/build.sh": "\n"}

    def expected(*parts):
        files = {"releases/sources.lock": LOCK.read_text()}
        for part in parts:
            files |= part
        return files

    pin(one=one, two=two)
    made("two components", expected(own, first, {"two/two.h": "two\n"}))
    check((OUT / "SOURCES").read_text() == f"one {one}\ntwo {two}\n", "SOURCES")
    check(state()["tests/one/run"][1] == 0o755 and state()["one/main.c"][1] == 0o644, "the modes")
    before = state()
    made("again", expected(own, first, {"two/two.h": "two\n"}))
    check({n: v for n, v in state().items() if n != "SOURCES"} ==
          {n: v for n, v in before.items() if n != "SOURCES"}, "a second run wrote a file")
    check((WORK / "calls").read_text().count("fetched") == 2, "a second run fetched something")
    # It would go on in the background and write the file `shallow` that the next fetch has read.
    trace = (WORK / "trace").read_text()
    check(trace.count("fetch --quiet") >= 2 and "maintenance run" not in trace,
          "a fetch starts git's maintenance")
    # component-repository-test makes a repository with the same function, and then walks through it.
    os.environ["PATH"] = f"{WORK / 'bin'}:{os.environ['PATH']}"
    new = WORK / "new"
    new.mkdir()
    for args in (["init", "--quiet"], ["-c", "user.name=test", "-c", "user.email=test@release.invalid",
                                       "commit", "--quiet", "--allow-empty", "--message", "one"]):
        check(source_tree.git("-C", new, *args).returncode == 0, f"git {args} failed")
    trace = (WORK / "trace").read_text()
    check("commit --quiet" in trace and "maintenance run" not in trace, "a commit starts git's maintenance")

    # Changes here that are not committed, a new file, a deleted one, and what does not belong there.
    (HERE / "Makefile").write_text("all: more\n")
    (HERE / "new").write_text("new\n")
    (HERE / "config/enabled").unlink()
    (HERE / "build/ignored").write_text("\n")
    (OUT / "one/old.c").write_text("old\n")
    (OUT / "one/main.c").unlink()
    (OUT / "one/main.c").symlink_to(HERE / "new")
    (OUT / "two/two.h").chmod(0o600)
    (OUT / "left/over").mkdir(parents=True)
    (OUT / "build/obj").mkdir(parents=True)
    (OUT / "build/obj/main.o").write_text("object\n")
    changed = {name: text for name, text in own.items() if name != "config/enabled"}
    changed |= {"Makefile": "all: more\n", "new": "new\n", "build/obj/main.o": "object\n"}
    made("changes", expected(changed, first, {"two/two.h": "two\n"}))
    check(state()["two/two.h"][1] == 0o644 and not (OUT / "left").exists(), "a mode or a directory is left")
    check((HERE / "new").read_text() == "new\n", "it wrote through a link")

    # Another release: only what it changes is written.
    before = state()
    (WORK / "two.git/two/two.h").unlink()
    pin(one=one, two=commit(WORK / "two.git", {"two/other.h": "other\n"}))
    made("another release", expected(changed, first, {"two/other.h": "other\n"}))
    check(state()["one/main.c"] == before["one/main.c"], "it wrote a file that is the same")

    # The same file in two places: only if it is the same.
    good = LOCK.read_text()
    (HERE / "one").mkdir()
    (HERE / "one/main.c").write_text("one\n")
    made("the same file here", expected(changed, first, {"two/other.h": "other\n"}))
    (HERE / "one/main.c").write_text("another\n")
    refused("another file here", "one/main.c of one is not the one of this repository")
    shutil.rmtree(HERE / "one")
    third = commit(WORK / "two.git", {"one/main.c": "another\n"})
    LOCK.write_text(good.splitlines()[0] + f"\n{third} https://release.invalid/two.git\n")
    refused("another file of another component", "one/main.c of two is not the one of one")

    for what, lock in (("an empty line", good + "\n"), ("a short commit", good.replace(one, one[:12])),
                       ("no https address", good.replace("https:", "http:")),
                       ("a component twice", good + good)):
        LOCK.write_text(lock)
        refused(what, "not the commit and the https address of another repository")
    LOCK.write_text(good.replace(one, "0" * 40))
    refused("no such commit", f"cannot fetch the commit {'0' * 40} of https://release.invalid/one.git")
    LOCK.unlink()
    refused("no lock", "No such file")
    LOCK.write_text(good)
    (OUT / "SOURCES").unlink()
    refused("a directory of somebody else", "is not empty and was not made by this program")

    # The two locks of this repository name the same releases.
    store = WORK / "two.git/.git"
    tests = commit(WORK / "two.git", {"tests/two/run": "another\n", "scripts/image.py": "\n",
                                           "docs/two/STATUS.md": "\n", "README.md": "\n"})
    check(beyond_tests(store, "", third, tests) == [], "tests, scripts and documents need no release")
    source = commit(WORK / "two.git", {"two/other.h": "fixed\n", "settings.mk": "\n", "tests.c": "\n"})
    check(beyond_tests(store, "", third, source) == ["settings.mk", "tests.c", "two/other.h"],
          "another source was not noticed")
    store = Path(os.environ["SLOPCC_DOWNLOADS"]).absolute() / "sources.git"
    published = {}
    for line in (ROOT / "packages/released.txt").read_text().splitlines():
        if not line.startswith("#"):
            name, version, _, repository, number = line.split()
            published[name, version] = repository, number
    sources = source_tree.read(ROOT / "releases/sources.lock")
    check(list(sources) == sorted(sources), "releases/sources.lock is not sorted")
    for name, version in re.findall(r"/Slopinux/([a-z0-9-]+)/releases/download/v([0-9.]+)/",
                                    (ROOT / "releases/programs.lock").read_text()):
        if name in sources and (name, version) in published:  # a test-only package is not
            repository, released = published[name, version]
            pinned, url = sources[name]
            other = [] if pinned == released else beyond_tests(store, url, released, pinned)
            check(repository == name and not other,
                  f"releases/sources.lock does not have the sources of {name} {version}: {other}")
    print(f"source-tree-test: PASS ({checks} checks)")


if __name__ == "__main__":
    main()
