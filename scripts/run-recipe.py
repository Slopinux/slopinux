#!/usr/bin/env python3
"""Run a library's recipe on the build machine, as `spam build` runs it on Slopinux (D-280).

usage: run-recipe.py NAME VERSION OUT --sources FILE... --packages DIR --sloplibc INCLUDE
                     --files PLACE...

Run it in the directory of the library NAME, below whose build/ OUT is. What is there already is
removed. OUT/recipe/ is then the recipe as a release has it, written from recipe/ and the SOURCES
(release.py). Its script gets nothing else but the packages that package.toml names under `build`:
  slopcc, slopcc-bootstrap  from DIR, which slopcc-pin.py wrote
  sloplibc                  only its headers, from INCLUDE: a library is compiled, but not linked
It must write exactly the FILES, with the mode 0644, which are then in OUT/tree/.

The script runs with slopsh from the SDK's test image, so this file works only in the SDK. SPAM
shows a script the paths /build and /deps; here they are directories in OUT, and the script is a
copy with these paths.
"""
import argparse
import os
from pathlib import Path
import re
import shutil
import stat
import subprocess
import sys
import tarfile
import tomllib

import release

IMAGE = Path(__file__).resolve().with_name("image") / "base.cpio"
# /build/ and /deps/ where a word begins, also after a quote, NAME= or an option such as -I.
PATHS = re.compile(r"""(^|[\s="':]|[\s="']-[A-Z])/(build|deps)(?=/)""", re.M)


def from_image(wanted):
    """One file of the test image, an uncompressed cpio archive (newc)."""
    data, at = release.contents(IMAGE), 0
    while data[at:at + 6] == b"070701":
        field = [int(data[at + 6 + 8 * i:at + 14 + 8 * i], 16) for i in range(13)]
        size, length = field[6], field[11]
        name = data[at + 110:at + 110 + length - 1].decode()
        start = (at + 110 + length + 3) & ~3
        if name.removeprefix("./").lstrip("/") == wanted:
            return data[start:start + size]
        at = (start + size + 3) & ~3
    release.refuse(f"{IMAGE} has no {wanted}")


def dependencies(manifest, deps, packages, include):
    """Put the packages that the recipe is built with into deps/, where SPAM shows them."""
    deps.mkdir()
    for need in tomllib.loads(manifest).get("dependencies", {}).get("build", []):
        name = need.partition("@")[0]
        payload = packages / "packages" / name / "payload"
        if name == "sloplibc":
            (deps / name).mkdir()
            (deps / name / "include").symlink_to(include.resolve())
        elif payload.is_dir():
            (deps / name).symlink_to(payload.resolve())
        else:
            release.refuse(f"the recipe needs {name}, which is neither in {packages} nor sloplibc")


def made(tree):
    """{place: type and mode} of all that the script wrote. A link, and a directory with nothing in
    it, count as files that nobody asked for."""
    return {path.relative_to(tree).as_posix(): path.lstat().st_mode
            for path in tree.rglob("*")
            if path.is_symlink() or not path.is_dir() or not any(path.iterdir())}


def main():
    parser = argparse.ArgumentParser(usage=__doc__.split("usage: ")[1].split("\n\n")[0])
    parser.add_argument("name")
    parser.add_argument("version")
    parser.add_argument("out")
    parser.add_argument("--sources", nargs="+", required=True)
    parser.add_argument("--packages", type=Path, required=True)
    parser.add_argument("--sloplibc", type=Path, required=True)
    parser.add_argument("--files", nargs="+", required=True)
    args = parser.parse_args()

    os.umask(0o022)
    # An earlier result is removed, so the place is checked first, and only the checked path is used. A
    # link could lead to another directory of build/.
    out = release.below_build(args.out)
    if out != Path(os.path.abspath(args.out)):
        release.refuse(f"{args.out}: goes through a link")
    if out.is_dir():
        shutil.rmtree(out)
    release.new_directory(out)
    manifest = release.write_recipe(out / "recipe", Path("recipe"), args.version,
                                    release.library_sources(args.name, args.sources),
                                    directory=args.name)
    source, = (out / "recipe/sources").iterdir()
    with tarfile.open(source) as archive:
        archive.extractall(out / "build/src", filter="data")
    dependencies(manifest, out / "deps", args.packages, args.sloplibc)
    release.write(out / "slopsh", from_image("bin/slopsh"), 0o755)

    text = (out / "recipe/build.sh").read_text()
    script, replaced = PATHS.subn(lambda match: f"{match[1]}{out}/{match[2]}", text)
    if replaced != text.count("/build/") + text.count("/deps/"):
        release.refuse("recipe/build.sh.in has /build/ or /deps/ in the middle of a word")
    release.write(out / "build.sh", script.encode())
    result = subprocess.run([out / "slopsh", out / "build.sh"], cwd=out, check=False,
                            stdin=subprocess.DEVNULL,
                            env={"PATH": "/usr/bin:/bin", "DESTDIR": str(out / "tree")})
    if result.returncode:
        release.refuse(f"the recipe failed with status {result.returncode}")
    wanted, found = dict.fromkeys(args.files, stat.S_IFREG | 0o644), made(out / "tree")
    if found != wanted:
        wrong = sorted(place for place in found.keys() | wanted.keys()
                       if found.get(place) != wanted.get(place))
        release.refuse(f"not the files of the package, or not regular ones with the mode 0644: {wrong}")
    print(f"run-recipe.py: the recipe of {args.name} {args.version} made {len(wanted)} files")


if __name__ == "__main__":
    sys.exit(main())
