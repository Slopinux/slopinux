#!/usr/bin/env python3
"""Prepare a component's release and try it (D-241). Run it in the component's directory.

release.py prepare RECIPE VERSION OUT [--sources FILE...] [--programs PLACE=FILE...]
                   [--files PLACE=FILE...] [--library NAME] [--test-only]
  RECIPE holds package.toml.in and build.sh.in. @VERSION@ in both and @SHA256@, of the
  source archive, in the first are filled in. Below the directory's build/ it writes
    OUT/tree/     package.toml and payload/, for `spam package`: the programs with mode
                  0755 and the files with mode 0644, each at its PLACE
    OUT/recipe/   package.toml, build.sh and sources/NAME-VERSION.tar.gz with the
                  sources, for `spam package --recipe` and `spam build`
    OUT/SHA256SUMS
  The script must name each program as $DESTDIR/PLACE.
  Without --sources it is a package without a recipe, for a program that cannot be built on
  Slopinux (D-254): there is no OUT/recipe/, and package.toml.in must not promise one.
  With --library it is the package of a library (D-261), and OUT also has the archive
  NAME-VERSION.tar.gz that `source` writes. The recipe builds from the same archive, in
  /build/src/NAME. Without a build.sh.in the package has no recipe.
  With --test-only there is also OUT/TEST-ONLY, which says that no official channel may have
  this package: its program is only for tests (D-265).
  The output depends only on the version and the contents of the files.

release.py source NAME VERSION OUT --sources FILE...
  For a library that is not a package, whose source its users pin (D-254). Below build/ it
  writes
    OUT/NAME-VERSION.tar.gz  the directory NAME/ with the sources. One from another
                             directory, such as LICENSE, is put into NAME/ itself.
    OUT/SHA256SUMS

release.py remove OUT...
  Removes what an earlier `prepare` or `source` wrote, or a stopped one. Each OUT must be a
  directory below build/ that is reached without a link, or not be there.

release.py try OUT SPAM [--previous OLD] [--beside OTHER...]
  Makes a whole release of OUT with the program SPAM, in a directory below build/ that is
  removed at the end: keys, signed archives, a repository, a client that installs the
  package. OLD is prepared like OUT, from an earlier version: the client then updates from
  it and goes back to it. The package slopcc-bootstrap has no recipe (D-219).
  Each OTHER is prepared like OUT too, such as the release/ in another component's release.tar. It
  is in the repository before OUT, and SPAM must install it with OUT, which needs it at run time.

It never signs a real release: an owner does that with `spam package`. It uses nothing else
of its repository, so that the SDK can hold a copy. slopcc-pin.py and run-recipe.py, which are
beside it there too, and slopcc's make-slopcc-packages.py use the functions of the first part.
"""
import argparse
import gzip
import hashlib
import io
import json
import os
from pathlib import Path
import re
import shutil
import signal
import stat
import subprocess
import sys
import tarfile
import tempfile
import time
import tomllib

# The one line of a NAME.lock or of slopcc.release: the SHA-256 and the address of an archive.
# scripts/component-repository/Makefile accepts exactly the same.
PIN = re.compile(rb"([0-9a-f]{64})[ \t]+(https://[!-~]+)\n?")
VERSION = re.compile(r"(0|[1-9][0-9]{0,8})(\.(0|[1-9][0-9]{0,8})){2}")
PLACEHOLDER = re.compile(r"@(\w+)@")
TEST_ONLY = "TEST-ONLY"
# The line of package.toml.in that goes with --test-only, so that neither is lost alone (D-265).
TEST_ONLY_LINE = "# Only for tests: no official channel may have this package (D-265)."
ROLES = ("root", "targets", "snapshot", "timestamp")
# The commands in /bin of the Slopinux images and the package each belongs to (D-243). The
# login PATH has installed programs before /bin, so in bin/ of another package they would
# hide the system's. None: in bin/ of no package. passwd needs the set-user-ID bit, which a
# package cannot hold, so it goes to libexec/; the other two are parts of the Live image.
BASE_COMMANDS = {command: package for package, commands in (
    ("slopinit", "slopinit"),
    ("slopctl", "slopctl"),
    ("sloplogd", "sloplogd"),
    ("sloplog", "sloplog"),
    ("slopbox", "slopbox base64 cat chmod chown clear cp cut date df dmesg echo env find grep "
                "head hexdump id kill ln ls mkdir mount mv printf ps pwd readlink rm rmdir seq "
                "sleep sort stat strings sync tail tee touch umount uname uniq wc whoami xxd"),
    ("slopsh", "slopsh"),
    ("slopuser", "getty login login-verify slopuser"),
    ("slopnet", "slopnet"),
    ("spam", "spam"),
    ("slopgfx", "slopgfx slopui"),
    (None, "passwd live-session load-gpu-modules"),
) for command in commands.split()}


