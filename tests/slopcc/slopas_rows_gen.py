#!/usr/bin/env python3
"""Writes tests/slopcc/as/rows.txt: instances of every row of slopcc/astab.c with the
bytes and the .note.gnu.property features GNU as gives them (docs/slopcc/README.md §11).

Run by hand after the table changes, on a host with GNU as and gcc (the build container):
    BUILD=build python3 tests/slopcc/slopas_rows_gen.py
It builds a copy of slopas that reports the row each instruction used (on standard error;
the copy lives in $BUILD/test/slopas/rowgen and is not installed), tries operand forms for
every row and size, and keeps those that the row encodes and on which slopas and GNU as
agree. A row without such a form, or a form on which they disagree, is reported and the
file is not written. slopas-test then checks the stored bytes and features without GNU as.
"""
import itertools, json, os, re, shutil, subprocess, sys
ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
BUILD = os.path.abspath(os.environ.get("BUILD", os.path.join(ROOT, "build")))
T = os.path.join(BUILD, "test", "slopas", "rowgen")
CFLAGS = ("-std=c17 -O2 -ffreestanding -fno-builtin -nostdinc -Isloplibc/include "
          "-Isloplibc/arch/x86_64 -Islopinit -Isloplogd -fno-stack-protector -fno-pie "
          "-fno-asynchronous-unwind-tables -U_FORTIFY_SOURCE -Wall -Wextra").split()
os.chdir(ROOT)
sys.path.insert(0, os.path.join(ROOT, "tests", "slopcc"))
import as_elf

def build():
    shutil.rmtree(T, ignore_errors=True)
    shutil.copytree("slopcc", T)
    src = open(T + "/asinsn.c").read()
    a = "        if (!row_matches(c, ops, nops, suffix, &size, nosize))\n            continue;\n"
    assert a in src
    src = src.replace(a, a + '        fprintf(stderr, "ROW %d\\n", i);\n')
    open(T + "/asinsn.c", "w").write(src)
    objs = []
    for s in ["asmain", "arena", "asutil", "assym", "asexpr", "asparse", "asdir", "astab", "asinsn", "asopnd", "aslayout", "asobj"]:
        o = "%s/%s.o" % (T, s)
        subprocess.check_call(["gcc"] + CFLAGS + ["-Werror", "-I" + T, "-c", "-o", o,
                               "%s/%s.c" % (T, s)])
        objs.append(o)
    subprocess.check_call(["gcc", "-static", "-no-pie", "-nostdlib", "-nostartfiles",
                           "-nodefaultlibs", "-o", T + "/slopas"] + objs +
                          [BUILD + "/obj/sloplibc/arch/x86_64/start.o", BUILD + "/lib/libsloplibc.a"])

def rows():
    r = []
    for m in re.finditer(r'\{ "([^"]*)", "([^"]*)", "([^"]*)", "([^"]*)" \}', open("slopcc/astab.c").read()):
        r.append(m.groups())
    return r

REG = {1: ["%cl", "%r9b", "%sil", "%bh"], 2: ["%cx", "%r9w"], 4: ["%ecx", "%r9d"], 8: ["%rcx", "%r9"]}
ACC = {1: "%al", 2: "%ax", 4: "%eax", 8: "%rax"}
MEM = ["(%rax)", "0x12(%r12,%r9,8)", "-0x1234(%rip)"]
CC = ["o", "no", "b", "c", "nae", "nb", "nc", "ae", "e", "z", "ne", "nz", "be", "na", "a", "nbe",
      "s", "ns", "p", "pe", "np", "po", "l", "nge", "ge", "nl", "le", "ng", "g", "nle"]

def cands(cls, s):
    fixed = {"r8": 1, "r16": 2, "r32": 4, "r64": 8, "rm8": 1, "rm16": 2, "rm32": 4, "rm64": 8}
    if cls in fixed:
        z = fixed[cls]
        return REG[z] + (MEM if cls.startswith("rm") else [])
    if cls == "r": return REG.get(s, REG[8])
    if cls == "rm": return REG.get(s, REG[8]) + MEM
    if cls == "m": return MEM
    if cls == "a": return [ACC.get(s, "%rax")]
    if cls == "cl": return ["%cl"]
    if cls == "ax": return ["%ax"]
    if cls == "1": return ["$1"]
    if cls == "3": return ["$3"]
    if cls == "i": return {1: ["$0x12"], 2: ["$0x1234", "$0x12"]}.get(s, ["$0x12345678", "$-0x12345678", "$0x12"])
    if cls == "i8s": return ["$-2", "$0x7f"]
    if cls == "i8": return ["$3", "$0xff", "$-2"]
    if cls == "u8": return ["$3", "$0xff"]
    if cls == "i64": return ["$0x123456789abcdef0", "$1"]
    if cls == "x": return ["%xmm1", "%xmm9"]
    if cls == "xm": return ["%xmm2", "%xmm10"] + MEM
    if cls == "st0": return ["%st", "%st(0)"]
    if cls == "sti": return ["%st(3)", "%st(0)"]
    if cls == "rel": return [".+0x10", ".+0x200"]
    if cls == "*rm64": return ["*%rax", "*%r11", "*(%rax)", "*0x12(%r12,%r9,8)"]
    raise SystemExit("class " + cls)

