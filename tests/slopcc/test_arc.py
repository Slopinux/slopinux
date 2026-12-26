#!/usr/bin/env python3
"""sloparc-test: the archiver sloparc (14h, D-141, docs/slopcc/README.md §12).

1. The build's archives: for every `ar rcs` command of the Makefile (the archives in
   SLOPARC_LIBS), sloparc on the same objects must give exactly the bytes of
   `ar rcsD` (GNU ar, deterministic mode).
2. Hand-made archives, each compared byte for byte with `ar rcsD`: member names of 15
   and 16 characters and longer ones (the long-name table), odd-sized members, an
   object without symbols (an empty index), weak, common and absolute symbols. Each is
   then read by `ar t` (member names in order), `nm -s` (the index), the independent
   reader of tests/slopcc/elfread.py (index entries against the objects' symbols),
   GNU ld and slopld (a link that needs a member).
3. Determinism: a second run gives the same bytes; changing the inputs' times and
   modes changes nothing; every header has date, uid and gid 0 and mode 644.
4. Every diagnostic and usage error, exactly, with no archive left behind.
All runs on sloparc and on its UBSan trap build sloparc-ubsan.
"""

import glob
import os
import re
import shlex
import shutil
import subprocess
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(os.path.dirname(HERE))
sys.path.insert(0, HERE)
import elfread  # noqa: E402
import elfwrite as ew  # noqa: E402

BUILD = os.path.abspath(os.environ.get("BUILD", os.path.join(ROOT, "build")))
# The slopcc, slopas, slopld and sloparc under test: build/bin's, or stage 2's with
# SLOPCC_TOOLS (14m, make slopcc-stage2-suites); their UBSan builds stay build/bin's.
TOOLS_DIR = os.environ.get("SLOPCC_TOOLS") or os.path.join(BUILD, "bin")
MAKE = os.environ.get("MAKE", "make")
AR = os.environ.get("AR", "ar")
LIBS = os.environ.get("SLOPARC_LIBS", "").split()
SLOPARC = os.path.join(TOOLS_DIR, "sloparc")
SLOPARC_UBSAN = os.path.join(BUILD, "bin", "sloparc-ubsan")
SLOPLD = os.path.join(TOOLS_DIR, "slopld")
# Modes and times matter here: work outside the (possibly bind-mounted) build tree.
WORK = os.path.join(os.environ.get("TMPDIR", "/tmp"), "sloparc-test-%d" % os.getpid())
USAGE = "usage: sloparc rcs ARCHIVE OBJECT...\n"

checks = 0
failures = []


def fail(name, msg):
    failures.append(name)
    print("sloparc-test: %s: FAIL: %s" % (name, msg.rstrip()[:4000]))


def run(cmd, cwd, **kw):
    return subprocess.run(cmd, cwd=cwd, stdout=subprocess.PIPE, stderr=subprocess.PIPE,
                          timeout=300, **kw)


def make_env():
    env = dict(os.environ)
    for k in ("MAKEFLAGS", "MFLAGS", "MAKELEVEL", "MAKEOVERRIDES"):
        env.pop(k, None)
    return env


def read(path):
    with open(path, "rb") as f:
        return f.read()


def sloparc_both(name, args, cwd):
    """Runs sloparc and sloparc-ubsan on the same arguments (archive name in args[1]);
    returns the archive bytes, or None after reporting a difference."""
    global checks
    out = []
    for tool in (SLOPARC, SLOPARC_UBSAN):
        checks += 1
        path = os.path.join(cwd, args[1])
        if os.path.exists(path):
            os.unlink(path)
        p = run([tool] + args, cwd)
        if p.returncode != 0 or p.stdout or p.stderr:
            fail(name, "%s: status %d\n%s" % (os.path.basename(tool), p.returncode,
                                              p.stderr.decode("utf-8", "replace")))
            return None
        out.append(read(path))
    if out[0] != out[1]:
        fail(name, "sloparc-ubsan's archive differs from sloparc's")
        return None
    return out[0]


def gnu_archive(name, objs, cwd):
    path = os.path.join(cwd, "gnu-" + name)
    if os.path.exists(path):
        os.unlink(path)
    p = run([AR, "rcsD", path] + objs, cwd)
    if p.returncode != 0:
        fail(name, "ar rcsD failed: " + p.stderr.decode("utf-8", "replace"))
        return None
    return read(path)


