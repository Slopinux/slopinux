#!/usr/bin/env python3
"""Write a component's future repository with split-component.py and work in it (D-246, D-249).

usage: split-test.py COMPONENT, one that has a file repository/split.toml

split-component.py reads only commits, so the files here, committed or not, first become a
commit of a clone in BUILD/test/split/COMPONENT/. The repository written from it must be the same
when it is written again, keep every commit's author, dates, message and files, and lie on its
own: its Makefile fetches the SDK that sdk.lock pins from a curl that serves the archive of
`make sdk-archive`. There these must pass, with the ordinary build's programs:

  - `make all`, unless split.toml says all = false, the targets that `suites` in it names, and
    `make release`
  - if the release has a recipe, the target `recipe-suite` with the program that the recipe
    gives, built with slopcc on this host. The suite must fail with a broken program in its
    place. Without that key the program is only built

After the first of these, git must find nothing to add in the repository.

A library has no recipe: `make release` builds it from the released archive alone (D-254). The
packages of sloplibc and slopcrypto must have exactly their headers, the library and for sloplibc
start.o (D-261).
A component that links one gets its source as such an archive, made here from the library's
files, and curl serves that too, as it does the header of another program (D-272). spam's suites must refuse a sloptls without the files for tests.
sloplibc must be built and tested without the SDK's own sloplibc: its test programs have the same
bytes when everything in the SDK that is or contains it is spoiled. slopbox with a
sloplibc.lock must link that sloplibc, and may not find the SDK's headers (D-260). The same holds
for slopcrypto, with sloptls as the component that has a slopcrypto.lock (D-263). With a recipe
and RELEASE_RECIPE, slopcrypto's package must be what the pinned slopcc makes of it (D-280). With a
sloplibc.lock sloplogd leaves out the fuzz build that needs the debug allocator (D-273).

What is the same for every component is tested with FULL only: all of `make check`, a made-up
history with merges and renames, one with the same change on two branches, a repository that is
written again after its list of files changed (#531), that `make clean` spares the component's
sources, and what must fail: a file left out of the repository or of its list, a
shallow clone, a broken download, a wrong archive, SDK, version or commit.

sdk-boot-test.py boots the programs in such repositories and uses write() of this file.

Environment: that of sdk-test.py.
"""
import importlib.util
import io
import json
import os
from pathlib import Path
import re
import shutil
import stat
import subprocess
import sys
import tarfile

import kernelfixture


def load(name, path):
    spec = importlib.util.spec_from_file_location(name, path)
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    return module


sdk_test = load("sdk_test", Path(__file__).with_name("sdk-test.py"))
ROOT, BUILD, ARCHIVE = sdk_test.ROOT, sdk_test.BUILD, sdk_test.ARCHIVE
SCRIPT = ROOT / "scripts/split-component.py"
split = load("split", SCRIPT)
FULL = "slopbox"
SITE = "https://sdk.invalid"  # a name that no network has
URL = f"{SITE}/{ARCHIVE.name}"
IDENTITY = {f"GIT_{who}_{what}": value for who in ("AUTHOR", "COMMITTER") for what, value in
            (("NAME", "Test"), ("EMAIL", "test@example.invalid"), ("DATE", "1700000000 +0230"))}
# spam package refuses root (D-112), and CI also runs this suite as root: make then runs as
# this user. Group 0 lets it pass a /root that others may not enter, and passwd-test needs a second
# group (D-083).
USER = {"user": 65534, "group": 0, "extra_groups": [65534]} if os.geteuid() == 0 else {}
CURL = """#!/bin/sh
# Stands for curl: gives an archive to exactly the command the Makefile should run.
options="--fail --silent --show-error --location --proto =https --output"
for url in {urls}; do
    name=${{url##*/}} new=build/${{url##*/}}.part
    [ "$*" = "$options $new $url" ] || continue
    [ -e "{served}/$name" ] || {{ echo half >"$new"; echo "curl: broken" >&2; exit 18; }}
    exec cp "{served}/$name" "$new"
done
echo "curl: unexpected: $*" >&2
exit 1
"""
LIBRARIES = []  # write() sets these two
HEADERS = []
KERNEL = {}  # main() sets it
# The libraries that have a package, and its files in lib/.
PACKAGED = {"sloplibc": ("start.o", "libsloplibc.a"), "slopcrypto": ("libslopcrypto.a",)}
# The test programs that are built without the SDK's own build of the library.
ALONE = {"sloplibc": ["libc-test", "libc-test-ubsan", "rust-test"],
         "slopcrypto": ["slopcrypto-test", "slopcrypto-test-ubsan", "slopcrypto-rust-test"]}
checks = 0


def check(ok, what):
    global checks
    checks += 1
    if not ok:
        raise SystemExit(f"split-test: FAIL: {what}")


def git(directory, *args, **options):
    """git also works in a repository that serve() gave to make's user."""
    return split.git(directory, "-c", "safe.directory=*", *args, **options)


def snapshot(directory):
    """A clone of this repository whose last commit has the files that are here now."""
    git(ROOT, "clone", "--quiet", "--shared", "--no-checkout", ".", directory)
    git(directory, f"--work-tree={ROOT}", "add", "--all")
    git(directory, "commit", "--quiet", "--allow-empty", "--message", "The working tree",
        env=IDENTITY)


def source_archive(component, name):
    """The source archive that this tree would release of the library name, for component."""
    settings = f"{name}/repository/settings.mk"
    rules = f"include {settings}\nall:\n\t@echo $(RELEASE_VERSION) $(sort $(RELEASE_SOURCES))\n"
    listed = subprocess.run(
        [os.environ["MAKE"], "--no-print-directory", "-f", "-"], cwd=ROOT, input=rules,
        text=True, capture_output=True, check=True, env=sdk_test.environment()).stdout.split()
    out = BUILD / "test/split/libraries" / component / name
    shutil.rmtree(out, ignore_errors=True)
    subprocess.run([sys.executable, "-B", ROOT / "scripts/release.py", "source", name,
                    listed[0], out, "--sources", *listed[1:]], cwd=ROOT, check=True,
                   stdout=subprocess.DEVNULL)
    return out / f"{name}-{listed[0]}.tar.gz"


def pins(component):
    """The archive of each library that the component links, and the headers of other programs."""
    lists = split.tomllib.loads((ROOT / component / "repository/split.toml").read_text())
    return ([source_archive(component, name) for name in lists.get("libraries", [])],
            [ROOT / name / "include" / f"{name}.h" for name in lists.get("headers", [])])


def address(path):
    """Where curl finds an archive, or a header at the tag of a release."""
    return f"{SITE}/{path.name}" if path.suffix != ".h" else \
        f"{SITE}/Slopinux/{path.stem}/v1.2.3/{path.relative_to(ROOT)}"


def digest(path):
    return sdk_test.hashlib.sha256(path.read_bytes()).hexdigest()


def run_script(source, component, out, *more, env=None, full=False):
    """CI checks out one commit, which the script refuses if full is set."""
    commit = git(source, "rev-parse", "HEAD").strip()
    result = subprocess.run(
        [sys.executable, "-B", SCRIPT, component, out, "--sdk-url", URL,
         "--sdk-sha256", digest(ARCHIVE), "--workflow", commit,
         *(word for option, paths in (("--library", LIBRARIES), ("--header", HEADERS))
           for path in paths for word in (option, address(path), digest(path))),
         *([] if full else ["--allow-shallow"]), *more],
        cwd=source, env={**os.environ, **(env or {})}, text=True, stdout=subprocess.PIPE,
        stderr=subprocess.STDOUT)
    return result.returncode, result.stdout


def write(work, component):
    """The component's repository in work/repository, written from a snapshot in work/source."""
    global LIBRARIES, HEADERS
    LIBRARIES, HEADERS = pins(component)
    snapshot(work / "source")
    status, output = run_script(work / "source", component, work / "repository")
    if status != 0:
        raise SystemExit(output)
    return work / "repository"


def components():
    return sorted(path.parents[1].name for path in ROOT.glob("*/repository/split.toml"))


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


def test_history(work):
    """A history with what real ones have: other files, merges of both kinds, a conflict,
    renames into and out of the paths, a deletion, modes and unusual names."""
    source, out = work / "history", work / "history-out"
    git(work, "init", "--quiet", "--initial-branch=main", source)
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
        trace = work / "history-trace"
        git(source, "commit", "--quiet", "--message", message, env={**env, "GIT_TRACE": trace})
        check("maintenance" not in trace.read_text(),
              "git still works on the repository after a commit has returned (#503)")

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
    split.history(source, git(source, "rev-parse", "HEAD~").strip(), paths, work / "history-old")
    check(git(work / "history-old", "rev-parse", "main").strip() == new[-2][0],
          "made-up history: an earlier commit gives another history")