def refuse(message):
    raise SystemExit(f"{Path(sys.argv[0]).name}: {message}")


# ---------------------------------------------------------------------------
# Writing packages and recipes

def contents(path):
    try:
        if not stat.S_ISREG(os.lstat(path).st_mode):
            refuse(f"{path}: not a regular file")
        return Path(path).read_bytes()
    except OSError as error:
        refuse(f"{path}: {error.strerror}")


def write(path, content, mode=0o644):
    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_bytes(content)
    path.chmod(mode)


def archive(top, files):
    """top.tar.gz of {name: bytes}: directories before their files, all sorted."""
    directories = {""}
    for name in files:
        directories.update(str(p) for p in Path(name).parents if str(p) != ".")
    data = io.BytesIO()
    # GzipFile writes the same header with every Python; gzip.compress does not.
    with gzip.GzipFile(filename="", fileobj=data, mode="wb", mtime=0) as packed, \
            tarfile.open(fileobj=packed, mode="w", format=tarfile.USTAR_FORMAT) as tar:
        for name in sorted(directories | files.keys()):
            info = tarfile.TarInfo(f"{top}/{name}".rstrip("/"))  # owner, group and time 0
            if name in files:
                info.mode, info.size = 0o644, len(files[name])
                tar.addfile(info, io.BytesIO(files[name]))
            else:
                info.mode, info.type = 0o755, tarfile.DIRTYPE
                tar.addfile(info)
    return data.getvalue()


def fill(path, values):
    """The text of a template, which must have exactly the placeholders of values."""
    try:
        text = contents(path).decode()
    except UnicodeDecodeError as error:
        refuse(f"{path}: {error}")
    found = set(PLACEHOLDER.findall(text))
    for name in sorted(found ^ values.keys()):
        refuse(f"{path}: " + (f"unknown placeholder @{name}@" if name in found
                              else f"no placeholder @{name}@"))
    return PLACEHOLDER.sub(lambda match: values[match[1]], text)


def check_version(version):
    if not isinstance(version, str) or not VERSION.fullmatch(version):
        refuse(f"the version {version!r} is not MAJOR.MINOR.PATCH")


def metadata(text, path):
    """A manifest's data, its package's name and its version, both safe as file names."""
    try:
        data = tomllib.loads(text)
        name, version = data["package"]["name"], data["package"]["version"]
    except (tomllib.TOMLDecodeError, KeyError, TypeError) as error:
        refuse(f"{path}: {type(error).__name__}: {error}")
    if not isinstance(name, str) or not re.fullmatch(r"[a-z0-9][a-z0-9+._-]*", name):
        refuse(f"{path}: {name!r} is not a package name")
    check_version(version)
    return data, name, version


def package_name(templates, version, recipe=True):
    check_version(version)
    path = templates / "package.toml.in"
    return metadata(fill(path, {"VERSION": version, **({"SHA256": ""} if recipe else {})}),
                    path)[1]


def binary_manifest(templates, version, missing="are no --sources"):
    """The package.toml of a package without a recipe, for which something is missing."""
    path = templates / "package.toml.in"
    if (templates / "build.sh.in").exists():
        refuse(f"{templates}: has a recipe, so name its --sources")
    text = fill(path, {"VERSION": version})
    data, _, filled = metadata(text, path)
    if filled != version:
        refuse(f"{path}: the package's version is {filled!r}, not {version}")
    if "source" in data or "build" in data or data.get("dependencies", {}).get("build"):
        refuse(f"{path}: names a recipe, but there {missing}")
    return text