def build_archives():
    """Part 1: the `ar rcs` commands of the build."""
    global checks
    if not LIBS:
        fail("build archives", "SLOPARC_LIBS is empty")
        return
    # They are built already, as prerequisites of sloparc-test: building them here would race
    # with the make that runs this test beside other suites.
    db = subprocess.run([MAKE, "-pq"], cwd=ROOT, env=make_env(), stdout=subprocess.PIPE,
                        stderr=subprocess.DEVNULL, timeout=600)
    rules = re.findall(r"^sloparc-test: (.*)$", db.stdout.decode("utf-8", "replace"), re.M)
    missing = set(LIBS) - {w for r in rules for w in r.split()}
    if missing:
        fail("build archives", "not prerequisites of the Makefile's sloparc-test: "
             + " ".join(sorted(missing)))
        return
    missing = [x for x in LIBS if not os.path.isfile(os.path.join(ROOT, x))]
    if missing:
        fail("build archives", "not built: " + " ".join(missing))
        return
    dry = subprocess.run([MAKE, "-n", "-B"] + LIBS, cwd=ROOT, env=make_env(),
                         stdout=subprocess.PIPE, stderr=subprocess.PIPE, timeout=600)
    cmds = []
    for line in dry.stdout.decode("utf-8", "replace").replace("\\\n", " ").splitlines():
        words = shlex.split(line)
        for i in range(len(words) - 3):
            if os.path.basename(words[i]) == os.path.basename(AR) and words[i + 1] == "rcs":
                cmds.append(words[i:])
                break
    rules = 0
    # A library whose repository is its own has the rules of the library itself in library.mk.
    for path in [os.path.join(ROOT, "Makefile")] + [
            path for name in ("rules.mk", "library.mk")
            for path in glob.glob(os.path.join(ROOT, "*", name))]:
        with open(path, encoding="utf-8") as f:
            rules += f.read().count("$(AR) rcs ")
    if rules != len(LIBS):
        fail("build archives", "the make files have %d `$(AR) rcs` rules, SLOPARC_LIBS names %d"
             % (rules, len(LIBS)))
    want = {os.path.abspath(os.path.join(ROOT, x)) for x in LIBS}
    got = {os.path.abspath(os.path.join(ROOT, w[2])) for w in cmds}
    if want != got:
        fail("build archives", "the dry run lists %s, expected %s" % (sorted(got), sorted(want)))
        return
    d = os.path.join(WORK, "build")
    os.makedirs(d)
    members = 0
    for words in cmds:
        name = os.path.basename(words[2])
        objs = [os.path.join(ROOT, o) for o in words[3:]]
        mine = sloparc_both(name, ["rcs", name] + objs, d)
        gnu = gnu_archive(name, objs, d)
        checks += 1
        if mine is not None and gnu is not None:
            if mine != gnu:
                fail(name, "sloparc's archive differs from ar rcsD's")
            else:
                members += len(objs)
                print("sloparc-test: %s: identical to ar rcsD (%d members, %d bytes)"
                      % (name, len(objs), len(mine)))
    print("sloparc-test: %d build archives, %d members" % (len(cmds), members))


def obj_with(symbols, text=b"\xc3", data=b"", odd=False):
    """An object with global `symbols`: (name, kind) with kind text, weak, common, abs."""
    o = ew.Obj()
    t = o.sec(".text", ew.SHT_PROGBITS, ew.SHF_ALLOC | ew.SHF_EXECINSTR, text)
    dt = o.sec(".data", ew.SHT_PROGBITS, ew.SHF_ALLOC | ew.SHF_WRITE, data or b"\0" * 8)
    o.sym("local_one", 0, 0, ew.STB_LOCAL, ew.STT_NOTYPE, shndx=t)
    for name, kind in symbols:
        if kind == "text":
            o.sym(name, 0, 1, ew.STB_GLOBAL, ew.STT_FUNC, shndx=t)
        elif kind == "weak":
            o.sym(name, 0, 8, ew.STB_WEAK, ew.STT_OBJECT, shndx=dt)
        elif kind == "common":
            o.sym(name, 8, 16, ew.STB_GLOBAL, ew.STT_OBJECT, shndx=ew.SHN_COMMON)
        elif kind == "abs":
            o.sym(name, 0x1234, 0, ew.STB_GLOBAL, ew.STT_NOTYPE, shndx=ew.SHN_ABS)
        elif kind == "undef":
            o.sym(name, bind=ew.STB_GLOBAL)
    data = o.build().bytes()
    if odd != (len(data) % 2 == 1):
        # Pad the file by one byte after the section headers: still a valid object.
        data += b"\0"
    return data


