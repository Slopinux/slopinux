#!/usr/bin/env python3
"""slopas hand-written cases (make slopas-test; docs/slopcc/README.md §11).

Run on slopas and on slopas-ubsan (the UBSan trap build); both must give the same
result.

  tests/slopcc/as/encode.txt   instructions with their exact bytes
  tests/slopcc/as/rows.txt     forms of every row of the instruction table with their bytes
                               and property-note features (written by slopas_rows_gen.py
                               from GNU as; checked here without it)
  tests/slopcc/as/obj/NAME.s   whole objects: NAME.dump is the expected dump
                               (tests/slopcc/as_elf.py dump(): sections with their
                               contents, symbols, relocations)
  tests/slopcc/as/err/NAME.s   wrong inputs: NAME.err is the exact standard error
                               ("FILE" stands for the input path); no object may be left
  GENERATED below              wrong inputs too large to keep (the limits)
  OPTIONS below                the command line

With SLOPAS_TEST_GAS=1 every encode line and every object case is also assembled by
GNU as and compared (as_elf.compare), to recheck the expectations on a new GNU as.
"""

import os
import re
import subprocess
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(os.path.dirname(HERE))
sys.path.insert(0, HERE)
import as_elf  # noqa: E402
import limits  # noqa: E402

BUILD = os.environ.get("BUILD", os.path.join(ROOT, "build"))
# The slopcc, slopas, slopld and sloparc under test: build/bin's, or stage 2's with
# SLOPCC_TOOLS (14m, make slopcc-stage2-suites); their UBSan builds stay build/bin's.
TOOLS_DIR = os.environ.get("SLOPCC_TOOLS") or os.path.join(BUILD, "bin")
CASES = os.path.join(HERE, "as")
SCRATCH = os.path.join(BUILD, "test", "slopas", "cases")
TIMEOUT = limits.limit("slopas-test")
USE_GAS = os.environ.get("SLOPAS_TEST_GAS") == "1"
BINARIES = [os.path.join(TOOLS_DIR, "slopas"), os.path.join(BUILD, "bin", "slopas-ubsan")]

checks = 0
failures = []

USAGE = "usage: slopas [--64] -o out.o file.s\n"

# (arguments with IN for an existing input file and OUT for the output path,
#  exit status, standard error with FILE for the input path)
OPTIONS = [
    ([], 2, "slopas: no input file\n" + USAGE),
    (["IN"], 2, "slopas: no output file (-o)\n" + USAGE),
    (["-o"], 2, "slopas: option requires an argument: -o\n" + USAGE),
    (["-o", "OUT", "-o", "OUT", "IN"], 2, "slopas: more than one output file: OUT\n" + USAGE),
    (["-o", "", "IN"], 2, "slopas: empty output file name\n" + USAGE),
    (["-o", "OUT", "IN", "IN"], 2, "slopas: more than one input file: IN\n" + USAGE),
    (["-o", "OUT", "-"], 2, "slopas: standard input is not read; name a file\n" + USAGE),
    (["-o", "OUT", ""], 2, "slopas: empty input file name\n" + USAGE),
    (["-o", "OUT", "-g", "IN"], 2, "slopas: unknown option: -g\n" + USAGE),
    (["-o", "OUT", "--32", "IN"], 2, "slopas: unknown option: --32\n" + USAGE),
    (["-o", "OUT", "/nonexistent/x.s"], 1,
     "slopas: cannot open /nonexistent/x.s: No such file or directory\n"),
    (["-o", "OUT", "DIR"], 1, "slopas: DIR: not a regular file\n"),
    (["-o", "/nonexistent/x.o", "IN"], 1,
     "slopas: cannot create /nonexistent/x.o: No such file or directory\n"),
    (["--64", "-o", "OUT", "IN"], 0, ""),
    (["IN", "-o", "OUT", "--64"], 0, ""),
]


def check(ok, what, detail=""):
    global checks
    checks += 1
    if not ok:
        failures.append(what)
        print("slopas-test: FAIL: %s" % what)
        if detail:
            print("  " + detail.replace("\n", "\n  "))
    return ok


def run(cmd):
    p = subprocess.run(cmd, stdout=subprocess.PIPE, stderr=subprocess.PIPE,
                       timeout=TIMEOUT)
    return p.returncode, p.stdout.decode("utf-8", "replace"), p.stderr.decode("utf-8", "replace")