def check_commands(package, places):
    """Refuse a package that would hide a command of the system."""
    for place in places:
        directory, _, command = place.rpartition("/")
        if directory == "bin" and BASE_COMMANDS.get(command, package) != package:
            refuse(f"{place} in the package {package} would hide the system's /bin/{command} "
                   "(D-243)")


def write_recipe(out, templates, version, sources, lists=None, directory=None):
    """Write the recipe of the templates and {name: bytes}, and return its package.toml.
    lists has the values of more placeholders in build.sh.in. directory is the one in the
    source archive, NAME-VERSION if it is None."""
    top = f"{package_name(templates, version)}-{version}"
    path = templates / "package.toml.in"
    directory = directory or top
    source = archive(directory, sources)
    digest = hashlib.sha256(source).hexdigest()
    manifest = fill(path, {"VERSION": version, "SHA256": digest})
    data, _, filled = metadata(manifest, path)
    if filled != version:
        refuse(f"{path}: the package's version is {filled!r}, not {version}")
    if data.get("source") != {"file": f"{top}.tar.gz", "sha256": digest}:
        refuse(f"{path}: [source] is not the file {top}.tar.gz and its sha256")
    if data.get("build") != {"script": "./build.sh"}:
        refuse(f"{path}: [build] is not the script ./build.sh")
    path = templates / "build.sh.in"
    # A library's directory has no version, so its script needs none.
    named = directory == top or b"@VERSION@" in contents(path)
    script = fill(path, {**({"VERSION": version} if named else {}), **(lists or {})})
    if not re.search(rf"/build/src/{re.escape(directory)}(?![\w.+-])", script):
        refuse(f"{path}: the script does not build in /build/src/{directory}")
    write(out / "package.toml", manifest.encode())
    write(out / "build.sh", script.encode())
    write(out / "sources" / f"{top}.tar.gz", source)
    return manifest


def write_tree(out, manifest, programs, files):
    check_commands(metadata(manifest, out / "package.toml")[1], [*programs, *files])
    write(out / "package.toml", manifest.encode())
    for place, content in programs.items():
        write(out / "payload" / place, content, 0o755)
    for place, content in files.items():
        write(out / "payload" / place, content)


def sums(out):
    """The lines of OUT/SHA256SUMS: every other file, sorted."""
    return "".join(f"{hashlib.sha256(contents(path)).hexdigest()}  {path.relative_to(out)}\n"
                   for path in sorted(out.rglob("*"))
                   if (path.is_symlink() or not path.is_dir()) and path != out / "SHA256SUMS")


# ---------------------------------------------------------------------------
# prepare

def plain(name):
    """A relative path that stays where it is put, also in SHA256SUMS and in an archive."""
    if not re.fullmatch(r"[A-Za-z0-9._+-]+(/[A-Za-z0-9._+-]+)*", name) \
            or {".", ".."} & set(name.split("/")):
        refuse(f"{name!r} is not a plain relative path")
    return name


def component_file(name):
    if os.path.realpath(plain(name)) != os.path.join(os.getcwd(), name):
        refuse(f"{name}: a symbolic link, or below one")
    return contents(name)


def below_build(name):
    """Where the name leads, if that is below build/. Who removes something there must use this path
    and not the name: after a link, `..` means another directory than in the text of the name."""
    real = Path(os.path.realpath(name))
    if Path.cwd() / "build" not in real.parents:
        refuse(f"{name}: not below the build/ of this directory")
    return real


def earlier_result(name):
    """The path of a directory below build/ that may be removed, or of none. Through a link the name
    could mean another directory there than the one that it seems to."""
    out = below_build(name)
    if out != Path(os.path.abspath(name)):
        refuse(f"{name}: goes through a link")
    if out.exists() and not out.is_dir():
        refuse(f"{name}: not a directory")
    return out


