#!/usr/bin/env python3
"""Write slopfetch's future repository with split-component.py and work in it (D-246).

split-component.py reads only commits, so the files here, committed or not, first become a
commit of a clone in BUILD/test/split/. The repository written from it must be the same when it is
written again, keep every commit's author, dates, message and files (also in a made-up history with
merges and renames, and in one with the same change on two branches), and lie on its own: its Makefile fetches the SDK that sdk.lock pins from a
curl that serves the archive of `make sdk-archive`, and `make check` and `make release` pass
with the ordinary build's program. The release's recipe is built with slopcc on this host, and
that program must pass slopfetch's tests too. What must fail: a file left out of the
repository or of its list, a wrong archive, SDK, version or commit.

sdk-boot-test.py boots the program in such a repository and uses write() of this file.

Environment: that of sdk-test.py.
"""
import importlib.util
import os
from pathlib import Path
import re
import shutil
import subprocess
import sys
import tarfile


def load(name, path):
    spec = importlib.util.spec_from_file_location(name, path)
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    return module


sdk_test = load("sdk_test", Path(__file__).with_name("sdk-test.py"))
ROOT, BUILD, ARCHIVE = sdk_test.ROOT, sdk_test.BUILD, sdk_test.ARCHIVE
SCRIPT = ROOT / "scripts/split-component.py"
split = load("split", SCRIPT)
WORK = BUILD / "test" / "split"
URL = f"https://sdk.invalid/{ARCHIVE.name}"  # a name that no network has
IDENTITY = {f"GIT_{who}_{what}": value for who in ("AUTHOR", "COMMITTER") for what, value in
            (("NAME", "Test"), ("EMAIL", "test@example.invalid"), ("DATE", "1700000000 +0230"))}
# spam package refuses root (D-112), and CI also runs this suite as root: make then runs as
# this user. Group 0 lets it pass a /root that others may not enter.
USER = {"user": 65534, "group": 0, "extra_groups": []} if os.geteuid() == 0 else {}
CURL = """#!/bin/sh
# Stands for curl: gives the archive to exactly the command the Makefile should run.
new=build/{name}.part
[ "$*" = "--fail --silent --show-error --location --proto =https --output $new {url}" ] ||
    {{ echo "curl: unexpected: $*" >&2; exit 1; }}
[ ! -e "{served}.broken" ] || {{ echo half >"$new"; echo "curl: broken" >&2; exit 18; }}
cp "{served}" "$new"
"""
checks = 0


def check(ok, what):
    global checks
    checks += 1
    if not ok:
        raise SystemExit(f"split-test: FAIL: {what}")


def git(directory, *args, **options):
    return split.git(directory, *args, **options)


def snapshot(directory):
    """A clone of this repository whose last commit has the files that are here now."""
    git(ROOT, "clone", "--quiet", "--shared", "--no-checkout", ".", directory)
    git(directory, f"--work-tree={ROOT}", "add", "--all")
    git(directory, "commit", "--quiet", "--allow-empty", "--message", "The working tree",
        env=IDENTITY)


def run_script(source, out, *more, env=None, full=False):
    """CI checks out one commit, which the script refuses if full is set."""
    commit = git(source, "rev-parse", "HEAD").strip()
    result = subprocess.run(
        [sys.executable, "-B", SCRIPT, "slopfetch", out, "--sdk-url", URL,
         "--sdk-sha256", sdk_test.hashlib.sha256(ARCHIVE.read_bytes()).hexdigest(),
         "--workflow", commit, *([] if full else ["--allow-shallow"]), *more],
        cwd=source, env={**os.environ, **(env or {})}, text=True, stdout=subprocess.PIPE,
        stderr=subprocess.STDOUT)
    return result.returncode, result.stdout


def write(work):
    """The repository of slopfetch in work/slopfetch, written from a snapshot in work/source."""
    snapshot(work / "source")
    status, output = run_script(work / "source", work / "slopfetch")
    if status != 0:
        raise SystemExit(output)
    return work / "slopfetch"


