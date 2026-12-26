#!/usr/bin/env python3
"""The slopcc build with a compiler that this tree did not build (make slopcc-pinned-test,
D-253): the way slopcc-build/ will use the slopcc package when slopcc/ has moved.

The tools are those of the slopcc package's tree (make slopcc-packages), copied to a
directory of their own. In an empty BUILD, make gets only SLOPB_TOOLS and
  1. makes the whole slopcc build, runs a host suite on it and makes an image. The build and
     the image must be byte for byte those of the ordinary slopcc build, and no slopcc may
     have been built;
  2. must do nothing when it runs again, and make the build again when a tool has changed,
     even if the file's time is older;
  3. must fail when a tool is missing, is another program, or compiles wrongly.

Environment: BUILD, IMAGE (the ordinary slopcc build's image), MAKE.
"""
import os
from pathlib import Path
import shutil
import subprocess
import sys

ROOT = Path(__file__).resolve().parents[2]
BUILD = Path(os.environ["BUILD"]).resolve()
IMAGE = Path(os.environ["IMAGE"])
PACKAGE = BUILD / "slopcc-packages/packages/slopcc/payload/bin"
WORK = BUILD / "test" / "slopcc-pinned"
TOOLS = WORK / "tools"
OWN = WORK / "build"
STAMP = OWN / "slop/.built"
NAMES = ("slopcc", "slopas", "sloparc", "slopld")
# A slopcc whose code is wrong: every `ret` of the assembly it writes becomes a trap.
WRONG = """#!/bin/sh
"%s" "$@" || exit
while [ $# -gt 1 ]; do
    case $1 in -o) %s -i 's/^\\tret$/\\tud2/' "$2" ;; esac
    shift
done
"""


def make(*targets):
    env = {k: v for k, v in os.environ.items()
           if k not in ("MAKEFLAGS", "MFLAGS", "MAKELEVEL", "MAKEOVERRIDES", "SLOPCC_TOOLS")
           and not k.startswith("SLOPB")}
    result = subprocess.run([os.environ["MAKE"], "--no-print-directory", "-j2", f"BUILD={OWN}",
                             f"SLOPB_TOOLS={TOOLS}", *targets], cwd=ROOT, env=env, text=True,
                            errors="replace", stdout=subprocess.PIPE, stderr=subprocess.STDOUT,
                            check=False)
    return result.returncode, result.stdout


def main():
    problems = []

    def expect(what, good, output=""):
        if not good:
            problems.append(what)
            print(f"slopcc-pinned-test: FAIL: {what}\n{output[-3000:]}", file=sys.stderr)

    def install():
        shutil.rmtree(TOOLS, ignore_errors=True)
        TOOLS.mkdir(parents=True)
        for name in NAMES:
            shutil.copy(PACKAGE / name, TOOLS / name)
            os.utime(TOOLS / name, (0, 0))

    shutil.rmtree(WORK, ignore_errors=True)
    install()
    image = OWN / IMAGE.name
    status, output = make("slophello-test-slopcc", str(image))
    expect("the build, a host suite and an image with the package's tools", status == 0, output)
    if problems:
        return 1
    result = subprocess.run([sys.executable, "scripts/slopcc-build.py", "compare", BUILD / "slop",
                             OWN / "slop", "--b-tools", TOOLS, "--name", "slopcc-pinned-test"],
                            cwd=ROOT, text=True, stdout=subprocess.PIPE,
                            stderr=subprocess.STDOUT, check=False)
    expect("the same build as the ordinary one", result.returncode == 0, result.stdout)
    expect("the same image", image.read_bytes() == IMAGE.read_bytes())
    built = [str(p) for p in (OWN / "bin/slopcc", OWN / "obj/slopcc", OWN / ".audit-slopcc")
             if p.exists()]
    expect(f"no slopcc built here, not {built}", not built)

    before = STAMP.stat().st_mtime_ns
    status, output = make("slopcc-libc")
    expect("nothing to do the second time",
           status == 0 and STAMP.stat().st_mtime_ns == before, output)
    # Bytes after the end of an ELF file change nothing but its hash.
    with open(TOOLS / "slopas", "ab") as f:
        f.write(b"\0")
    os.utime(TOOLS / "slopas", (0, 0))
    status, output = make("slopcc-libc")
    expect("a build made again with a changed slopas",
           status == 0 and STAMP.stat().st_mtime_ns != before, output)

    for name in NAMES:
        install()
        (TOOLS / name).unlink()
        status, output = make("slopcc-libc")
        expect(f"a missing {name} noticed",
               status != 0 and f"No rule to make target '{TOOLS / name}'" in output, output)
    install()
    shutil.copy(PACKAGE / "sloparc", TOOLS / "slopas")
    status, output = make("slopcc-libc")
    expect("another program as slopas noticed", status != 0 and "sloparc:" in output, output)
    install()
    (TOOLS / "slopcc").write_text(WRONG % (PACKAGE / "slopcc", shutil.which("sed")))
    status, output = make("slophello-test-slopcc")
    expect("a slopcc that compiles wrongly noticed", status != 0, output)

    if problems:
        return 1
    print("slopcc-pinned-test: PASS (the slopcc build, slophello's suite and an image with the "
          "package's tools, the same bytes; a changed, 4 missing and 2 wrong tools noticed)")
    return 0


if __name__ == "__main__":
    sys.exit(main())
