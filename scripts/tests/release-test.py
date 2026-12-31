#!/usr/bin/env python3
"""scripts/release.py makes slophello's release as slophello's own repository will (D-241).

BUILD/test/release/NAME are copies of such a repository: the source, its recipe,
the built program and release.py as sdk/release.py. Checks what `prepare` writes, that two directories give the same bytes, a whole trial
release with an update and a rollback, and that wrong inputs and wrong results of SPAM are
refused with a message that names them. The recipes of the components here must ask for what they
use, and D-261 must name those that change with the package of sloplibc. A library's release is its source archive, and for
one made from sloplibc's headers, start.o and libsloplibc.a also a package (D-261). SPAM runs
behind a script that notes the keys and directories it is given and can falsify one result. Not checked here: the build of the
recipe in SPAM's sandbox (run-test-slopcc-package does it for slophello).

Environment: BUILD, SLOPLIBC_START, SLOPLIBC_LIB.
"""
import hashlib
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
import tomllib

ROOT = Path(__file__).resolve().parents[2]
BUILD = Path(os.environ.get("BUILD", ROOT / "build")).resolve()
WORK = BUILD / "test/release"
HOME = WORK / "home"
SPY = WORK / "spam"
LOG = WORK / "spam.log"
OUT = "build/release"
# The files of the library in lib/ of its package.
LIBRARY = {"start.o": Path(os.environ["SLOPLIBC_START"]),
           "libsloplibc.a": Path(os.environ["SLOPLIBC_LIB"])}
LIBRARY_MANIFEST = """[package]
name = "sloplib"
version = "@VERSION@"
description = "A library to try a release with"
license = "MIT"
maintainer = "Slopinux"
architecture = ["x86_64"]

[dependencies]
runtime = []
build = []
optional = []
"""
LIBRARY_RECIPE = LIBRARY_MANIFEST.replace("build = []", 'build = ["slopcc-bootstrap"]') + """
[source]
file = "sloplib-@VERSION@.tar.gz"
sha256 = "@SHA256@"

[build]
script = "./build.sh"
"""
LIBRARY_SCRIPT = "#!/bin/slopsh\n# slopsh-version: 1\nset -eu\ncd /build/src/sloplib\n" \
    "cp tool \"$DESTDIR/bin/tool\"\ncp tool \"$DESTDIR/libexec/helper\"\n"
# spam package refuses root (D-112), and CI also runs this suite as root: release.py then
# runs as this user. Group 0 lets it pass a /root that others may not enter.
USER = {"user": 65534, "group": 0, "extra_groups": []} if os.geteuid() == 0 else {}
checks = 0

# What stands between release.py and SPAM. FAULT is code that may change the result.
SPY_SOURCE = """#!{python} -IB
import json, os, pathlib, signal, subprocess, sys, time
args = sys.argv[1:]
result = subprocess.run([{spam!r}, *args], capture_output=True, text=True)
keys = []
for path in map(pathlib.Path, args):
    if path.is_absolute() and path.is_file() and path.stat().st_size == 97:
        keys.append([str(path), path.stat().st_mode & 0o7777,
                     path.parent.stat().st_mode & 0o7777])
with open({log!r}, "a") as log:
    log.write(json.dumps([args, os.environ["HOME"], keys]) + "\\n")
answer = json.loads(result.stdout) if result.returncode == 0 else {{}}
{fault}
sys.stdout.write(result.stdout)
sys.stderr.write(result.stderr)
sys.exit(result.returncode)
"""


def check(ok, what):
    global checks
    checks += 1
    if not ok:
        raise AssertionError(what)


def spy(fault=""):
    SPY.write_text(SPY_SOURCE.format(python=sys.executable, spam=str(BUILD / "bin/spam"),
                                     log=str(LOG), fault=fault))
    SPY.chmod(0o755)
    LOG.unlink(missing_ok=True)


def component(name, program=b""):
    """A repository of slophello, with program at the end of the built file."""
    top = WORK / name
    shutil.copytree(ROOT / "recipes/slophello", top / "recipe")
    for directory in ("slophello", "sdk", "build/bin"):
        (top / directory).mkdir(parents=True)
    shutil.copyfile(ROOT / "LICENSE", top / "LICENSE")
    shutil.copyfile(ROOT / "slophello/slophello.c", top / "slophello/slophello.c")
    shutil.copyfile(ROOT / "scripts/release.py", top / "sdk/release.py")
    (top / "build/bin/slophello").write_bytes((BUILD / "bin/slophello").read_bytes() + program)
    return top


def release(top, *args, umask=0o022):
    """Run release.py in a component's directory: its exit status and its output."""
    if USER:
        for path in (WORK, *WORK.rglob("*")):
            os.chown(path, 65534, 0, follow_symlinks=False)
    result = subprocess.run([sys.executable, "-B", "sdk/release.py", *map(str, args)], cwd=top,
                            env={"PATH": "/usr/bin:/bin", "HOME": str(HOME)}, text=True,
                            timeout=120, umask=umask, stdin=subprocess.DEVNULL,
                            stdout=subprocess.PIPE, stderr=subprocess.STDOUT, **USER)
    return result.returncode, result.stdout


def prepare(top, version, out=OUT, sources=("LICENSE", "slophello/slophello.c"),
            programs=("bin/slophello=build/bin/slophello",), files=(), more=(), **options):
    return release(top, "prepare", "recipe", version, out, *more,
                   *(("--sources", *sources) if sources else ()),
                   *(("--programs", *programs) if programs else ()),
                   *(("--files", *files) if files else ()), **options)


def tree(top):
    """{path: (type and mode, bytes)} of everything below a directory."""
    return {p.relative_to(top).as_posix():
            (p.lstat().st_mode, p.read_bytes() if stat.S_ISREG(p.lstat().st_mode) else None)
            for p in top.rglob("*")}