def test_same_change(work):
    """Of the same change on two merged branches the history has one commit, the first
    parent's. So a later main need not contain an earlier one, which --published is for."""
    source = work / "same"
    git(work, "init", "--quiet", "--initial-branch=main", source)

    def commit(message, content):
        (source / "tool").write_text(content)
        git(source, "add", "--all")
        git(source, "commit", "--quiet", "--message", message, env=IDENTITY)

    def written(name, expected):
        split.history(source, git(source, "rev-parse", "HEAD").strip(), ("tool",), work / name)
        found = git(work / name, "log", "--reverse", "--format=%s", "main").splitlines()
        check(found == expected, f"the same change twice, {name}: {found}")

    def contained(earlier, later):
        git(work / later, "fetch", "--quiet", work / earlier, "main")
        return subprocess.run(["git", "-C", work / later, "merge-base", "--is-ancestor",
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


def test_refresh(work):
    """A repository that exists already is written again, after a file went out of the lists and
    with changes made only there: both branches must contain the published ones (#531)."""
    source, published = work / "refresh", work / "published"
    git(work, "init", "--quiet", "--initial-branch=main", source)
    clock = 1700000000

    def save(where, message, changes):
        nonlocal clock
        clock += 60
        for name, content in changes.items():
            path = where / name
            path.parent.mkdir(parents=True, exist_ok=True)
            path.unlink() if content is None else path.write_text(content)
        git(where, "add", "--all")
        git(where, "commit", "--quiet", "--message", f"{message}\n\nCo-Authored-By: {message}",
            env={**IDENTITY, "GIT_AUTHOR_DATE": f"{clock} +0100"})

    def lists(*copies, former="old/a"):
        return (f"moves = ['tool']\ncopies = {['LICENSE', *copies]}\nstays = []\n"
                f"former = {[former] if former else []}\n")

    def again(name):
        out = work / "refreshed" / name  # where ../published is another directory
        status, output = run_script(source, "tool", out, "--published", "../published", full=True)
        return status, output, out

    def tips(repository):
        return git(repository, "for-each-ref", "--format=%(objectname) %(refname)", "refs/heads")

    def push(repository):  # without a force, as an agent does
        git(repository, "push", "--quiet", published, "main", split.BRANCH)
        check(tips(published) == tips(repository), "the push did not change both branches")

    def refused(name, message):
        status, output, out = again(name)
        check(status == 1 and message in output, f"{name}, expected '{message}': {output}")

    def change_there(branch, message, changes):
        copy = work / f"there-{clock}"
        git(work, "clone", "--quiet", "--branch", branch, published, copy)
        save(copy, message, changes)
        git(copy, "push", "--quiet", "origin", branch)

    shared = {path.relative_to(ROOT).as_posix(): path.read_text()
              for path in (ROOT / split.SHARED).rglob("*") if path.is_file()}
    lines = "".join(f"line {n}\n" for n in range(20))
    save(source, "before the move", {"old/a": "1\n", "old/b": "1\n"})
    save(source, "first", {
        "old/a": None, **shared, split.WORKFLOW: "on: workflow_call\n", "LICENSE": "free\n",
        "scripts/sdk-version": (ROOT / "scripts/sdk-version").read_text(), "helper": "1\n",
        "tool/a": "1\n", "tool/repository/split.toml": lists("helper"),
        "tool/repository/README.md": lines, "tool/repository/settings.mk": lines})
    status, output = run_script(source, "tool", work / "refresh-1", full=True)
    check(status == 0, output)
    # The history begins where the file was before the component had a directory (D-264).
    found = git(work / "refresh-1", "log", "--reverse", "--format=%s", "--name-only", "main")
    check(found.startswith("before the move\n\nold/a\nfirst\n") and "old/b" not in found, found)
    git(work, "clone", "--quiet", "--bare", work / "refresh-1", published)
    status, output, out = again("refresh-same")
    check(status == 0 and tips(out) == tips(published), f"nothing is new, but it changed: {output}")

    # Only main grew: it is the ordinary one.
    save(source, "second", {"tool/a": "2\n"})
    status, output, out = again("refresh-2")
    check(status == 0, output)
    status, plain = run_script(source, "tool", work / "plain-2", full=True)
    check(git(out, "rev-parse", "main") == git(work / "plain-2", "rev-parse", "main"), output)
    push(out)

    # The helper is no longer copied, and the pull request there has changes of its own.
    change_there(split.BRANCH, "only there", {"README.md": lines.replace("line 1\n", "there\n"),
                                              "new": "there\n"})
    save(source, "third", {
        "helper": None, "tool/a": "3\n", "tool/repository/split.toml": lists(),
        "tool/repository/README.md": lines.replace("line 18\n", "here\n")})
    status, plain = run_script(source, "tool", work / "plain-3", full=True)
    git(work / "plain-3", "fetch", "--quiet", published, "main")
    check(status == 0 and not split.contains(work / "plain-3", "main", "FETCH_HEAD"),
          "a changed list does not change the history: this test shows nothing")
    status, output, out = again("refresh-3")
    check(status == 0, output)
    check(split.files(out, "main") == split.files(work / "plain-3", "main"), "main: other files")
    message = git(out, "log", "-1", "--format=%B", "main")
    check("third" in message and "second" not in message and "- helper\n" in message
          and message.strip().endswith("\n\nCo-Authored-By: third"), message)
    new, plain = (split.files(repository, split.BRANCH) for repository in (out, work / "plain-3"))
    check((out / "README.md").read_text() == lines.replace("line 1\n", "there\n")
          .replace("line 18\n", "here\n") and (out / "new").read_text() == "there\n"
          and {name for name in new.keys() | plain.keys() if new.get(name) != plain.get(name)}
          == {"README.md", "new"}, f"{split.BRANCH}: {sorted(new)}")
    push(out)

    # Again on top of that, first with nothing new.
    status, output, out = again("refresh-3-same")
    check(status == 0 and tips(out) == tips(published), f"nothing is new, but it changed: {output}")
    git(source, "checkout", "--quiet", "-b", "side")
    save(source, "beside", {"tool/repository/README.md": (
        source / "tool/repository/README.md").read_text().replace("line 10\n", "side\n")})
    git(source, "checkout", "--quiet", "main")
    save(source, "fourth", {"tool/a": "4\n", "tool/repository/settings.mk": lines + "4\n"})
    git(source, "merge", "--quiet", "--no-ff", "--message", "Merge pull request", "side",
        env=IDENTITY)
    status, output, out = again("refresh-4")
    check(status == 0 and (out / "tool/a").read_text() == "4\n"
          and (out / "new").read_text() == "there\n", output)
    message = git(out, "log", "-1", "--format=%B", "main")
    check("fourth" in message and "third" not in message, message)
    # The newest commit of these files is the merge that GitHub made, which has no credit. Each of
    # the three commits written now has that of a change (AGENTS.md section 6).
    check(git(source, "log", "-1", "--format=%s", "--", "tool/repository")
          == "Merge pull request\n", "the merge is not the last change: this shows nothing")
    for written in ("main", split.BRANCH, f"{split.BRANCH}^2"):
        message = git(out, "log", "-1", "--format=%B", written).strip()
        check(message.endswith(("\n\nCo-Authored-By: fourth", "\n\nCo-Authored-By: beside")),
              f"{written} has no credit: {message}")
    push(out)
    (source / "tool/repository/settings.mk").write_text(lines)
    git(source, "commit", "--quiet", "--all", "--message", "no credit", env=IDENTITY)
    refused("refresh-uncredited", "has no model credit")

    # What a person has to merge.
    change_there(split.BRANCH, "the same line", {"settings.mk": "there\n" + lines})
    save(source, "fifth", {"tool/repository/settings.mk": "here\n" + lines})
    refused("refresh-5", "has other changes in settings.mk")
    change_there("main", "in main", {"tool/a": "there\n"})
    refused("refresh-6", "changes that were not made here: tool/a")
    for path, message in (("old/b", "still exists"), ("old/c", "was never here")):
        save(source, "another list", {"tool/repository/split.toml": lists(former=path)})
        status, output = run_script(source, "tool", work / "former", full=True)
        check(status == 1 and f"former: {path} {message}" in output
              and not (work / "former").exists(), output)
    git(source, "checkout", "--quiet", "--orphan", "other")
    save(source, "another history", {"tool/repository/split.toml": lists(former=None)})
    refused("refresh-7", "does not contain")


def test_written(work, component, lists):
    """The branches, and that nothing else decides what they are."""
    source, out = work / "source", work / "repository"
    (work / "settings/git").mkdir(parents=True)
    (work / "settings/git/ignore").write_text("CLAUDE.md\n*.lock\n")
    (work / "settings/git/attributes").write_text("*.md ident eol=crlf\n")
    os.umask(0o077)
    status, output = run_script(source, component, work / "again", env={
        "TZ": "Asia/Tokyo", "GIT_AUTHOR_NAME": "Somebody", "GIT_COMMITTER_DATE": "1 +0000",
        "GIT_DIR": "/nowhere", "XDG_CONFIG_HOME": str(work / "settings")})
    os.umask(0o022)
    check(status == 0, output)
    check(git(out, "for-each-ref") == git(work / "again", "for-each-ref"),
          "written twice, the repository is different")
    check(git(out, "for-each-ref", "--format=%(refname)").split()
          == [f"refs/heads/{split.BRANCH}", "refs/heads/main"], "other branches")
    paths = lists["moves"] + lists["copies"]
    same_history(source, [*paths, *lists.get("former", [])], out, component)
    check(split.files(out, "main") == split.files(source, "HEAD", *paths), "main: other files")
    check(git(out, "rev-parse", f"{split.BRANCH}^") == git(out, "rev-parse", "main"),
          f"{split.BRANCH} is not one commit on top of main")

    for name in ("sdk", *(name for key in ("libraries", "headers", "generated")
                          for name in lists.get(key, []))):
        # Fails if git would commit it. This command knows no literal paths.
        git(out, "check-ignore", f"{name}/file", env={"GIT_LITERAL_PATHSPECS": "0"})

    # On top: every file is still there, with the shared ones, and only documents differ.
    old, new = split.files(out, "main"), split.files(out, split.BRANCH)
    origin = {name.removeprefix(f"{component}/repository/"): name for name in old}
    moved = {name: old[origin[name]] for name in origin}
    del moved["split.toml"]
    shared = {name.removeprefix(f"{split.SHARED}/") for name in split.files(source, "HEAD",
                                                                           split.SHARED)}
    check(len(shared) >= 6 and not shared & moved.keys()
          and moved.keys() | shared | {"sdk.lock"}
          | {f"{name}.lock" for name in lists.get("libraries", [])}
          | {f"{name}.header" for name in lists.get("headers", [])} == new.keys(),
          f"a file was lost or added: {sorted(new)}")
    changed = {name for name in moved if moved[name] != new[name]}
    check(all(name.startswith("docs/") and name.endswith(".md")
              for name in changed), f"changed: {changed}")
    inside = {parent for name in new for parent in (out / name, *(out / name).parents)
              if parent.is_relative_to(out)}
    for name in new:
        text = (out / name).read_text()
        # Documents may name a directory that this one happens to be, as CI's root job does.
        before = git(out, "show", f"main:{origin[name]}") if name in origin and str(ROOT) in text \
            else ""
        check(text.count(str(ROOT)) == before.count(str(ROOT)),
              f"{name} names this repository's directory")
        check(name not in shared or not re.search("@(COMPONENT|GENERATED|COMMIT)", text),
              f"{name} was not filled in")
        for _, link in split.LINK.findall(text) if name.endswith(".md") else ():
            check("://" in link or (out / name).parent.joinpath(link).resolve() in inside,
                  f"{name} has a link out of the repository: {link}")


def test_refusals(work, lists):
    source = work / "source"

    def refused(message, *more, component=FULL):
        status, output = run_script(source, component, work / "refused", *more)
        check(status == 1 and message in output, f"expected '{message}': {output}")
        check(not (work / "refused").exists(), f"{message}: something was written")

    refused("the SDK of the commit", "--sdk-url", URL.replace(".tar.gz", "0.tar.gz"))
    refused("the SDK of the commit", "--sdk-url", URL.replace("https", "http"))
    refused("the SDK of the commit", "--sdk-url", URL.replace("https://", "https://\u00e4"))
    refused("is not a SHA-256", "--sdk-sha256", "0" * 63)
    refused("the full ID of a commit with", "--workflow", "main")
    library = f"{SITE}/sloptls-0.1.0.tar.gz"
    refused("is not the https address", "--library", library.replace("https", "http"), "0" * 64)
    refused("is not the https address", "--library", library, "0" * 63)
    refused("is not the https address", "--library",
            library.replace("https://", "https://\u00e4"), "0" * 64)
    refused("or a second one", "--library", library, "0" * 64, "--library", library, "0" * 64)
    refused("--library is needed for exactly these: []", "--library", library, "0" * 64)
    header = f"{SITE}/v0.1.0/sloplogd/include/sloplogd.h"
    for wrong in (header.replace("https", "http"), header.replace("v0.1.0", "main"),
                  header.replace("sloplogd.h", "journal.h")):
        refused("is not the https address of a header at a release's tag", "--header", wrong,
                "0" * 64)
    refused("is not the https address of a header", "--header", header, "0" * 63)
    refused("or a second one", "--header", header, "0" * 64, "--header", header, "0" * 64)
    refused("--header is needed for exactly these: []", "--header", header, "0" * 64)
    refused("git ls-tree failed", "--workflow", "0" * 40)
    refused("git rev-parse failed", "--commit", "nothing")
    refused("scripts/repository/split.toml is not in the commit", component="scripts")
    status, output = run_script(source, FULL, source)
    check(status == 1 and "exists already" in output, output)
    git(work, "clone", "--quiet", "--depth", "1", source.as_uri(), work / "shallow")
    status, output = run_script(work / "shallow", FULL, work / "refused", full=True)
    check(status == 1 and "has not the whole history" in output
          and not (work / "refused").exists(), f"a shallow repository: {output}")

    # Each path left out of the lists. LICENSE does not have the component's name: test_full.
    def paths_of(**changes):
        try:
            return split.paths_of(source, "HEAD", FULL, {**lists, **changes})
        except SystemExit as error:
            return str(error)

    for path in lists["moves"]:
        others = [p for p in lists["moves"] if p != path]
        found = paths_of(moves=others)
        check(path in found and "split.toml leaves it out" in found, f"without {path}: {found}")
        check(paths_of(moves=others, stays=[path]) == sorted(others + lists["copies"]),
              f"{path} is listed as one that stays, but refused or taken along")
        check(path in paths_of(moves=others, copies=[path]), f"{path} is a copy, but left out")
    for name in ("moves", "copies", "stays"):
        found = paths_of(**{name: [*lists[name], "docs/no"]})
        check("docs/no is in split.toml, but not in the commit" in found, f"{name}: {found}")
        for path in (FULL, f"{FULL}/main.c"):
            for other in {"moves", "copies", "stays"} - {name}:
                found = paths_of(**{"moves": [], "copies": [], "stays": [], name: [FULL],
                                    other: [path]})
                check(f"{path} is in more than one list" in found, f"{name}, {other}: {found}")
        for path in (f"{FULL}/", f"./{FULL}", f"docs/../{FULL}", "."):
            found = paths_of(**{"moves": [], "copies": [], "stays": [], name: [path]})
            check(f"{path} is in split.toml: write it" in found, f"{name}: {found}")

    # The former paths, in a made-up repository: old/a.c went to tool/, old/b.c to other/.
    made = work / "former-made"
    git(work, "init", "--quiet", "--initial-branch=main", made)
    empty = "moves = []\ncopies = []\nstays = []\n"

    def save(changes):
        for name, content in changes.items():
            (made / name).parent.mkdir(parents=True, exist_ok=True)
            (made / name).unlink() if content is None else (made / name).write_text(content)
        git(made, "add", "--all")
        git(made, "commit", "--quiet", "--message", "x", env=IDENTITY)

    save({f"{top}/{name}.c": name for top in ("old", "lost", "past", "theirs")
          for name in "ab"})
    save({**{f"{top}/{name}.c": None for top in ("old", "lost", "past", "theirs")
             for name in "ab"},
          "tool/a.c": "a", "other/b.c": "b", "tool/repository/split.toml": empty,
          "other/repository/split.toml":
              "moves = ['other', 'theirs/new']\ncopies = ['shared']\nstays = []\n"
              "former = ['old/b.c', 'lost']\n", "theirs/new": "x", "shared": "x"})

    def former_of(*former):
        try:
            return split.former_of(made, "HEAD", "tool", {"former": list(former)}, False)
        except SystemExit as error:
            return str(error)

    check(former_of("old/a.c") == ["old/a.c"] and former_of() == [], former_of("old/a.c"))
    for path in ("./old/a.c", "old/../old/a.c", "old//a.c", "old/a.c/", "/old/a.c", "../old/a.c",
                 "", ".", ".."):
        check("write it without" in former_of(path), f"former {path!r}: {former_of(path)}")
    for path in ("old/*.c", "old/?.c", "old/[a].c", ":(glob)old/*.c", ":/old/a.c", "*"):
        check(f"{path} was never here" in former_of(path), f"former {path}: {former_of(path)}")
    for paths in (("old/a.c", "old/a.c"), ("past/a.c", "past"), ("past", "past/a.c")):
        check("is there twice, or below" in former_of(*paths), f"{paths}: {former_of(*paths)}")
    for path, theirs in (("old/b.c", "old/b.c"), ("lost/a.c", "lost"), ("other/old.c", "other"),
                         ("shared/x", "shared"), ("lost", "lost"), ("theirs", "theirs/new")):
        check(f"{path} belongs to other: its split.toml has {theirs}" in former_of(path),
              f"former {path}: {former_of(path)}")
    # A pattern takes nothing else along either where Git itself reads the list.
    split.history(made, git(made, "rev-parse", "HEAD").strip(), ["tool", "old/a.c", "old/*"],
                  work / "former-out")
    listed = set(git(work / "former-out", "log", "--format=", "--name-only", "main").split())
    check(listed == {"old/a.c", "tool/a.c", "tool/repository/split.toml"},
          f"the history has {listed}")


def make(out, *args, **options):
    """A component without Rust sources must not need rustc. The kernel is a stand-in, because
    only its drivers are used; without KERNEL a repository takes the build host's."""
    rust = any((out / out.parent.name).rglob("*.rs"))
    kernel = [f"{name}={value}" for name, value in KERNEL.items()]
    return sdk_test.make(out, *(() if rust else ("RUSTC=/no/rustc",)), *kernel, *args, **USER,
                         **options)


def give(work):
    """Let make's user write to work."""
    if USER:
        for path in (work, *work.rglob("*")):
            os.chown(path, 65534, 0, follow_symlinks=False)


def serve(work):
    """Put a curl into the PATH that serves work/served, and let make's user write to work."""
    curl = work / "bin/curl"
    curl.parent.mkdir()
    paths = (ARCHIVE, *LIBRARIES, *HEADERS)
    curl.write_text(CURL.format(urls=" ".join(map(address, paths)), served=work / "served"))
    curl.chmod(0o755)
    os.environ["PATH"] = f"{curl.parent}:{os.environ['PATH']}"
    (work / "served").mkdir()
    for path in paths:
        shutil.copy(path, work / "served")
    give(work)


def ordinary(directory, programs):
    """Whether these programs in directory, at least one, are those of the ordinary build."""
    return programs and all(
        (directory / name).read_bytes() == (BUILD / "bin" / Path(name).name).read_bytes()
        for name in programs)


def test_use(work, component, lists):
    """What a developer and the CI do in the repository, as far as it is quick."""
    out = work / "repository"
    status, output = make(out, "-j2", "-Otarget", *(["all"] if lists.get("all", True) else []),
                          *lists["suites"])
    check(status == 0, output)
    selected = out / "build/kmods-net/selected-kernel"
    if selected.exists():
        kernel = json.loads(selected.read_text())["kernel"]
        check(kernel == os.path.realpath(KERNEL["KERNEL"]), f"the drivers are those of {kernel}")
    results = sdk_test.COMPONENTS[component][1]
    for name in results:
        check((out / "build" / name).read_bytes() == (BUILD / name).read_bytes(),
              f"{name} differs from the ordinary build's")
    # What make knows: the audit of every UBSan program, and the list of those to check.
    status, output = make(out, "-pq", "--eval=nothing: ;", "nothing")
    listed = re.search(r"^UBSAN_PROGRAMS :=(.*)$", output, re.M)
    audited = set(re.findall(r"^\S*/\.audit-([^%\s]+-ubsan):", output, re.M))
    check(listed and audited >= {name for name in sdk_test.TESTS.get(component, ((), ()))[1]
                                 if name.endswith("-ubsan")}, f"no list of audits: {output}")
    check(audited <= set(listed[1].split()),
          f"UBSAN_PROGRAMS lacks {audited - set(listed[1].split())}")

    status, output = make(out, "release")
    check(status == 0, output)
    left = git(out, "status", "--porcelain")
    check(not left, f"git would add what the suites and the release left: {left}")
    if any(name.startswith("lib/") for name in results):
        check("release: the archive gives the same" in output
              and len(list((out / "build/release").glob(f"{component}-*.tar.gz"))) == 1, output)
        if component in PACKAGED:
            test_library_package(component, out / "build/release/tree/payload", output)
        return
    check("updated from 0.0.0 and rolled back" in output, output)
    payload = out / "build/release/tree/payload"
    programs = sorted(contents(payload))  # each with its directory, such as bin/slopbox
    package = split.tomllib.loads((ROOT / "packages/base.toml").read_text())[component]
    check(ordinary(payload, programs) and programs == sorted(package["programs"]),
          f"the release has other programs than the package made here: {programs}")
    check((out / "build/release/TEST-ONLY").exists() == package.get("test-only", False),
          "only one of the release and packages/base.toml says that the package is only for tests")
    if (out / "recipe/build.sh.in").exists():
        test_recipe(work, programs, lists.get("recipe-suite"))
    else:
        check("which has no recipe" in output and "without a recipe" in output, output)


def test_library_package(component, payload, output):
    """The package (D-261) has exactly the public headers and the files of PACKAGED, and no UBSan
    build or rlib."""
    check("updated from 0.0.0 and rolled back" in output and "without a recipe" in output, output)
    headers = ROOT / component / "include"
    expected = {f"include/{path.relative_to(headers)}": path for path in headers.rglob("*.h")}
    expected |= {f"lib/{name}": BUILD / "lib" / name for name in PACKAGED[component]}
    check(contents(payload) == {name: (0o100644, path.read_bytes())
                                for name, path in expected.items()},
          f"the package of {component} has {sorted(contents(payload))}")


RECIPE = """#!/bin/slopsh
# slopsh-version: 1
set -eu
cd /build/src/slopcrypto/..
mkdir -p /build/obj "$DESTDIR/lib" "$DESTDIR/include"
set --
for source in slopcrypto/src/*.c; do
    object=${source##*/}
    object=/build/obj/${object%.c}.o
    /deps/slopcc/bin/slopcc -c -I/deps/sloplibc/include -Islopcrypto/include -o "$object" "$source"
    set -- "$@" "$object"
done
/deps/slopcc/bin/sloparc rcs "$DESTDIR/lib/libslopcrypto.a" "$@"
cp slopcrypto/include/slopcrypto.h "$DESTDIR/include/slopcrypto.h"
"""


def crypto_package(work):
    """The files of slopcrypto's package, from its recipe, for a recipe that asks for it."""
    source, own = work / "slopcrypto-recipe", work / "slopcrypto"
    (source / "sources").mkdir(parents=True)
    shutil.copy(source_archive(work.name, "slopcrypto"), source / "sources")
    (source / "build.sh").write_text(RECIPE)
    deps = own / "recipe/deps"
    (deps / "sloplibc").mkdir(parents=True)
    (deps / "sloplibc/include").symlink_to(BUILD / "sdk/include")
    (deps / "slopcc").symlink_to(BUILD / "slopcc-packages/packages/slopcc/payload")
    run_recipe(own, source)
    return own / "recipe/build"


def test_library_recipe(work):
    """The package of slopcrypto from a recipe (D-280), which is added here: slopcrypto's own
    repository has it (D-263)."""
    out = work / "repository"
    settings, manifest = out / "settings.mk", out / "recipe/package.toml.in"
    old = {path: path.read_text() for path in (settings, manifest)}
    text = re.sub(r"^RELEASE_PACKAGE :=(.*\\\n)*.*\n", "", old[settings], flags=re.M)
    check(text != old[settings] and "RELEASE_PACKAGE" not in text, "no RELEASE_PACKAGE to replace")
    text += "RELEASE_RECIPE := lib/libslopcrypto.a include/slopcrypto.h\n"
    settings.write_text(text)
    manifest.write_text(old[manifest].replace("build = []", 'build = ["slopcc", "sloplibc"]') + """
[source]
file = "slopcrypto-@VERSION@.tar.gz"
sha256 = "@SHA256@"

[build]
script = "./build.sh"
""")
    recipe, pin = out / "recipe/build.sh.in", out / "slopcc.release"
    recipe.write_text(RECIPE)
    # The file that the build here has fetched: tests/slopcc-build/pin_test.py is about the download.
    downloads = work / "downloads"
    shutil.copytree(os.environ["SLOPCC_DOWNLOADS"], downloads)
    give(downloads)
    pinned = (ROOT / "slopcc-build/slopcc.lock").read_text()

    def release(*args):
        for name in ("release", "previous"):
            shutil.rmtree(out / "build" / name, ignore_errors=True)
        return make(out, "-j2", *(args or ("release",)), f"SLOPCC_DOWNLOADS={downloads}")

    status, output = release()
    check(status != 0 and "slopcc.release" in output, f"no pinned compiler: {output}")
    pin.write_text(pinned.replace("https", "http"))
    status, output = release()
    check(status != 0 and f"slopcc.release {ONE_LINE}" in output, f"a wrong pin: {output}")
    pin.write_text(pinned)
    status, output = release()
    check(status == 0 and "recipe fetched" in output
          and "updated from 0.0.0 and rolled back" in output, output)
    header = (ROOT / "slopcrypto/include/slopcrypto.h").read_bytes()
    package, built = out / "build/release/tree/payload", out / "build/package/tree"
    library = (built / "lib/libslopcrypto.a").read_bytes()
    check(contents(package) == {"include/slopcrypto.h": (0o100644, header),
                                "lib/libslopcrypto.a": (0o100644, library)},
          f"the package is not what the recipe made: {sorted(contents(package))}")
    check(library != (BUILD / "lib/libslopcrypto.a").read_bytes(), "GCC compiled the package")
    # The recipe is run again for a change of what it reads, and `make check` runs it twice.
    recipe.write_text(RECIPE.replace("slopcc -c", "slopcc -O1 -c"))
    status, output = release("repro-check")
    check(status == 0 and "libslopcrypto.a slopcrypto.h)" in output
          and output.count("run-recipe.py: the recipe of slopcrypto") == 2, output)
    check((built / "lib/libslopcrypto.a").read_bytes() != library, "the old package was kept")
    status, output = release("repro-check")
    check(status == 0 and output.count("run-recipe.py: the recipe of") == 1,
          f"the package was made again without a reason: {output}")
    # A source that was removed is in neither the archive nor the package, without `make clean`.
    # Nothing else changes between the two builds.
    recipe.write_text(RECIPE)
    extra = out / "slopcrypto/src/extra.c"
    extra.write_text("int slopcrypto_extra(void) { return 1; }\n")
    give(extra)
    status, output = release(str(built / "lib/libslopcrypto.a"))
    check(status == 0 and b"extra.o" in (built / "lib/libslopcrypto.a").read_bytes(), output)
    extra.unlink()
    status, output = release()
    check(status == 0 and (package / "lib/libslopcrypto.a").read_bytes() == library
          and (built / "lib/libslopcrypto.a").read_bytes() == library,
          f"the package has a source that was removed: {output}")
    recipe.write_text(RECIPE + ': > "$DESTDIR/lib/more"\n')
    status, output = release()
    check(status != 0 and "not the files of the package" in output, f"one file more: {output}")
    recipe.write_text(RECIPE)
    settings.write_text(text + "RELEASE_PACKAGE := lib/a=build/lib/libslopcrypto.a\n")
    status, output = release()
    check(status != 0 and "sets RELEASE_PACKAGE and RELEASE_RECIPE" in output, output)
    for path in (recipe, pin):
        path.unlink()
    for path, before in old.items():
        path.write_text(before)


def contents(top):
    return {path.relative_to(top).as_posix(): (path.stat().st_mode, path.read_bytes())
            for path in top.rglob("*") if path.is_file()}


def modes(top):
    return {name: f"{stat.S_IMODE(mode):04o}" for name, (mode, _) in contents(top).items()}


def candidate(out, archive, change=None):
    """Pin the archive of a library in its lock, as one tries it before its release: the archive
    lies in build/. change(name, content) gives the new content of a file, or None to leave
    it out."""
    path, library = out / "build" / archive.name, archive.name.split("-")[0]
    shutil.rmtree(out / library, ignore_errors=True)
    path.parent.mkdir(exist_ok=True)
    with tarfile.open(archive) as old, tarfile.open(path, "w:gz") as new:
        for member in old:
            content = old.extractfile(member).read() if member.isfile() else b""
            if change and member.isfile():
                content = change(member.name, content)
            if content is not None:
                member.size = len(content)
                new.addfile(member, io.BytesIO(content))
    (out / f"{library}.lock").write_text(f"{digest(path)} {SITE}/{path.name}\n")
    if USER:
        os.chown(path.parent, 65534, 0)


def links_candidate(out, program, library="libsloplibc.a"):
    """The linker map of program names the library built from sloplibc/, not the SDK's."""
    linked = re.findall(r"^LOAD (.+)$", (out / f"build/bin/{program}.map").read_text(), re.M)
    check(f"{out}/build/lib/{library}" in linked
          and not any("/build/sdk/" in name for name in linked), f"{program} links {linked}")


def spoil(sdk, library):
    """Make everything in the SDK that is or contains the library useless. The sums are right."""
    parts = {"sloplibc": r"(bin|image|include|lib|sloplibc|source|test)/",
             "slopcrypto": r"slopcrypto/|bin/spam$|.*/libslopcrypto|test/rsa-test-entry\.o$"}
    lines = (sdk / "SHA256SUMS").read_text().splitlines()
    for number, line in enumerate(lines):
        name = line.split("  ", 1)[1]
        if re.match(parts[library], name):
            (sdk / name).write_text(f"#error the {library} of the SDK\n")
            lines[number] = f"{digest(sdk / name)}  {name}"
    (sdk / "SHA256SUMS").write_text("".join(f"{line}\n" for line in lines))


def test_alone(work, component):
    """The tests link the library that is built there, whatever the SDK has of it, and it does not
    need itself to be built. All of its sources are analysed."""
    out, programs = work / "repository", ALONE[component]
    (out / "sdk").rename(work / "sdk")
    shutil.copytree(work / "sdk", out / "sdk")
    spoil(out / "sdk", component)
    alone = out / "build/alone"
    status, output = make(out, "-j2", "-Otarget", f"BUILD={alone}",
                          *(f"{alone}/.audit-{name}" for name in programs))
    check(status == 0, output)
    check(ordinary(alone / "bin", programs), f"without the SDK's {component} the programs differ")
    shutil.rmtree(out / "sdk")
    (work / "sdk").rename(out / "sdk")

    # What an editor or a merge leaves behind is not released.
    release, = (out / "build/release").glob(f"{component}-*.tar.gz")
    old, strays = digest(release), [out / component / name for name in (
        "src/notes.orig", "include/notes.orig", "rust/lib.rs.rej")]
    for path in strays:
        path.write_text("not a source file\n")
    for name in ("release", "previous"):
        shutil.rmtree(out / "build" / name, ignore_errors=True)
    status, output = make(out, "-j2", "release")
    check(status == 0 and digest(release) == old, f"a stray file is in the release: {output}")
    for path in strays:
        path.unlink()

    status, output = make(out, "analyze", "CC=true")  # only which files, not the analysis
    for path in (*(out / component).rglob("*.c"), *(out / "tests" / component).rglob("*.c")):
        check(status == 0 and f"analyze: PASS {path.relative_to(out)}\n" in output,
              f"{path} is not analysed: {output}")


def test_library_release(work):
    """The trial of a library's release uses the sloplibc.lock too. The Rust crate of this
    candidate differs, and so does every library compiled with it."""
    out = work / "repository"
    built = (out / "build/lib/libsloptls.rlib").read_bytes()
    shutil.rmtree(out / "build")
    candidate(out, source_archive("sloptls", "sloplibc"), lambda name, content:
              content + b"\npub const CANDIDATE: u32 = 1;\n" * (name == "sloplibc/rust/lib.rs"))
    status, output = make(out, "-j2", "release")
    check(status == 0 and "release: the archive gives the same" in output, output)
    check((out / "build/lib/libsloptls.rlib").read_bytes() != built,
          "sloptls was not built with its sloplibc.lock")


def test_consumer(work):
    """slopbox's repository with a sloplibc.lock."""
    release, = (work / "repository/build/release").glob("sloplibc-*.tar.gz")
    (work / "consumer").mkdir()
    out = write(work / "consumer", "slopbox")
    give(work / "consumer")
    audit = f"{out}/build/.audit-slopbox"

    # Objects compiled with the SDK's headers must not be linked with a candidate.
    status, output = make(out, "-j2", audit)
    check(status == 0, output)
    candidate(out, release)
    status, output = make(out, "-j2", audit)
    check(status != 0 and f"the sloplibc of {out}/sdk, not of {out}/sloplibc: delete" in output,
          f"a build has the SDK's headers and another library: {output}")
    for path in (out / "build").glob("*"):  # as rm does, which leaves the names with a dot
        shutil.rmtree(path) if path.is_dir() else path.unlink()

    candidate(out, release)
    status, output = make(out, "-j2", audit)
    check(status == 0 and ordinary(out / "build/bin", ["slopbox"]),
          f"slopbox with this sloplibc differs: {output}")
    links_candidate(out, "slopbox")

    # Its UBSan build and the objects of tests are not in sdk/test/, and are for no release either.
    lines = (out / "slopbox/vars.mk").read_text()
    for line, part in (("SLOPLIBC_LIB := $(SLOPLIBC_UBSAN_LIB)\n", "lib/libsloplibc-ubsan.a"),
                       ("SLOPBOX_OBJS += $(OBJ)/tests/extra.o\n$(OBJ)/tests/extra.o:\n"
                        "\t@mkdir -p $(@D) && $(CC) $(CFLAGS) -x c -c -o $@ /dev/null\n",
                        "obj/tests/")):
        (out / "slopbox/vars.mk").write_text(lines + line)
        (out / "build/bin/slopbox").unlink(missing_ok=True)
        status, output = make(out, "-j2", "sdk-parts-check")
        check(status != 0 and "slopbox uses a part that no" in output and part in output,
              f"a released program may link {part}: {output}")
    (out / "slopbox/vars.mk").write_text(lines)

    source = "sloplibc/src/startup.c"
    candidate(out, release, lambda name, content:
              content + b"\nconst int candidate = 1;\n" * (name == source))
    status, output = make(out, "-j2", audit)
    check(status == 0 and not ordinary(out / "build/bin", ["slopbox"]),
          f"slopbox does not link the changed sloplibc: {output}")
    links_candidate(out, "slopbox")
    # In a moved checkout make would not notice the headers of another candidate.
    moved = out.with_name("moved")
    out.rename(moved)
    status, output = make(moved, f"{moved}/build/.audit-slopbox")
    check(status != 0 and f"of {out}/sloplibc, not of {moved}/sloplibc: delete" in output,
          f"a build of another directory was used: {output}")
    moved.rename(out)

    header = "include/stdio.h"
    candidate(out, release, lambda name, content:
              None if name == f"sloplibc/{header}" else content)
    status, output = make(out, f"{out}/build/obj/slopbox/main.o")
    check(status != 0 and "stdio.h: No such file" in output and (out / "sdk" / header).exists(),
          f"slopbox found a header that its sloplibc does not have: {output}")

    (out / "sloplibc.lock").unlink()
    status, output = make(out, audit)
    check(status != 0 and "without sloplibc.lock" in output,
          f"a sloplibc without its lock was used: {output}")
    shutil.rmtree(out / "sloplibc")
    status, output = make(out, audit)
    check(status != 0 and f"the sloplibc of {out}/sloplibc, not of {out}/sdk: delete" in output,
          f"a build has the headers of a candidate and the SDK's library: {output}")
    shutil.rmtree(out / "build")
    status, output = make(out, audit)
    check(status == 0 and ordinary(out / "build/bin", ["slopbox"]),
          f"without the lock slopbox does not link the SDK's sloplibc: {output}")
    # And what test_alone does to the SDK is noticed by a program that uses it.
    spoil(out / "sdk", "sloplibc")
    status, output = make(out, audit)
    check(status != 0 and "#error the sloplibc of the SDK" in output,
          f"the SDK's sloplibc was not spoiled: {output}")


def test_crypto_consumer(work):
    """sloptls's repository with a slopcrypto.lock. sloptls-trace links the library and the test-only
    RSA entry, and is compiled with the crate."""
    release, = (work / "repository/build/release").glob("slopcrypto-*.tar.gz")
    (work / "sloptls").mkdir()  # the name tells make() that Rust is needed
    out = write(work / "sloptls", "sloptls")
    give(work / "sloptls")
    program = "sloptls-trace"
    audit = f"{out}/build/.audit-{program}"

    def clean():
        shutil.rmtree(out / "build")

    def linked():
        names = re.findall(r"^LOAD (.+)$", (out / f"build/bin/{program}.map").read_text(), re.M)
        return {Path(name).relative_to(out / "build").as_posix() for name in names
                if re.search("libslopcrypto|rsa-test-entry", name)}

    there = {"lib/libslopcrypto.a", "obj/tests/slopcrypto/rsa-test-entry.o"}
    status, output = make(out, "-j2", audit)
    check(status == 0 and ordinary(out / "build/bin", [program])
          and linked() >= {"sdk/libslopcrypto.a", "sdk/test/rsa-test-entry.o"}, output)
    candidate(out, release)
    status, output = make(out, audit)
    check(status != 0 and f"the slopcrypto of {out}/sdk, not of {out}/slopcrypto: delete" in output,
          f"a build has the SDK's slopcrypto and another one: {output}")
    clean()

    candidate(out, release)
    status, output = make(out, "-j2", audit)
    check(status == 0 and ordinary(out / "build/bin", [program]),
          f"{program} with this slopcrypto differs: {output}")
    check(linked() >= there and not any(name.startswith("sdk/") for name in linked()),
          f"{program} links {linked()}")
    # As released programs these two would be refused: the candidate's test parts are not in sdk/test/.
    for name, part in ((program, "obj/tests/slopcrypto/rsa-test-entry.o"),
                       (f"{program}-ubsan", "lib/libslopcrypto-ubsan.a")):
        status, output = make(out, "-j2", "sdk-parts-check", f"RELEASE_PROGRAMS={name}")
        check(status != 0 and f"{name} uses a part that no" in output
              and re.search(f"^LOAD .*{re.escape(part)}$", output, re.M),
              f"a released program may link {part}: {output}")

    source, crate = "slopcrypto/src/x25519.c", "slopcrypto/rust/lib.rs"
    candidate(out, release, lambda name, content:
              content.replace(b"\nint slop_x25519(", b"\nconst int candidate = 1;\nint slop_x25519(")
              if name == source else content)
    status, output = make(out, "-j2", audit)
    check(status == 0 and not ordinary(out / "build/bin", [program]) and linked() >= there,
          f"{program} does not link the changed slopcrypto: {output}")
    candidate(out, release, lambda name, content:
              content.replace(b"fn slop_x25519(", b"fn slop_x25519_renamed(")
              if name == crate else content)
    status, output = make(out, audit)
    check(status != 0 and "cannot find function `slop_x25519`" in output
          and "fn slop_x25519(" in (out / "sdk" / crate).read_text(),
          f"{program} found a declaration that its slopcrypto does not have: {output}")

    (out / "slopcrypto.lock").unlink()
    status, output = make(out, audit)
    check(status != 0 and "slopcrypto/ is here without slopcrypto.lock" in output,
          f"a slopcrypto without its lock was used: {output}")
    shutil.rmtree(out / "slopcrypto")
    status, output = make(out, audit)
    check(status != 0 and f"the slopcrypto of {out}/slopcrypto, not of {out}/sdk: delete" in output,
          f"a build has a candidate's slopcrypto and the SDK's: {output}")
    clean()
    spoil(out / "sdk", "slopcrypto")
    status, output = make(out, audit)
    check(status != 0 and "#error the slopcrypto of the SDK" in output,
          f"the SDK's slopcrypto was not spoiled: {output}")


def run_recipe(work, source, added=None):
    """slopsh runs the recipe with SPAM's directories replaced by work/recipe, where deps/ is.
    The source has one more file, added, if that is given."""
    recipe = work / "recipe"
    for archive in (source / "sources").iterdir():
        with tarfile.open(archive) as tar:
            tar.extractall(recipe / "src", filter="data")
    if added:
        parent, = (recipe / "src").glob(f"*/{Path(added).parent}")
        (parent / Path(added).name).write_text('const char added[] = "a file added later";\n')
    script = (source / "build.sh").read_text()
    for name in ("/deps/", "/build/src/", "/build/obj"):
        script = script.replace(name, f"{recipe}/{name.removeprefix('/build/').strip('/')}"
                                + "/" * name.endswith("/"))
    (recipe / "build.sh").write_text(script)
    result = subprocess.run(
        [BUILD / "bin/slopsh", recipe / "build.sh"], text=True, stdout=subprocess.PIPE,
        stderr=subprocess.STDOUT, env={**sdk_test.environment(), "DESTDIR": str(recipe / "build")})
    check(result.returncode == 0, f"the recipe does not build: {result.stdout}")


def test_recipe(work, programs, suite):
    """The recipe's programs, built with slopcc, pass the suite in the place of the ordinary
    ones. The library is GCC's build of it. A source file that the recipe does not name must
    be in the program too. Without a suite, for a program that may not run on this host, only
    that is tested. programs are places in the package."""
    out, recipe = work / "repository", work / "recipe"
    tools = recipe / "deps/slopcc"
    (tools / "bin").mkdir(parents=True)
    (tools / "lib").mkdir()
    for name in ("slopcc", "slopas", "slopld", "sloparc"):
        (tools / "bin" / name).symlink_to(
            BUILD / "slopcc-packages/packages/slopcc/payload/bin" / name)
    for name in ("start.o", "libsloplibc.a"):
        (tools / "lib" / name).symlink_to(BUILD / "sdk/lib" / name)
    (tools / "include").symlink_to(BUILD / "sdk/include")
    if "/deps/slopcrypto/" in (out / "recipe/build.sh.in").read_text():
        (recipe / "deps/slopcrypto").symlink_to(crypto_package(work))
    run_recipe(work, out / "build/release/recipe", f"{work.name}/added.c")
    payload = modes(out / "build/release/tree/payload")
    check(modes(recipe / "build") == payload,
          f"the recipe installs {modes(recipe / 'build')}, the package has {payload}")

    check(any(b"a file added later" in (recipe / "build" / place).read_bytes()
              for place in programs),
          "the recipe does not compile every source file")
    if not suite:
        return

    # make must take these programs as they are: -o names their audits, which it then neither
    # makes again nor compares with anything.
    built = out / "build/bin"
    names = {Path(place).name: recipe / "build" / place for place in programs}
    audited = [f"--old-file={out}/build/.audit-{name}" for name in names]
    for name, compiled in names.items():
        shutil.copy2(built / name, recipe / name)
        shutil.copyfile(compiled, built / name)
    status, output = make(out, *audited, suite)
    check(status == 0, f"the recipe's programs fail: {output}")
    for name, compiled in names.items():
        check((built / name).read_bytes() == compiled.read_bytes(),
              f"the suite ran with another {name} than the recipe's")
        # A suite that runs something else, such as a test program with the same source, says
        # nothing about the recipe's program (review of #556).
        (built / name).write_text("#!/bin/sh\nexit 99\n")
        check(make(out, *audited, suite)[0] != 0, f"{suite} passes without {name}")
        shutil.copyfile(recipe / name, built / name)
        shutil.copystat(recipe / name, built / name)

    if work.name == FULL:  # a recipe that hides a command of the system (D-243)
        hiding = shutil.copytree(out / "build/release/recipe", work / "hiding")
        with open(hiding / "build.sh", "a") as script:
            script.write(f'\ncp "$DESTDIR/{programs[0]}" "$DESTDIR/bin/ls"\n')
        run_recipe(work, hiding)
        found = modes(recipe / "build")
        check(found.pop("bin/ls", None) and found == payload, f"bin/ls is not noticed: {found}")


def test_full(work):
    """All of `make check`, and what must fail."""
    out, served = work / "repository", work / "served" / ARCHIVE.name
    # After each of these the next make must download again without a make clean.
    lock = (out / "sdk.lock").read_text()
    (out / "sdk.lock").write_text(lock.rstrip("\n"))
    served.unlink()
    status, output = make(out, "check")
    check(status != 0 and "curl: broken" in output and not (out / "sdk").exists(),
          f"a broken download was used: {output}")
    (out / "sdk.lock").write_text(lock)
    served.write_bytes(ARCHIVE.read_bytes() + b"\n")
    status, output = make(out, "check")
    check(status != 0 and "FAILED" in output and not (out / "sdk").exists(),
          f"a changed archive was used: {output}")
    served.write_bytes(ARCHIVE.read_bytes())

    status, output = make(out, "-j2", "-Otarget", "check")
    check(status == 0, output)
    sources = sum(1 for top in (out / FULL, out / "tests" / FULL) for _ in top.rglob("*.c"))
    for line in (r"slopbox: audited", r"slopbox-test: PASS \((\d+) checks\).*",
                 rf"analyze: PASS \({sources} C source.*",
                 r"repro-check: PASS \(slopbox slopbox-ubsan\)"):
        check(re.search(f"^{line}$", output, re.M), f"make check does not say '{line}':\n{output}")


ONE_LINE = "is not one line with a SHA-256 and an https address"


def bad_pins(pinned):
    """What a pin may not be (#551), made from one that is right."""
    line = pinned.rstrip("\n")
    return (f"{line} extra\n", f"{line}\n{line}\n", f"{line}\n\n", f" {line}\n",
            f"{line[:64].upper()}{line[64:]}\n", line.replace("https", "http") + "\n", "")


def test_library(work):
    """A changed archive of a library is refused, and so is a source that is older than its lock
    or is not what the lock pins."""
    out = work / "repository"
    for path in LIBRARIES:
        name = path.name.split("-")[0]

        def refused(what):
            status, output = make(out, f"{name}/vars.mk")
            check(status != 0 and f"{name}/ is not what {name}.lock pins" in output,
                  f"{name} was used with {what}: {output}")

        source, lock = out / name / "library.mk", out / f"{name}.lock"
        text, pinned, times = source.read_text(), lock.read_text(), lock.stat()
        source.write_text(text + "# an edit\n")
        refused("an edited file")
        source.write_text(text)
        (out / name / "new.rs").touch()
        refused("a new file")
        (out / name / "new.rs").unlink()
        lock.write_text(pinned.replace(digest(path), "0" * 64))
        os.utime(lock, ns=(times.st_atime_ns, times.st_mtime_ns))
        refused("a changed lock that has its old time")
        # A lock that a Makefile without this check unpacked: what is there does agree with it.
        marker = out / name / ".unpacked"
        contents = marker.read_text()
        check(contents.startswith(pinned), f"{marker} does not begin with the lock")
        for other in bad_pins(pinned):
            lock.write_text(other)
            os.utime(lock, ns=(times.st_atime_ns, times.st_mtime_ns))
            marker.write_text(other + contents.removeprefix(pinned))
            status, output = make(out, f"{name}/vars.mk")
            check(status != 0 and f"{lock.name} {ONE_LINE}" in output and source.exists(),
                  f"{name} was used with the lock {other!r}: {output}")
        marker.write_text(contents)
        lock.write_text(pinned)
        os.utime(lock, ns=(times.st_atime_ns, times.st_mtime_ns))
        status, output = make(out, f"{name}/vars.mk")
        check(status == 0, output)
        os.utime(out / f"{name}.lock")
        status, output = make(out, f"{name}/vars.mk")
        check(status != 0 and "delete it and run make again" in output,
              f"an old {name} was used: {output}")
        shutil.rmtree(out / name)
        (out / "build" / path.name).write_bytes(path.read_bytes() + b"\n")
        status, output = make(out, f"{name}/vars.mk")
        check(status != 0 and "FAILED" in output and not (out / name).exists(),
              f"a changed {name} was used: {output}")
        (out / "build" / path.name).unlink()
        status, output = make(out, f"{name}/vars.mk")
        check(status == 0 and (out / name / "library.mk").exists(), output)


def test_journal_fuzz(work):
    """sloplogd's fuzz builds: test_use made all three with the SDK's sloplibc. With a sloplibc.lock and
    nothing built yet it is the two whose library that sloplibc can build, and they link only that."""
    out = work / "repository"

    def built():
        return {path.name for path in (out / "build/bin").glob("journal-fuzz*") if not path.suffix}

    check(built() == {"journal-fuzz", "journal-fuzz-debug", "journal-fuzz-ubsan"},
          f"the fuzz builds with the SDK's sloplibc are {built()}")
    shutil.rmtree(out / "build")
    candidate(out, source_archive("sloplogd", "sloplibc"))
    status, output = make(out, "-j2", "-Otarget", "journal-fuzz-run")
    check(status == 0 and "cases, builds: journal-fuzz-ubsan journal-fuzz);" in output
          and built() == {"journal-fuzz", "journal-fuzz-ubsan"},
          f"the fuzz builds with a sloplibc.lock are {built()}: {output}")
    links_candidate(out, "journal-fuzz")
    links_candidate(out, "journal-fuzz-ubsan", "libsloplibc-ubsan.a")


def test_header(work, component):
    """A header is refused if it is not exactly what its pin names, and a candidate that lies there
    with its pin is used."""
    out, audit = work / "repository", f"{work}/repository/build/.audit-{component}"
    for path in HEADERS:
        name, there = path.stem, out / path.relative_to(ROOT)
        pin, served, text = out / f"{name}.header", work / "served" / path.name, path.read_text()
        pinned = pin.read_text()

        def refused(what, message=f"{name}/ is not what {name}.header pins: delete it"):
            status, output = make(out, audit)
            check(status != 0 and message in output, f"{path.name} was used with {what}: {output}")

        check(there.read_text() == text, f"{there} is another header")
        there.write_text(text + "/* an edit */\n")
        refused("an edit")
        pin.write_text(pinned.replace(digest(path), digest(there)))
        status, output = make(out, "-q", audit)
        check(status == 1, f"another {path.name} does not make {component} again: {output}")
        status, output = make(out, audit)
        check(status == 0, output)
        pin.write_text(pinned)
        refused("its old pin")
        there.write_text(text)
        (there.parent / "new.h").touch()
        refused("a new file beside it")
        shutil.rmtree(out / name)
        served.write_text(text + "\n")
        refused("other bytes from the network", "FAILED")
        check(not (out / name).exists(), f"a changed {path.name} was kept")
        served.unlink()
        refused("a broken download", "curl: broken")
        served.write_text(text)
        # The pin has the form of a NAME.lock (#551), whether the header is there or not.
        line = pinned.rstrip("\n")
        for other in bad_pins(pinned):
            pin.write_text(other)
            refused(f"the pin {other!r}", f"{pin.name} {ONE_LINE}")
            check(not (out / name).exists(), f"{path.name} was kept")
        for other in (line, line.replace(" ", "  ") + "\n", line.replace(" ", "\t") + "\n"):
            pin.write_text(other)
            status, output = make(out, audit)
            check(status == 0 and there.read_text() == text
                  and ordinary(out / "build/bin", [component]), output)
            shutil.rmtree(out / name)
        pin.write_text(pinned)
        status, output = make(out, audit)
        check(status == 0, output)
        for other in bad_pins(pinned):
            pin.write_text(other)
            refused(f"the pin {other!r} and the header there", f"{pin.name} {ONE_LINE}")
        pin.write_text(pinned)
        test_changing_header(out, component, path, served, audit)


def test_changing_header(out, component, path, served, audit):
    """make sees only times, and a header may be older than what was compiled before. Whatever was
    done before, the program must be the one that an empty directory gives with the same pin."""
    name, there, pin = path.stem, out / path.relative_to(ROOT), out / f"{path.stem}.header"
    text, pinned = path.read_text(), pin.read_text()
    program, fresh = out / "build/bin" / component, out / "build/test/fresh"
    marked = text + 'static const char candidate[] __attribute__((used)) = "candidate";\n'
    pins, expected = {}, {}

    def change(header, way):
        """Pin the header and put it there with an old time, or let make fetch it or fail to."""
        pin.write_text(pins[header])
        shutil.rmtree(out / name, ignore_errors=True)
        if way == "old":
            there.parent.mkdir(parents=True)
            there.write_text(header)
            os.utime(there, (1, 1))
            give(out / name)
        served.write_text(header if way == "fetched" else "another file")
        return make(out, audit)

    for header in (marked, text):
        served.write_text(header)
        pins[header] = pinned.replace(digest(path), digest(served))
        status, output = change(header, "old")
        check(status == 0, output)
        status, output = make(out, f"BUILD={fresh}", f"{fresh}/.audit-{component}")
        check(status == 0, output)
        expected[header] = (fresh / "bin" / component).read_bytes()
        shutil.rmtree(fresh)
    check(expected[marked] != expected[text], f"{component} does not depend on {path.name}")
    status, output = make(out, "-q", audit)
    check(status == 0, f"a build in another directory makes {component} again: {output}")

    # For one small program a walk with every step after every two others. The Makefile is the same
    # for all, so the others only do each step once.
    steps = [(header, way) for header in (text, marked) for way in ("old", "fetched", "broken")]
    walk = steps
    if component == "test-journal-record":
        walk = steps[:1] * 2
        while new := [step for step in reversed(steps)
                      if (*walk[-2:], step) not in zip(walk, walk[1:], walk[2:])]:
            walk.append(new[0])
        check(len(walk) == len(steps) ** 3 + 2, f"a walk of {len(walk)} steps")
    for number, (header, way) in enumerate(walk):
        status, output = change(header, way)
        done = [("the marked" if step[0] == marked else "the first", step[1])
                for step in walk[max(number - 2, 0):number + 1]]
        check(status != 0 if way == "broken" else
              status == 0 and program.read_bytes() == expected[header],
              f"{component} is not the one for the last header after {done}: {output}")
    status, output = change(text, "fetched")
    check(status == 0 and program.read_bytes() == expected[text], output)


def test_pins(work):
    """A pin that is missing is refused although what it names is still there, and a header's pin
    that the Makefile does not know is refused too."""
    out = work / "repository"
    pins = ["sdk.lock", *(f"{path.name.partition('-')[0]}.lock" for path in LIBRARIES),
            *(f"{path.stem}.header" for path in HEADERS)]
    for name in pins:
        pin, away = out / name, work / name
        check(pin.exists(), f"no {name}")
        pin.rename(away)
        for goal in ("all", "release"):
            status, output = make(out, goal)
            check(status != 0 and f"{name} is missing" in output,
                  f"make {goal} without {name}: {output}")
        away.rename(pin)
    other = out / "other.header"
    other.touch()
    status, output = make(out, "all")
    check(status != 0 and "other.header is not in PINS" in output, output)
    other.unlink()


def leave_protected(build):
    """Directories as spam's tests leave them: rm alone cannot empty them (#513)."""
    for name, mode in (("read-only", 0o500), ("closed", 0)):
        path = build / "test" / name
        path.mkdir(parents=True)
        (path / "file").touch()
        if USER:
            for made in (build, path.parent, path):
                os.chown(made, 65534, 0)
        path.chmod(mode)


def test_candidate(work, suite):
    """The suite refuses a release of sloptls without a file that only spam's tests need, which
    sloptls's own `make release` cannot notice. It is tried as before a public release: the
    archive lies in build/ and its sum in sloptls.lock."""
    out, path = work / "repository", LIBRARIES[0]
    lock, archive = out / "sloptls.lock", out / "build" / path.name
    before = lock.read_text()
    with tarfile.open(path) as good:
        needed = [name for name in good.getnames() if name.startswith("sloptls/testing/")]
        check(len(needed) == 2, f"the files for the tests of programs: {needed}")
        for missing in needed:
            with tarfile.open(archive, "w:gz") as bad:
                for member in good:
                    if member.name != missing:
                        bad.addfile(member, good.extractfile(member) if member.isfile() else None)
            lock.write_text(before.replace(digest(path), digest(archive)))
            shutil.rmtree(out / "sloptls")
            status, output = make(out, suite)
            check(status != 0 and Path(missing).name in output and (out / "sloptls").exists(),
                  f"a sloptls without {missing} was accepted: {output}")
    lock.write_text(before)
    archive.unlink()
    shutil.rmtree(out / "sloptls")
    status, output = make(out, suite)
    check(status == 0, output)


def test_clean(work):
    """`make clean` and .gitignore spare the sources of a component that has the name of another
    one's generated directory, as sloplibc has of slopcc's, and not a directory that split.toml
    names as generated. The commit of this repository is written into a slopinux.commit."""
    source, out = work / "clean-source", work / "clean"
    git(work / "source", "clone", "--quiet", ".", source)
    added = source / "sloplibc/repository"
    shutil.rmtree(added, ignore_errors=True)
    added.mkdir()
    (added / "README.md").write_text("# sloplibc\n")
    (added / "settings.mk").touch()
    others = [name for name in split.files(source, "HEAD") if "sloplibc" in name
              and not name.startswith("sloplibc/")]

    def written(directory, **more):
        lists = {"moves": ["sloplibc"], "copies": ["LICENSE"], "stays": others, **more}
        (added / "split.toml").write_text("".join(
            f"{key} = {json.dumps(value)}\n" for key, value in lists.items()))
        git(source, "add", "--all")
        git(source, "commit", "--quiet", "--message", "a repository for sloplibc", env=IDENTITY)
        return run_script(source, "sloplibc", directory)

    (added / "slopinux.commit").write_text("COMMIT\n")
    status, output = written(out, generated=["copied"])
    check(status == 0, output)
    check((out / "slopinux.commit").read_text()
          == f"{git(source, 'rev-parse', 'HEAD').strip()} {split.SLOPINUX}\n",
          "slopinux.commit was not filled in")
    edited, new = "sloplibc/src/string.c", "sloplibc/src/new.c"
    text = (out / edited).read_text() + "/* an edit */\n"
    (out / edited).write_text(text)
    (out / new).write_text("/* a new file */\n")
    for name in ("build", "sdk", "copied"):
        (out / name).mkdir()
        (out / name / "file").touch()
    check(git(out, "status", "--porcelain") == f" M {edited}\n?? {new}\n",
          "git sees a generated directory")
    result = subprocess.run([os.environ["MAKE"], "clean"], cwd=out, env=sdk_test.environment(),
                            text=True, stdout=subprocess.PIPE, stderr=subprocess.STDOUT)
    check(result.returncode == 0 and not (out / "build").exists()
          and not (out / "sdk").exists() and not (out / "copied").exists(), result.stdout)
    check((out / edited).exists() and (out / edited).read_text() == text and (out / new).exists(),
          "make clean deleted sources of sloplibc")
    check(git(out, "status", "--porcelain") == f" M {edited}\n?? {new}\n",
          f"git does not see the changes: {git(out, 'status', '--porcelain')}")

    for name, message in (("sloplibc", "has files of the component"), ("..", "is not the name"),
                          ("docs/x", "is not the name")):
        status, output = written(work / "refused", generated=[name])
        check(status == 1 and message in output and not (work / "refused").exists(),
              f"generated = {name}: {output}")


def test_other_build(out):
    """A release with another BUILD would audit the program there and package that of build/. Here
    they differ."""
    source, target = out / "slopbox/main.c", out / "build/candidate/bin/slopbox"
    text = source.read_text()
    source.write_text(text + 'const char candidate[] = "a candidate";\n')
    status, output = make(out, "BUILD=build/candidate", str(target))
    check(status == 0 and target.read_bytes() != (out / "build/bin/slopbox").read_bytes(),
          f"no other program in another BUILD: {output}")
    for name in ("previous", "release"):
        shutil.rmtree(out / "build" / name)

    def files():
        return {path: path.lstat().st_mtime_ns for path in (out / "build").rglob("*")}

    before = files()
    for other in ("build/candidate", "build/release"):
        status, output = make(out, f"BUILD={other}", "release")
        check(status != 0 and "make release works only with" in output and files() == before,
              f"a release with BUILD={other}: {output}")
    source.write_text(text)
    shutil.rmtree(out / "build/candidate")
    status, output = make(out, "BUILD=build/.", "release")  # another name of build/
    check(status == 0, output)


def test_missed(work):
    out = work / "repository"
    # A program for tests that settings.mk does not name.
    forgotten = out / "build/bin/forgotten-ubsan"
    forgotten.touch()
    status, output = make(out, "check")
    check(status != 0 and "forgotten-ubsan is not in UBSAN_PROGRAMS" in output,
          f"a UBSan program without a check: {output}")
    forgotten.unlink()
    # The parts of the SDK that no released program may use.
    for name, line, part in (
            ("slopbox/vars.mk", "SLOPLIBC_LIB := $(SLOPLIBC_UBSAN_LIB)\n", "sdk/test/"),
            ("slopbox/main.c", '#include "../sdk/source/sloplibc/arch/x86_64/slop_syscall.h"\n',
             "sdk/source/")):
        text = (out / name).read_text()
        (out / name).write_text(text + line)
        for target in ("check", "release"):
            (out / "build/bin/slopbox").unlink(missing_ok=True)
            status, output = make(out, target)
            check(status != 0 and "slopbox uses a part that no" in output and part in output,
                  f"make {target} accepts a program with {part}: {output}")
        (out / name).write_text(text)
    status, output = make(out, "VERSION=9.9.9", "release")
    check(status != 0 and "but this is version" in output, f"a wrong version: {output}")
    test_other_build(out)
    for name, target in (("LICENSE", "release"), ("scripts/tests/slopbox-test.sh", "check"),
                         ("recipe/build.sh.in", "release"), ("slopbox/common.h", "check"),
                         ("settings.mk", "check")):
        (out / name).rename(work / "away")
        shutil.rmtree(out / "build/previous", ignore_errors=True)
        status, output = make(out, target)
        check(status != 0 and Path(name).name in output, f"not missed: {name}: {output}")
        (work / "away").rename(out / name)

    # Another lock counts even if its file is not newer than sdk/, for example after mv.
    lock, times = (out / "sdk.lock").read_text(), (out / "sdk.lock").stat()
    (out / "sdk.lock").write_text(lock.replace(lock[:64], "0" * 64))
    os.utime(out / "sdk.lock", ns=(times.st_atime_ns, times.st_mtime_ns))
    status, output = make(out, "check")
    check(status != 0 and "sdk/ is not what sdk.lock pins: run make clean" in output,
          f"the SDK of another lock was used: {output}")
    (out / "sdk.lock").write_text(lock)
    status, output = make(out, "check")
    check(status != 0 and "run make clean" in output, f"an old SDK was used: {output}")
    # Neither a link to a directory outside nor the ways to write it may lead make clean there.
    outside = work / "outside"
    outside.mkdir()
    (outside / "keep").write_text("data\n")
    if USER:
        os.chown(outside, 65534, 0)
    outside.chmod(0o500)
    for value in ("build/link", "build/link/", "build/link/."):
        leave_protected(out / "build")
        (out / "build/link").symlink_to(outside)
        status, output = make(out, "clean", f"BUILD={value}")
        check(status == 0 and not (out / "build").exists() and not (out / "sdk").exists(), output)
        check(outside.stat().st_mode & 0o777 == 0o500 and (outside / "keep").is_file(),
              f"make clean BUILD={value} changed what a link in build/ points to: {output}")
    # The same rule of this repository's Makefile, in a copy of the tree.
    subprocess.run(["git", "-C", work / "source", "checkout-index", "--all"], env=split.ENV,
                   check=True, **USER)
    leave_protected(work / "source/build")
    result = subprocess.run([os.environ["MAKE"], "clean"], cwd=work / "source",
                            env=sdk_test.environment(), text=True, stdout=subprocess.PIPE,
                            stderr=subprocess.STDOUT, **USER)
    check(result.returncode == 0 and not (work / "source/build").exists(), result.stdout)


def main():
    if sys.argv[1:] not in [[name] for name in components()]:
        raise SystemExit(f"usage: split-test.py {' | '.join(components())}")
    component = sys.argv[1]
    work = BUILD / "test" / "split" / component
    for top, directories, _ in os.walk(work):  # spam's suites leave some that cannot be read
        for name in directories:
            if not os.path.islink(os.path.join(top, name)):
                os.chmod(os.path.join(top, name), 0o700)
    shutil.rmtree(work, ignore_errors=True)
    os.umask(0o022)
    work.mkdir(parents=True)
    KERNEL.update(kernelfixture.write(work / "kernel"))
    write(work, component)
    lists = split.settings(work / "source", "HEAD", component)
    test_written(work, component, lists)
    if component == FULL:
        test_history(work)
        test_same_change(work)
        test_refresh(work)
        test_refusals(work, lists)
    serve(work)
    if component == FULL:
        test_full(work)
    test_use(work, component, lists)
    test_library(work)
    test_header(work, component)
    test_pins(work)
    if component == "spam":
        test_candidate(work, lists["suites"][0])
    if component == "sloptls":
        test_library_release(work)
    if component == "sloplogd":
        test_journal_fuzz(work)
    if component in ALONE:
        test_alone(work, component)
    if component == "sloplibc":
        test_consumer(work)
    if component == "slopcrypto":
        test_crypto_consumer(work)
        test_library_recipe(work)
    if component == FULL:
        test_clean(work)
        test_missed(work)
    print(f"split-test: {component}: PASS ({checks} checks)")


if __name__ == "__main__":
    main()