def commits(repository, *selection):
    """[(ID, author, dates and message)], the oldest first."""
    log = git(repository, "log", "--topo-order", "--reverse",
              "--format=%H%x00%an%x00%ae%x00%ad%x00%cn%x00%ce%x00%cd%x00%B%x01", "--date=raw",
              *selection)
    return [tuple(entry.strip("\n").split("\0", 1)) for entry in log.split("\x01")[:-1]]


def same_history(source, paths, out, what):
    """main of out has the commits of source that changed paths, with the same files."""
    old, new = commits(source, "HEAD", "--", *paths), commits(out, "main")
    check([entry for _, entry in old] == [entry for _, entry in new] and new,
          f"{what}: other commits, authors, dates or messages")
    for (before, _), (after, _) in zip(old, new):
        check(split.files(source, before, *paths) == split.files(out, after),
              f"{what}: {after} has other files than {before}")
    return new


def test_history():
    """A history with what real ones have: other files, merges of both kinds, a conflict,
    renames into and out of the paths, a deletion, modes and unusual names."""
    source, out = WORK / "history", WORK / "history-out"
    git(WORK, "init", "--quiet", "--initial-branch=main", source)
    clock = 1700000000

    def commit(message, changes, *merge):
        nonlocal clock
        clock += 60
        env = {**IDENTITY, "GIT_AUTHOR_NAME": "Zażółć", "GIT_AUTHOR_DATE": f"{clock} -0700",
               "GIT_COMMITTER_DATE": f"{clock + 7} +0530"}
        if merge:  # both sides change one file: the result is written below
            subprocess.run(["git", "-C", source, "merge", "--quiet", "--no-commit", "--no-ff",
                            *merge], env={**split.ENV, **env}, capture_output=True)
        for name, content in changes.items():
            path = source / name
            path.parent.mkdir(parents=True, exist_ok=True)
            if content is None:
                path.unlink()
            else:
                path.write_text(content)
                path.chmod(0o755 if name.endswith(".sh") else 0o644)
        git(source, "add", "--all")
        git(source, "commit", "--quiet", "--message", message, env=env)

    text = "".join(f"line {n}\n" for n in range(40))
    commit("start", {"tool/a": text, "tool/run.sh": "x\n", "LICENSE": "free\n", "old/b": text})
    commit("other files only", {"other/x": "1\n"})
    commit("move into the paths\n\nwith a body\n\nKey: value", {"old/b": None, "tool/b": text})
    git(source, "checkout", "--quiet", "-b", "side")
    commit("side: change a", {"tool/a": text + "side\n", "tool/sp ä ce": "1\n"})
    git(source, "checkout", "--quiet", "-b", "elsewhere", "main")
    commit("elsewhere", {"other/x": "2\n"})
    git(source, "checkout", "--quiet", "main")
    commit("main: change a", {"tool/a": text + "main\n"})
    commit("merge without a change here", {}, "elsewhere")
    commit("merge with a conflict", {"tool/a": text + "both\n"}, "side")
    commit("move out of the paths", {"tool/b": None, "other/b": text})
    commit("change LICENSE and more", {"LICENSE": "freer\n", "other/x": "3\n"})

    paths = ("LICENSE", "tool")
    before = {path: path.read_bytes() for path in source.rglob("*") if path.is_file()}
    split.history(source, git(source, "rev-parse", "HEAD").strip(), paths, out)
    check(before == {path: path.read_bytes() for path in source.rglob("*") if path.is_file()},
          "the script changed the repository it reads")
    new = same_history(source, paths, out, "made-up history")
    graph = git(out, "log", "--topo-order", "--reverse", "--format=%s: %p", "main").splitlines()
    check([line.split(":")[0] for line in graph if len(line.split(": ")[-1].split()) == 2]
          == ["merge with a conflict"] and len(new) == 7, f"made-up history: {graph}")
    # Written again later, main only grows.
    split.history(source, git(source, "rev-parse", "HEAD~").strip(), paths, WORK / "history-old")
    check(git(WORK / "history-old", "rev-parse", "main").strip() == new[-2][0],
          "made-up history: an earlier commit gives another history")