def test_prepare():
    first, second = component("first"), component("second/of/two")
    # Neither the place, the umask nor the inputs' modes and times reach the output.
    for path in second.rglob("*"):
        os.utime(path, (1, 1))
        path.chmod(0o700)
    for top, umask in ((first, 0o077), (second, 0)):
        status, output = prepare(top, "1.0.1", umask=umask)
        check(status == 0, output)
    written = tree(first / OUT)
    check(written == tree(second / OUT), "two directories give different releases")
    check(not any(content and os.fsencode(WORK) in content for _, content in written.values()),
          "the release names the directory it was made in")

    files = {"SHA256SUMS": 0o644, "recipe/build.sh": 0o644, "recipe/package.toml": 0o644,
             "recipe/sources/slophello-1.0.1.tar.gz": 0o644, "tree/package.toml": 0o644,
             "tree/payload/bin/slophello": 0o755}
    directories = {"recipe", "recipe/sources", "tree", "tree/payload", "tree/payload/bin"}
    check({path: mode for path, (mode, _) in written.items()}
          == {**{path: stat.S_IFREG | mode for path, mode in files.items()},
              **{path: stat.S_IFDIR | 0o755 for path in directories}},
          f"other files or modes: {sorted(written)}")
    check(written["tree/payload/bin/slophello"][1] == (BUILD / "bin/slophello").read_bytes(),
          "another program")
    check(subprocess.run(["sha256sum", "--check", "--strict", "--quiet", "SHA256SUMS"],
                         cwd=first / OUT, check=False).returncode == 0, "wrong SHA256SUMS")

    # What the users of the published slophello 1.0.1 rely on, and one manifest for both.
    manifest = written["tree/package.toml"][1]
    check(manifest == written["recipe/package.toml"][1], "two different manifests")
    data = tomllib.loads(manifest.decode())
    check(data["package"] == {
        "name": "slophello", "version": "1.0.1", "description": "The first Slopinux program",
        "license": "MIT", "maintainer": "Slopinux", "architecture": ["x86_64"]}
        and data["dependencies"] == {"runtime": [], "build": ["slopcc@>=0.1.2", "sloplibc"], "optional": []},
        f"the manifest changed: {data}")

    packed = written["recipe/sources/slophello-1.0.1.tar.gz"][1]
    check(packed[4:8] == bytes(4) and packed[3] == 0 and packed[9] == 255, "gzip header")
    with tarfile.open(fileobj=io.BytesIO(packed)) as tar:
        members = {m.name: (m.type, m.mode, tar.extractfile(m).read() if m.isfile() else None)
                   for m in tar}
        check(all((m.uid, m.gid, m.uname, m.gname, m.mtime) == (0, 0, "", "", 0) for m in tar),
              "the source archive has an owner or a time")
    top = "slophello-1.0.1"
    check(list(members.items()) == [
        (top, (tarfile.DIRTYPE, 0o755, None)),
        (f"{top}/LICENSE", (tarfile.REGTYPE, 0o644, (ROOT / "LICENSE").read_bytes())),
        (f"{top}/slophello", (tarfile.DIRTYPE, 0o755, None)),
        (f"{top}/slophello/slophello.c",
         (tarfile.REGTYPE, 0o644, (ROOT / "slophello/slophello.c").read_bytes()))],
        f"the source archive has {list(members)}")

    status, output = prepare(first, "1.0.1", "build/data", programs=(),
                             files=("share/slophello/LICENSE=LICENSE",))
    check(status == 0, output)
    check((first / "build/data/tree/payload/share/slophello/LICENSE").stat().st_mode
          == stat.S_IFREG | 0o644, "a data file is not 0644")

    # A package that is only for tests says so in one more file, and in nothing else (D-265).
    # Its manifest has the same mark, and neither may be there alone.
    manifest = first / "recipe/package.toml.in"
    text = manifest.read_text()
    line = "# Only for tests: no official channel may have this package (D-265).\n"
    status, output = prepare(first, "1.0.1", "build/test-only", more=("--test-only",))
    check(status == 1 and "does not have the line" in output
          and not (first / "build/test-only").exists(), output)
    manifest.write_text(line + text)
    status, output = prepare(first, "1.0.1", "build/test-only")
    check(status == 1 and "is not given" in output
          and not (first / "build/test-only").exists(), output)
    status, output = prepare(first, "1.0.1", "build/test-only", more=("--test-only",))
    manifest.write_text(text)
    check(status == 0 and output.endswith("never publish it officially\n"), output)
    marked, sums = tree(first / "build/test-only"), "SHA256SUMS"
    mode, text = marked.pop("TEST-ONLY")
    check(mode == stat.S_IFREG | 0o644 and text.startswith(b"slophello is only for tests")
          and f"{hashlib.sha256(text).hexdigest()}  TEST-ONLY\n".encode() in marked.pop(sums)[1]
          and {path: (mode, content and content.replace(line.encode(), b""))
               for path, (mode, content) in marked.items()}
          == {path: entry for path, entry in written.items() if path != sums},
          f"--test-only writes {text} and {sorted(marked)}")


def test_prepare_refusals():
    top = component("refusals")
    (top / "data").mkdir()
    os.mkfifo(top / "fifo")
    (top / "link").symlink_to("LICENSE")
    (top / "linked").symlink_to("slophello")
    (top / "build/exists").mkdir()
    (top / "build/dangling").symlink_to("nowhere")
    (top / "build/away").symlink_to("../data")
    before = tree(top)

    def refused(message, version="1.0.1", **options):
        status, output = prepare(top, version, **options)
        check(status == 1 and output.startswith("release.py: ") and output.count("\n") == 1
              and message in output, f"expected {message!r}, exit {status}:\n{output}")
        check(tree(top) == before, f"{message}: something was written")

    for version in ("", "1", "1.0", "1.0.1.0", "v1.0.1", "01.0.1", "1.0.01", "1.0.1-rc1",
                    "1.0.1\n", " 1.0.1", "1.0.1234567890", "1.0.\u0661", "1.0.*", "../1.0.1"):
        refused("is not MAJOR.MINOR.PATCH", version=version)

    for name, message in (("missing", "missing: No such file"), ("data", "not a regular file"),
                          ("fifo", "not a regular file"), ("link", "a symbolic link"),
                          ("linked/slophello.c", "a symbolic link"),
                          ("../first/LICENSE", "not a plain relative path"),
                          (str(top / "LICENSE"), "not a plain relative path"),
                          ("data/../LICENSE", "not a plain relative path"),
                          ("./LICENSE", "not a plain relative path"),
                          ("LICENSE\n", "not a plain relative path")):
        refused(message, sources=("LICENSE", name))
        refused(message, programs=(f"bin/slophello={name}",))
        refused(message, files=(f"share/data={name}",))
    for place in ("../bin/x", "/bin/x", "bin/../../x", "bin//x", "bin/", "", ".", "bin/a b"):
        refused("not a plain relative path", programs=(f"{place}=LICENSE",))
    refused("'LICENSE' is not PLACE=FILE", programs=("LICENSE",))
    refused("bin/x: named twice", programs=("bin/x=LICENSE",), files=("bin/x=LICENSE",))
    refused("bin: a file and the directory", programs=("bin/x=LICENSE", "bin=LICENSE"))
    refused("no programs and no files", programs=())
    for place in ("bin/passwd", "bin/ls", "bin/slopsh"):  # D-243
        refused(f"{place} in the package slophello would hide", programs=(f"{place}=LICENSE",))
        refused(f"{place} in the package slophello would hide", files=(f"{place}=LICENSE",))

    for out in ("build/exists", "build/dangling", "data", "LICENSE"):
        refused("exists already", out=out)
    for out in ("release", "build/../release", "../release", str(WORK / "release"),
                "build/away/release"):
        refused("not below the build/ of this directory", out=out)

    manifest, script = (top / "recipe" / name for name in ("package.toml.in", "build.sh.in"))
    for path, old, new, message in (
            (manifest, 'license = "MIT"', 'license = "@LICENSE@"', "unknown placeholder @LICENSE@"),
            (script, "set -eu", "set -eu @SHA256@", "unknown placeholder @SHA256@"),
            (script, "-@VERSION@", "-1.0.1", "no placeholder @VERSION@"),
            (manifest, "@SHA256@", "0" * 64, "no placeholder @SHA256@"),
            (manifest, "@VERSION@", "1.0.1", "no placeholder @VERSION@"),
            (manifest, 'version = "@VERSION@"', 'version = "@VERSION"', "version '@VERSION' is not"),
            (manifest, 'version = "@VERSION@"', 'version = "1.0.0"', "version is '1.0.0', not"),
            (manifest, "slophello-@VERSION@", "other-@VERSION@", "[source] is not the file"),
            (manifest, "./build.sh", "./other.sh", "[build] is not the script"),
            (script, "src/slophello", "src/other", "does not build in /build/src/slophello-1.0.1"),
            (script, "$DESTDIR/bin/slophello", "$DESTDIR/libexec/slophello",
             "does not write $DESTDIR/bin/slophello"),
            (script, "$DESTDIR/bin/slophello", "$DESTDIR/bin/slophello2",
             "does not write $DESTDIR/bin/slophello"),
            (manifest, 'name = "slophello"', 'name = "../slophello"', "is not a package name"),
            (manifest, "[package]", "[package", "TOMLDecodeError"),
            (manifest, "[package]", "[other]", "KeyError: 'package'")):
        text = path.read_text()
        check(old in text, f"{path.name} has no {old}")
        path.write_text(text.replace(old, new))
        before = tree(top)
        refused(message)
        path.write_text(text)
    script.unlink()
    before = tree(top)
    refused("build.sh.in: No such file")


