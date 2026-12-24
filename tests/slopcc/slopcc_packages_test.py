#!/usr/bin/env python3
"""Regression test for issue #402: `make slopcc-packages` must verify the prepared tree.

The real scripts/make-slopcc-packages.py first builds a small prepared tree from
synthetic stage-2 and slophello inputs. Verification must accept it. Each case then
plants one defect -- a missing or changed payload, an unexpected path, a wrong file
mode, or a bad SHA256SUMS entry -- and requires verification to fail naming the path;
after taking the defect out again, verification must pass.

Environment: BUILD (default <repo>/build), PYTHON.
"""

import os
import shlex
import shutil
import subprocess
import sys
from pathlib import Path

HERE = Path(__file__).resolve().parent
ROOT = HERE.parents[1]
BUILD = Path(os.environ.get("BUILD", str(ROOT / "build")))
if not BUILD.is_absolute():
    BUILD = ROOT / BUILD
BUILD = BUILD.resolve()
PYTHON = os.environ.get("PYTHON", sys.executable)
MAKE = os.environ.get("MAKE", "make")
SCRIPT = ROOT / "scripts" / "make-slopcc-packages.py"
WORK = BUILD / "test" / "slopcc" / "packages-test"
GOOD = WORK / "good"
TREE = WORK / "case"
MAKEBUILD = WORK / "make-build"
PACKAGES = MAKEBUILD / "slopcc-packages"
SOURCES = "sloplibc/include/stdio.h sloplibc/include/sys/types.h"
TOOLS = ("slopcc", "slopas", "slopld", "sloparc", "cc")

failures = []
checks = 0


def fail(message):
    failures.append(message)
    print("slopcc-packages-test: FAIL: " + message, file=sys.stderr)


def run(argv, env=os.environ):
    env = dict(env, PYTHONDONTWRITEBYTECODE="1")
    p = subprocess.run([str(a) for a in argv], cwd=ROOT, env=env,
                       stdout=subprocess.PIPE, stderr=subprocess.STDOUT)
    return p.returncode, p.stdout.decode("utf-8", "replace")


def make_good_tree():
    shutil.rmtree(WORK, ignore_errors=True)
    stage2 = WORK / "fake-stage2"
    (stage2 / "bin").mkdir(parents=True)
    for tool in TOOLS:
        path = stage2 / "bin" / tool
        path.write_bytes(f"stage-2 {tool}\n".encode())
        path.chmod(0o755)
    (stage2 / "lib").mkdir()
    (stage2 / "lib" / "libsloplibc.a").write_bytes(b"fake libsloplibc.a\n")
    start = stage2 / "obj" / "sloplibc" / "arch" / "x86_64" / "start.o"
    start.parent.mkdir(parents=True)
    start.write_bytes(b"fake start.o\n")
    slophello = WORK / "fake-slophello"
    slophello.write_bytes(b"fake slophello\n")
    rc, out = run([
        *shlex.split(PYTHON), SCRIPT, GOOD,
        "--stage2", stage2,
        "--slophello", slophello,
        "--sources", SOURCES,
        "--sloplibc", "sloplibc/src/malloc.o",
        "--slopcc", "slopcc/main.o",
        "--slopas", "slopas/main.o",
        "--slopld", "slopld/main.o",
        "--sloparc", "sloparc/main.o",
        "--cc", "slopcc/ccmain.o",
    ])
    if rc != 0:
        raise SystemExit("slopcc-packages-test: FAIL: the generator failed:\n" + out)


def verify(tree):
    return run([*shlex.split(PYTHON), SCRIPT, tree, "--verify", "--sources", SOURCES])


def make_slopcc_packages():
    """Run the real make target on a prepared tree, with its stamp rule suppressed."""
    env = {key: value for key, value in os.environ.items()
           if key not in ("MAKEFLAGS", "MFLAGS", "MAKELEVEL", "MAKEOVERRIDES")}
    argv = shlex.split(MAKE) + [
        "--no-print-directory",
        f"BUILD={MAKEBUILD}",
        "SLOPCC2_SRCS=",
        f"SLOPCC2_HEADERS={SOURCES}",
        f"PYTHON={PYTHON}",
        "-o", str(PACKAGES / "SHA256SUMS"),
        "slopcc-packages",
    ]
    p = subprocess.run(argv, cwd=ROOT, env=env, stdout=subprocess.PIPE, stderr=subprocess.STDOUT)
    return p.returncode, p.stdout.decode("utf-8", "replace")


