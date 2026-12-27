#!/usr/bin/env python3
"""Write the repository a component will have, from what is committed in this one (D-246, D-249).

usage, in this repository:
  split-component.py COMPONENT OUT --sdk-url URL --sdk-sha256 SUM --workflow COMMIT
                     [--library URL SUM]... [--header URL SUM]... [--commit COMMIT]
                     [--published REPOSITORY] [--allow-shallow]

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
                       links by --library, NAME.header the header of another program by --header,
                       the CI calls component.yml at --workflow, and links to documents that stay
                       here become web addresses. A slopinux.commit among the component's files
                       gets the same commit (D-255)

COMPONENT/repository/split.toml lists files and directories of this repository:

  moves    what belongs to the component, and is removed here after the move
  copies   what the component needs and others here do too: it is in both repositories
  stays    what has the component's name in its path, but does not go along

and, if it links any, the libraries with their own repository: libraries = ["NAME"]. Each needs
one --library with the https address of NAME-VERSION.tar.gz, a release of it (D-254).

and, if it includes any, the programs whose header it takes: headers = ["NAME"]. Each needs one
--header with the https address of NAME/include/NAME.h at the tag vVERSION of a release of NAME,
which ends with vVERSION/NAME/include/NAME.h (D-272).

and, if its files were at other paths before, those: former = ["OLD/PATH"]. The history then
begins there and not with the commit that moved them (D-264). None of them may still exist here, be
there twice or belong to another component's split.toml. The script cannot know whose any other old
path was: whoever writes the list looks at the files in the history that it wrote.

and, if its settings.mk makes copies at the top of the repository, their directories:
generated = ["NAME"]. Git ignores these there, and `make clean` deletes them. So none may hold a
file of the component.

The paths stay the same there. Every file with the component's name in its path must be in one
of the lists, and no listed path may be, or be below, one of another list. So each is written in
one way only: no `./`, `..` or slash at the end. split-test.py uses the other keys.

The same arguments and commits give the same two commit IDs. But a later --commit can give a main
that does not contain the earlier one: the lists of split.toml count for the whole history, and
after some merges Git lists another one of two equal changes. So if the repository exists already,
name it with --published, as an address or a directory. Then both branches contain the published
ones, and a push never has to be forced:

  main                 as above if that contains the published main. If not, one commit on top of
                       the published main, with everything that changed here since then. The script
                       refuses if the published main has a change that was not made here
  build/slopinux-sdk   the published one, with the difference between what this script wrote then
                       and what it writes now. So changes made only there stay, and the script
                       refuses if both changed the same lines

The script reads no file that is not committed, uses the network only for --published, changes
nothing here and pushes nothing. It refuses a shallow clone, which would give a history that is
cut off; --allow-shallow is for tests in CI, which has no other.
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
PUBLISHED = "refs/published"
# How the message of the commit on top names the commit here that main was written from. Before
# there was --published, two merges were made by hand. They name none.
EXPORTED = re.compile(r"\nup to ([0-9a-f]{40})\.\n"
                      r"scripts/split-component\.py wrote it and this commit")
BY_HAND = ("\nThe files are those that scripts/split-component.py in Slopinux/slopinux writes "
           "for this main.")
WEB = "https://github.com/Slopinux/slopinux/blob/main/"
SLOPINUX = "https://github.com/Slopinux/slopinux.git"
SDK_URL = re.compile(r"https://[!-~]+/slopinux-sdk-([1-9][0-9]*)\.tar\.gz")
LIBRARY_URL = re.compile(r"https://[!-~]+/([a-z][a-z0-9]*)-[0-9]+\.[0-9]+\.[0-9]+\.tar\.gz")
HEADER_URL = re.compile(r"https://[!-~]+/v[0-9]+\.[0-9]+\.[0-9]+/([a-z][a-z0-9]*)/include/\1\.h")
LINK = re.compile(r"(\]\()([^)#\s]+)")
# Neither the user's settings nor a calling Git may change the result.
ENV = {**{name: value for name, value in os.environ.items() if not name.startswith("GIT_")},
       # A path is only that path: `*` or `:(glob)` in a list is no pattern.
       "GIT_LITERAL_PATHSPECS": "1",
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


def contains(repository, commit, earlier):
    """Whether commit contains the earlier one. No if the repository does not have that."""
    return subprocess.run(["git", "-C", repository, "merge-base", "--is-ancestor", earlier, commit],
                          env=ENV, capture_output=True).returncode == 0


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


def plain(path):
    """Whether a path in split.toml is written in the one way that names it."""
    return path == os.path.normpath(path) and path.split("/")[0] not in ("", ".", "..")


def below(path, top):
    return path == top or path.startswith(f"{top}/")


def paths_of(source, commit, component, lists):
    """What the new repository gets. Refuse a listed path that has no file or that another list
    has too, and a file named after the component that no list has."""
    paths = sorted(lists["moves"] + lists["copies"])
    for path in [*paths, *lists["stays"]]:
        if not plain(path):
            refuse(f"{path} is in split.toml: write it without ./, .. or a slash at an end")
        if not files(source, commit, path):
            refuse(f"{path} is in split.toml, but not in the commit")
    listed = [(name, path) for name in ("moves", "copies", "stays") for path in lists[name]]
    for name, path in listed:
        if any(name != other and below(path, top) for other, top in listed):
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


def former_of(source, commit, component, lists, shallow):
    """The paths that the component's files had before. Refuse one that is still there or never
    was, which a shallow clone may not know, one that is there twice, and one of another component.
    An old path that no split.toml names can belong to anybody, which nothing here can notice."""
    former = lists.get("former", [])
    others = []
    for name in files(source, commit) if former else ():
        other = name.removesuffix("/repository/split.toml")
        if other != name and "/" not in other and other != component:
            theirs = settings(source, commit, other)
            others += [(other, path) for key in ("moves", "copies", "former")
                       for path in theirs.get(key, [])]
    for number, path in enumerate(former):
        if not plain(path):
            refuse(f"former: {path!r}: write it without ./, .. or a slash at an end")
        if any(below(path, top) for top in former[:number] + former[number + 1:]):
            refuse(f"former: {path} is there twice, or below another one")
        for other, theirs in others:
            if below(path, theirs) or below(theirs, path):
                refuse(f"former: {path} belongs to {other}: its split.toml has {theirs}")
        if files(source, commit, path):
            refuse(f"former: {path} still exists")
        if not shallow and not git(source, "log", "-1", "--format=%H", commit, "--", path):
            refuse(f"former: {path} was never here")
    return former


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


def last_change(source, commit, *paths):
    """The last change to the paths here: author and date as an environment, and the credit. No
    merge counts, because those that GitHub makes have no credit."""
    name, mail, date, credit = git(
        source, "log", "--no-merges", "-1",
        "--format=%an%x00%ae%x00%aI%x00%(trailers:key=Co-Authored-By)",
        commit, "--", *paths).split("\0")
    return {f"GIT_{who}_{what}": value for who in ("AUTHOR", "COMMITTER")
            for what, value in (("NAME", name), ("EMAIL", mail), ("DATE", date))}, credit


def last_export(out):
    """The newest commit of the published branch whose files this script wrote, and the commit here
    that they are from. What came after it was changed there."""
    tip = f"{PUBLISHED}/{BRANCH}"
    for line in git(out, "rev-list", "--first-parent", "--parents", tip,
                    f"^{PUBLISHED}/main").splitlines():
        commit, *parents = line.split()
        for found in (*parents[1:], commit):  # a refresh merges what the script wrote
            message = git(out, "show", "--no-patch", "--format=%B", found)
            if named := EXPORTED.search(message):
                return found, named[1]
            if BY_HAND in message:
                return found, None
    refuse(f"the published {BRANCH} has no commit that this script wrote on top of main")


def follow_main(source, commit, component, paths, out, previous):
    """Let main contain the published one, with one commit on top of that if it does not yet."""
    published = f"{PUBLISHED}/main"
    if contains(out, "main", published):
        return
    if previous is None or not contains(source, commit, previous):
        refuse("the published main is not in the new one, and it was written from "
               f"{previous or 'a commit that nothing names'}, which {commit} does not contain")
    lists = settings(source, previous, component)
    old = lists["moves"] + lists["copies"]
    then, there, now = files(source, previous, *old), files(out, published), files(out, "main")
    changed = sorted(path for path in then.keys() | there.keys()
                     if then.get(path) != there.get(path))
    if changed:
        refuse(f"the published main has changes that were not made here: {', '.join(changed)}")
    if there == now:
        git(out, "update-ref", "refs/heads/main", published)
        return
    both = sorted({*old, *paths})
    changes = git(source, "log", "--no-merges", "--reverse", "--abbrev=12", "--format=- %h %s",
                  f"{previous}..{commit}", "--", *both)
    gone = "".join(f"- {path}\n" for path in sorted(there.keys() - now.keys()))
    env, credit = last_change(source, commit, *both)
    message = (f"{component}: follow Slopinux/slopinux\n\n"
               f"The history that scripts/split-component.py writes there for\n{commit}\n"
               "does not contain this one. So this commit has all changes since\n"
               f"{previous} at once:\n\n{changes}"
               + (f"\nThese files are no longer here:\n\n{gone}" if gone else "")
               + f"\n{credit}").rstrip()
    git(out, "update-ref", "refs/heads/main",
        git(out, "commit-tree", "main^{tree}", "-p", published, "-m", message, env=env).strip())


def follow_branch(source, commit, component, out, export):
    """Merge what the script wrote now into the published branch."""
    published = f"{PUBLISHED}/{BRANCH}"
    if files(out, export) == files(out, BRANCH) and contains(out, published, "main"):
        git(out, "checkout", "--quiet", "-B", BRANCH, published)
        return
    merged = subprocess.run(
        ["git", "-C", out, "merge-tree", "--write-tree", "--name-only", "--no-messages",
         f"--merge-base={export}", published, BRANCH], env=ENV, text=True, capture_output=True)
    if merged.returncode not in (0, 1):
        refuse(f"git merge-tree failed: {merged.stderr}")
    tree, *conflicts = merged.stdout.split("\n")
    if merged.returncode:
        refuse(f"the published {BRANCH} has other changes in {', '.join(filter(None, conflicts))}: "
               "merge there by hand")
    env, credit = last_change(source, commit, f"{component}/repository", SHARED)
    message = (f"{component}: take the new files from Slopinux/slopinux\n\n"
               "Merges what scripts/split-component.py writes now. Changes made only here stay."
               f"\n\n{credit}").rstrip()
    git(out, "checkout", "--quiet", "-B", BRANCH,
        git(out, "commit-tree", tree, "-p", published, "-p", BRANCH, "-m", message,
            env=env).strip())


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
        for mark, names in (("@GENERATED@", generated), ("@PINS@", sorted(locks))):
            text = text.replace(mark, "".join(f" {name}" for name in names))
        new.write_text(text)
    for name, lock in locks.items():
        (out / name).write_text(lock)
    # The Makefile puts a library or a header beside the component, as it does the SDK.
    pins = [Path(name).stem for name in locks if name != "sdk.lock"]
    edit(out / ".gitignore", lambda text: text + "".join(
        f"/{name}/\n" for name in [*pins, *generated]))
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
    env, credit = last_change(source, commit, f"{component}/repository", SHARED)
    pinned = " and ".join(["the SDK", *sorted(pins)])
    git(out, "add", "--all")
    git(out, "commit", "--quiet", "--message",
        f"{component}: build in a repository of its own\n\n"
        f"The history before this commit is that of the component's files in Slopinux/slopinux\n"
        f"up to {commit}.\n"
        f"scripts/split-component.py wrote it and this commit, which moves the files of\n"
        f"{component}/repository/ to the top, adds those that every component's repository has,\n"
        f"pins {pinned} and the shared CI, and turns links to documents that stayed there into web\n"
        f"addresses.\n\n{credit}".rstrip(), env=env)


def main():
    parser = argparse.ArgumentParser(description="Write the repository a component will have.",
                                     allow_abbrev=False)
    parser.add_argument("component", help="with a file repository/split.toml")
    parser.add_argument("out", type=Path, help="a new directory")
    parser.add_argument("--sdk-url", required=True, help="of the published SDK archive")
    parser.add_argument("--sdk-sha256", required=True, help="of the same file")
    parser.add_argument("--library", nargs=2, action="append", default=[],
                        metavar=("URL", "SHA256"), help="of a library's published source")
    parser.add_argument("--header", nargs=2, action="append", default=[],
                        metavar=("URL", "SHA256"), help="of a header at the tag of its release")
    parser.add_argument("--workflow", required=True, metavar="COMMIT",
                        help=f"full ID of a commit on main of Slopinux/slopinux with {WORKFLOW}")
    parser.add_argument("--commit", default="HEAD", help="the last commit to take (HEAD)")
    parser.add_argument("--published", metavar="REPOSITORY",
                        help="the component's repository, if it has these branches already")
    parser.add_argument("--allow-shallow", action="store_true",
                        help="take a history that is cut off, only for tests")
    args = parser.parse_args()

    source = Path(git(".", "rev-parse", "--show-toplevel").removesuffix("\n"))
    commit = git(source, "rev-parse", "--verify", f"{args.commit}^{{commit}}").strip()
    shallow = git(source, "rev-parse", "--is-shallow-repository") != "false\n"
    if shallow and not args.allow_shallow:
        refuse("this clone is shallow and has not the whole history: run git fetch --unshallow")
    out = Path(os.path.abspath(args.out))
    if os.path.lexists(out):
        refuse(f"{out} exists already")
    lists = settings(source, commit, args.component)
    paths = paths_of(source, commit, args.component, lists)
    former = former_of(source, commit, args.component, lists, shallow)
    generated = generated_of(source, commit, paths, lists)
    # A pushed commit without one cannot be corrected (AGENTS.md section 6), and no CI looks there.
    if not args.allow_shallow:
        for group in ([f"{args.component}/repository", SHARED], paths):
            if not last_change(source, commit, *group)[1].strip():
                refuse(f"the last change to {', '.join(group)} has no model credit")
    url = SDK_URL.fullmatch(args.sdk_url)
    version = git(source, "show", f"{commit}:scripts/sdk-version").strip()
    if not url or url[1] != version:
        refuse(f"--sdk-url is not the https address of slopinux-sdk-{version}.tar.gz, "
               "the SDK of the commit")
    if not re.fullmatch(r"[0-9a-f]{64}", args.sdk_sha256):
        refuse("--sdk-sha256 is not a SHA-256")
    locks = {"sdk.lock": f"{args.sdk_sha256} {args.sdk_url}\n"}
    for option, given, pattern, suffix, wanted in (
            ("--library", args.library, LIBRARY_URL, "lock",
             "is not the https address of a library's NAME-VERSION.tar.gz"),
            ("--header", args.header, HEADER_URL, "header",
             "is not the https address of a header at a release's tag")):
        for address, digest in given:
            found = pattern.fullmatch(address)
            if not found or f"{found[1]}.{suffix}" in locks \
                    or not re.fullmatch(r"[0-9a-f]{64}", digest):
                refuse(f"{option} {address} {digest} {wanted} and its SHA-256, or a second one "
                       "for the same name")
            locks[f"{found[1]}.{suffix}"] = f"{digest} {address}\n"
    for option, key, suffix in (("--library", "libraries", "lock"), ("--header", "headers", "header")):
        names = sorted(Path(name).stem for name in locks
                       if name.endswith(f".{suffix}") and name != "sdk.lock")
        if names != sorted(lists.get(key, [])):
            refuse(f"{option} is needed for exactly these: {lists.get(key, [])}")
    if not re.fullmatch(r"[0-9a-f]{40}", args.workflow) \
            or WORKFLOW not in files(source, args.workflow, WORKFLOW):
        refuse(f"--workflow is not the full ID of a commit with {WORKFLOW}")

    history(source, commit, [*paths, *former], out)
    if args.published:
        published = os.path.abspath(args.published) if os.path.isdir(args.published) \
            else args.published
        git(out, "fetch", "--quiet", "--no-tags", "--", published,
            *(f"refs/heads/{name}:{PUBLISHED}/{name}" for name in ("main", BRANCH)))
        export, previous = last_export(out)
        follow_main(source, commit, args.component, paths, out, previous)
    own_files(source, commit, args.component, out, locks, generated, args.workflow)
    if args.published:
        follow_branch(source, commit, args.component, out, export)
        for name in ("main", BRANCH):
            if not contains(out, name, f"{PUBLISHED}/{name}"):
                refuse(f"{name} does not contain the published one")
            git(out, "update-ref", "-d", f"{PUBLISHED}/{name}")
    count = git(out, "rev-list", "--count", "main").strip()
    print(f"split-component.py: {out} has the history of {args.component} ({count} commits) as\n"
          f"main {git(out, 'rev-parse', 'main').strip()}\n"
          f"and, on top, as\n"
          f"{BRANCH} {git(out, 'rev-parse', BRANCH).strip()}\n"
          f"These files also stay here: {', '.join(lists['copies'])}\n"
          "Nothing was pushed.")


if __name__ == "__main__":
    main()
