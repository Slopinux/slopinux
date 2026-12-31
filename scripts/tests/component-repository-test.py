#!/usr/bin/env python3
"""Work in the components' own repositories with the SDK that is made here (D-246, D-249, D-287).

usage: component-repository-test.py COMPONENT, one that releases/sources.lock pins

The repository is the one of the pinned commit, with three changes: sdk.lock pins the archive of `make
sdk-archive`, the Makefile is the one in scripts/component-repository/, which every repository has,
and the locks of libraries and headers of other programs pin what is in this tree. So a change of a
file that the repositories share is tried with each of them before it is published. A curl that has no
network serves what they pin. There these must pass, with the programs of the build here:

  - `make all`, the targets that SETTINGS names, and `make release`
  - if the release has a recipe, the target `recipe-suite` with the program that the recipe
    gives, built with slopcc on this host. The suite must fail with a broken program in its
    place. Without that key the program is only built

After the first of these, git must find nothing to add in the repository. A recipe asks for exactly the
packages that it uses. If it takes the C library from slopcc's package, it asks for a slopcc that has it
(D-277), and step 3 of D-261 names it.

`make release` of a library builds it from the released archive alone (D-254). The packages of sloplibc
and slopcrypto must have exactly their headers, the library that the pinned slopcc makes and for
sloplibc start.o (D-261, D-280).
A component that links one gets its source as such an archive, made here from the library's
files, and curl serves that too, as it does the header of another program (D-272). spam's suites must refuse a sloptls without the files for tests.
sloplibc must be built and tested without the SDK's own sloplibc: its test programs have the same
bytes when everything in the SDK that is or contains it is spoiled. slopbox with a
sloplibc.lock must link that sloplibc, and may not find the SDK's headers (D-260). The same holds
for slopcrypto, with sloptls as the component that has a slopcrypto.lock (D-263). With a
sloplibc.lock sloplogd leaves out the fuzz build that needs the debug allocator (D-273).

What is the same for every component is tested with FULL only: all of `make check`, that `make clean`
spares the component's sources, and what must fail: a file left out of the repository, a broken
download, a wrong archive, SDK, version or commit.

sdk-boot-test.py boots the programs in such repositories and uses write() of this file, and
tests/slopcc-build/recipe_compiler_test.py runs recipes with it.

Environment: that of sdk-test.py, and SLOPCC_DOWNLOADS, where source-tree.py keeps the repositories.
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
import tomllib


def load(name, path):
    spec = importlib.util.spec_from_file_location(name, path)
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    return module


sys.path.insert(1, str(Path(__file__).resolve().parents[1]))
sdk_test = load("sdk_test", Path(__file__).with_name("sdk-test.py"))
kernelfixture = load("kernelfixture", Path(__file__).with_name("kernelfixture.py"))
ROOT, BUILD, ARCHIVE = sdk_test.ROOT, sdk_test.BUILD, sdk_test.ARCHIVE
DOWNLOADS = Path(os.environ["SLOPCC_DOWNLOADS"])
source_tree = load("source_tree", ROOT / "scripts/source-tree.py")
slopcc_pin = load("slopcc_pin", ROOT / "scripts/slopcc-pin.py")
PINS = source_tree.read(ROOT / "releases/sources.lock")
FULL = "slopbox"
SLOPCC = "slopcc@>=0.1.2"  # what the recipes of the programs use; the C library is in the package sloplibc
# suites: targets that must pass, beside `all` and `release`. all: False if `make all` would build the same
# again and takes long. recipe-suite: what tests the program of the recipe. one-source: the recipe names
# the only source file.
SETTINGS = {
    "slopbox": {"suites": [], "recipe-suite": "slopbox-test"},
    "slopcrypto": {"suites": ["slopcrypto-test-run", "slopcrypto-rust-test-run"]},
    "slopctl": {"suites": ["slopctl-test", "slopctl-test-ubsan"]},
    "slopgfx": {"suites": ["slopgfx-test-quick", "slopgfx-program-test"],
                "recipe-suite": "slopgfx-program-test"},
    "slophello": {"suites": ["slophello-test"], "recipe-suite": "slophello-test", "one-source": True},
    "slopinit": {"suites": ["logfwd-test-run", "slopinit-test-run"]},
    "sloplibc": {"suites": ["math-consts-check", "resolv-unit", "rust-test-run"]},
    "sloplog": {"suites": [], "recipe-suite": "sloplog-test"},
    "sloplogd": {"suites": ["journal-fuzz-run", "sloplogd-test-ubsan"], "recipe-suite": "sloplogd-test"},
    "slopnet": {"suites": ["slopnet-unit", "slopnet-initramfs-test", "ubsan-check"],
                "recipe-suite": "slopnet-test"},
    "slopsetup": {"suites": ["slopsetup-test"]},
    "slopsh": {"suites": ["slopsh-fuzz"], "recipe-suite": "slopsh-test"},
    "sloptls": {"suites": ["analyze", "sloptls-hooks-probe"]},
    "slopuser": {"suites": ["passwd-test-run", "passwd-test-ubsan-run", "slopuser-auth-test-run",
                            "slopuser-test-run", "slopuser-test-ubsan-run"],
                 "recipe-suite": "slopuser-auth-test-run"},
    "spam": {"all": False, "suites": ["clippy-spam-https-test", "httpfixture-test", "spam-codec-run",
                                      "spam-http-initramfs"]},
    "test-crash-writer": {"suites": ["test-crash-writer-test"], "recipe-suite": "test-crash-writer-test"},
    "test-journal-record": {"suites": ["test-journal-record-test"]},
}
SITE = "https://sdk.invalid"  # a name that no network has
URL = f"{SITE}/{ARCHIVE.name}"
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
        raise SystemExit(f"component-repository-test: FAIL: {what}")


def git(directory, *args, **options):
    """git without anybody's settings, also in a repository that serve() gave to make's user."""
    result = source_tree.git("-C", directory, "-c", "safe.directory=*", *args,
                             stderr=subprocess.STDOUT, **options)
    if result.returncode:
        raise SystemExit(f"component-repository-test: git {args[0]} failed: {result.stdout}")
    return result.stdout


def address(path):
    """Where curl finds an archive, or a header at the tag of a release."""
    return f"{SITE}/{path.name}" if path.suffix != ".h" else \
        f"{SITE}/Slopinux/{path.stem}/v1.2.3/{path.relative_to(ROOT)}"


def digest(path):
    return sdk_test.hashlib.sha256(path.read_bytes()).hexdigest()


def checkout(component, out):
    """The files of the component's repository at the pinned commit, with the shared Makefile of this
    tree and the SDK that was made here."""
    archive = source_tree.git("-C", DOWNLOADS / "sources.git", "archive", "--format=tar",
                              PINS[component][0], text=False)
    check(archive.returncode == 0, f"the commit of {component} is not in {DOWNLOADS}/sources.git")
    with tarfile.open(fileobj=io.BytesIO(archive.stdout)) as tar:
        tar.extractall(out, filter="data")
    old = (out / "Makefile").read_text()
    new = (ROOT / "scripts/component-repository/Makefile").read_text().replace("@COMPONENT@", component)
    for name in ("GENERATED", "PINS"):
        value, = re.findall(rf"^{name} :=(.*)$", old, re.M)
        new = new.replace(f"@{name}@", value)
    check(not re.search("@[A-Z]+@", new), f"the Makefile of {component} is not filled in")
    (out / "Makefile").write_text(new)
    (out / "sdk.lock").write_text(f"{digest(ARCHIVE)} {URL}\n")
    return out


def source_archive(component, name):
    """The source archive that this tree would release of the library name, for component."""
    out = BUILD / "test/repositories-libraries" / component / name
    shutil.rmtree(out, ignore_errors=True)
    settings = checkout(name, out / "repository") / "settings.mk"
    # The settings have rules, so the goal needs a name.
    rules = f"include {settings}\nlist-it:\n\t@echo $(RELEASE_VERSION) $(sort $(RELEASE_SOURCES))\n"
    version, *sources = subprocess.run(
        [os.environ["MAKE"], "--no-print-directory", "-s", "-f", "-", "BUILD=build", "list-it"], cwd=ROOT,
        input=rules, text=True, capture_output=True, check=True,
        env=sdk_test.environment()).stdout.split()
    subprocess.run([sys.executable, "-B", ROOT / "scripts/release.py", "source", name, version,
                    out / "archive", "--sources", *sources], cwd=ROOT, check=True, stdout=subprocess.DEVNULL)
    return out / "archive" / f"{name}-{version}.tar.gz"


def write(work, component):
    """The component's repository in work/repository, with the libraries and headers of this tree."""
    global LIBRARIES, HEADERS
    out = checkout(component, work / "repository")
    LIBRARIES = [source_archive(component, path.stem) for path in sorted(out.glob("*.lock"))
                 if path.stem != "sdk"]
    HEADERS = [ROOT / path.stem / "include" / f"{path.stem}.h" for path in sorted(out.glob("*.header"))]
    for path in LIBRARIES:
        (out / f"{path.name.rpartition('-')[0]}.lock").write_text(f"{digest(path)} {address(path)}\n")
    for path in HEADERS:
        (out / f"{path.stem}.header").write_text(f"{digest(path)} {address(path)}\n")
    git(out, "init", "--quiet", "--initial-branch=main")
    git(out, "add", "--all")
    git(out, "-c", "user.name=Test", "-c", "user.email=test@example.invalid", "commit", "--quiet",
        "--message", f"{component} with the SDK of this tree")
    if (out / "slopcc.release").exists():
        # tests/slopcc-build/pin_test.py is about the download.
        sha256, url = (out / "slopcc.release").read_text().split()
        (out / "build/downloads").mkdir(parents=True)
        (out / "build/downloads" / sha256).write_bytes(slopcc_pin.fetch(sha256, url, DOWNLOADS))
    return out