def test_source():
    """A library's release: one archive, which unpacks to the directory with its name."""
    top, sources = component("library"), ("LICENSE", "slophello/slophello.c")

    def source(name="slophello", version="1.0.1", out=OUT, sources=sources, **options):
        return release(top, "source", name, version, out, "--sources", *sources, **options)

    for out, umask in ((OUT, 0o077), ("build/again", 0)):
        status, output = source(out=out, umask=umask)
        check(status == 0, output)
        for path in top.glob("slophello/*"):
            os.utime(path, (1, 1))
            path.chmod(0o700)
    check(tree(top / OUT) == tree(top / "build/again"), "made again, the archive is different")
    check(subprocess.run(["sha256sum", "--check", "--strict", "--quiet", "SHA256SUMS"],
                         cwd=top / OUT, check=False).returncode == 0, "wrong SHA256SUMS")
    check(sorted(tree(top / OUT)) == ["SHA256SUMS", "slophello-1.0.1.tar.gz"], "other files")
    with tarfile.open(top / OUT / "slophello-1.0.1.tar.gz") as tar:
        members = [(m.name, m.mode, m.mtime, tar.extractfile(m).read() if m.isfile() else None)
                   for m in tar]
    check(members == [
        ("slophello", 0o755, 0, None),
        ("slophello/LICENSE", 0o644, 0, (ROOT / "LICENSE").read_bytes()),
        ("slophello/slophello.c", 0o644, 0, (ROOT / "slophello/slophello.c").read_bytes())],
        f"the archive has {members}")

    (top / "slophello/LICENSE").write_text("another\n")
    before = tree(top)
    for message, options in (
            ("is not MAJOR.MINOR.PATCH", {"version": "1.0"}),
            ("'a/b' is not a name", {"name": "a/b"}),
            ("exists already", {}),
            ("not below the build/ of this directory", {"out": "release"}),
            ("missing: No such file", {"sources": ("missing",)}),
            ("not in slophello/ or the top directory", {"sources": ("recipe/build.sh.in",)}),
            ("slophello/LICENSE: named twice", {"sources": ("LICENSE", "slophello/LICENSE")})):
        status, output = source(**{"out": OUT if message == "exists already" else "build/new",
                                   **options})
        check(status == 1 and message in output, f"expected {message!r}, exit {status}:\n{output}")
        check(tree(top) == before, f"{message}: something was written")


def test_remove():
    """What `make release` left is removed, and nothing else. A name through a link could mean another
    directory. If one of the names is refused, nothing is removed."""
    top = component("remove")
    for name in ("build/release/recipe", "build/previous", "build/kept/release", "kept"):
        (top / name).mkdir(parents=True)
        (top / name / "file").write_text("a file\n")
    (top / "build/file").write_text("a file\n")
    (top / "build/link").symlink_to("kept")
    (top / "build/out").symlink_to("../kept")
    (top / "build/deep").symlink_to("kept/release")
    before = tree(top)
    for name, message in (("build/link", "goes through a link"),
                          ("build/link/release", "goes through a link"),
                          ("build/deep/../release", "goes through a link"),
                          ("build/out", "not below the build/"), ("build/out/file", "not below"),
                          ("kept", "not below the build/"), ("build", "not below the build/"),
                          ("build/../kept", "not below the build/"), ("", "not below the build/"),
                          ("build/file", "not a directory")):
        status, output = release(top, "remove", "build/previous", name)
        check(status == 1 and message in output and tree(top) == before,
              f"remove {name!r}, expected {message!r}, exit {status}: {output}")
    status, output = release(top, "remove", "build/previous", "build/release", "build/missing")
    check(status == 0 and not output, f"remove: {output}")
    left = {name: entry for name, entry in before.items()
            if not name.startswith(("build/previous", "build/release"))}
    check(tree(top) == left, f"remove left other files: {sorted(tree(top))}")