def test_same_change():
    """Of the same change on two merged branches the history has one commit, the first
    parent's. So a later main need not contain an earlier one, and the check before a push that the
    script's help names must notice it."""
    source = WORK / "same"
    git(WORK, "init", "--quiet", "--initial-branch=main", source)

    def commit(message, content):
        (source / "tool").write_text(content)
        git(source, "add", "--all")
        git(source, "commit", "--quiet", "--message", message, env=IDENTITY)

    def written(name, expected):
        split.history(source, git(source, "rev-parse", "HEAD").strip(), ("tool",), WORK / name)
        found = git(WORK / name, "log", "--reverse", "--format=%s", "main").splitlines()
        check(found == expected, f"the same change twice, {name}: {found}")

    def contained(earlier, later):
        git(WORK / later, "fetch", "--quiet", WORK / earlier, "main")
        return subprocess.run(["git", "-C", WORK / later, "merge-base", "--is-ancestor",
                               "FETCH_HEAD", "main"], env=split.ENV).returncode == 0

    commit("start", "1\n")
    git(source, "branch", "side")
    commit("change", "2\n")
    written("same-1", ["start", "change"])
    git(source, "checkout", "--quiet", "side")
    commit("the same change", "2\n")
    git(source, "checkout", "--quiet", "main")
    git(source, "merge", "--quiet", "--no-edit", "side", env=IDENTITY)
    commit("another change", "3\n")
    written("same-2", ["start", "change", "another change"])
    check(contained("same-1", "same-2"), "the later main does not contain the earlier one")
    git(source, "checkout", "--quiet", "side")
    git(source, "merge", "--quiet", "--no-edit", "--no-ff", "main~2", env=IDENTITY)
    commit("another change", "3\n")
    written("same-3", ["start", "the same change", "another change"])
    check(not contained("same-1", "same-3"), "a main without the earlier one is not noticed")


def test_written(source, out):
    """The branches, and that nothing else decides what they are."""
    (WORK / "settings/git").mkdir(parents=True)
    (WORK / "settings/git/ignore").write_text("CLAUDE.md\n*.lock\n")
    (WORK / "settings/git/attributes").write_text("*.md ident eol=crlf\n")
    os.umask(0o077)
    status, output = run_script(source, WORK / "again", env={
        "TZ": "Asia/Tokyo", "GIT_AUTHOR_NAME": "Somebody", "GIT_COMMITTER_DATE": "1 +0000",
        "GIT_DIR": "/nowhere", "XDG_CONFIG_HOME": str(WORK / "settings")})
    os.umask(0o022)
    check(status == 0, output)
    check(git(out, "for-each-ref") == git(WORK / "again", "for-each-ref"),
          "written twice, the repository is different")
    check(git(out, "for-each-ref", "--format=%(refname)").split()
          == [f"refs/heads/{split.BRANCH}", "refs/heads/main"], "other branches")
    paths = split.PATHS["slopfetch"]
    same_history(source, paths, out, "slopfetch")
    check(split.files(out, "main") == split.files(source, "HEAD", *paths), "main: other files")
    check(git(out, "rev-parse", f"{split.BRANCH}^") == git(out, "rev-parse", "main"),
          f"{split.BRANCH} is not one commit on top of main")

    # On top: every file is still there, and only documents and the CI differ.
    old, new = split.files(out, "main"), split.files(out, split.BRANCH)
    moved = {name.removeprefix("slopfetch/repository/"): entry for name, entry in old.items()}
    check(moved.keys() | {"sdk.lock"} == new.keys(), f"a file was lost or added: {sorted(new)}")
    changed = {name for name in moved if moved[name] != new[name]}
    check(".github/workflows/ci.yml" in changed
          and all(name.startswith("docs/slopfetch/") and name.endswith(".md")
                  for name in changed - {".github/workflows/ci.yml"}), f"changed: {changed}")
    for name in new:
        text = (out / name).read_text()
        check(str(ROOT) not in text, f"{name} names this repository's directory")
        check(not name.endswith(".md") or not re.search(r"\]\(\.\./", text),
              f"{name} has a link out of the repository")


