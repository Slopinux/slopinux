#!/usr/bin/env python3
"""Put together the slopcc packages (Stage 8 #14n, D-219), ready to be signed.

OUT/packages/NAME/{package.toml,payload/} is a prepared tree for `spam package`:
  slopcc-bootstrap  the four tools of stage 2, the starting package
  slopcc            the four tools and cc, libsloplibc.a, start.o and sloplibc's headers
  slophello         the slopcc build's slophello
OUT/recipes/NAME/{package.toml,build.sh,sources/} is a recipe for `spam build`, for the
last two; run-test-slopcc-package builds both inside Slopinux and requires the content of
the trees above, byte for byte.

Everything comes from spam/recipes/ (the metadata and the scripts), the stage-2 tree and
the sources named on the command line; nothing is signed and no key is read. The output
depends on those files only: owners, times and order are fixed, and no path of the host is
in it. The lists of objects, in link order, are the Makefile's, so the recipe cannot
drift from the ordinary build.
"""
import argparse
import gzip
import hashlib
import io
import os
from pathlib import Path
import re
import shutil
import stat
import sys
import tarfile
import textwrap
import tomllib

ROOT = Path(__file__).resolve().parents[1]
RECIPES = ROOT / "spam" / "recipes"
TOOLS = ("slopcc", "slopas", "slopld", "sloparc")   # of the starting package
PROGRAMS = (*TOOLS, "cc")                           # of the slopcc package
INCLUDE = "sloplibc/include/"


def archive(top, files):
    """top.tar.gz of {name: bytes}: directories before their files, all sorted."""
    directories = {""}
    for name in files:
        directories.update(str(p) for p in Path(name).parents if str(p) != ".")
    data = io.BytesIO()
    with tarfile.open(fileobj=data, mode="w", format=tarfile.USTAR_FORMAT) as tar:
        for name in sorted(directories | files.keys()):
            info = tarfile.TarInfo(f"{top}/{name}".rstrip("/"))  # owner, group and time 0
            if name in files:
                info.mode, info.size = 0o644, len(files[name])
                tar.addfile(info, io.BytesIO(files[name]))
            else:
                info.mode, info.type = 0o755, tarfile.DIRTYPE
                tar.addfile(info)
    return gzip.compress(data.getvalue(), mtime=0)


def write(path, content, mode=0o644):
    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_bytes(content)
    path.chmod(mode)


def version(metadata):
    return tomllib.loads(metadata)["package"]["version"]


def recipe(out, name, files, lists=None):
    """OUT/recipes/NAME; returns the recipe's package.toml, which is the package's."""
    toml = (RECIPES / name / "package.toml.in").read_text()
    top = f"{name}-{version(toml)}"
    source = archive(top, files)
    if toml.count("@SHA256@") != 1:
        raise SystemExit(f"{name}/package.toml.in: @SHA256@ is not there once")
    toml = toml.replace("@SHA256@", hashlib.sha256(source).hexdigest())
    if tomllib.loads(toml)["source"]["file"] != f"{top}.tar.gz":
        raise SystemExit(f"{name}: the recipe's source is not {top}.tar.gz")
    if lists is None:
        script = (RECIPES / name / "build.sh").read_text()
    else:
        script = (RECIPES / name / "build.sh.in").read_text()
        for key, names in lists.items():
            words = textwrap.fill(" ".join(names), 88, initial_indent="    ",
                                  subsequent_indent="    ", break_on_hyphens=False,
                                  break_long_words=False)
            if script.count(f" @{key}@\n") != 1:
                raise SystemExit(f"{name}/build.sh.in: @{key}@ is not there once")
            script = script.replace(f" @{key}@\n",
                                    " \\\n" + words.replace("\n", " \\\n") + "\n")
    if f"/build/src/{top}\n" not in script:
        raise SystemExit(f"{name}: the script does not build in /build/src/{top}")
    write(out / "recipes" / name / "package.toml", toml.encode())
    write(out / "recipes" / name / "build.sh", script.encode())
    write(out / "recipes" / name / "sources" / f"{top}.tar.gz", source)
    return toml


def package(out, name, metadata, programs, files):
    tree = out / "packages" / name
    write(tree / "package.toml", metadata.encode())
    for path, content in programs.items():
        write(tree / "payload" / path, content, 0o755)
    for path, content in files.items():
        write(tree / "payload" / path, content)


