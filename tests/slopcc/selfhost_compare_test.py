#!/usr/bin/env python3
"""Negative test of the self-hosting comparison (make slopcc-selfhost-compare-test; Stage 8
#14m, D-152, docs/slopcc/README.md §19): `scripts/slopcc-build.py compare A B --b-tools
A/bin`, which slopcc-selfhost runs on stage 2 and stage 3, must fail on every kind of
difference it is there to see, and pass when there is none.

The test copies the real stage-2 and stage-3 trees of -O0 (SLOPCC2-O0, SLOPCC3-O0, both
verified first) to A and B below BUILD/test/slopcc/selfhost-compare-test, and moves each
copy to its new place: in its record and link maps the tree's own path becomes the
copy's, B's toolbin links lead to A's bin/, and each copy's .built is written again.
The copies must then compare equal ("control"). Each case plants a difference in B
(or, for the paired record cases, the same malformed record in both A and B), writes
B's .built again to match (so that only the comparison, not verify, can see it; the
case "unverified" leaves .built alone), and the comparison must fail with the case's
message; then the difference is taken out again and the comparison must pass once
more. A comparison with a disabled check therefore fails this test.

Environment: BUILD, SLOPCC2 and SLOPCC3 (the trees' prefixes; default BUILD/slop-stage2
and BUILD/slop-stage3), PYTHON.
"""

import hashlib
import os
import shlex
import shutil
import subprocess
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(os.path.dirname(HERE))
BUILD = os.path.abspath(os.environ.get("BUILD", os.path.join(ROOT, "build")))
SLOPCC2 = os.environ.get("SLOPCC2", os.path.join(BUILD, "slop-stage2")) + "-O0"
SLOPCC3 = os.environ.get("SLOPCC3", os.path.join(BUILD, "slop-stage3")) + "-O0"
PYTHON = shlex.split(os.environ["PYTHON"]) if os.environ.get("PYTHON") else [sys.executable]
DRIVER = os.path.join(ROOT, os.environ.get("SLOPCC_DRIVER", "scripts/slopcc-build.py"))
WORK = os.path.join(BUILD, "test", "slopcc", "selfhost-compare-test")
A = os.path.join(WORK, "a")
B = os.path.join(WORK, "b")
TOOLS = ("slopcc", "slopas", "sloparc", "slopld")
SKIP = ("commands.rec", "toolbin", ".built")

failures = []


def fail(msg):
    failures.append(msg)
    print("slopcc-selfhost-compare-test: FAIL: " + msg)


def driver(*args):
    p = subprocess.run([*PYTHON, DRIVER, *args], cwd=ROOT, stdout=subprocess.PIPE,
                       stderr=subprocess.STDOUT)
    return p.returncode, p.stdout.decode("utf-8", "replace")


def files(d):
    out = []
    for top, dirs, names in os.walk(d):
        rel = os.path.relpath(top, d)
        dirs[:] = sorted(x for x in dirs if os.path.normpath(os.path.join(rel, x)) not in SKIP)
        out += [os.path.normpath(os.path.join(rel, n)) for n in sorted(names)
                if os.path.normpath(os.path.join(rel, n)) not in SKIP]
    return sorted(out)


def write_built(d):
    """The manifest slopcc-build.py writes as DIR/.built: SHA-256 and path, sorted."""
    lines = []
    for rel in files(d):
        with open(os.path.join(d, rel), "rb") as f:
            lines.append("%s  %s\n" % (hashlib.sha256(f.read()).hexdigest(), rel))
    with open(os.path.join(d, ".built"), "w") as f:
        f.write("".join(lines))


def move(src, dst):
    """A copy of the tree src at dst, as if it had been built there."""
    shutil.copytree(src, dst, symlinks=True)
    for rel in ["commands.rec"] + [r for r in files(dst) if r.endswith(".map")]:
        p = os.path.join(dst, rel)
        with open(p, "rb") as f:
            data = f.read()
        with open(p, "wb") as f:
            f.write(data.replace(src.encode() + b"/", dst.encode() + b"/"))