def test_refusals(source):
    def refused(message, *more):
        status, output = run_script(source, WORK / "refused", *more)
        check(status == 1 and message in output, f"expected '{message}': {output}")
        check(not (WORK / "refused").exists(), f"{message}: something was written")

    refused("the SDK of the commit", "--sdk-url", URL.replace(".tar.gz", "0.tar.gz"))
    refused("the SDK of the commit", "--sdk-url", URL.replace("https", "http"))
    refused("is not a SHA-256", "--sdk-sha256", "0" * 63)
    refused("the full ID of a commit with", "--workflow", "main")
    refused("git ls-tree failed", "--workflow", "0" * 40)
    refused("git rev-parse failed", "--commit", "nothing")
    status, output = run_script(source, source)
    check(status == 1 and "exists already" in output, output)
    git(WORK, "clone", "--quiet", "--depth", "1", source.as_uri(), WORK / "shallow")
    status, output = run_script(WORK / "shallow", WORK / "refused", full=True)
    check(status == 1 and "has not the whole history" in output
          and not (WORK / "refused").exists(), f"a shallow repository: {output}")

    # Each path left out of the list. LICENSE does not have the component's name: test_use.
    paths = split.PATHS["slopfetch"]
    lists = [(path, "PATHS leaves it out", tuple(p for p in paths if p != path))
             for path in paths if path != "LICENSE"]
    for path, message, listed in [*lists, ("docs/no", "not in the commit", (*paths, "docs/no"))]:
        split.PATHS["slopfetch"] = listed
        try:
            split.check_paths(source, "HEAD", "slopfetch")
            found = "no refusal"
        except SystemExit as error:
            found = str(error)
        check(path in found and message in found, f"PATHS with {listed}: {found}")
    split.PATHS["slopfetch"] = paths


def make(out, *args):
    return sdk_test.make(out, "RUSTC=/no/rustc", *args, **USER)