def expected_files(sources):
    """The prepared tree's relative paths and modes, except SHA256SUMS."""
    if sources is None:
        include = ROOT / "sloplibc" / "include"
        headers = sorted(p.relative_to(include).as_posix()
                         for pattern in ("*.h", "*/*.h") for p in include.glob(pattern)
                         if p.is_file())
    else:
        headers = sorted({name.removeprefix(INCLUDE) for name in sources.split()
                          if name.startswith(INCLUDE)})
    files = {}

    def add(path, mode=0o644):
        if path in files:
            raise SystemExit(f"make-slopcc-packages.py: duplicate expected path {path}")
        files[path] = mode

    add("packages/slopcc-bootstrap/package.toml")
    for tool in TOOLS:
        add(f"packages/slopcc-bootstrap/payload/bin/{tool}", 0o755)
    add("packages/slopcc/package.toml")
    for tool in PROGRAMS:
        add(f"packages/slopcc/payload/bin/{tool}", 0o755)
    add("packages/slopcc/payload/lib/libsloplibc.a")
    add("packages/slopcc/payload/lib/start.o")
    for header in headers:
        add(f"packages/slopcc/payload/include/{header}")
    add("packages/slophello/package.toml")
    add("packages/slophello/payload/bin/slophello", 0o755)
    for name in ("slopcc", "slophello"):
        version_number = version((RECIPES / name / "package.toml.in").read_text())
        add(f"recipes/{name}/package.toml")
        add(f"recipes/{name}/build.sh")
        add(f"recipes/{name}/sources/{name}-{version_number}.tar.gz")
    return files


def verify(out, sources):
    """Return the problems of a prepared tree: paths, modes, checksums and SHA256SUMS."""
    try:
        expected = expected_files(sources)
    except (OSError, tomllib.TOMLDecodeError) as error:
        return [f"cannot determine expected tree: {error}"]
    if out.is_symlink() or not out.is_dir():
        return [f"{out}: not a prepared-tree directory"]
    expected_regular = {**expected, "SHA256SUMS": 0o644}
    dirs = {".": 0o755}
    mode = stat.S_IMODE(out.stat().st_mode)
    if mode != dirs["."]:
        return [f"{out}: root mode is {mode:04o}, expected 0755"]
    for rel in expected_regular:
        parent = Path(rel).parent
        while parent != Path("."):
            dirs[parent.as_posix()] = 0o755
            parent = parent.parent
    problems = []
    seen_files = set()
    seen_dirs = set()

    def scan(directory, rel):
        try:
            with os.scandir(directory) as iterator:
                entries = sorted(iterator, key=lambda entry: entry.name)
        except OSError as error:
            label = "tree" if rel == "." else rel
            problems.append(f"{label}: cannot read directory: {error}")
            return
        for entry in entries:
            path_rel = entry.name if rel == "." else f"{rel}/{entry.name}"
            try:
                info = entry.stat(follow_symlinks=False)
            except OSError as error:
                problems.append(f"{path_rel}: cannot stat: {error}")
                continue
            mode = stat.S_IMODE(info.st_mode)
            if stat.S_ISLNK(info.st_mode):
                problems.append(f"{path_rel}: unexpected symbolic link")
            elif stat.S_ISDIR(info.st_mode):
                seen_dirs.add(path_rel)
                wanted = dirs.get(path_rel)
                if wanted is None:
                    problems.append(f"{path_rel}: unexpected directory")
                elif mode != wanted:
                    problems.append(f"{path_rel}: mode is {mode:04o}, expected {wanted:04o}")
                scan(entry.path, path_rel)
            elif stat.S_ISREG(info.st_mode):
                seen_files.add(path_rel)
                wanted = expected_regular.get(path_rel)
                if wanted is None:
                    problems.append(f"{path_rel}: unexpected file")
                elif mode != wanted:
                    problems.append(f"{path_rel}: mode is {mode:04o}, expected {wanted:04o}")
            else:
                problems.append(f"{path_rel}: not a regular file or directory")

    scan(out, ".")
    for rel in sorted(expected_regular):
        if rel not in seen_files:
            problems.append(f"{rel}: missing file")
    for rel in sorted(dirs):
        if rel != "." and rel not in seen_dirs:
            problems.append(f"{rel}: missing directory")

    digests = {}
    for rel in sorted(expected):
        if rel not in seen_files:
            continue
        try:
            digests[rel] = hashlib.sha256((out / rel).read_bytes()).hexdigest()
        except OSError as error:
            problems.append(f"{rel}: cannot read: {error}")

    if "SHA256SUMS" in seen_files:
        try:
            text = (out / "SHA256SUMS").read_bytes().decode("ascii")
        except (OSError, UnicodeDecodeError) as error:
            problems.append(f"SHA256SUMS: cannot read as ASCII: {error}")
        else:
            if not text.endswith("\n"):
                problems.append("SHA256SUMS: missing final newline")
            listed = []
            for number, line in enumerate(text.splitlines(), 1):
                match = re.fullmatch(r"([0-9a-f]{64})  (.+)", line)
                if match is None:
                    problems.append(f"SHA256SUMS:{number}: malformed line")
                    continue
                digest, rel = match.groups()
                listed.append(rel)
                if rel not in expected:
                    problems.append(f"SHA256SUMS:{number}: unexpected path {rel}")
                elif rel in digests and digests[rel] != digest:
                    problems.append(f"{rel}: SHA-256 differs from SHA256SUMS")
            duplicates = sorted({rel for rel in listed if listed.count(rel) > 1})
            for rel in duplicates:
                problems.append(f"SHA256SUMS: lists {rel} more than once")
            missing_entries = sorted(set(expected) - set(listed))
            for rel in missing_entries:
                problems.append(f"SHA256SUMS: missing entry for {rel}")
            expected_order = [path.as_posix() for path in sorted(Path(rel) for rel in expected)]
            if (not duplicates and not missing_entries
                    and set(listed) == set(expected_order) and listed != expected_order):
                problems.append("SHA256SUMS: entries are not sorted")
    return problems