def read_obj(path):
    with open(path, "rb") as f:
        return as_elf.Obj(f.read())


def text_of(path):
    o = read_obj(path)
    return next(s.data for s in o.sections if s.name == ".text")


def encode_cases(binary, tag):
    lines = []
    with open(os.path.join(CASES, "encode.txt")) as f:
        for n, line in enumerate(f, 1):
            line = line.split("#", 1)[0].strip() if not line.lstrip().startswith("#") else ""
            if not line:
                continue
            insn, hexbytes = (x.strip() for x in line.split("|"))
            lines.append((n, insn, bytes.fromhex(hexbytes)))
    src = os.path.join(SCRATCH, "encode.s")
    with open(src, "w") as f:
        f.write("".join("\t%s\n" % insn for _, insn, _ in lines))
    obj = os.path.join(SCRATCH, "encode-%s.o" % tag)
    rc, _, err = run([binary, "-o", obj, src])
    if not check(rc == 0 and err == "", "%s: encode.txt assembles" % tag, err):
        return
    got = text_of(obj)
    off = 0
    for n, insn, want in lines:
        check(got[off:off + len(want)] == want, "%s: encode.txt:%d %s" % (tag, n, insn),
              "expected %s, got %s" % (want.hex(" "), got[off:off + len(want)].hex(" ")))
        if got[off:off + len(want)] != want:
            return
        off += len(want)
    check(off == len(got), "%s: encode.txt: %d bytes expected, %d written" % (tag, off, len(got)))
    if USE_GAS and tag == "slopas":
        gobj = os.path.join(SCRATCH, "encode-gas.o")
        rc, _, err = run(["as", "--64", "-o", gobj, src])
        check(rc == 0, "GNU as: encode.txt assembles", err)
        if rc == 0:
            g = text_of(gobj)
            off = 0
            for n, insn, want in lines:
                check(g[off:off + len(want)] == want, "GNU as: encode.txt:%d %s" % (n, insn),
                      "expected %s, GNU as %s" % (want.hex(" "), g[off:off + len(want)].hex(" ")))
                off += len(want)


def table_rows():
    """The rows of slopcc/astab.c, as written."""
    import re
    with open(os.path.join(ROOT, "slopcc", "astab.c")) as f:
        return re.findall(r'\{ "([^"]*)", "([^"]*)", "([^"]*)", "([^"]*)" \}', f.read())


def features_of(path):
    """The GNU_PROPERTY_X86_FEATURE_2_USED value of an object's .note.gnu.property."""
    o = read_obj(path)
    b = next((s.data for s in o.sections if s.name == ".note.gnu.property"), b"")
    if not b:
        return 0
    namesz, descsz = int.from_bytes(b[0:4], "little"), int.from_bytes(b[4:8], "little")
    off = 12 + ((namesz + 3) & ~3)
    while off < 12 + ((namesz + 3) & ~3) + descsz:
        t, sz = int.from_bytes(b[off:off + 4], "little"), int.from_bytes(b[off + 4:off + 8], "little")
        if t == 0xc0010001:
            return int.from_bytes(b[off + 8:off + 8 + sz], "little")
        off += 8 + ((sz + 7) & ~7)
    return 0