def test_without_recipe():
    """A package that cannot be built on Slopinux says so and is released all the same."""
    top = component("binary")
    manifest, script = (top / "recipe" / name for name in ("package.toml.in", "build.sh.in"))

    def refused(message):
        before = tree(top)
        status, output = prepare(top, "1.0.1", sources=())
        check(status == 1 and message in output, f"expected {message!r}, exit {status}:\n{output}")
        check(tree(top) == before, f"{message}: something was written")

    refused("unknown placeholder @SHA256@")
    text = manifest.read_text().replace("@SHA256@", "0" * 64)
    manifest.write_text(text)
    refused("has a recipe, so name its --sources")
    script.unlink()
    refused("names a recipe, but there are no --sources")
    text = text[:text.index("[source]")]
    manifest.write_text(text)
    refused("names a recipe, but there are no --sources")  # its build dependency
    manifest.write_text(text.replace('build = ["slopcc@>=0.1.2", "sloplibc"]', "build = []"))
    for version, out in (("1.0.0", "build/previous"), ("1.0.1", OUT)):
        status, output = prepare(top, version, out, sources=())
        check(status == 0 and "which has no recipe" in output, output)
    check({name for name, (_, content) in tree(top / OUT).items() if content is not None}
          == {"SHA256SUMS", "tree/package.toml", "tree/payload/bin/slophello"}, "other files")
    spy()
    status, output = release(top, "try", OUT, SPY, "--previous", "build/previous")
    check(status == 0 and "without a recipe" in output and "rolled back" in output, output)
    calls = [json.loads(line)[0] for line in LOG.read_text().splitlines()]
    check(sum(args[0] == "package" for args in calls) == 4
          and not any(args[0] == "fetch-recipe" or "--recipe" in args for args in calls),
          f"SPAM ran {calls}")
    status, output = prepare(top, "1.0.1", "build/new")
    check(status == 1 and "no placeholder @SHA256@" in output, output)


def finds_sloplibc(entry):
    """Whether this build dependency is a slopcc that finds the package sloplibc: 0.1.2 is the first (D-261)."""
    version = re.fullmatch(r"slopcc@(?:>=)?(\d+)\.(\d+)\.(\d+)", entry)
    return version is not None and tuple(map(int, version.groups())) >= (0, 1, 2)


def test_recipes():
    """The recipes of the components ask for exactly the packages that they use."""
    scripts = sorted(ROOT.glob("recipes/*/build.sh.in"))
    check(len(scripts) > 10, f"only {len(scripts)} recipes in recipes/")
    for script in scripts:
        build = tomllib.loads(script.with_name("package.toml.in").read_text())["dependencies"]["build"]
        asks = {entry.partition("@")[0] for entry in build}
        uses = set(re.findall(r"/deps/([a-z0-9-]+)", script.read_text()))
        check(uses == asks, f"{script} uses {sorted(uses)} and asks for {sorted(asks)}")
        check(all(finds_sloplibc(entry) for entry in build if entry.partition("@")[0] == "slopcc"),
              f"{script} asks for {build}")
    for entry, right in (("slopcc@>=0.1.2", True), ("slopcc@0.1.10", True), ("slopcc@>=0.10.0", True),
                         ("slopcc@>=1.0.0", True), ("slopcc@>=0.1.1", False), ("slopcc@0.0.9", False), ("slopcc", False)):
        check(finds_sloplibc(entry) == right, f"finds_sloplibc({entry})")


def library(name, headers, recipe=True):
    """A repository of the library sloplib with these headers, {name: bytes}."""
    top = WORK / name
    for directory in ("recipe", "sdk", "build/lib", "sloplib"):
        (top / directory).mkdir(parents=True)
    shutil.copyfile(ROOT / "LICENSE", top / "LICENSE")
    shutil.copyfile(ROOT / "scripts/release.py", top / "sdk/release.py")
    for file, path in LIBRARY.items():
        shutil.copyfile(path, top / "build/lib" / file)
    for header, content in headers.items():
        path = top / "sloplib/include" / header
        path.parent.mkdir(parents=True, exist_ok=True)
        path.write_bytes(content)
    (top / "recipe/package.toml.in").write_text(
        LIBRARY_RECIPE if recipe else LIBRARY_MANIFEST)
    if recipe:
        (top / "recipe/build.sh.in").write_text(LIBRARY_SCRIPT)
    return top


def library_files(headers):
    return [f"lib/{name}=build/lib/{name}" for name in LIBRARY] \
        + [f"include/{name}=sloplib/include/{name}" for name in headers]


def prepare_library(top, version, headers, out=OUT, more=(), name="sloplib", **options):
    sources = ["LICENSE", *(f"sloplib/include/{header}" for header in headers)]
    return release(top, "prepare", "recipe", version, out, "--library", name,
                   "--sources", *sources, "--files", *library_files(headers), *more, **options)


def real_headers():
    top = ROOT / "sloplibc/include"
    headers = {p.relative_to(top).as_posix(): p.read_bytes() for p in top.rglob("*.h")}
    check({"stdio.h", "math.h", "sys/stat.h", "netinet/in.h"} <= headers.keys(),
          f"sloplibc's headers are {sorted(headers)}")
    return headers


def test_library():
    """The package of a library beside its source archive, with an update that adds, changes
    and removes headers, and the way back."""
    new = real_headers()
    old = {**new, "stdio.h": b"/* an older one */\n", "sys/old.h": b"int old;\n",
           "gone/only.h": b"int only;\n"}
    del old["math.h"], old["netinet/in.h"]
    tops = {}
    for name, version, headers in (("library-old", "0.1.0", old), ("library-new", "0.1.1", new)):
        tops[version] = library(name, headers)
        status, output = prepare_library(tops[version], version, headers)
        check(status == 0 and "and the source of sloplib" in output, output)
    top, previous = tops["0.1.1"], ("--previous", tops["0.1.0"] / OUT)

    archive = "sloplib-0.1.1.tar.gz"
    written = {path: (stat.S_IMODE(mode), content)
               for path, (mode, content) in tree(top / OUT).items() if content is not None}
    payload = {**{f"lib/{name}": path.read_bytes() for name, path in LIBRARY.items()},
               **{f"include/{name}": content for name, content in new.items()}}
    check({path.removeprefix("tree/payload/"): entry for path, entry in written.items()
           if path.startswith("tree/payload/")}
          == {path: (0o644, content) for path, content in payload.items()}, "another package")
    check({path for path in written if not path.startswith("tree/payload/")}
          == {"SHA256SUMS", archive, "tree/package.toml", "recipe/package.toml",
              "recipe/build.sh", f"recipe/sources/{archive}"}, f"other files: {sorted(written)}")
    # One source archive for those who pin it and for the recipe: the one `source` writes.
    status, output = release(top, "source", "sloplib", "0.1.1", "build/source", "--sources",
                             "LICENSE", *(f"sloplib/include/{name}" for name in new))
    check(status == 0, output)
    pinned = (top / "build/source" / archive).read_bytes()
    check(pinned == written[archive][1] == written[f"recipe/sources/{archive}"][1],
          "two different source archives")
    data = tomllib.loads(written["tree/package.toml"][1].decode())
    check(data["source"]["sha256"] == hashlib.sha256(pinned).hexdigest(), "another source")

    def attempt(message, fault="", status=1):
        spy(fault)
        before = tree(top)
        result, output = release(top, "try", OUT, SPY, *previous)
        check(result == status and message in output,
              f"expected {message!r}, exit {result}:\n{output}")
        check(tree(top) == before, "files left behind or changed")

    attempt("updated from 0.1.0 and rolled back", status=0)
    # What a wrong update or rollback would leave, after SPAM's own check.
    for command, code, path in (
            ("upgrade", "write_bytes(b'int old;\\n')", "include/sys/old.h"),
            ("upgrade", "unlink()", "include/math.h"),
            ("upgrade", "resolve().write_bytes(b'/* an older one */\\n')", "include/stdio.h"),
            ("rollback", "write_bytes(b'')", "include/math.h"),
            ("rollback", "unlink()", "include/sys/old.h")):
        attempt(f"{path} is not installed as it was prepared", f"""
if args[0] == "list" and '["{command}"' in pathlib.Path({str(LOG)!r}).read_text():
    pathlib.Path(args[-2], "profiles/default/current/tree", {path!r}).{code}
""")

    # Without a recipe: the source archive is there all the same.
    plain = library("library-plain", new, recipe=False)
    for version, out in (("0.1.0", "build/previous"), ("0.1.1", OUT)):
        status, output = prepare_library(plain, version, new, out)
        check(status == 0 and "which has no recipe, and the source" in output, output)
    check((plain / OUT / archive).read_bytes() == pinned and not (plain / OUT / "recipe").exists(),
          "another release without a recipe")
    spy()
    status, output = release(plain, "try", OUT, SPY, "--previous", "build/previous")
    check(status == 0 and "without a recipe" in output, output)