def remove(args):
    """All of them are checked before the first is removed."""
    for out in [earlier_result(name) for name in args.out]:
        if out.exists():
            shutil.rmtree(out)


def new_directory(name):
    out = Path(name)
    if os.path.lexists(out):
        refuse(f"{out}: exists already")
    below_build(out)
    return out


def library_sources(library, names):
    """{place in the directory of the library's archive: bytes}"""
    if "/" in plain(library):
        refuse(f"{library!r} is not a name")
    files = {}
    for name in names:
        content = component_file(name)
        place = name.removeprefix(f"{library}/")
        if place == name and "/" in name:
            refuse(f"{name}: not in {library}/ or the top directory")
        if place in files:
            refuse(f"{library}/{place}: named twice")
        files[place] = content
    return files


def source(args):
    out = new_directory(args.out)
    check_version(args.version)
    files = library_sources(args.name, args.sources)
    os.umask(0o022)
    write(out / f"{args.name}-{args.version}.tar.gz", archive(args.name, files))
    write(out / "SHA256SUMS", sums(out).encode())
    print(f"release.py: prepared in {out}: the source of {args.name} {args.version}")


def prepare(args):
    out = new_directory(args.out)
    programs, files = {}, {}
    for argument, group in [(a, programs) for a in args.programs] + \
                           [(a, files) for a in args.files]:
        place, separator, name = argument.partition("=")
        if not separator:
            refuse(f"{argument!r} is not PLACE=FILE")
        if plain(place) in programs or place in files:
            refuse(f"{place}: named twice")
        group[place] = component_file(name)
    places = programs.keys() | files.keys()
    if not places:
        refuse("no programs and no files")
    for place in sorted(places):
        for parent in Path(place).parents:
            if str(parent) in places:
                refuse(f"{parent}: a file and the directory of {place}")
    templates, library = Path(args.recipe), args.library
    if library is None:
        sources = {name: component_file(name) for name in args.sources}
        recipe = bool(sources)
    else:
        sources = library_sources(library, args.sources)
        if not sources:
            refuse(f"no sources of the library {library}")
        recipe = (templates / "build.sh.in").exists()
    package = package_name(templates, args.version, recipe)
    if library not in (None, package):
        refuse(f"{templates}: the package is {package}, not {library}")
    check_commands(package, places)
    marked = TEST_ONLY_LINE in contents(templates / "package.toml.in").decode().splitlines()
    if marked != args.test_only:
        refuse(f"{templates / 'package.toml.in'}: it {'has' if marked else 'does not have'} the line "
               f"'{TEST_ONLY_LINE}', but --test-only (RELEASE_TEST_ONLY := yes in settings.mk) is "
               f"{'not ' if marked else ''}given")
    for place in files:
        if place.startswith("bin/") or os.path.dirname(place) == "libexec":
            refuse(f"{place}: would not be executable; name it with --programs")
    if recipe:  # The package and the recipe must have the programs at the same places.
        script = contents(templates / "build.sh.in").decode(errors="replace")
        for place in sorted(programs):
            if not re.search(rf"\$DESTDIR/{re.escape(place)}(?![\w/.+-])", script):
                refuse(f"{templates / 'build.sh.in'}: does not write $DESTDIR/{place}, which the "
                       "package has")
    manifest = None if recipe else binary_manifest(
        templates, args.version, "are no --sources" if library is None else "is no build.sh.in")

    os.umask(0o022)  # the directories' modes are part of the package
    if recipe:
        manifest = write_recipe(out / "recipe", templates, args.version, sources,
                                directory=library)
    if library is not None:
        write(out / f"{library}-{args.version}.tar.gz", archive(library, sources))
    write_tree(out / "tree", manifest, programs, files)
    if args.test_only:
        write(out / TEST_ONLY, f"{package} is only for tests (D-265). Never publish it in an "
                               "official channel.\n".encode())
    write(out / "SHA256SUMS", sums(out).encode())
    print(f"release.py: prepared in {out}: the package {'and the recipe ' if recipe else ''}"
          f"of version {args.version}{'' if recipe else ', which has no recipe'}"
          + (f", and the source of {library}" if library else "")
          + ("; only for tests, never publish it officially" if args.test_only else ""))


