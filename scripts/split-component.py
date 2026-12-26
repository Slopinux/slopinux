#!/usr/bin/env python3
"""Write the repository a component will have, from what is committed in this one (D-246, D-249).

usage, in this repository:
  split-component.py COMPONENT OUT --sdk-url URL --sdk-sha256 SUM --workflow COMMIT
                     [--library URL SUM]... [--commit COMMIT] [--allow-shallow]

OUT is a new directory. It becomes a Git repository with two branches:

  main                 the commits up to --commit (default HEAD) that `git log -- PATHS` lists
                       for the component's paths, with only those paths, and with their own
                       author, dates and message. Git leaves out commits of a merged branch if
                       the merge has the other side's version of these paths: of the same change
                       on two branches one is listed, and a change that a merge dropped is not
  build/slopinux-sdk   one commit on top. The files in COMPONENT/repository/ move to the top,
                       those that every component's repository has come from
                       scripts/component-repository/, sdk.lock pins the SDK by --sdk-url and
                       --sdk-sha256, NAME.lock the source of a library that the component
                       links by --library, the CI calls component.yml at --workflow, and links to
                       documents that stay here become web addresses. A slopinux.commit among the
                       component's files gets the same commit (D-255)

COMPONENT/repository/split.toml lists files and directories of this repository:

  moves    what belongs to the component, and is removed here after the move
  copies   what the component needs and others here do too: it is in both repositories
  stays    what has the component's name in its path, but does not go along

and, if it links any, the libraries with their own repository: libraries = ["NAME"]. Each needs
one --library with the https address of NAME-VERSION.tar.gz, a release of it (D-254).

and, if its settings.mk makes copies at the top of the repository, their directories:
generated = ["NAME"]. Git ignores these there, and `make clean` deletes them. So none may hold a
file of the component.

The paths stay the same there. Every file with the component's name in its path must be in one
of the lists, and no listed path may be, or be below, one of another list. So each is written in
one way only: no `./`, `..` or slash at the end. split-test.py uses the other keys.

The same arguments and commits give the same two commit IDs. A later --commit usually only adds
commits to main. But if a merge since then brought a change that was here already, main can have
the other one of the two commits and no longer contain the earlier main. So before a push to a
repository that has a main, this must succeed, and it must never be forced:

  git -C OUT fetch URL main && git -C OUT merge-base --is-ancestor FETCH_HEAD main

The script reads no file that is not committed, uses no network, changes nothing here and
pushes nothing. It refuses a shallow clone, which would give a history that is cut off;
--allow-shallow is for tests in CI, which has no other.
"""
import argparse
import os
from pathlib import Path
import re
import shutil
import subprocess
import sys
import tomllib

SHARED = "scripts/component-repository"
BRANCH = "build/slopinux-sdk"
WORKFLOW = ".github/workflows/component.yml"
WEB = "https://github.com/Slopinux/slopinux/blob/main/"
SLOPINUX = "https://github.com/Slopinux/slopinux.git"
SDK_URL = re.compile(r"https://\S+/slopinux-sdk-([1-9][0-9]*)\.tar\.gz")
LIBRARY_URL = re.compile(r"https://\S+/([a-z][a-z0-9]*)-[0-9]+\.[0-9]+\.[0-9]+\.tar\.gz")
LINK = re.compile(r"(\]\()([^)#\s]+)")
# Neither the user's settings nor a calling Git may change the result.
ENV = {**{name: value for name, value in os.environ.items() if not name.startswith("GIT_")},
       "LC_ALL": "C", "GIT_CONFIG_NOSYSTEM": "1", "GIT_CONFIG_GLOBAL": os.devnull,
       # After a commit git tidies up in the background, with a lock file in the repository.
       "GIT_CONFIG_COUNT": "3", "GIT_CONFIG_KEY_0": "maintenance.auto",
       "GIT_CONFIG_VALUE_0": "false",
       # Git reads these two of the user without any setting.
       "GIT_CONFIG_KEY_1": "core.excludesFile", "GIT_CONFIG_VALUE_1": os.devnull,
       "GIT_CONFIG_KEY_2": "core.attributesFile", "GIT_CONFIG_VALUE_2": os.devnull}


def refuse(message):
    raise SystemExit(f"split-component.py: {message}")


def git(directory, *args, env=None):
    result = subprocess.run(["git", "-C", directory, *args], env={**ENV, **(env or {})},
                            text=True, capture_output=True)
    if result.returncode != 0:
        refuse(f"git {args[0]} failed: {result.stderr}")
    return result.stdout


def files(repository, commit, *paths):
    """{path: mode and content's ID} of the committed files, all of them or below paths."""
    entries = git(repository, "ls-tree", "-r", "-z", commit, "--", *paths).split("\0")[:-1]
    return {path: entry for entry, path in (line.split("\t") for line in entries)}