def test_library_refusals():
    headers = {"a.h": b"", "sys/a.h": b""}
    top = library("library-refusals", headers)
    (top / "other").mkdir()
    (top / "other/x.h").write_bytes(b"")
    (top / "build/lib/tool").write_bytes(b"")

    def refused(message, **options):
        before = tree(top)
        status, output = prepare_library(top, "0.1.0", headers, **options)
        check(status == 1 and output.startswith("release.py: ") and message in output,
              f"expected {message!r}, exit {status}:\n{output}")
        check(tree(top) == before, f"{message}: something was written")

    refused("include/a.h: named twice", more=["include/a.h=sloplib/include/sys/a.h"])
    refused("include: a file and the directory", more=["include=LICENSE"])
    for place in ("../a.h", "/include/a.h", "include/../../a.h"):
        refused("not a plain relative path", more=[f"{place}=LICENSE"])
    refused("sloplib/include/b.h: No such file", more=["include/b.h=sloplib/include/b.h"])
    for place in ("bin/tool", "libexec/helper"):
        refused(f"{place}: would not be executable", more=[f"{place}=build/lib/tool"])
    refused("not in sloplib/ or the top directory", more=["--sources", "other/x.h"])
    refused("the package is sloplib, not other", name="other", more=["--sources", "LICENSE"])
    refused("'a/b' is not a name", name="a/b")
    status, output = release(top, "prepare", "recipe", "0.1.0", OUT, "--library", "sloplib",
                             "--files", *library_files(headers))
    check(status == 1 and "no sources of the library sloplib" in output, output)

    # A program is executable, and the trial notices one that is not any more, in either place.
    status, output = prepare_library(top, "0.1.0", headers, "build/tool", more=[
        "--programs", "bin/tool=build/lib/tool", "libexec/helper=build/lib/tool"])
    check(status == 0, output)
    spy()
    for place in ("bin/tool", "libexec/helper"):
        program = top / "build/tool/tree/payload" / place
        check(stat.S_IMODE(program.stat().st_mode) == 0o755, f"{place} is not 0755")
        program.chmod(0o644)
        status, output = release(top, "try", "build/tool", SPY)
        check(status == 1 and f"payload/{place}: not executable" in output, output)
        program.chmod(0o755)
    payload = top / "build/tool/tree/payload"  # as after unpacking with another umask
    for path, mode in ((payload / "include/a.h", 0o600), (payload / "lib/start.o", 0o664),
                       (payload / "include/sys", 0o700), (payload, 0o775)):
        right = stat.S_IMODE(path.stat().st_mode)
        path.chmod(mode)
        status, output = release(top, "try", "build/tool", SPY)
        check(status == 1 and f"{path.relative_to(top)}: its mode is {mode:04o}, not {right:04o}"
              in output, output)
        path.chmod(right)
    status, output = release(top, "try", "build/tool", SPY)
    check(status == 0, output)

    script, manifest = (top / "recipe" / name for name in ("build.sh.in", "package.toml.in"))
    for wrong in ("sloplib-@VERSION@", "sloplibc", "other"):
        script.write_text(LIBRARY_SCRIPT.replace("src/sloplib", f"src/{wrong}"))
        refused("does not build in /build/src/sloplib")
    # A manifest that promises a recipe which is not there.
    script.unlink()
    manifest.write_text(LIBRARY_RECIPE.replace("@SHA256@", "0" * 64))
    refused("names a recipe, but there is no build.sh.in")