# ---------------------------------------------------------------------------
# try

def entries(top):
    """{path: (mode, bytes, or None for a directory)}. A profile is made of links into
    SPAM's store, so links are followed."""
    return {path.relative_to(top).as_posix():
            (stat.S_IMODE(path.stat().st_mode), None if path.is_dir() else path.read_bytes())
            for path in top.rglob("*")}


def prepared(out):
    """The directory, name and version of prepared inputs that are as prepare wrote them."""
    if contents(out / "SHA256SUMS") != sums(out).encode():
        refuse(f"{out}: its files are not those of its SHA256SUMS")
    payload = out / "tree/payload"
    for path in (payload, *sorted(payload.rglob("*"))):  # SHA256SUMS has no modes
        mode = stat.S_IMODE(path.stat().st_mode)
        if path.parent in (payload / "bin", payload / "libexec") and mode != 0o755:
            refuse(f"{path}: not executable; copy prepared inputs with their modes")
        # A file elsewhere may be a program too, such as libexec/NAME/PROGRAM.
        if mode != 0o755 and (path.is_dir() or mode != 0o644):
            refuse(f"{path}: its mode is {mode:04o}, not {'0755' if path.is_dir() else '0644'}; "
                   "copy prepared inputs with their modes")
    path = out / "tree/package.toml"
    return out, *metadata(contents(path).decode(), path)[1:]


def attempt(args):
    release = prepared(args.out)
    releases = [prepared(args.previous), release] if args.previous else [release]
    if len({name for _, name, _ in releases}) != 1:
        refuse(f"{args.previous} is another package")
    beside = [prepared(out) for out in args.beside]
    names = [name for _, name, _ in (release, *beside)]
    if len(set(names)) != len(names):
        refuse(f"the same package twice: {' '.join(names)}")
    if not args.spam.is_file():
        refuse(f"{args.spam}: no such program")
    signal.signal(signal.SIGTERM, lambda *_: sys.exit(143))  # removes the directory too
    Path("build").mkdir(exist_ok=True)
    with tempfile.TemporaryDirectory(prefix="release-try-", dir="build") as directory:
        trial(Path(directory).resolve(), args.spam.resolve(), releases, beside)
    fetched = "recipe fetched" if (release[0] / "recipe").exists() else "without a recipe"
    print(f"release.py: {release[1]} {release[2]}: signed twice with the same result, "
          f"published, {fetched}, package installed and verified"
          + "".join(f", with {name} {version}" for _, name, version in beside)
          + (f", updated from {releases[0][2]} and rolled back" if args.previous else "")
          + ("; only for tests, never publish it officially"
             if (args.out / TEST_ONLY).exists() else ""))