def make_slophello(audit):
    """Make the slophello of the packages with stand-ins for the tools; an audit with status
    AUDIT."""
    stage2 = MAKEBUILD / "stage2-O0"
    tools = stage2 / "bin"
    tools.mkdir(parents=True, exist_ok=True)
    (stage2 / ".built").touch()
    for tool in ("slopcc", "slopld"):
        (tools / tool).write_text('#!/bin/sh\nwhile [ "$1" != -o ]; do shift; done\n: >"$2"\n')
        (tools / tool).chmod(0o755)
    python = WORK / "fake-python"
    python.write_text(f'#!/bin/sh\ncase "$1" in *elf-audit.py) exit {audit} ;; esac\n')
    python.chmod(0o755)
    env = {key: value for key, value in os.environ.items()
           if key not in ("MAKEFLAGS", "MFLAGS", "MAKELEVEL", "MAKEOVERRIDES")}
    return run([*shlex.split(MAKE), "--no-print-directory", f"BUILD={MAKEBUILD}",
                f"SLOPCC2={MAKEBUILD / 'stage2'}",
                f"PYTHON={python}", "-o", stage2 / ".built",
                MAKEBUILD / "slopcc-slophello" / "slophello"], env)


def expect_pass(label, tree=GOOD):
    global checks
    checks += 1
    rc, out = verify(tree)
    if rc != 0:
        fail(f"{label}: verification should pass (status {rc}):\n{out[-2000:]}")
        return False
    return True


def expect_fail(label, tree, needles):
    global checks
    checks += 1
    rc, out = verify(tree)
    if rc == 0:
        fail(f"{label}: verification passed a defective tree:\n{out[-2000:]}")
        return False
    missing = [n for n in needles if n not in out]
    if missing:
        fail(f"{label}: failed without naming {missing}:\n{out[-2000:]}")
        return False
    return True


def fresh_case():
    shutil.rmtree(TREE, ignore_errors=True)
    shutil.copytree(GOOD, TREE, symlinks=True)


def check_case(label, mutate, needles):
    fresh_case()
    undo = mutate(TREE)
    ok = expect_fail(label + " (planted)", TREE, needles)
    undo()
    ok = expect_pass(label + " (taken out)", TREE) and ok
    if ok:
        print(f"slopcc-packages-test: {label}: failed as it must and passed again")
    return ok


def move_aside(tree, rel):
    src = tree / rel
    keep = WORK / ("saved-" + rel.replace("/", "_"))
    shutil.rmtree(keep, ignore_errors=True)
    keep.parent.mkdir(parents=True, exist_ok=True)
    shutil.move(str(src), str(keep))
    return lambda: shutil.move(str(keep), str(src))


def replace_bytes(tree, rel, transform):
    path = tree / rel
    old = path.read_bytes()
    path.write_bytes(transform(old))
    return lambda: path.write_bytes(old)


def flip_last(data):
    return data[:-1] + bytes([data[-1] ^ 1])