def rows_cases(binary, tag):
    """tests/slopcc/as/rows.txt (slopas_rows_gen.py): every row of the table has forms,
    with their bytes; each x87 or xmm row sets its feature bit alone, and the other rows
    together set none."""
    import shlex
    rows, cur = [], None
    with open(os.path.join(CASES, "rows.txt")) as f:
        for n, line in enumerate(f, 1):
            if line.startswith("#= "):
                head, feats = line[3:].rsplit("|", 1)
                cur = (tuple(shlex.split(head)), feats.split(), [])
                rows.append(cur)
            elif line.strip() and not line.startswith("#"):
                insn, hexbytes = (x.strip() for x in line.split("|"))
                cur[2].append((n, insn, bytes.fromhex(hexbytes)))
    table = table_rows()
    check([r[0] for r in rows] == table, "%s: rows.txt has the rows of astab.c, in order" % tag,
          "missing %s" % [r for r in table if r not in [x[0] for x in rows]][:5])
    check(all(r[2] for r in rows), "%s: rows.txt has forms for every row" % tag)
    lines = [x for r in rows for x in r[2]]
    src = os.path.join(SCRATCH, "rows.s")
    with open(src, "w") as f:
        f.write("".join("\t%s\n" % insn for _, insn, _ in lines))
    obj = os.path.join(SCRATCH, "rows-%s.o" % tag)
    rc, _, err = run([binary, "-o", obj, src])
    if not check(rc == 0 and err == "", "%s: rows.txt assembles" % tag, err):
        return
    got = text_of(obj)
    off = 0
    for n, insn, want in lines:
        if not check(got[off:off + len(want)] == want, "%s: rows.txt:%d %s" % (tag, n, insn),
                     "expected %s, got %s" % (want.hex(" "), got[off:off + len(want)].hex(" "))):
            return
        off += len(want)
    check(off == len(got), "%s: rows.txt: %d bytes expected, %d written" % (tag, off, len(got)))
    plain = [insn for r in rows if r[1] == ["x86"] for _, insn, _ in r[2]]
    with open(src, "w") as f:
        f.write("".join("\t%s\n" % insn for insn in plain))
    rc, _, err = run([binary, "-o", obj, src])
    check(rc == 0 and features_of(obj) == 1, "%s: rows.txt: the x86-only rows set no other "
          "feature" % tag, "status %d, features %#x" % (rc, features_of(obj) if rc == 0 else -1))
    for head, feats, forms in rows:
        if feats == ["x86"]:
            continue
        want = 1 | (2 if "x87" in feats else 0) | (8 if "xmm" in feats else 0)
        with open(src, "w") as f:
            f.write("\t%s\n" % forms[0][1])
        rc, _, err = run([binary, "-o", obj, src])
        check(rc == 0 and features_of(obj) == want, "%s: rows.txt:%d %s sets features %#x" %
              (tag, forms[0][0], forms[0][1], want),
              "status %d, features %#x" % (rc, features_of(obj) if rc == 0 else -1))


def obj_cases(binary, tag):
    d = os.path.join(CASES, "obj")
    for name in sorted(f[:-2] for f in os.listdir(d) if f.endswith(".s")):
        src = os.path.join(d, name + ".s")
        obj_case(binary, tag, name, src)
        # `x = y` must give the same object as `.set x, y`
        with open(src) as f:
            text = f.read()
        equ = re.sub(r"\.set\s+([^\s,]+)\s*,", r"\1 =", text)
        if equ != text:
            src = os.path.join(SCRATCH, "obj-%s-equ.s" % name)
            with open(src, "w") as f:
                f.write(equ)
            obj_case(binary, tag, name, src)


def obj_case(binary, tag, name, src):
    shown = "obj/" + os.path.basename(src) if src.startswith(CASES) else "obj/%s.s with =" % name
    obj = os.path.join(SCRATCH, "obj-%s-%s.o" % (name, tag))
    rc, _, err = run([binary, "--64", "-o", obj, src])
    if not check(rc == 0 and err == "", "%s: %s assembles" % (tag, shown), err):
        return
    got = as_elf.dump(read_obj(obj))
    with open(os.path.join(CASES, "obj", name + ".dump")) as f:
        want = f.read()
    check(got == want, "%s: %s gives obj/%s.dump" % (tag, shown, name), diff_text(want, got))
    if USE_GAS and tag == "slopas":
        gobj = os.path.join(SCRATCH, "obj-%s-gas.o" % name)
        rc, _, err = run(["as", "--64", "-o", gobj, src])
        if check(rc == 0, "GNU as: %s" % shown, err):
            d2 = as_elf.compare_files(gobj, obj)
            check(not d2, "GNU as: %s gives the same object" % shown, "\n".join(d2))


def diff_text(want, got):
    w, g = want.splitlines(), got.splitlines()
    for i in range(max(len(w), len(g))):
        a = w[i] if i < len(w) else "<end>"
        b = g[i] if i < len(g) else "<end>"
        if a != b:
            return "line %d: expected %r\n         got      %r" % (i + 1, a, b)
    return ""