def settings(source, commit, component):
    """The component's split.toml."""
    name = f"{component}/repository/split.toml"
    if name not in files(source, commit, name):
        refuse(f"{name} is not in the commit")
    return tomllib.loads(git(source, "show", f"{commit}:{name}"))


def paths_of(source, commit, component, lists):
    """What the new repository gets. Refuse a listed path that has no file or that another list
    has too, and a file named after the component that no list has."""
    paths = sorted(lists["moves"] + lists["copies"])
    for path in [*paths, *lists["stays"]]:
        if path != os.path.normpath(path) or path == ".":
            refuse(f"{path} is in split.toml: write it without ./, .. or a slash at the end")
        if not files(source, commit, path):
            refuse(f"{path} is in split.toml, but not in the commit")
    listed = [(name, path) for name in ("moves", "copies", "stays") for path in lists[name]]
    for name, path in listed:
        if any(name != other and (path == top or path.startswith(f"{top}/"))
               for other, top in listed):
            refuse(f"{path} is in more than one list of split.toml, or below a path of another")
    known = files(source, commit, *paths, *lists["stays"]).keys()
    for path in sorted(files(source, commit).keys() - known):
        if component in path:
            refuse(f"{path} has the component's name, but split.toml leaves it out")
    return paths


def generated_of(source, commit, paths, lists):
    """The directories that `make clean` deletes there. Refuse one with files of the component."""
    names = lists.get("generated", [])
    for name in names:
        if not re.fullmatch(r"[a-z][a-z0-9-]*", name):
            refuse(f"generated: {name} is not the name of a directory at the top")
        if any(path.split("/")[0] == name for path in files(source, commit, *paths)):
            refuse(f"generated: {name}/ has files of the component, which make clean would delete")
    return names


def history(source, commit, paths, out):
    """Make out a repository whose branch main is the history of paths up to commit."""
    git(source, "init", "--quiet", "--initial-branch=main", out)
    # The export names its commits after a branch, which commit need not have, and nothing may
    # change in source: so it reads a copy that borrows the objects.
    copy = out / ".git/source"
    git(source, "clone", "--quiet", "--bare", "--shared", ".", copy)
    git(copy, "update-ref", "refs/heads/main", commit)
    # The first -- ends the options, the second the commits.
    export = subprocess.Popen(
        ["git", "-C", copy, "fast-export", "--reencode=no", "--use-done-feature",
         "refs/heads/main", "--", "--", *paths], env=ENV, stdout=subprocess.PIPE)
    imported = subprocess.run(["git", "-C", out, "fast-import", "--quiet", "--done"], env=ENV,
                              stdin=export.stdout)
    export.stdout.close()
    if export.wait() != 0 or imported.returncode != 0:
        refuse("the history could not be copied")
    shutil.rmtree(copy)
    if files(out, "main") != files(source, commit, *paths):
        refuse("the copied history does not end with the files of the commit")


def edit(path, change):
    text = path.read_text(encoding="utf-8")
    if change(text) != text:
        path.write_text(change(text), encoding="utf-8")


def own_files(source, commit, component, out, locks, generated, workflow):
    """Turn the files of main into those of a repository of its own, and commit them."""
    git(out, "checkout", "--quiet", "-b", BRANCH, "main")
    inside = out / component / "repository"
    for path in sorted(inside.iterdir()):
        if (out / path.name).exists():
            refuse(f"{path.relative_to(out)} would replace a file")
        path.rename(out / path.name)
    inside.rmdir()
    (out / "split.toml").unlink()
    for path in files(source, commit, SHARED):
        new = out / path.removeprefix(f"{SHARED}/")
        if new.exists():
            refuse(f"{path} would replace a file of the component")
        new.parent.mkdir(parents=True, exist_ok=True)
        text = git(source, "show", f"{commit}:{path}").replace("@COMPONENT@", component)
        new.write_text(text.replace("@GENERATED@", "".join(f" {name}" for name in generated)))
    for name, lock in locks.items():
        (out / f"{name}.lock").write_text(lock)
    # The Makefile unpacks a library beside the component, as it does the SDK.
    edit(out / ".gitignore", lambda text: text + "".join(
        f"/{name}/\n" for name in [*locks, *generated] if name != "sdk"))
    ci = out / ".github/workflows/ci.yml"
    if ci.read_text().count(f"{WORKFLOW}@COMMIT\n") != 1:
        refuse(f"ci.yml does not call {WORKFLOW}@COMMIT")
    edit(ci, lambda text: text.replace(f"{WORKFLOW}@COMMIT", f"{WORKFLOW}@{workflow}"))
    if (out / "slopinux.commit").exists():
        edit(out / "slopinux.commit", lambda text: f"{workflow} {SLOPINUX}\n")

    moved = {path.relative_to(out).as_posix() for path in out.rglob("*")}
    here = files(source, commit).keys()
    here |= {str(directory) for path in here for directory in Path(path).parents}
    for document in sorted(out.rglob("*.md")):
        def link(match):
            name = os.path.normpath(document.parent.relative_to(out) / match[2])
            if "://" in match[2] or name in moved:
                return match[0]
            if name not in here:
                refuse(f"{document.relative_to(out)}: the link {match[2]} leads nowhere")
            return f"{match[1]}{WEB}{name}"
        edit(document, lambda text: LINK.sub(link, text))

    # The author, date and model credit are those of the last change to these files here.
    name, mail, date, credit = git(
        source, "log", "-1", "--format=%an%x00%ae%x00%aI%x00%(trailers:key=Co-Authored-By)",
        commit, "--", f"{component}/repository", SHARED).split("\0")
    pinned = " and ".join(["the SDK", *sorted(locks.keys() - {"sdk"})])
    git(out, "add", "--all")
    git(out, "commit", "--quiet", "--message",
        f"{component}: build in a repository of its own\n\n"
        f"The history before this commit is that of the component's files in Slopinux/slopinux\n"
        f"up to {commit}.\n"
        f"scripts/split-component.py wrote it and this commit, which moves the files of\n"
        f"{component}/repository/ to the top, adds those that every component's repository has,\n"
        f"pins {pinned} and the shared CI, and turns links to documents that stayed there into web\n"
        f"addresses.\n\n{credit}".rstrip(),
        env={f"GIT_{who}_{what}": value for who in ("AUTHOR", "COMMITTER")
             for what, value in (("NAME", name), ("EMAIL", mail), ("DATE", date))})