# Hand-made archives: (case name, [(member file name, bytes)]).
CASES = [
    ("names", [("a.o", obj_with([("fa", "text")])),
               ("fifteen-chars.o", obj_with([("f15", "text")])),
               ("sixteen-chars1.o", obj_with([("f16", "text")])),
               ("a-much-longer-member-name.o", obj_with([("flong", "text")])),
               ("x.o", obj_with([("fx", "text")]))]),
    ("odd-sizes", [("odd1.o", obj_with([("o1", "text")], odd=True)),
                   ("even.o", obj_with([("e1", "text")], odd=False)),
                   ("odd2-long-name-here.o", obj_with([("o2", "text")], odd=True))]),
    ("no-symbols", [("empty.o", obj_with([]))]),
    ("symbol-kinds", [("kinds.o", obj_with([("t1", "text"), ("w1", "weak"), ("c1", "common"),
                                            ("a1", "abs"), ("u1", "undef")])),
                      ("more.o", obj_with([("t2", "text"), ("u2", "undef")]))]),
    ("long-table-odd", [("abcdefghijklmnop.o", obj_with([("g1", "text")])),
                        ("abcdefghijklmnopq.o", obj_with([("g2", "text")]))]),
]


def expected_index(members):
    idx = []
    for name, data in members:
        e = elfread.Elf(data, name)
        for y in e.symbols[e.first_global:]:
            if y.bind in (elfread.STB_GLOBAL, elfread.STB_WEAK) and y.shndx != 0:
                idx.append((y.name, name))
    return idx


def hand_archives():
    """Parts 2 and 3."""
    global checks
    n = 0
    for case, members in CASES:
        d = os.path.join(WORK, case)
        os.makedirs(d)
        names = []
        for name, data in members:
            with open(os.path.join(d, name), "wb") as f:
                f.write(data)
            names.append(name)
        mine = sloparc_both(case, ["rcs", "lib.a"] + names, d)
        gnu = gnu_archive("lib.a", names, d)
        if mine is None or gnu is None:
            continue
        checks += 1
        if mine != gnu:
            fail(case, "differs from ar rcsD")
            continue
        # Readers.
        checks += 1
        got_members, got_index = elfread.read_archive(mine, case)
        if [m for m, _ in got_members] != names or [b for _, b in got_members] != \
                [data for _, data in members]:
            fail(case, "members read back differ")
        if got_index != expected_index(members):
            fail(case, "index %r, expected %r" % (got_index, expected_index(members)))
        p = run([AR, "t", "lib.a"], d)
        checks += 1
        if p.returncode != 0 or p.stdout.decode().split("\n")[:-1] != names:
            fail(case, "ar t lists %r" % p.stdout)
        p = run(["nm", "-s", "lib.a"], d)
        checks += 1
        lines = p.stdout.decode("utf-8", "replace").split("\n")
        armap = []
        if "Archive index:" in lines:
            for ln in lines[lines.index("Archive index:") + 1:]:
                if not ln:
                    break
                armap.append(ln)
        want = ["%s in %s" % (s, m) for s, m in expected_index(members)]
        if p.returncode != 0 or armap != want:
            fail(case, "nm -s index %r, expected %r" % (armap, want))
        # Determinism: second run, then changed times and modes of the inputs.
        again = sloparc_both(case + " again", ["rcs", "lib.a"] + names, d)
        for name in names:
            os.utime(os.path.join(d, name), (1, 2 ** 31 - 7))
            os.chmod(os.path.join(d, name), 0o600)
        changed = sloparc_both(case + " touched", ["rcs", "lib.a"] + names, d)
        checks += 1
        if again != mine or changed != mine:
            fail(case, "a second run or changed input times/modes change the archive")
        headers_constant(case, mine)
        n += 1
    # Linking: GNU ld and slopld each need a member with a long name from sloparc's
    # archive of the "names" case.
    d = os.path.join(WORK, "names")
    main = ew.Obj()
    code = b"\xe8\0\0\0\0" + ew.EXIT0
    t = main.sec(".text", ew.SHT_PROGBITS, ew.SHF_ALLOC | ew.SHF_EXECINSTR, code)
    main.sym("_start", 0, len(code), ew.STB_GLOBAL, ew.STT_FUNC, shndx=t)
    u = main.sym("flong", bind=ew.STB_GLOBAL)
    main.rela(".text", 1, 4, u, -4)
    with open(os.path.join(d, "main.o"), "wb") as f:
        f.write(main.build().bytes())
    sloparc_both("names link", ["rcs", "lib.a", "a.o", "fifteen-chars.o", "sixteen-chars1.o",
                                "a-much-longer-member-name.o", "x.o"], d)
    for linker in (["ld", "-static", "-Map=gnu.map", "-o", "gnu"],
                   [SLOPLD, "-Map=slop.map", "-o", "slop"]):
        checks += 1
        p = run(linker + ["main.o", "lib.a"], d)
        mp = os.path.join(d, linker[-3][len("-Map="):])
        if p.returncode != 0:
            fail("names link", "%s: %s" % (linker[0], p.stderr.decode("utf-8", "replace")))
            continue
        with open(mp, encoding="utf-8") as f:
            if "lib.a(a-much-longer-member-name.o)" not in f.read():
                fail("names link", "%s did not link the long-named member" % linker[0])
    print("sloparc-test: %d hand-made archives identical to ar rcsD and read back" % n)