def err_cases(binary, tag):
    d = os.path.join(CASES, "err")
    for name in sorted(f[:-2] for f in os.listdir(d) if f.endswith(".s")):
        src = os.path.join(d, name + ".s")
        obj = os.path.join(SCRATCH, "err-%s-%s.o" % (name, tag))
        if os.path.exists(obj):
            os.unlink(obj)
        rc, out, err = run([binary, "-o", obj, src])
        with open(os.path.join(d, name + ".err")) as f:
            want = f.read().replace("FILE", src)
        check(rc == 1 and out == "" and err == want, "%s: err/%s" % (tag, name),
              "status %d\n%s" % (rc, diff_text(want, err)))
        check(not os.path.exists(obj), "%s: err/%s leaves no object" % (tag, name))


# Inputs too large to keep in the repository: (name, text, expected standard error).
GENERATED = [
    # no line limit (D-142 choice 22): only the input limit, 64 MiB
    ("toolarge", "\t.ascii \"" + "a" * (64 * 1024 * 1024 - 9) + "\"\n",
     "slopas: FILE: larger than 67108864 bytes\n"),
    ("sections", "".join("\t.section .s%d,\"a\"\n" % i for i in range(4000)),
     "FILE:3998: error: too many sections (more than 4000)\n"),
    ("pushed", "\t.pushsection .data\n" * 65,
     "FILE:65: error: .pushsection nested too deeply (more than 64 levels)\n"),
    ("bigzero", "\t.zero 200000000\n\t.zero 100000000\n",
     "FILE:2: error: section .text too large (more than 268435456 bytes in all sections)\n"),
    # a message longer than the 1024-byte buffer is cut, and says so
    ("longecho", "\t.byte 1 " + "x" * 3000 + "\n",
     "FILE:1: error: unexpected text: " + "x" * (1023 - 17) +
     "... [cut at 1023 of 3017 bytes]\n"),
]


def generated_cases(binary, tag):
    for name, text, want in GENERATED:
        src = os.path.join(SCRATCH, "gen-%s.s" % name)
        with open(src, "w") as f:
            f.write(text)
        obj = os.path.join(SCRATCH, "gen-%s-%s.o" % (name, tag))
        if os.path.exists(obj):
            os.unlink(obj)
        rc, out, err = run([binary, "-o", obj, src])
        want = want.replace("FILE", src)
        check(rc == 1 and out == "" and err == want, "%s: generated %s" % (tag, name),
              "status %d\n%s" % (rc, diff_text(want, err)))
        check(not os.path.exists(obj), "%s: generated %s leaves no object" % (tag, name))


def bound_cases(binary, tag):
    """Costs that must not grow with the input in a product (README §11 "Limits"): the
    time for relaxing a chain of jumps grows about linearly with its length, and the
    time for switching sections does not depend on how many sections there are.
    Measured as ratios of two runs, so that the machine's speed does not matter."""
    import time

    switches = 200000

    def timed(name, text):
        src = os.path.join(SCRATCH, "bound-%s.s" % name)
        with open(src, "w") as f:
            f.write(text)
        obj = os.path.join(SCRATCH, "bound-%s-%s.o" % (name, tag))
        best = None
        for _ in range(2):
            t = time.monotonic()
            rc, _, err = run([binary, "-o", obj, src])
            t = time.monotonic() - t
            if rc != 0:
                check(False, "%s: bound %s assembles" % (tag, name), err)
                return None
            best = t if best is None else min(best, t)
        return best

    def chain(n):
        """n jumps, each in range only while the next one is short: they grow one per
        pass, from the last to the first (the worst case for jumps that never shrink)."""
        out = []
        for k in range(1, n + 1):
            out.append(".LJ%d: jmp .LT%d\n\t.skip 27, 0x90\n" % (k, k))
            if k > 1:
                out.append(".LT%d:\n" % (k - 1))
            out.append("\t.skip 71, 0x90\n")
        out.append("\t.skip 200, 0x90\n.LT%d:\n\tret\n" % n)
        return "".join(out)

    short = timed("chain-21000", chain(21000))
    long = timed("chain-100000", chain(100000))
    if short is not None and long is not None:
        check(long < 10 * short + 0.5, "%s: relaxing a chain of 100,000 jumps takes at most "
              "about 5 times as long as one of 21,000" % tag,
              "%.2f s against %.2f s" % (long, short))
        text = text_of(os.path.join(SCRATCH, "bound-chain-100000-%s.o" % tag))
        check(len(text) == 100000 * 103 + 201 and
              all(text[k * 103] == 0xe9 for k in range(100000)),
              "%s: every jump of the chain is near" % tag)

    def spans(n):
        """n jumps, each spanning the next two: they grow one per pass, from the last to
        the first, and a growing jump is spanned by jumps that are not its neighbours."""
        out = []
        for k in range(n):
            out.append(".LS%d: jmp .LS%d\n\t.skip 40, 0x90\n" % (k, min(k + 3, n + 1)))
        out.append(".LS%d:\n\t.skip 200, 0x90\n.LS%d:\n\tret\n" % (n, n + 1))
        return "".join(out)

    if timed("spans-20000", spans(20000)) is not None:
        text = text_of(os.path.join(SCRATCH, "bound-spans-20000-%s.o" % tag))
        check(len(text) == 20000 * 45 + 201 and
              all(text[k * 45] == 0xe9 for k in range(20000)),
              "%s: every jump of the spanning chain is near" % tag)

    few = timed("sections-few", "\t.section .s0,\"a\"\n" + "\t.section .s0\n" * switches)
    many = timed("sections-many", "".join("\t.section .s%d,\"a\"\n" % i for i in range(3990)) +
                 "\t.section .s3989\n" * switches)
    if few is not None and many is not None:
        check(many < 3 * few + 0.5, "%s: %d section switches take as long with 3,990 sections "
              "as with one" % (tag, switches), "%.2f s against %.2f s" % (many, few))