def components():
    if SETTINGS.keys() != PINS.keys():
        raise SystemExit("component-repository-test: SETTINGS and releases/sources.lock have others: "
                         f"{sorted(SETTINGS.keys() ^ PINS.keys())}")
    return sorted(SETTINGS)


def make(out, *args, **options):
    """A component without Rust sources must not need rustc. The kernel is a stand-in, because
    only its drivers are used; without KERNEL a repository fetches the one that the SDK pins."""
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
    if (out / "recipe/build.sh.in").exists():
        test_dependencies(component, out / "recipe")
    if any(name.startswith("lib/") for name in results):
        check("release: the archive gives the same" in output
              and len(list((out / "build/release").glob(f"{component}-*.tar.gz"))) == 1, output)
        if component in PACKAGED:
            test_library_package(component, out / "build/release/tree/payload", output)
        return
    check("updated from 0.0.0 and rolled back" in output, output)
    payload = out / "build/release/tree/payload"
    programs = sorted(contents(payload))  # each with its directory, such as bin/slopbox
    packages = tomllib.loads((ROOT / "packages/base.toml").read_text())
    package = packages.get(component, {"programs": [f"bin/{component}"]})  # slophello is in no image
    check(ordinary(payload, programs) and programs == sorted(package["programs"]),
          f"the release has other programs than the package made here: {programs}")
    check((out / "build/release/TEST-ONLY").exists() == package.get("test-only", False),
          "only one of the release and packages/base.toml says that the package is only for tests")
    if (out / "recipe/build.sh.in").exists():
        test_recipe(work, programs, lists.get("recipe-suite"), lists.get("one-source", False))
    else:
        check("which has no recipe" in output and "without a recipe" in output, output)