def test_use(out):
    """Everything a developer and the CI do in the repository."""
    curl = WORK / "bin/curl"
    curl.parent.mkdir()
    curl.write_text(CURL.format(name=ARCHIVE.name, url=URL, served=WORK / "served"))
    curl.chmod(0o755)
    os.environ["PATH"] = f"{curl.parent}:{os.environ['PATH']}"
    if USER:
        for path in (WORK, *WORK.rglob("*")):
            os.chown(path, 65534, 0, follow_symlinks=False)

    # After each of these the next make must download again without a make clean.
    broken = WORK / "served.broken"
    broken.touch()
    lock = (out / "sdk.lock").read_text()
    (out / "sdk.lock").write_text(lock.rstrip("\n"))
    status, output = make(out, "check")
    check(status != 0 and "curl: broken" in output and not (out / "sdk").exists(),
          f"a broken download was used: {output}")
    broken.unlink()
    (out / "sdk.lock").write_text(lock)
    (WORK / "served").write_bytes(ARCHIVE.read_bytes() + b"\n")
    (WORK / "served").chmod(0o644)
    status, output = make(out, "check")
    check(status != 0 and "FAILED" in output and not (out / "sdk").exists(),
          f"a changed archive was used: {output}")

    (WORK / "served").write_bytes(ARCHIVE.read_bytes())
    status, output = make(out, "-j2", "-Otarget", "check")
    check(status == 0, output)
    for line in (r"slopfetch: audited", r"slopfetch-test: (\d+) of \1 checks passed",
                 r"analyze: PASS", r"repro-check: PASS"):
        check(re.search(f"^{line}$", output, re.M), f"make check does not say '{line}':\n{output}")
    program = (BUILD / "bin/slopfetch").read_bytes()
    check((out / "build/bin/slopfetch").read_bytes() == program,
          "the program differs from the ordinary build's")

    status, output = make(out, "release")
    check(status == 0 and "updated from 0.0.0 and rolled back" in output, output)
    check((out / "build/release/tree/payload/bin/slopfetch").read_bytes() == program,
          "the release has another program")
    test_recipe(out / "build/release/recipe")

    status, output = make(out, "VERSION=9.9.9", "release")
    check(status != 0 and "but the program says" in output, f"a wrong version: {output}")
    for name, target in (("LICENSE", "release"), ("scripts/tests/slopfetch-test.py", "check"),
                         ("recipe/build.sh.in", "release"), ("slopfetch/logo.h", "check")):
        (out / name).rename(WORK / "away")
        shutil.rmtree(out / "build/previous", ignore_errors=True)
        status, output = make(out, target)
        check(status != 0 and Path(name).name in output, f"not missed: {name}: {output}")
        (WORK / "away").rename(out / name)

    os.utime(out / "sdk.lock")
    status, output = make(out, "check")
    check(status != 0 and "run make clean" in output, f"an old SDK was used: {output}")
    status, output = make(out, "clean")
    check(status == 0 and not (out / "build").exists() and not (out / "sdk").exists(), output)


def test_recipe(recipe):
    """slopsh builds the recipe with slopcc, with SPAM's directories replaced by WORK/recipe,
    and the program passes slopfetch's tests. The library is GCC's build of it. A source file
    that the recipe does not name must be in the program too."""
    work = WORK / "recipe"
    tools = work / "deps/slopcc"
    (tools / "bin").mkdir(parents=True)
    (tools / "lib").mkdir()
    for name in ("slopcc", "slopas", "slopld"):
        (tools / "bin" / name).symlink_to(BUILD / "bin" / name)
    for name in ("start.o", "libsloplibc.a"):
        (tools / "lib" / name).symlink_to(BUILD / "sdk/lib" / name)
    (tools / "include").symlink_to(BUILD / "sdk/include")
    for archive in (recipe / "sources").iterdir():
        with tarfile.open(archive) as tar:
            tar.extractall(work / "src", filter="data")
    added, = (work / "src").glob("*/slopfetch")
    (added / "added.c").write_text('const char added[] = "a source file added later";\n')
    script = (recipe / "build.sh").read_text()
    script = script.replace("/deps/", f"{work}/deps/").replace("/build/src/", f"{work}/src/")
    (work / "build.sh").write_text(script)
    for command, what in (([BUILD / "bin/slopsh", work / "build.sh"], "the recipe does not build"),
                          ([sys.executable, "-B", ROOT / "scripts/tests/slopfetch-test.py"],
                           "the recipe's program fails")):
        result = subprocess.run(command, text=True, stdout=subprocess.PIPE,
                                stderr=subprocess.STDOUT,
                                env={**sdk_test.environment(), "DESTDIR": str(work / "build"),
                                     "BUILD": str(work / "build")})
        check(result.returncode == 0, f"{what}: {result.stdout}")
    check(b"a source file added later" in (work / "build/bin/slopfetch").read_bytes(),
          "the recipe does not compile every source file")


def main():
    shutil.rmtree(WORK, ignore_errors=True)
    os.umask(0o022)
    WORK.mkdir(parents=True)
    test_history()
    test_same_change()
    out = write(WORK)
    test_written(WORK / "source", out)
    test_refusals(WORK / "source")
    test_use(out)
    print(f"split-test: PASS ({checks} checks)")


if __name__ == "__main__":
    main()