def memory_cases(binary, tag):
    """Inputs inside the documented limits that must not reach the memory limit (README
    §11 "Limits"): memory grows with what the input holds, not with the number of
    strings or sections, and a section of the largest allowed size assembles."""
    cases = [
        ("strings", "\t.ascii \"x\"\n" * 20000, {".text": b"x" * 20000}),
        ("flags", "\t.section .x,\"a\"\n\t.byte 7\n" * 20000, {".x": b"\x07" * 20000}),
        # each section refers to its own start through a local label (a section's name
        # is not a symbol, D-142); GNU as relocates that against the section symbol
        ("sections", "".join("\t.section .s%d,\"a\"\n.Ls%d:\n\t.byte %d\n\t.quad .Ls%d\n" %
                             (i, i, i % 256, i) for i in range(3990)), None),
        ("largest", "\t.skip 268435456, 1\n", {".text": 268435456}),
    ]
    for name, text, want in cases:
        src = os.path.join(SCRATCH, "memory-%s.s" % name)
        with open(src, "w") as f:
            f.write(text)
        obj = os.path.join(SCRATCH, "memory-%s-%s.o" % (name, tag))
        rc, _, err = run([binary, "-o", obj, src])
        ok = rc == 0 and err == ""
        detail = "status %d, stderr %r" % (rc, err)
        if ok:
            o = read_obj(obj)
            secs = {s.name: s for s in o.sections}
            if want is None:
                rel = {sec: o.relocs.get(".rela" + sec) for sec in secs}
                ok = all(len(secs[".s%d" % i].data) == 9 and
                         secs[".s%d" % i].data[0] == i % 256 and
                         rel[".s%d" % i] is not None and len(rel[".s%d" % i]) == 1 and
                         o.sym_key(rel[".s%d" % i][0][2]) == "[section .s%d]" % i
                         for i in range(3990))
                detail = "sections .s0 to .s3989 not as written"
            else:
                for sec, w in want.items():
                    got = secs[sec].size if isinstance(w, int) else secs[sec].data
                    if got != w:
                        ok = False
                        detail = "%s: %r" % (sec, got if isinstance(w, int) else got[:32])
        check(ok, "%s: memory %s assembles" % (tag, name), detail)
        if os.path.exists(obj):
            os.unlink(obj)