def trial(scratch, program, releases, beside):
    keys, repository, state = scratch / "keys", scratch / "repository", scratch / "state"
    expires = time.strftime("%Y-%m-%dT%H:%M:%SZ", time.gmtime(time.time() + 86400))
    client = ("--root", state)

    def spam(*command):
        result = subprocess.run([program, *command, "--json"], text=True, timeout=120,
                                stdin=subprocess.DEVNULL, capture_output=True,
                                env={"HOME": str(scratch), "PATH": "/usr/bin:/bin"})
        if result.returncode != 0:
            refuse(f"spam {command[0]} failed: {result.stdout}{result.stderr}")
        return json.loads(result.stdout)

    def sign(release, output):
        output.mkdir(parents=True)
        options = ("--sign-key", keys / "package", "--output", output)
        archives = [Path(spam("package", release / "tree", *options)["package"])]
        if (release / "recipe").exists():
            archives.append(
                Path(spam("package", release / "recipe", "--recipe", *options)["recipe"]))
        return archives

    def installed(release, name, version):
        """The client has this release's package and those beside it, whole and unchanged, and
        nothing else."""
        spam("verify", name, *client)
        found = sorted((p["name"], p["version"]) for p in spam("list", *client))
        if found != sorted([(name, version), *(other[1:] for other in beside)]):
            refuse(" and ".join(f"{name} {version}" for _, name, version in
                                ((release, name, version), *beside))
                   + f" should be installed, but it is {found}")
        there, expected = entries(state / "profiles/default/current/tree"), {}
        for out in (release, *(other[0] for other in beside)):
            expected |= entries(out / "tree/payload")
        for path in sorted(there.keys() | expected.keys()):
            if there.get(path) != expected.get(path):
                refuse(f"{path} is not installed as it was prepared")

    keys.mkdir(mode=0o700)
    for key in ("package", *ROLES):
        spam("key", "generate", keys / key)
    signing = {role: ("--expires", f"{role}={expires}", "--signing-key", keys / role)
               for role in ROLES}
    anchor = ("--root-sha256", spam(
        "repo", "create", repository, "--name", "trial",
        *(word for role in ROLES
          for word in ("--role-key", f"{role}={keys / role}.pub", *signing[role])))["root_sha256"])

    def publish(archives):
        spam("repo", "publish", repository, *archives, *anchor,
             "--publisher-key", keys / "package.pub",
             *(word for role in ROLES[1:] for word in signing[role]))

    for release, name, _ in beside:
        publish(sign(release, scratch / "beside" / name))
    for release, name, version in releases:
        archives, again = (sign(release, scratch / version / n) for n in ("first", "second"))
        for one, other in zip(archives, again):
            if one.name != other.name or one.read_bytes() != other.read_bytes():
                refuse(f"{one.name} is different when it is signed again")
        publish(archives)
        if state.exists():
            spam("update", *client)
            spam("upgrade", name, *client)
        else:
            spam("repo", "add", "trial", repository, *anchor, *client)
            spam("install", "--binary", name, *client)
        installed(release, name, version)
        if len(archives) == 2:
            fetched = spam("fetch-recipe", f"{name}@{version}", "--output", scratch, *client)
            if Path(fetched["path"]).read_bytes() != archives[1].read_bytes():
                refuse("the fetched recipe is not the published one")
    if len(releases) > 1:
        spam("rollback", *client)
        installed(*releases[0])


def main():
    parser = argparse.ArgumentParser(description="Prepare a component's release and try it.",
                                     allow_abbrev=False)
    actions = parser.add_subparsers(required=True, metavar="prepare|source|remove|try")
    action = actions.add_parser("prepare", allow_abbrev=False)
    action.set_defaults(run=prepare)
    action.add_argument("recipe",
                        help="directory of package.toml.in and, for a recipe, build.sh.in")
    action.add_argument("version", help="MAJOR.MINOR.PATCH")
    action.add_argument("out", help="new directory below build/")
    action.add_argument("--sources", nargs="+", default=[], metavar="FILE")
    action.add_argument("--programs", nargs="+", default=[], metavar="PLACE=FILE")
    action.add_argument("--files", nargs="+", default=[], metavar="PLACE=FILE")
    action.add_argument("--library", metavar="NAME", help="of the library and its directory")
    action.add_argument("--test-only", action="store_true",
                        help="say in OUT that no official channel may have the package")
    action = actions.add_parser("source", allow_abbrev=False)
    action.set_defaults(run=source)
    action.add_argument("name", help="of the library and its directory")
    action.add_argument("version", help="MAJOR.MINOR.PATCH")
    action.add_argument("out", help="new directory below build/")
    action.add_argument("--sources", nargs="+", required=True, metavar="FILE")
    action = actions.add_parser("remove", allow_abbrev=False)
    action.set_defaults(run=remove)
    action.add_argument("out", nargs="+", help="directory below build/")
    action = actions.add_parser("try", allow_abbrev=False)
    action.set_defaults(run=attempt)
    action.add_argument("out", type=Path, help="what prepare wrote")
    action.add_argument("spam", type=Path, help="the spam program")
    action.add_argument("--previous", type=Path, metavar="OLD",
                        help="the same, of an earlier version")
    action.add_argument("--beside", type=Path, nargs="+", default=[], metavar="OTHER",
                        help="the same, of a package that SPAM must install with it")
    args = parser.parse_args()
    args.run(args)


if __name__ == "__main__":
    main()