def test_program_release():
    """`make release` in a program's repository, with component.mk as it is in the SDK and the
    rest of the SDK reduced to what the rule needs."""
    top = component("program-make")
    (top / "sdk/bin").mkdir()
    shutil.copyfile(ROOT / "scripts/component.mk", top / "sdk/component.mk")
    shutil.copy2(BUILD / "bin/spam", top / "sdk/bin/spam")
    (top / "sdk/sdk.mk").write_text(
        "SDK := sdk\nBUILD ?= $(CURDIR)/build\nBIN = $(BUILD)/bin\n"
        f"PYTHON := {sys.executable} -B\n")
    (top / "slophello/vars.mk").write_text("")
    (top / "slophello/rules.mk").write_text("$(BUILD)/.audit-slophello:\n\t@touch $@\n")
    (top / "build/bin/slophello.map").write_text("")
    (top / "Makefile").write_text("COMPONENT := slophello\ninclude sdk/component.mk\n")
    settings = ("RELEASE_VERSION := 0.1.0\nRELEASE_PROGRAMS := slophello\n"
                "RELEASE_SOURCES := LICENSE slophello/slophello.c\n")
    script = top / "recipe/build.sh.in"
    in_bin = script.read_text()

    def make(more, *args, environment=(), again=False):
        """The status, the output and the prepared files, without the previous version. With again,
        what an earlier release left is still there."""
        (top / "settings.mk").write_text(settings + more)
        for name in () if again else ("release", "previous"):
            shutil.rmtree(top / "build" / name, ignore_errors=True)
        if USER:
            for path in (top, *top.rglob("*")):
                os.chown(path, 65534, 0, follow_symlinks=False)
        result = subprocess.run(["make", "release", *args], cwd=top, text=True, timeout=120,
                                env={"PATH": "/usr/bin:/bin", "HOME": str(HOME),
                                     **dict(environment)},
                                stdin=subprocess.DEVNULL, stdout=subprocess.PIPE,
                                stderr=subprocess.STDOUT, **USER)
        return result.returncode, result.stdout, \
            set(tree(top / OUT)) if (top / OUT).exists() else set()

    # RELEASE_DIRECTORY (D-264): bin or libexec, and only settings.mk says which.
    libexec = "RELEASE_DIRECTORY := libexec\n"
    for more, text, place in (("", in_bin, "bin"), (libexec, in_bin.replace("/bin/slophello",
                                                    "/libexec/slophello"), "libexec")):
        script.write_text(text)
        for environment in ({}, {"RELEASE_DIRECTORY": "libexec" if place == "bin" else "bin"}):
            status, output, files = make(more, environment=environment)
            check(status == 0 and "rolled back" in output
                  and f"tree/payload/{place}/slophello" in files, f"{place}, {environment}: {output}")
        prepared = tree(top / OUT)
        for name in ("release", "previous"):  # an earlier one, or a part of it
            (top / "build" / name / "SHA256SUMS").unlink()
            (top / "build" / name / "old").write_text("of an earlier release\n")
        status, output, files = make(more, again=True)
        check(status == 0 and "rolled back" in output and tree(top / OUT) == prepared
              and not (top / "build/previous/old").exists(), f"a second release: {output}")
        (top / OUT / "tree/payload" / place / "slophello").chmod(0o644)  # a transport lost it
        status, output = release(top, "try", OUT, "sdk/bin/spam")
        check(status == 1 and f"payload/{place}/slophello: not executable" in output, output)
        for arguments in (("RELEASE_DIRECTORY=libexec",), ("RELEASE_DIRECTORY=bin",), ("-e",)):
            status, output, files = make(more, *arguments,
                                         environment={"RELEASE_DIRECTORY": place})
            check(status != 0 and "set in settings.mk only" in output and not files,
                  f"{more}{arguments}: {output}")
        status, output, files = make("" if more else libexec)  # the recipe has the other place
        check(status != 0 and "does not write $DESTDIR/" in output and not files, output)
    for word in ("libexc", "bin/", "./bin", "bin libexec", ""):
        status, output, files = make(f"RELEASE_DIRECTORY := {word}\n")
        check(status != 0 and "must be bin or libexec" in output and not files,
              f"RELEASE_DIRECTORY {word!r}: {output}")

    # RELEASE_LIBEXEC (D-281): one of two programs is in libexec/, the other in bin/.
    shutil.copy2(top / "build/bin/slophello", top / "build/bin/second")
    (top / "build/bin/second.map").write_text("")
    (top / "slophello/rules.mk").write_text(
        "$(BUILD)/.audit-slophello $(BUILD)/.audit-second:\n\t@touch $@\n")
    both = "RELEASE_PROGRAMS := slophello second\n"
    second = both + "RELEASE_LIBEXEC := second\n"
    script.write_text(in_bin + '\nmkdir -p "$DESTDIR/libexec"\n'
                      'cp "$DESTDIR/bin/slophello" "$DESTDIR/libexec/second"\n')
    for environment in ({}, {"RELEASE_LIBEXEC": "slophello"}):
        status, output, files = make(second, environment=environment)
        programs = {name for name in files if name.startswith("tree/payload/") and "/" in name[13:]}
        check(status == 0 and "rolled back" in output and
              programs == {"tree/payload/bin/slophello", "tree/payload/libexec/second"},
              f"{environment}: {programs}, {output}")
    status, output, files = make(both)  # the recipe has it in libexec/
    check(status != 0 and "does not write $DESTDIR/bin/second" in output and not files, output)
    for arguments in (("RELEASE_LIBEXEC=second",), ("RELEASE_LIBEXEC=",), ("-e",)):
        status, output, files = make(second, *arguments, environment={"RELEASE_LIBEXEC": "second"})
        check(status != 0 and "set in settings.mk only" in output and not files,
              f"{arguments}: {output}")
    for more in ("RELEASE_LIBEXEC := third\n", "RELEASE_LIBEXEC := second third\n",
                 "RELEASE_LIBEXEC := libexec/second\n", libexec + "RELEASE_LIBEXEC := second\n"):
        status, output, files = make(both + more)
        check(status != 0 and "must name some of the RELEASE_PROGRAMS" in output and not files,
              f"{more}: {output}")

    # RELEASE_SCRIPTS: a slopsh script has no linker map, and nothing else may be named there.
    (top / "build/bin/slophello.map").rename(top / "build/bin/other.map")
    script.write_text(in_bin)
    program = top / "build/bin/slophello"
    scripts = "RELEASE_SCRIPTS := slophello\n"
    for content, more, wanted in (
            (b"#!/bin/slopsh\necho hello\n", scripts, "rolled back"),
            (program.read_bytes(), scripts, "slophello is not a slopsh script"),
            (b"#!/bin/sh\necho hello\n", scripts, "slophello is not a slopsh script"),
            (b"#!/bin/slop\0sh\necho hello\n", scripts, "slophello is not a slopsh script"),
            (b"#!/bin/slopsh\r\necho hello\r\n", scripts, "slophello is not a slopsh script"),
            (b"#!/bin/slopsh", scripts, "slophello is not a slopsh script"),
            (b"#!/bin/slopsh\necho hello\n", scripts.replace("hello", "hello other"),
             "other is not in RELEASE_PROGRAMS")):
        program.write_bytes(content)
        status, output, files = make(more)
        check((status == 0) == (wanted == "rolled back") and wanted in output
              and bool(files) == (status == 0), f"{more}{content[:20]}: {output}")
    (top / "build/bin/other.map").rename(top / "build/bin/slophello.map")

    # RELEASE_TEST_ONLY (D-265): empty or yes, only from settings.mk, and with the manifest's line.
    script.write_text(in_bin)
    manifest = top / "recipe/package.toml.in"
    unmarked = manifest.read_text()
    marked = "# Only for tests: no official channel may have this package (D-265).\n" + unmarked
    yes = "RELEASE_TEST_ONLY := yes\n"
    for more, text in (("", unmarked), ("RELEASE_TEST_ONLY :=\n", unmarked), (yes, marked)):
        manifest.write_text(text)
        status, output, files = make(more, environment={"RELEASE_TEST_ONLY": "" if more else "yes"})
        check(status == 0 and ("TEST-ONLY" in files) == (more == yes), f"{more}: {output}")
        for arguments in (("RELEASE_TEST_ONLY=yes",), ("RELEASE_TEST_ONLY=",), ("-e",)):
            status, output, files = make(more, *arguments, environment={"RELEASE_TEST_ONLY": "yes"})
            check(status != 0 and "set in settings.mk only" in output and not files,
                  f"{more}{arguments}: {output}")
    for more, text in (("RELEASE_TESTONLY := yes\n", marked), ("", marked), (yes, unmarked)):
        manifest.write_text(text)
        status, output, files = make(more)
        check(status != 0 and "the line '# Only for tests" in output and not files,
              f"{more}: {output}")
    manifest.write_text(marked)
    for word in ("no", "Yes", "yes yes", "1"):
        status, output, files = make(f"RELEASE_TEST_ONLY := {word}\n")
        check(status != 0 and "must be yes or empty" in output and not files,
              f"RELEASE_TEST_ONLY {word}: {output}")