def main():
    parser = argparse.ArgumentParser(description="Write the repository a component will have.",
                                     allow_abbrev=False)
    parser.add_argument("component", help="with a file repository/split.toml")
    parser.add_argument("out", type=Path, help="a new directory")
    parser.add_argument("--sdk-url", required=True, help="of the published SDK archive")
    parser.add_argument("--sdk-sha256", required=True, help="of the same file")
    parser.add_argument("--library", nargs=2, action="append", default=[],
                        metavar=("URL", "SHA256"), help="of a library's published source")
    parser.add_argument("--workflow", required=True, metavar="COMMIT",
                        help=f"full ID of a commit on main of Slopinux/slopinux with {WORKFLOW}")
    parser.add_argument("--commit", default="HEAD", help="the last commit to take (HEAD)")
    parser.add_argument("--allow-shallow", action="store_true",
                        help="take a history that is cut off, only for tests")
    args = parser.parse_args()

    source = Path(git(".", "rev-parse", "--show-toplevel").removesuffix("\n"))
    commit = git(source, "rev-parse", "--verify", f"{args.commit}^{{commit}}").strip()
    if git(source, "rev-parse", "--is-shallow-repository") != "false\n" and not args.allow_shallow:
        refuse("this clone is shallow and has not the whole history: run git fetch --unshallow")
    out = Path(os.path.abspath(args.out))
    if os.path.lexists(out):
        refuse(f"{out} exists already")
    lists = settings(source, commit, args.component)
    paths = paths_of(source, commit, args.component, lists)
    generated = generated_of(source, commit, paths, lists)
    url = SDK_URL.fullmatch(args.sdk_url)
    version = git(source, "show", f"{commit}:scripts/sdk-version").strip()
    if not url or url[1] != version:
        refuse(f"--sdk-url is not the https address of slopinux-sdk-{version}.tar.gz, "
               "the SDK of the commit")
    if not re.fullmatch(r"[0-9a-f]{64}", args.sdk_sha256):
        refuse("--sdk-sha256 is not a SHA-256")
    locks = {"sdk": f"{args.sdk_sha256} {args.sdk_url}\n"}
    for address, digest in args.library:
        library = LIBRARY_URL.fullmatch(address)
        if not library or library[1] in locks or not re.fullmatch(r"[0-9a-f]{64}", digest):
            refuse(f"--library {address} {digest} is not the https address of a library's "
                   "NAME-VERSION.tar.gz and its SHA-256, or a second one for the library")
        locks[library[1]] = f"{digest} {address}\n"
    if sorted(locks.keys() - {"sdk"}) != sorted(lists.get("libraries", [])):
        refuse(f"--library is needed for exactly these: {lists.get('libraries', [])}")
    if not re.fullmatch(r"[0-9a-f]{40}", args.workflow) \
            or WORKFLOW not in files(source, args.workflow, WORKFLOW):
        refuse(f"--workflow is not the full ID of a commit with {WORKFLOW}")

    history(source, commit, paths, out)
    own_files(source, commit, args.component, out, locks, generated, args.workflow)
    count = git(out, "rev-list", "--count", "main").strip()
    print(f"split-component.py: {out} has the history of {args.component} ({count} commits) as\n"
          f"main {git(out, 'rev-parse', 'main').strip()}\n"
          f"and one commit on top as\n"
          f"{BRANCH} {git(out, 'rev-parse', BRANCH).strip()}\n"
          f"These files also stay here: {', '.join(lists['copies'])}\n"
          "Nothing was pushed.")


if __name__ == "__main__":
    main()