def headers_constant(case, data):
    off = 8
    while off < len(data):
        h = data[off:off + 60]
        size = int(h[48:58])
        name = h[:16].rstrip()
        fields = (h[16:28].rstrip(), h[28:34].rstrip(), h[34:40].rstrip(), h[40:48].rstrip())
        if name == b"//":
            ok = fields == (b"", b"", b"", b"")
        elif name == b"/":
            ok = fields == (b"0", b"0", b"0", b"0")
        else:
            ok = fields == (b"0", b"0", b"0", b"644")
        if not ok:
            fail(case, "header at %d has fields %r" % (off, fields))
            return
        off += 60 + size + size % 2


def expect(name, args, cwd, status, text, archive=None, fresh=None):
    global checks
    for tool in (SLOPARC, SLOPARC_UBSAN):
        checks += 1
        if fresh and os.path.exists(os.path.join(cwd, fresh)):
            os.unlink(os.path.join(cwd, fresh))
        p = run([tool] + args, cwd)
        got = (p.returncode, p.stdout.decode("utf-8", "replace") +
               p.stderr.decode("utf-8", "replace"))
        if got != (status, text):
            fail("%s (%s)" % (name, os.path.basename(tool)),
                 "expected %d:\n%s--- got %d:\n%s" % (status, text, got[0], got[1]))
            return 0
        if archive and os.path.exists(os.path.join(cwd, archive)):
            fail(name, "an archive was left behind")
            os.unlink(os.path.join(cwd, archive))
    return 1