def test_component_release():
    """`make release` in a library's repository, with component.mk as it is in the SDK and the
    rest of the SDK reduced to what the rule needs."""
    top = library("library-make", {"a.h": b"int a;\n"}, recipe=False)
    shutil.rmtree(top / "build")
    for directory in ("sdk/bin", "sdk/lib"):
        (top / directory).mkdir()
    shutil.copyfile(ROOT / "scripts/component.mk", top / "sdk/component.mk")
    shutil.copy2(BUILD / "bin/spam", top / "sdk/bin/spam")
    for name, path in LIBRARY.items():
        shutil.copyfile(path, top / "sdk/lib" / name)
    (top / "sdk/sdk.mk").write_text(
        f"SDK := sdk\nBUILD ?= $(CURDIR)/build\nLIBDIR = $(BUILD)/lib\nPYTHON := {sys.executable} -B\n")
    (top / "sloplib/vars.mk").write_text("")
    (top / "sloplib/rules.mk").write_text("include sloplib/library.mk\n")
    (top / "sloplib/library.mk").write_text(
        "$(LIBDIR)/%: $(SDK)/lib/%\n\t@mkdir -p $(@D)\n\t@cp $< $@\n")
    (top / "Makefile").write_text("COMPONENT := sloplib\ninclude sdk/component.mk\n")
    settings = ("RELEASE_VERSION := 0.1.0\nRELEASE_LIBRARY := libsloplibc.a\n"
                "RELEASE_SOURCES := LICENSE $(wildcard sloplib/*.mk sloplib/include/*.h)\n")

    def make(text, *args):
        """Into an empty build/, or with arguments into the one that is there."""
        (top / "settings.mk").write_text(text)
        if not args:
            shutil.rmtree(top / "build", ignore_errors=True)
        if USER:
            for path in (top, *top.rglob("*")):
                os.chown(path, 65534, 0, follow_symlinks=False)
        result = subprocess.run(["make", "release", *args], cwd=top, text=True, timeout=120,
                                env={"PATH": "/usr/bin:/bin", "HOME": str(HOME)},
                                stdin=subprocess.DEVNULL, stdout=subprocess.PIPE,
                                stderr=subprocess.STDOUT, **USER)
        files = {name for name, (_, content) in tree(top / OUT).items() if content is not None} \
            if (top / OUT).exists() else set()
        return result.returncode, result.stdout, files

    archive = {"SHA256SUMS", "sloplib-0.1.0.tar.gz"}
    status, output, files = make(settings)
    check(status == 0 and files == archive and "tried" not in output
          and "the archive gives the same libsloplibc.a" in output, f"{sorted(files)}\n{output}")
    places = " ".join(library_files(["a.h"]))
    status, output, files = make(f"{settings}RELEASE_PACKAGE := {places}\n")
    check(status == 0 and "updated from 0.0.0 and rolled back" in output
          and "the archive gives the same libsloplibc.a" in output
          and files == archive | {"tree/package.toml", "tree/payload/include/a.h",
                                  *(f"tree/payload/lib/{name}" for name in LIBRARY)},
          f"{sorted(files)}\n{output}")
    # With another BUILD the archive would be compared with the library there, and the package would
    # get that of build/. The source has changed since that was built, so they would differ.
    source, built = top / "sdk/lib/libsloplibc.a", top / "build/lib/libsloplibc.a"
    before = source.read_bytes()
    source.write_bytes(before + b"\n")
    for name in ("release", "previous"):
        shutil.rmtree(top / "build" / name)
    status, output, files = make(f"{settings}RELEASE_PACKAGE := {places}\n",
                                 f"BUILD={top}/build/candidate")
    check(status != 0 and "make release works only with" in output and not files
          and not (top / "build/candidate").exists() and built.read_bytes() == before, output)
    source.write_bytes(before)
    status, output, files = make(f"{settings}RELEASE_PACKAGE := {places} include/b.h=sloplib/b.h\n")
    check(status != 0 and "sloplib/b.h: No such file" in output and not files, output)


def tree_with_version(prepared, version):
    """A copy with another version in the manifest and a matching SHA256SUMS."""
    copy = prepared.with_name("crafted")
    shutil.copytree(prepared, copy)
    path = copy / "tree/package.toml"
    sums = copy / "SHA256SUMS"
    old = hashlib.sha256(path.read_bytes()).hexdigest() + "  tree"
    path.write_text(path.read_text().replace("1.0.2", version))
    sums.write_text(sums.read_text().replace(
        old, hashlib.sha256(path.read_bytes()).hexdigest() + "  tree"))
    return copy