def main():
    global checks
    make_good_tree()
    if not expect_pass("control", GOOD):
        return 1

    cases = []

    def case(label, mutate, needles):
        cases.append((label, mutate, needles))

    def missing_payload(tree):
        return move_aside(tree, "packages/slopcc/payload/bin/slopcc")

    case("missing payload", missing_payload,
         ["packages/slopcc/payload/bin/slopcc", "missing"])

    def changed_payload(tree):
        return replace_bytes(tree, "packages/slopcc/payload/bin/slopcc", flip_last)

    case("changed payload", changed_payload,
         ["packages/slopcc/payload/bin/slopcc", "differs from SHA256SUMS"])

    def missing_header(tree):
        return move_aside(tree, "packages/slopcc/payload/include/sys/types.h")

    case("missing header", missing_header,
         ["packages/slopcc/payload/include/sys/types.h", "missing"])

    def changed_library(tree):
        return replace_bytes(tree, "packages/slopcc/payload/lib/libsloplibc.a", flip_last)

    case("changed library", changed_library,
         ["packages/slopcc/payload/lib/libsloplibc.a", "differs from SHA256SUMS"])

    def changed_recipe_source(tree):
        rel = "recipes/slophello/sources/slophello-0.1.0.tar.gz"
        return replace_bytes(tree, rel, flip_last)

    case("changed recipe source", changed_recipe_source,
         ["recipes/slophello/sources/slophello-0.1.0.tar.gz", "differs from SHA256SUMS"])

    def extra_payload(tree):
        path = tree / "packages/slophello/payload/bin/extra"
        path.write_bytes(b"not in the package\n")
        path.chmod(0o755)
        return lambda: path.unlink()

    case("unexpected payload path", extra_payload,
         ["packages/slophello/payload/bin/extra", "unexpected"])

    def wrong_exec_mode(tree):
        rel = "packages/slopcc-bootstrap/payload/bin/slopcc"
        path = tree / rel
        path.chmod(0o644)
        return lambda: path.chmod(0o755)

    case("non-executable compiler", wrong_exec_mode,
         ["packages/slopcc-bootstrap/payload/bin/slopcc", "mode is 0644", "expected 0755"])

    def wrong_data_mode(tree):
        rel = "packages/slopcc/payload/lib/start.o"
        path = tree / rel
        path.chmod(0o755)
        return lambda: path.chmod(0o644)

    case("executable data file", wrong_data_mode,
         ["packages/slopcc/payload/lib/start.o", "mode is 0755", "expected 0644"])

    def wrong_dir_mode(tree):
        path = tree / "packages/slopcc/payload/bin"
        path.chmod(0o700)
        return lambda: path.chmod(0o755)

    case("wrong directory mode", wrong_dir_mode,
         ["packages/slopcc/payload/bin", "mode is 0700", "expected 0755"])

    def missing_sum_entry(tree):
        path = tree / "SHA256SUMS"
        old = path.read_text()
        rel = "packages/slophello/package.toml"
        lines = [line for line in old.splitlines(keepends=True) if not line.endswith("  " + rel + "\n")]
        if len(lines) != len(old.splitlines()):
            path.write_text("".join(lines))
        return lambda: path.write_text(old)

    case("missing SHA256SUMS entry", missing_sum_entry,
         ["SHA256SUMS", "packages/slophello/package.toml", "missing"])

    def changed_sum_digest(tree):
        path = tree / "SHA256SUMS"
        old = path.read_text()
        lines = old.splitlines(keepends=True)
        for i, line in enumerate(lines):
            if line.endswith("  recipes/slophello/build.sh\n"):
                lines[i] = ("f" if line[0] != "f" else "0") + line[1:]
                break
        path.write_text("".join(lines))
        return lambda: path.write_text(old)

    case("tampered SHA256SUMS digest", changed_sum_digest,
         ["recipes/slophello/build.sh", "differs from SHA256SUMS"])

    def missing_sums(tree):
        return move_aside(tree, "SHA256SUMS")

    case("missing SHA256SUMS", missing_sums, ["SHA256SUMS", "missing"])

    def linked_root(tree):
        target = tree.with_suffix(".original")
        tree.rename(target)
        tree.symlink_to(target)

        def restore():
            tree.unlink()
            target.rename(tree)
        return restore

    def private_root(tree):
        tree.chmod(0o700)
        return lambda: tree.chmod(0o755)

    case("linked root", linked_root, ["not a prepared-tree directory"])
    case("private root", private_root, ["root mode", "0755"])

    passed = 0
    for label, mutate, needles in cases:
        if check_case(label, mutate, needles):
            passed += 1

    shutil.rmtree(MAKEBUILD, ignore_errors=True)
    MAKEBUILD.mkdir(parents=True)
    shutil.copytree(GOOD, PACKAGES, symlinks=True)
    rc, out = make_slopcc_packages()
    checks += 1
    if rc != 0:
        fail(f"make control: slopcc-packages should pass (status {rc}):\n{out[-2000:]}")
    make_passed = 0
    for label, mutate, needles in cases:
        if label not in ("missing payload", "changed payload", "unexpected payload path",
                         "non-executable compiler", "linked root", "private root"):
            continue
        shutil.rmtree(PACKAGES, ignore_errors=True)
        shutil.copytree(GOOD, PACKAGES, symlinks=True)
        undo = mutate(PACKAGES)
        rc, out = make_slopcc_packages()
        checks += 1
        bad = rc == 0 or any(n not in out for n in needles)
        if bad:
            fail(f"make {label} (planted): slopcc-packages should fail naming {needles} "
                 f"(status {rc}):\n{out[-2000:]}")
        undo()
        rc, out = make_slopcc_packages()
        checks += 1
        if rc != 0:
            bad = True
            fail(f"make {label} (taken out): slopcc-packages should pass "
                 f"(status {rc}):\n{out[-2000:]}")
        if not bad:
            make_passed += 1
            print(f"slopcc-packages-test: make target with {label}: failed as it must and "
                  "passed again")

    # A slophello that fails its audit must not be taken as up to date by the next make.
    for label, audit in (("a failed audit", 1), ("make again after it", 1), ("a good audit", 0)):
        rc, out = make_slophello(audit)
        checks += 1
        if (rc == 0) != (audit == 0) or "No rule" in out:
            fail(f"slophello, {label}: make gives status {rc}:\n{out[-2000:]}")

    if failures:
        print(f"slopcc-packages-test: FAIL ({len(failures)} problem(s))", file=sys.stderr)
        return 1
    print(f"slopcc-packages-test: PASS (control and {passed} planted defects, "
          f"{make_passed} through make, {checks} checks)")
    return 0


if __name__ == "__main__":
    sys.exit(main())