def test_dependencies(component, recipe):
    """What the recipe asks for. None may take the C library from slopcc's package, which will not have it
    from 0.2.0 on (D-261); recipe-compiler-test tries what SLOPCC means."""
    script = (recipe / "build.sh.in").read_text()
    build = tomllib.loads((recipe / "package.toml.in").read_text())["dependencies"]["build"]
    asks = {entry.partition("@")[0] for entry in build}
    uses = set(re.findall(r"/deps/([a-z0-9-]+)", script))
    check(uses == asks, f"the recipe uses {sorted(uses)} and asks for {sorted(asks)}")
    check(not re.search(r"/deps/slopcc(-bootstrap)?/(lib|include)\b", script),
          "the recipe takes the C library from slopcc's package and not from sloplibc's (D-261)")
    if component not in PACKAGED:  # a library has its own reasons for the version of the compiler
        check(SLOPCC in build and "sloplibc" in asks, f"the recipe asks for {build}, not {SLOPCC} and sloplibc")


def test_library_package(component, payload, output):
    """The package (D-261) has exactly the public headers and the files of PACKAGED, which the pinned
    slopcc compiled and not GCC (D-280)."""
    check("updated from 0.0.0 and rolled back" in output, output)
    headers, found = ROOT / component / "include", contents(payload)
    expected = {f"include/{path.relative_to(headers)}": (0o100644, path.read_bytes())
                for path in headers.rglob("*.h")}
    libraries = {f"lib/{name}" for name in PACKAGED[component]}
    check(found.keys() == expected.keys() | libraries
          and {name: file for name, file in found.items() if name not in libraries} == expected,
          f"the package of {component} has {sorted(found)}")
    for name in libraries:
        check(found[name][0] == 0o100644 and found[name][1] != (BUILD / name).read_bytes(),
              f"GCC compiled {name} of the package")