def diagnostics():
    """Part 4."""
    d = os.path.join(WORK, "diag")
    os.makedirs(os.path.join(d, "sub"))
    os.makedirs(os.path.join(d, "dir"))
    good = obj_with([("f", "text")])
    for name in ("a.o", "sub/a.o", "a\nb.o"):
        with open(os.path.join(d, name), "wb") as f:
            f.write(good)
    with open(os.path.join(d, "text.o"), "wb") as f:
        f.write(b"not an object\n")
    with open(os.path.join(d, "exec.o"), "wb") as f:
        f.write(ew.exit_object().build().ehdr("type", 2).bytes())
    with open(os.path.join(d, "exists.a"), "wb") as f:
        f.write(b"keep")
    # Symbol bindings other than local, global and weak (3 reserved, 10 GNU_UNIQUE, 13
    # processor-specific), with OS/ABI 0: refused by name, as slopld refuses them.
    for bind in (3, 10, 13):
        o = ew.Obj()
        t = o.sec(".text", ew.SHT_PROGBITS, ew.SHF_ALLOC | ew.SHF_EXECINSTR, b"\xc3\xc3")
        o.sym("glob", 0, 1, ew.STB_GLOBAL, ew.STT_FUNC, shndx=t)
        o.sym("odd", 1, 1, bind, ew.STT_FUNC, shndx=t)
        with open(os.path.join(d, "b%d.o" % bind), "wb") as f:
            f.write(o.build().bytes())

    def usage(why, what=None):
        return "sloparc: %s%s\n" % (why, ": " + what if what is not None else "") + USAGE

    def err(*lines):
        return "".join("sloparc: error: %s\n" % x for x in lines)

    n = 0
    for args, text in (([], usage("no operation given")),
                       (["rc", "l.a", "a.o"], usage("only the operation rcs is supported, not",
                                                    "rc")),
                       (["rcsv", "l.a", "a.o"], usage("only the operation rcs is supported, "
                                                      "not", "rcsv")),
                       (["rrcs", "l.a", "a.o"], usage("only the operation rcs is supported, "
                                                      "not", "rrcs")),
                       (["t", "l.a"], usage("only the operation rcs is supported, not", "t")),
                       (["-", "l.a", "a.o"], usage("only the operation rcs is supported, not",
                                                   "-")),
                       (["", "l.a", "a.o"], usage("only the operation rcs is supported, not",
                                                  "")),
                       (["rcs"], usage("no archive given")),
                       (["rcs", "l.a"], usage("no input files")),
                       (["rcs", "-v", "a.o"], usage("unknown option", "-v")),
                       (["rcs", "l.a", "a.o", "--"], usage("unknown option", "--")),
                       (["r\x1b\n", "l.a", "a.o"],
                        usage("only the operation rcs is supported, not", "r\\x1b\\x0a")),
                       (["rcs", "l.a", "a.o", "-\x7f"], usage("unknown option", "-\\x7f"))):
        n += expect("usage %r" % args, args, d, 2, text, "l.a")
    for args in (["rcs", "l.a", "a.o"], ["-rcs", "l.a", "a.o"], ["src", "l.a", "a.o"],
                 ["csr", "l.a", "a.o"]):
        n += expect("key %r" % args, args, d, 0, "", fresh="l.a")
    os.unlink(os.path.join(d, "l.a"))
    for args, text in ((["rcs", "exists.a", "a.o"], err("exists.a already exists")),
                       (["rcs", "l.a", "a.o", "sub/a.o"],
                        err("sub/a.o: a second member named a.o (from a.o)")),
                       (["rcs", "l.a", "text.o"], err("text.o: not an ELF file")),
                       (["rcs", "l.a", "exec.o"],
                        err("exec.o: not a relocatable object (ELF type 2)")),
                       (["rcs", "l.a", "a\nb.o"], err("a\\x0ab.o: not a usable member name")),
                       (["rcs", "l.a", "a.o", "b3.o"],
                        err("b3.o: symbol odd: unsupported symbol binding 3")),
                       (["rcs", "l.a", "b10.o"],
                        err("b10.o: symbol odd: unsupported symbol binding 10")),
                       (["rcs", "l.a", "b13.o"],
                        err("b13.o: symbol odd: unsupported symbol binding 13")),
                       (["rcs", "l.a", "nope.o", "nope2.o"],
                        err("cannot read nope.o: No such file or directory",
                            "cannot read nope2.o: No such file or directory")),
                       (["rcs", "l.a", "dir"], err("cannot read dir: not a regular file")),
                       (["rcs", "no/l.a", "a.o"],
                        err("cannot write no/l.a: No such file or directory"))):
        n += expect("diagnostic %r" % args, args, d, 1, text, "l.a")
    if read(os.path.join(d, "exists.a")) != b"keep":
        fail("diagnostic exists", "an existing archive was changed")
    print("sloparc-test: %d diagnostic and usage cases" % n)


def main():
    for tool in (SLOPARC, SLOPARC_UBSAN, SLOPLD):
        if not os.access(tool, os.X_OK):
            raise SystemExit("sloparc-test: FAIL: %s is not built" % tool)
    shutil.rmtree(WORK, ignore_errors=True)
    os.makedirs(WORK)
    try:
        build_archives()
        hand_archives()
        diagnostics()
    finally:
        shutil.rmtree(WORK, ignore_errors=True)
    if failures:
        raise SystemExit("sloparc-test: FAIL: %d of %d checks" % (len(failures), checks))
    print("sloparc-test: PASS (%d checks on sloparc and sloparc-ubsan)" % checks)


if __name__ == "__main__":
    main()