def edit_at(d, rel, change):
    """change(bytes) -> bytes applied to d/rel; returns the old bytes."""
    p = os.path.join(d, rel)
    with open(p, "rb") as f:
        old = f.read()
    with open(p, "wb") as f:
        f.write(change(old))
    return old


def edit(rel, change):
    """change(bytes) -> bytes applied to B/rel; returns the old bytes."""
    return edit_at(B, rel, change)


def flip(data, at):
    return data[:at] + bytes([data[at] ^ 0x01]) + data[at + 1:]


def relink(tool, target):
    p = os.path.join(B, "toolbin", tool)
    old = os.readlink(p)
    os.unlink(p)
    os.symlink(target, p)
    return old


# A byte changed in one file of each kind: the four tools and cc, the archive, start.o, objects
# and assembly of the tools and of sloplibc.
CHANGED = {"tool-" + t: "bin/" + t for t in (*TOOLS, "cc")}
CHANGED.update({"archive": "lib/libsloplibc.a",
                "start-object": "obj/sloplibc/arch/x86_64/start.o",
                "object": "obj/slopcc/lex.o", "assembly": "obj/slopcc/ofold.s",
                "libc-object": "obj/sloplibc/src/malloc.o",
                "libc-assembly": "obj/sloplibc/src/malloc.s"})