def crypto_package(work):
    """The files of slopcrypto's package, from its recipe, for a recipe that asks for it."""
    source, own = work / "slopcrypto-recipe", work / "slopcrypto"
    (source / "sources").mkdir(parents=True)
    shutil.copy(source_archive(work.name, "slopcrypto"), source / "sources")
    shutil.copy(checkout("slopcrypto", source / "repository") / "recipe/build.sh.in", source / "build.sh")
    deps = own / "recipe/deps"
    (deps / "sloplibc").mkdir(parents=True)
    (deps / "sloplibc/include").symlink_to(BUILD / "sdk/include")
    (deps / "slopcc").symlink_to(BUILD / "slopcc-packages/packages/slopcc/payload")
    run_recipe(own, source)
    return own / "recipe/build"


def test_library_recipe(work):
    """The package of slopcrypto from its recipe (D-280): test_use made it once."""
    out = work / "repository"
    settings, recipe, pin = out / "settings.mk", out / "recipe/build.sh.in", out / "slopcc.release"
    text, script, pinned = settings.read_text(), recipe.read_text(), pin.read_text()
    check("RELEASE_RECIPE" in text and "slopcc\" -O1 -c" in script, "slopcrypto has another recipe")

    def release(*args):
        return make(out, "-j2", *(args or ("release",)))

    pin.unlink()
    status, output = release()
    check(status != 0 and "slopcc.release" in output, f"no pinned compiler: {output}")
    pin.write_text(pinned.replace("https", "http"))
    status, output = release()
    check(status != 0 and f"slopcc.release {ONE_LINE}" in output, f"a wrong pin: {output}")
    pin.write_text(pinned)
    status, output = release()
    check(status == 0 and "updated from 0.0.0 and rolled back" in output, output)
    header = (ROOT / "slopcrypto/include/slopcrypto.h").read_bytes()
    package, built = out / "build/release/tree/payload", out / "build/package/tree"
    library = (built / "lib/libslopcrypto.a").read_bytes()
    check(contents(package) == {"include/slopcrypto.h": (0o100644, header),
                                "lib/libslopcrypto.a": (0o100644, library)},
          f"the package is not what the recipe made: {sorted(contents(package))}")
    check(library != (BUILD / "lib/libslopcrypto.a").read_bytes(), "GCC compiled the package")
    # The recipe is run again for a change of what it reads, and `make check` runs it twice.
    recipe.write_text(script.replace('slopcc" -O1 -c', 'slopcc" -c'))
    status, output = release("repro-check")
    check(status == 0 and "libslopcrypto.a slopcrypto.h)" in output
          and output.count("run-recipe.py: the recipe of slopcrypto") == 2, output)
    check((built / "lib/libslopcrypto.a").read_bytes() != library, "the old package was kept")
    status, output = release("repro-check")
    check(status == 0 and output.count("run-recipe.py: the recipe of") == 1,
          f"the package was made again without a reason: {output}")
    # A source that was removed is in neither the archive nor the package, without `make clean`.
    # Nothing else changes between the two builds.
    recipe.write_text(script)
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
    recipe.write_text(script + ': > "$DESTDIR/lib/more"\n')
    status, output = release()
    check(status != 0 and "not the files of the package" in output, f"one file more: {output}")
    recipe.write_text(script)
    settings.write_text(text + "RELEASE_PACKAGE := lib/a=build/lib/libslopcrypto.a\n")
    status, output = release()
    check(status != 0 and "sets RELEASE_PACKAGE and RELEASE_RECIPE" in output, output)
    settings.write_text(text)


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