def longname_cases(binary, tag):
    """Operands as long as a line may be: slopcc writes symbol names of any length
    (README §11 "Limits")."""
    name = "n" * 60000
    src = os.path.join(SCRATCH, "longname.s")
    with open(src, "w") as f:
        f.write("\tmovq %s(%%rip), %%rax\n\tcall %s\n\tleaq %s+8(%%rip), %%rcx\n"
                "\tmovl $%s, %%eax\n" % (name, name, name, name))
    obj = os.path.join(SCRATCH, "longname-%s.o" % tag)
    rc, _, err = run([binary, "-o", obj, src])
    ok = rc == 0 and err == ""
    if ok:
        with open(obj, "rb") as f:
            data = f.read()
        o = as_elf.Obj(data)
        text = next(x.data for x in o.sections if x.name == ".text")
        rela = next(x for x in o.sections if x.name == ".rela.text")
        ok = (text == bytes.fromhex("488b0500000000 e800000000 488d0d00000000 b800000000"
                                    .replace(" ", "")) and
              rela.size == 4 * 24 and (b"\0" + name.encode() + b"\0") in data)
    check(ok, "%s: operands with a 60,000-byte symbol name" % tag,
          "status %d, stderr %r" % (rc, err[:200]))

# The longnames shape of slopcc's run test: a symbol defined, typed, sized, referred to
# from data and called. GNU as 2.47's object for the name NAME, as text (as_elf.dump).
LONG_NAME_TEMPLATE = ("\t.globl\tNAME\n\t.type\tNAME, @function\nNAME:\n\tret\n"
                      "\t.size\tNAME, .-NAME\n\t.data\n\t.quad\tNAME\n\t.text\n\tcall\tNAME\n")
LONG_NAME_DUMP = """section .text PROGBITS AX align=1 entsize=0 size=6
  0000: c3 e8 00 00 00 00
section .data PROGBITS AW align=1 entsize=0 size=8
  0000: 00 00 00 00 00 00 00 00
section .bss NOBITS AW align=1 entsize=0 size=0
section .note.gnu.property NOTE A align=8 entsize=0 size=48
  0000: 04 00 00 00 20 00 00 00 05 00 00 00 47 4e 55 00
  0010: 02 00 01 c0 04 00 00 00 01 00 00 00 00 00 00 00
  0020: 01 00 01 c0 04 00 00 00 01 00 00 00 00 00 00 00
symbol 1: NAME GLOBAL FUNC .text value=0x0 size=1
first global: 1
.rela.data 0x0 R_X86_64_64 NAME+0
.rela.text 0x2 R_X86_64_PLT32 NAME-4
"""