def test_try():
    old, new = component("old", b"\0"), component("new")
    for top, version in ((old, "1.0.1"), (new, "1.0.2")):
        status, output = prepare(top, version)
        check(status == 0, output)
    before = tree(new)
    previous = ("--previous", old / OUT)

    def attempt(*args):
        """A trial, after which nothing of it may be left."""
        status, output = release(new, "try", *args)
        check(tree(new) == before, f"files left behind or changed:\n{output}")
        check(not any(HOME.iterdir()), "something was written to the home directory")
        return status, output

    def refused(message, *args, fault="", status=1):
        spy(fault)
        result, output = attempt(*(args or (OUT, SPY, *previous)))
        check(result == status and message in output,
              f"expected {message!r}, exit {result}:\n{output}")

    spy()
    status, output = attempt(OUT, SPY, *previous)
    check(status == 0 and "slophello 1.0.2" in output
          and "updated from 1.0.1 and rolled back" in output
          and "only for tests" not in output, output)
    calls = [json.loads(line) for line in LOG.read_text().splitlines()]
    done = [" ".join(args[:2] if args[0] in ("repo", "key") else args[:1])
            for args, _, _ in calls]
    check(done == ["key generate"] * 5 + ["repo create"]
          + ["package"] * 4 + ["repo publish", "repo add", "install", "verify", "list",
                               "fetch-recipe"]
          + ["package"] * 4 + ["repo publish", "update", "upgrade", "verify", "list",
                               "fetch-recipe"]
          + ["rollback", "verify", "list"], f"SPAM ran {done}")
    # Every key is one it made below build/, for its owner only, and so is SPAM's state.
    used = {tuple(key) for _, _, keys in calls for key in keys}
    parents = {Path(path).parent for path, _, _ in used}
    check({Path(path).name for path, _, _ in used}
          == {"package", "root", "targets", "snapshot", "timestamp"} and len(parents) == 1
          and all((mode, parent) == (0o600, 0o700) for _, mode, parent in used),
          f"keys: {used}")
    scratch = parents.pop().parent
    check(scratch.parent == new / "build" and scratch.name.startswith("release-try-"),
          f"the keys are in {scratch}")
    for args, home, _ in calls:
        check(home == str(scratch), f"SPAM ran with HOME={home}")
        check(args[0] in ("repo", "key", "package") or args[args.index("--root") + 1]
              == str(scratch / "state"), f"SPAM ran without its own state: {args}")

    status, output = attempt(OUT, SPY)
    check(status == 0 and "rolled back" not in output, output)

    refused("signed again", fault="""
if args[0] == "package" and "second" in args[args.index("--output") + 1]:
    with open(answer.get("recipe") or answer["package"], "ab") as file:
        file.write(b"x")
""")
    refused("the fetched recipe is not the published one", fault="""
if args[0] == "fetch-recipe":
    pathlib.Path(answer["path"]).write_bytes(b"x")
""")
    # Changed after SPAM's own check, so that only the comparison can notice.
    for change in ("path.resolve().chmod(0o744)", "path.resolve().write_bytes(b'x')",
                   "path.unlink()", "path.with_name('extra').write_bytes(b'x')"):
        refused("is not installed as it was prepared", fault=f"""
if args[0] == "list":
    path = pathlib.Path(args[-2], "profiles/default/current/tree/bin/slophello")
    {change}
""")
    refused("slophello 1.0.2 should be installed, but it is [('slophello', '1.0.1')]", fault="""
if args[0] == "upgrade":
    subprocess.run([%r, "rollback", *args[args.index("--root"):]], capture_output=True)
""" % str(BUILD / "bin/spam"))
    refused("spam repo failed", fault="""
if args[1] == "publish":
    result.returncode = 1
""")
    # Terminated while its keys exist: they are removed as well.
    refused("", fault="""
if args[1] == "create":
    os.kill(os.getppid(), signal.SIGTERM)
    time.sleep(30)
""", status=143)

    refused("build/bin/spam: no such program", OUT, "build/bin/spam")
    refused("SHA256SUMS: No such file", "build/bin", SPY)
    refused("should be installed, but it is", old / OUT, SPY, "--previous", new / OUT)
    program = new / OUT / "tree/payload/bin/slophello"
    for change, undo in ((lambda: program.write_bytes(b"x"),
                          lambda: shutil.copyfile(BUILD / "bin/slophello", program)),
                         (lambda: program.with_name("extra").write_bytes(b"x"),
                          lambda: program.with_name("extra").unlink())):
        change()
        before = tree(new)
        refused("its files are not those of its SHA256SUMS")
        undo()
    program.chmod(0o644)  # as after a transport that loses modes
    before = tree(new)
    refused("payload/bin/slophello: not executable")
    program.chmod(0o755)
    # A version that would lead out of the trial's directory.
    crafted = tree_with_version(new / OUT, "../../../escape")
    before = tree(new)
    refused("the version '../../../escape' is not", crafted, SPY)
    manifest = old / "recipe/package.toml.in"
    manifest.write_text(manifest.read_text().replace("slophello", "other"))
    script = old / "recipe/build.sh.in"
    script.write_text(script.read_text().replace("src/slophello", "src/other"))
    status, output = prepare(old, "1.0.1", "build/other")
    check(status == 0, output)
    before = tree(new)
    refused("is another package", OUT, SPY, "--previous", old / "build/other")


def test_beside():
    """A package that needs another one to run, as slopcc 0.2.0 will need sloplibc (D-261)."""
    headers = {"a.h": b""}
    other = library("beside-library", headers)
    status, output = prepare_library(other, "0.1.0", headers)
    check(status == 0, output)
    top, alone = component("beside"), component("beside-alone")
    manifest = top / "recipe/package.toml.in"
    text = manifest.read_text()
    check(text.count("runtime = []") == 1, f"the manifest of slophello: {text}")
    manifest.write_text(text.replace("runtime = []", 'runtime = ["sloplib"]'))
    for where, version, out in ((top, "1.0.1", "build/previous"), (top, "1.0.2", OUT), (alone, "1.0.2", OUT)):
        status, output = prepare(where, version, out)
        check(status == 0, output)

    def attempt(message, *args, fault="", status=1, where=top):
        spy(fault)
        before = tree(where)
        result, output = release(where, "try", OUT, SPY, *args)
        check(result == status and message in output, f"expected {message!r}, exit {result}:\n{output}")
        check(tree(where) == before, "files left behind or changed")

    beside = ("--beside", other / OUT)
    attempt("verified, with sloplib 0.1.0, updated from 1.0.1 and rolled back",
            "--previous", "build/previous", *beside, status=0)
    attempt("spam install failed")
    attempt("the same package twice: slophello sloplib sloplib", *beside, other / OUT)
    attempt("should be installed, but it is [('slophello', '1.0.2')]", *beside, where=alone)
    attempt("include/a.h is not installed as it was prepared", *beside, fault="""
if args[0] == "list":
    pathlib.Path(args[-2], "profiles/default/current/tree/include/a.h").unlink()
""")
    (other / OUT / "tree/payload/include/a.h").write_bytes(b"x")
    attempt("its files are not those of its SHA256SUMS", *beside)


def main():
    shutil.rmtree(WORK, ignore_errors=True)
    HOME.mkdir(parents=True)
    for test in (test_prepare, test_prepare_refusals, test_source, test_remove,
                 test_without_recipe, test_recipes, test_library, test_library_refusals, test_program_release,
                 test_component_release, test_try, test_beside):
        try:
            test()
        except AssertionError as error:
            sys.exit(f"release-test: FAIL: {test.__name__}: {error}")
    print(f"release-test: PASS ({checks} checks"
          + ("; release.py ran as uid 65534)" if USER else ")"))


if __name__ == "__main__":
    main()