def plant(case):
    """Plants the case's difference in B; returns the function that takes it out."""
    if case in CHANGED:
        rel = CHANGED[case]
        size = os.path.getsize(os.path.join(B, rel))
        old = edit(rel, lambda d: flip(d, size // 2))
        return lambda: edit(rel, lambda d: old)
    if case == "longer":
        old = edit("bin/slopld", lambda d: d + b"\0")
        return lambda: edit("bin/slopld", lambda d: old)
    if case == "map":
        old = edit("bin/slopas.map", lambda d: d.replace(b"0x", b"0X", 1))
        return lambda: edit("bin/slopas.map", lambda d: old)
    if case == "extra-file":
        p = os.path.join(B, "obj", "extra.o")
        shutil.copy2(os.path.join(B, "obj", "slopcc", "lex.o"), p)
        return lambda: os.unlink(p)
    if case == "missing-file":
        p = os.path.join(B, "obj", "slopcc", "tool.s")
        keep = os.path.join(WORK, "tool.s.keep")
        shutil.move(p, keep)
        return lambda: shutil.move(keep, p)
    if case == "record-changed":
        old = edit("commands.rec", lambda d: d.replace(b"slopcc -S -O0 ", b"slopcc -S -O1 ", 1))
        return lambda: edit("commands.rec", lambda d: old)
    if case == "record-dropped":
        def drop(d):
            cmds = d.split(b"\0")
            return b"\0".join(cmds[:3] + cmds[4:])
        old = edit("commands.rec", drop)
        return lambda: edit("commands.rec", lambda d: old)
    if case == "record-swapped":
        # the same commands, the second and the third in the other order
        def swap(d):
            cmds = d.split(b"\0")
            assert cmds[1] != cmds[2]
            return b"\0".join([cmds[0], cmds[2], cmds[1]] + cmds[3:])
        old = edit("commands.rec", swap)
        return lambda: edit("commands.rec", lambda d: old)
    if case in ("record-empty", "record-blank", "record-blank-after"):
        def malformed(data):
            if case == "record-empty":
                return b""
            prefix = data.split(b"\0", 1)[0] + b"\0" if case == "record-blank-after" else b""
            return prefix + b" \t \0"
        old_a = edit_at(A, "commands.rec", malformed)
        old_b = edit("commands.rec", malformed)
        return lambda: (edit_at(A, "commands.rec", lambda d: old_a),
                        edit("commands.rec", lambda d: old_b))
    if case == "record-truncated":
        def truncate(d):
            assert d.endswith(b"\0")
            return d[:-1]
        old_a = edit_at(A, "commands.rec", truncate)
        old_b = edit("commands.rec", truncate)
        return lambda: (edit_at(A, "commands.rec", lambda d: old_a),
                        edit("commands.rec", lambda d: old_b))
    if case == "record-missing":
        p = os.path.join(B, "commands.rec")
        keep = os.path.join(WORK, "commands.rec.keep")
        shutil.move(p, keep)
        return lambda: shutil.move(keep, p)
    if case in ("tools-stage1", "tools-mixed"):
        tool = "slopcc" if case == "tools-stage1" else "slopld"
        old = relink(tool, os.path.join(BUILD, "bin", tool))
        return lambda: relink(tool, old)
    if case == "unverified":
        old = edit("obj/slopcc/lex.o", lambda d: flip(d, 100))
        return lambda: edit("obj/slopcc/lex.o", lambda d: old)
    raise SystemExit("unknown case " + case)


# (case, the messages the comparison must print)
CASES = [(case, [rel + " differs between"]) for case, rel in CHANGED.items()] + [
    ("longer", ["bin/slopld differs between", "sizes "]),
    ("map", ["bin/slopas.map differs between", "the tree paths read as DIR"]),
    ("extra-file", ["obj/extra.o has no counterpart"]),
    ("missing-file", ["obj/slopcc/tool.s has no counterpart"]),
    ("record-changed", ["the records of"]),
    ("record-dropped", ["the records of"]),
    ("record-swapped", ["the records of"]),
    ("record-empty", [os.path.join(A, "commands.rec") + " is empty",
                      os.path.join(B, "commands.rec") + " is empty"]),
    ("record-blank", [os.path.join(d, "commands.rec") + " holds an empty command"
                      for d in (A, B)]),
    ("record-blank-after", [os.path.join(d, "commands.rec") + " holds an empty command"
                            for d in (A, B)]),
    ("record-truncated", [os.path.join(A, "commands.rec") +
                          " does not end with a NUL byte",
                          os.path.join(B, "commands.rec") +
                          " does not end with a NUL byte"]),
    ("record-missing", ["cannot read the record " + os.path.join(B, "commands.rec")]),
    ("tools-stage1", ["toolbin/slopcc is not the link to", "was not made by the tools of"]),
    ("tools-mixed", ["toolbin/slopld is not the link to"]),
    ("unverified", ["are no longer those the check passed"]),
]


def compare(label, want):
    rc, out = driver("compare", A, B, "--b-tools", os.path.join(A, "bin"),
                     "--name", "selfhost-compare")
    if want is None:
        if rc != 0 or "PASS" not in out:
            fail("%s: the comparison should pass:\n%s" % (label, out[-2000:]))
            return False
        return True
    if rc == 0:
        fail("%s: the comparison passed a planted difference:\n%s" % (label, out[-2000:]))
        return False
    missing = [m for m in want if m not in out]
    if missing:
        fail("%s: failed, but without %s:\n%s" % (label, missing, out[-2000:]))
        return False
    return True


def main():
    for d in (SLOPCC2, SLOPCC3):
        rc, out = driver("verify", d)
        if rc != 0:
            raise SystemExit("slopcc-selfhost-compare-test: FAIL: %s does not verify (make "
                             "slopcc-stage3 first):\n%s" % (d, out))
    shutil.rmtree(WORK, ignore_errors=True)
    os.makedirs(WORK)
    move(SLOPCC2, A)
    move(SLOPCC3, B)
    for t in TOOLS:
        relink(t, os.path.join(A, "bin", t))
    write_built(A)
    write_built(B)
    if not compare("control", None):
        raise SystemExit("slopcc-selfhost-compare-test: FAIL (the unchanged copies do not "
                         "compare equal; no case can mean anything)")
    passed = 0
    for case, want in CASES:
        undo = plant(case)
        if case != "unverified":
            write_built(B)
        ok = compare(case, want)
        undo()
        write_built(B)
        ok = compare(case + " (taken out again)", None) and ok
        if ok:
            passed += 1
            print("slopcc-selfhost-compare-test: %s: failed as it must, passed again "
                  "without it" % case)
    if failures:
        print("slopcc-selfhost-compare-test: FAIL (%d problems)" % len(failures))
        return 1
    shutil.rmtree(WORK)
    print("slopcc-selfhost-compare-test: PASS (the control and %d planted differences)" %
          passed)
    return 0


if __name__ == "__main__":
    sys.exit(main())
