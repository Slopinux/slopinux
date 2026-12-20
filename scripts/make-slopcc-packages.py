#!/usr/bin/env python3
"""Put together the slopcc packages (Stage 8 #14n, D-219), ready to be signed.

OUT/packages/NAME/{package.toml,payload/} is a prepared tree for `spam package`:
  slopcc-bootstrap  the four tools of stage 2, the starting package
  slopcc            the four tools, libsloplibc.a, start.o and sloplibc's headers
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
import shutil
import tarfile
import textwrap
import tomllib

ROOT = Path(__file__).resolve().parents[1]
RECIPES = ROOT / "spam" / "recipes"
TOOLS = ("slopcc", "slopas", "slopld", "sloparc")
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


def main():
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("out", type=Path, help="replaced; below the repository's build/")
    parser.add_argument("--stage2", type=Path, required=True, help="the stage-2 tree")
    parser.add_argument("--slophello", type=Path, required=True,
                        help="slophello of the slopcc build")
    parser.add_argument("--sources", required=True, help="the sources and headers of stage 2")
    for name in ("sloplibc", *TOOLS):
        parser.add_argument(f"--{name}", required=True,
                            help="its objects below obj/, in link order")
    args = parser.parse_args()
    out = args.out.resolve()
    if not out.is_relative_to(ROOT / "build") or out == ROOT / "build":
        raise SystemExit("the output directory must be below the repository's build/")
    if out.exists():
        shutil.rmtree(out)
    os.umask(0o022)  # the directories' modes are part of the packages

    license_text = (ROOT / "LICENSE").read_bytes()
    sources = {name: (ROOT / name).read_bytes() for name in args.sources.split()}
    headers = {name.removeprefix("sloplibc/"): content for name, content in sources.items()
               if name.startswith(INCLUDE)}
    tools = {f"bin/{tool}": (args.stage2 / "bin" / tool).read_bytes() for tool in TOOLS}
    objects = {"SLOPLIBC": [o.removesuffix(".o") for o in args.sloplibc.split()]}
    for tool in TOOLS:
        objects[tool.upper()] = [o.removeprefix("slopcc/").removesuffix(".o")
                                 for o in getattr(args, tool).split()]

    package(out, "slopcc-bootstrap",
            (RECIPES / "slopcc-bootstrap" / "package.toml").read_text(), tools, {})
    toml = recipe(out, "slopcc", {"LICENSE": license_text, **sources}, objects)
    library = {"lib/libsloplibc.a": args.stage2 / "lib/libsloplibc.a",
               "lib/start.o": args.stage2 / "obj/sloplibc/arch/x86_64/start.o"}
    package(out, "slopcc", toml, tools,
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