def test_recipe(work, programs, suite, one_source):
    """The recipe's programs, built with slopcc, pass the suite in the place of the ordinary
    ones. The library is GCC's build of it, beside a slopcc that has none. A source file that the recipe does not name must
    be in the program too. Without a suite, for a program that may not run on this host, only
    that is tested. programs are places in the package. With one_source there must be only that file, so that
    a second one is noticed here."""
    out, recipe = work / "repository", work / "recipe"
    tools, library = recipe / "deps/slopcc", recipe / "deps/sloplibc"
    (tools / "bin").mkdir(parents=True)
    (library / "lib").mkdir(parents=True)
    for name in ("slopcc", "slopas", "slopld", "sloparc"):
        (tools / "bin" / name).symlink_to(
            BUILD / "slopcc-packages/packages/slopcc/payload/bin" / name)
    for name in ("start.o", "libsloplibc.a"):
        (library / "lib" / name).symlink_to(BUILD / "sdk/lib" / name)
    (library / "include").symlink_to(BUILD / "sdk/include")
    if "/deps/slopcrypto/" in (out / "recipe/build.sh.in").read_text():
        (recipe / "deps/slopcrypto").symlink_to(crypto_package(work))
    run_recipe(work, out / "build/release/recipe", f"{work.name}/added.c")
    payload = modes(out / "build/release/tree/payload")
    check(modes(recipe / "build") == payload,
          f"the recipe installs {modes(recipe / 'build')}, the package has {payload}")

    if one_source:
        found = [path.name for path in (out / work.name).rglob("*.c")]
        check(found == [f"{work.name}.c"], f"the recipe compiles only {work.name}.c, and there is {found}")
    else:
        check(any(b"a file added later" in (recipe / "build" / place).read_bytes() for place in programs),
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
    """`make clean` spares the sources of a component that has the name of another one's generated
    directory, as sloplibc has of slopcc's, and not a directory that GENERATED names."""
    out = checkout("sloplibc", work / "clean")
    makefile, count = re.subn(r"(?m)^GENERATED :=.*$", "GENERATED := copied", (out / "Makefile").read_text())
    check(count == 1, "the Makefile has no GENERATED")
    (out / "Makefile").write_text(makefile)
    for name in ("build", "sdk", "copied"):
        (out / name).mkdir()
        (out / name / "file").touch()
    before = {name: file for name, file in contents(out).items()
              if not name.startswith(("build/", "sdk/", "copied/"))}
    result = subprocess.run([os.environ["MAKE"], "clean"], cwd=out, env=sdk_test.environment(),
                            text=True, stdout=subprocess.PIPE, stderr=subprocess.STDOUT)
    check(result.returncode == 0 and not any((out / name).exists() for name in ("build", "sdk", "copied")),
          result.stdout)
    check(contents(out) == before, "make clean deleted sources of sloplibc")


def test_other_build(out):
    """A release with another BUILD would audit the program there and package that of build/. Here
    they differ."""
    source, target = out / "slopbox/main.c", out / "build/candidate/bin/slopbox"
    text = source.read_text()
    source.write_text(text + 'const char candidate[] = "a candidate";\n')
    status, output = make(out, "BUILD=build/candidate", str(target))
    check(status == 0 and target.read_bytes() != (out / "build/bin/slopbox").read_bytes(),
          f"no other program in another BUILD: {output}")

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
    status, output = make(out, "release")
    check(status == 0 and (out / "build/release/SHA256SUMS").exists(), output)
    status, output = make(out, "VERSION=9.9.9", "release")
    check(status != 0 and "but this is version" in output
          and not (out / "build/release").exists(), f"a wrong version: {output}")
    test_other_build(out)
    for name, target in (("LICENSE", "release"), ("scripts/tests/slopbox-test.sh", "check"),
                         ("recipe/build.sh.in", "release"), ("slopbox/common.h", "check"),
                         ("settings.mk", "check")):
        (out / name).rename(work / "away")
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
    copy = shutil.copytree(ROOT, work / "tree", symlinks=True,
                           ignore=lambda place, _: ["build"] if Path(place) == ROOT else [])
    give(copy)
    leave_protected(copy / "build")
    result = subprocess.run([os.environ["MAKE"], "clean"], cwd=copy,
                            env=sdk_test.environment(), text=True, stdout=subprocess.PIPE,
                            stderr=subprocess.STDOUT, **USER)
    check(result.returncode == 0 and not (copy / "build").exists(), result.stdout)


def main():
    if sys.argv[1:] not in [[name] for name in components()]:
        raise SystemExit(f"usage: component-repository-test.py {' | '.join(components())}")
    component = sys.argv[1]
    work = BUILD / "test/repositories" / component
    for top, directories, _ in os.walk(work):  # spam's suites leave some that cannot be read
        for name in directories:
            if not os.path.islink(os.path.join(top, name)):
                os.chmod(os.path.join(top, name), 0o700)
    shutil.rmtree(work, ignore_errors=True)
    os.umask(0o022)
    work.mkdir(parents=True)
    KERNEL.update(kernelfixture.write(work / "kernel"))
    write(work, component)
    lists = SETTINGS[component]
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
    print(f"component-repository-test: {component}: PASS ({checks} checks)")


if __name__ == "__main__":
    main()