def main():
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("out", type=Path,
                        help="replaced below the repository's build/, or checked with --verify")
    parser.add_argument("--verify", action="store_true",
                        help="check an existing prepared tree instead of writing it")
    parser.add_argument("--stage2", type=Path, help="the stage-2 tree")
    parser.add_argument("--slophello", type=Path, help="slophello of the slopcc build")
    parser.add_argument("--sources", help="the sources and headers of stage 2")
    for name in ("sloplibc", *PROGRAMS):
        parser.add_argument(f"--{name}",
                            help="its objects below obj/, in link order")
    args = parser.parse_args()
    if args.out.is_symlink():
        raise SystemExit(f"{args.out}: not a prepared-tree directory")
    out = args.out.resolve()
    if args.verify:
        problems = verify(out, args.sources)
        if problems:
            for problem in problems:
                print(f"slopcc-packages: verify: {problem}", file=sys.stderr)
            raise SystemExit(1)
        count = len(expected_files(args.sources)) + 1
        print(f"slopcc-packages: verified {count} files in {args.out}")
        return
    required = [("--stage2", args.stage2), ("--slophello", args.slophello),
                ("--sources", args.sources), ("--sloplibc", args.sloplibc),
                *((f"--{name}", getattr(args, name)) for name in PROGRAMS)]
    missing = [name for name, value in required if value is None]
    if missing:
        parser.error("the following arguments are required: " + ", ".join(missing))
    if not out.is_relative_to(ROOT / "build") or out == ROOT / "build":
        raise SystemExit("the output directory must be below the repository's build/")
    if out.exists():
        shutil.rmtree(out)
    os.umask(0o022)  # the directories' modes are part of the packages

    license_text = (ROOT / "LICENSE").read_bytes()
    sources = {name: (ROOT / name).read_bytes() for name in args.sources.split()}
    headers = {name.removeprefix("sloplibc/"): content for name, content in sources.items()
               if name.startswith(INCLUDE)}
    programs = {f"bin/{tool}": (args.stage2 / "bin" / tool).read_bytes() for tool in PROGRAMS}
    tools = {f"bin/{tool}": programs[f"bin/{tool}"] for tool in TOOLS}
    objects = {"SLOPLIBC": [o.removesuffix(".o") for o in args.sloplibc.split()]}
    for tool in PROGRAMS:
        objects[tool.upper()] = [o.removeprefix("slopcc/").removesuffix(".o")
                                 for o in getattr(args, tool).split()]

    package(out, "slopcc-bootstrap",
            (RECIPES / "slopcc-bootstrap" / "package.toml").read_text(), tools, {})
    toml = recipe(out, "slopcc", {"LICENSE": license_text, **sources}, objects)
    library = {"lib/libsloplibc.a": args.stage2 / "lib/libsloplibc.a",
               "lib/start.o": args.stage2 / "obj/sloplibc/arch/x86_64/start.o"}
    package(out, "slopcc", toml, programs,
            {**headers, **{name: path.read_bytes() for name, path in library.items()}})
    toml = recipe(out, "slophello", {
        "LICENSE": license_text,
        "slophello.c": (ROOT / "slophello" / "slophello.c").read_bytes()})
    package(out, "slophello", toml, {"bin/slophello": args.slophello.read_bytes()}, {})

    sums = [f"{hashlib.sha256(path.read_bytes()).hexdigest()}  {path.relative_to(out)}\n"
            for path in sorted(out.rglob("*")) if path.is_file()]
    write(out / "SHA256SUMS", "".join(sums).encode())
    print(f"slopcc-packages: {len(sums)} files in {args.out}: the packages slopcc-bootstrap, "
          f"slopcc and slophello ready for spam package, the last two also as recipes")


if __name__ == "__main__":
    main()