def long_line_cases(binary, tag):
    """Lines of any length up to the input limit (D-142 choice 22, decided 2026-12-13):
    long symbol names (their symbol and string table entries) and every kind of long
    line, compared with what GNU as writes for them."""
    mib = 1024 * 1024

    def assemble(name, text):
        src = os.path.join(SCRATCH, "longline-%s.s" % name)
        with open(src, "w") as f:
            f.write(text)
        obj = os.path.join(SCRATCH, "longline-%s-%s.o" % (name, tag))
        if os.path.exists(obj):
            os.unlink(obj)
        rc, _, err = run([binary, "-o", obj, src])
        ok = rc == 0 and err == ""
        check(ok, "%s: long line %s assembles" % (tag, name), "status %d, stderr %r" %
              (rc, err[:300]))
        if ok and USE_GAS:
            gobj = obj + ".gas.o"
            g = subprocess.run(["as", "--64", "-o", gobj, src], capture_output=True)
            d = as_elf.compare_files(gobj, obj) if g.returncode == 0 else ["GNU as failed"]
            check(not d, "%s: long line %s equals GNU as" % (tag, name), "\n".join(d))
        return obj if ok else None

    # names: the .globl line is 8 bytes longer than the name; 65,535 and 65,537 bytes
    # are the edges of the old limit, 70,008 the line of the longnames run test
    for n in (65527, 65529, 70000, mib):
        name = "f" * n
        obj = assemble("name-%d" % n, LONG_NAME_TEMPLATE.replace("NAME", name))
        if obj:
            with open(obj, "rb") as f:
                data = f.read()
            check(as_elf.dump(as_elf.Obj(data)) == LONG_NAME_DUMP.replace("NAME", name) and
                  data.count(b"\0" + name.encode() + b"\0") == 1,
                  "%s: long line name-%d: symbol, relocations and one string table entry "
                  "as GNU as writes them" % (tag, n))

    k = mib // 4
    kinds = [
        # the edges of the old 65,536-byte limit: the longest line it took and one more
        ("edge-65536", "\t.ascii \"" + "e" * 65526 + "\"\n", b"e" * 65526),
        ("edge-65537", "\t.ascii \"" + "e" * 65527 + "\"\n", b"e" * 65527),
        ("ascii", "\t.ascii \"" + "a" * mib + "\"\n", b"a" * mib),
        ("string", "\t.string \"" + "\\101" * (mib // 4) + "\"\n", b"A" * (mib // 4) + b"\0"),
        ("byte", "\t.byte " + ",".join(str(i % 256) for i in range(k)) + "\n",
         bytes(i % 256 for i in range(k))),
        ("quad", "\t.quad " + ",".join("%d" % (i * 0x10001) for i in range(mib // 16)) + "\n",
         b"".join((i * 0x10001).to_bytes(8, "little") for i in range(mib // 16))),
        ("comment", "\tnop # " + "x" * mib + "\n", b"\x90"),
        ("statements", "\tnop" + "; nop" * (mib // 5) + "\n", b"\x90" * (mib // 5 + 1)),
        ("sum", "\t.long 0" + "+1" * (mib // 2) + "\n", (mib // 2).to_bytes(4, "little")),
    ]
    for name, text, want in kinds:
        obj = assemble(name, text)
        if obj:
            check(text_of(obj) == want, "%s: long line %s gives its bytes" % (tag, name))

    # one line that is the whole input, up to the input limit
    whole = "\t.ascii \"" + "a" * (64 * mib - 10) + "\""
    assert len(whole) == 64 * mib
    obj = assemble("whole-input", whole)
    if obj:
        text = text_of(obj)
        check(len(text) == 64 * mib - 10 and text == b"a" * (64 * mib - 10),
              "%s: one line of 64 MiB gives its bytes" % tag)


def option_cases(binary, tag):
    src = os.path.join(SCRATCH, "options.s")
    with open(src, "w") as f:
        f.write("\tnop\n")
    out = os.path.join(SCRATCH, "options-%s.o" % tag)
    for args, status, want in OPTIONS:
        if os.path.exists(out):
            os.unlink(out)
        argv = [src if a == "IN" else out if a == "OUT" else SCRATCH if a == "DIR" else a
                for a in args]
        rc, so, se = run([binary] + argv)
        w = want.replace("IN", src).replace("OUT", out).replace("DIR", SCRATCH)
        check(rc == status and so == "" and se == w, "%s: options %s" % (tag, " ".join(args)),
              "status %d, stderr %r (expected %d, %r)" % (rc, se, status, w))
        if status == 0:
            check(os.path.exists(out) and text_of(out) == b"\x90",
                  "%s: options %s writes the object" % (tag, " ".join(args)))


def output_cases(binary, tag):
    """The output file (README §11): -o naming the input (by name, hard link or symbolic
    link) is refused before anything is written; nothing is written, truncated or removed
    on an error found before writing starts, so a stale object stays; only a regular file
    is written; a new file has mode 0666 less the umask, an existing one keeps its mode;
    on a failed write slopas removes the file only if it created it in this run."""
    import resource
    import signal
    import stat as st

    d = os.path.join(SCRATCH, "output-%s" % tag)
    if os.path.isdir(d):
        for f in os.listdir(d):
            os.unlink(os.path.join(d, f))
    else:
        os.makedirs(d)
    src = os.path.join(d, "in.s")
    body = "\tnop\n"
    with open(src, "w") as f:
        f.write(body)
    hard = os.path.join(d, "hard.s")
    soft = os.path.join(d, "soft.s")
    os.link(src, hard)
    os.symlink("in.s", soft)

    def go(args, **kw):
        with open(src, "w") as f:  # in place: the hard link keeps naming it
            f.write(body)
        try:
            p = subprocess.run([binary] + args, stdout=subprocess.PIPE, stderr=subprocess.PIPE,
                               timeout=20, **kw)
        except subprocess.TimeoutExpired:
            return -1, "(no exit within 20 s)"
        return p.returncode, p.stderr.decode("utf-8", "replace")

    def content(path):
        with open(path, "rb") as f:
            return f.read()

    for out in (src, hard, soft):
        rc, err = go(["-o", out, src])
        check(rc == 1 and err == "slopas: cannot write %s: it is the input %s\n" % (out, src)
              and content(src) == body.encode() and os.path.islink(soft),
              "%s: -o %s naming the input is refused" % (tag, os.path.basename(out)),
              "status %d, stderr %r" % (rc, err))
    rc, err = go(["-o", src, soft])
    check(rc == 1 and err == "slopas: cannot write %s: it is the input %s\n" % (src, soft) and
          content(src) == body.encode(), "%s: input through a symbolic link to -o" % tag,
          "status %d, stderr %r" % (rc, err))

    bad = os.path.join(d, "bad.s")
    with open(bad, "w") as f:
        f.write("\tnop\n\tbogus\n")
    stale = os.path.join(d, "stale.o")
    with open(stale, "w") as f:
        f.write("stale")
    rc, err = go(["-o", stale, bad])
    check(rc == 1 and content(stale) == b"stale", "%s: a failed run leaves a stale object" % tag,
          "status %d, stderr %r" % (rc, err))

    fifo = os.path.join(d, "fifo")
    os.mkfifo(fifo)
    rc, err = go(["-o", fifo, src])
    check(rc == 1 and err == "slopas: cannot write %s: not a regular file\n" % fifo and
          st.S_ISFIFO(os.lstat(fifo).st_mode), "%s: -o a FIFO is refused and kept" % tag,
          "status %d, stderr %r" % (rc, err))
    sub = os.path.join(d, "dir")
    os.mkdir(sub)
    rc, err = go(["-o", sub, src])
    check(rc == 1 and err == "slopas: cannot write %s: Is a directory\n" % sub and
          os.path.isdir(sub), "%s: -o a directory is refused and kept" % tag,
          "status %d, stderr %r" % (rc, err))
    os.rmdir(sub)

    for mask, mode in ((0o022, 0o644), (0o000, 0o666), (0o077, 0o600)):
        new = os.path.join(d, "mode.o")
        if os.path.exists(new):
            os.unlink(new)
        rc, err = go(["-o", new, src], preexec_fn=lambda m=mask: os.umask(m))
        got = st.S_IMODE(os.stat(new).st_mode) if os.path.exists(new) else -1
        check(rc == 0 and got == mode,
              "%s: a new object has mode %o under umask %03o" % (tag, mode, mask),
              "status %d, stderr %r, mode %o" % (rc, err, got))
    with open(new, "w") as f:
        f.write("old")
    os.chmod(new, 0o640)
    rc, err = go(["-o", new, src])
    check(rc == 0 and st.S_IMODE(os.stat(new).st_mode) == 0o640 and text_of(new) == b"\x90",
          "%s: an existing object keeps its mode" % tag, "status %d, stderr %r" % (rc, err))

    def small_files():
        signal.signal(signal.SIGXFSZ, signal.SIG_IGN)
        resource.setrlimit(resource.RLIMIT_FSIZE, (64, 64))

    os.unlink(new)
    rc, err = go(["-o", new, src], preexec_fn=small_files)
    check(rc == 1 and err == "slopas: cannot write %s: File too large\n" % new and
          not os.path.exists(new), "%s: a file created in the run is removed when writing "
          "fails" % tag, "status %d, stderr %r" % (rc, err))
    with open(new, "w") as f:
        f.write("old")
    rc, err = go(["-o", new, src], preexec_fn=small_files)
    check(rc == 1 and err == "slopas: cannot write %s: File too large (the partly written "
          "file is left)\n" % new and os.path.exists(new),
          "%s: an existing file is not removed when writing fails" % tag,
          "status %d, stderr %r" % (rc, err))


def main():
    os.makedirs(SCRATCH, exist_ok=True)
    for binary in BINARIES:
        tag = os.path.basename(binary)
        encode_cases(binary, tag)
        rows_cases(binary, tag)
        obj_cases(binary, tag)
        err_cases(binary, tag)
        generated_cases(binary, tag)
        bound_cases(binary, tag)
        memory_cases(binary, tag)
        longname_cases(binary, tag)
        long_line_cases(binary, tag)
        option_cases(binary, tag)
        output_cases(binary, tag)
    print("slopas-test: %d checks, %d failures" % (checks, len(failures)))
    if failures:
        print("slopas-test: FAIL")
        return 1
    print("slopas-test: PASS")
    return 0


if __name__ == "__main__":
    sys.exit(main())