def mnemonics(name, sizes):
    out = []
    sz = [c for c in sizes if c in "bwlq"]
    ccs = CC if "c" in sizes else [""]
    for cc in ccs:
        base = name + cc
        for c in sz:
            out.append((base + c, {"b": 1, "w": 2, "l": 4, "q": 8}[c]))
        out.append((base, sz and {"b": 1, "w": 2, "l": 4, "q": 8}[sz[-1]] or 0))
        if len(sz) > 1:
            for c in sz[:-1]:
                out.append((base, {"b": 1, "w": 2, "l": 4, "q": 8}[c]))
    return out

def text_and_note(path):
    o = as_elf.Obj(open(path, "rb").read())
    t = n = b""
    for s in o.sections:
        if s.name == ".text": t = s.data
        if s.name == ".note.gnu.property": n = s.data
    return t.hex(), n.hex()

FEATURE_X87, FEATURE_XMM = 2, 8


def features(note_hex):
    """The GNU_PROPERTY_X86_FEATURE_2_USED value of a .note.gnu.property section."""
    b = bytes.fromhex(note_hex)
    if not b:
        return 0
    namesz, descsz = int.from_bytes(b[0:4], "little"), int.from_bytes(b[4:8], "little")
    off = 12 + ((namesz + 3) & ~3)
    end = off + descsz
    while off < end:
        t, sz = int.from_bytes(b[off:off + 4], "little"), int.from_bytes(b[off + 4:off + 8], "little")
        if t == 0xc0010001:
            return int.from_bytes(b[off + 8:off + 8 + sz], "little")
        off += 8 + ((sz + 7) & ~7)
    return 0


def pick(cases):
    """Up to three forms per mnemonic: the first, one with memory, one with an extended
    register, when the earlier ones do not already have them."""
    out = []
    for c in cases:
        ops = c["insn"].split(" ", 1)[1] if " " in c["insn"] else ""
        mem = "(" in ops
        ext = re.search(r"%r(9|1[0-5])|%xmm(9|1[0-5])|%sil|%bh", ops) is not None
        if not out or (mem and not any("(" in o["insn"] for o in out)) or \
                (ext and not any(re.search(r"%r(9|1[0-5])|%xmm(9|1[0-5])|%sil|%bh", o["insn"])
                                 for o in out)):
            out.append(c)
        if len(out) == 3:
            break
    return out


def main():
    build()
    R = rows()
    by_row = {}
    bad = []
    seen = set()
    for idx, (name, sizes, ops, enc) in enumerate(R):
        classes = ops.split(",") if ops else []
        for mn, s in mnemonics(name, sizes):
            lists = [cands(c, s) for c in classes]
            for combo in itertools.islice(itertools.product(*lists), 40):
                insn = mn + (" " + ", ".join(combo) if combo else "")
                if insn in seen:
                    continue
                seen.add(insn)
                src = os.path.join(T, "g.s")
                with open(src, "w") as f:
                    f.write("\t" + insn + "\n")
                p = subprocess.run([T + "/slopas", "-o", T + "/s.o", src], capture_output=True,
                                   text=True)
                hit = [int(l.split()[1]) for l in p.stderr.splitlines() if l.startswith("ROW ")]
                g = subprocess.run(["as", "--64", "-o", T + "/g.o", src], capture_output=True,
                                   text=True)
                if p.returncode != 0 or g.returncode != 0 or g.stderr.strip() or not hit:
                    if p.returncode == 0 and (g.returncode != 0 or g.stderr.strip()):
                        bad.append("%s: slopas accepts it, GNU as: %s" % (insn, g.stderr.strip()))
                    continue
                gh, gn = text_and_note(T + "/g.o")
                sh, sn = text_and_note(T + "/s.o")
                if gh != sh or features(gn) != features(sn):
                    bad.append("%s: GNU as %s %x, slopas %s %x" % (insn, gh, features(gn), sh,
                                                               features(sn)))
                    continue
                by_row.setdefault(hit[-1], {}).setdefault(mn, []).append(
                    dict(insn=insn, hex=gh, feat=features(gn)))
    for idx in range(len(R)):
        if idx not in by_row:
            bad.append("row %d %s: no form found" % (idx, " ".join(R[idx])))
    if bad:
        print("\n".join(bad))
        sys.exit(1)
    lines = ["# slopas: instances of every row of slopcc/astab.c, written by",
             "# tests/slopcc/slopas_rows_gen.py from GNU as 2.47 (do not edit by hand; rerun it",
             "# after changing the table). \"#= ROW\" lines give the row as written in astab.c and",
             "# the .note.gnu.property features GNU as sets for it (x86, x87, xmm); the lines",
             "# under them are instances the row encodes, with their bytes."]
    for idx, (name, sizes, ops, enc) in enumerate(R):
        forms = [c for mn in by_row[idx] for c in pick(by_row[idx][mn])]
        feats = {c["feat"] for c in forms}
        if len(feats) != 1:
            print("row %d: GNU as sets different features for its forms" % idx)
            sys.exit(1)
        f = feats.pop()
        tag = "x86" + (" x87" if f & FEATURE_X87 else "") + (" xmm" if f & FEATURE_XMM else "")
        lines.append("")
        lines.append('#= "%s" "%s" "%s" "%s" | %s' % (name, sizes, ops, enc, tag))
        for c in forms:
            h = " ".join(c["hex"][i:i + 2] for i in range(0, len(c["hex"]), 2))
            lines.append("%-40s | %s" % (c["insn"], h))
    with open(os.path.join(ROOT, "tests", "slopcc", "as", "rows.txt"), "w") as f:
        f.write("\n".join(lines) + "\n")
    print("rows.txt: %d rows, %d forms" % (len(R), sum(1 for l in lines if "|" in l and not l.startswith("#"))))


main()
