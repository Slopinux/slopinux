#!/usr/bin/env python3
"""Grammar-directed programs for slopas, compared with GNU as (make slopas-fuzz;
docs/slopcc/README.md §11).

  slopas_fuzz_gas.py COUNT

COUNT valid assembler programs are generated (fixed seed) from slopas's own
instruction table (slopcc/astab.c, read as text): every row is used in turn, with
operands of its classes in every size the row allows -- registers including the ones
that need REX (r8-r15, spl-dil, xmm8-xmm15), memory in every addressing form (base,
base+disp8, base+disp32, rsp/r12 and rbp/r13 bases, base+index*scale, index*scale
without base, absolute, RIP-relative, symbolic displacements, with the %fs override and
with @tpoff), `lock` where the instruction allows it, @gottpoff loads, immediates at the
edges of every size class and symbolic ones -- mixed with labels, local and numeric
labels, jumps over random distances (relaxation), calls, alignment with and without
fill and maximum skip, data directives with symbols and label differences, several
sections (thread-local ones too, and mergeable ones that end inside an entry), .set (also
written with `=`) with and without an offset, .comm, .local, .globl, .weak, visibility and
comments after statements.

Each program is assembled by GNU as and by slopas; the objects must match
(tests/slopcc/as_elf.py). The report gives the table rows and addressing forms the
programs used (every row and form must be reached), and the bytes compared.
"""

import os
import random
import re
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(os.path.dirname(HERE))
sys.path.insert(0, HERE)
import as_elf  # noqa: E402
import as_run  # noqa: E402

BUILD = os.environ.get("BUILD", os.path.join(ROOT, "build"))
# The slopcc, slopas, slopld and sloparc under test: build/bin's, or stage 2's with
# SLOPCC_TOOLS (14m, make slopcc-stage2-suites); their UBSan builds stay build/bin's.
TOOLS_DIR = os.environ.get("SLOPCC_TOOLS") or os.path.join(BUILD, "bin")
SLOPAS = os.path.join(TOOLS_DIR, "slopas")
AS = os.environ.get("AS", "as")
WORK = os.path.join(BUILD, "test", "slopas", "fuzz-gas")
SEED = 14142

ROWS = re.findall(r'\{ "([a-z0-9]+)", "([a-zA-Z]*)", "([^"]*)", "([^"]*)" \}',
                  open(os.path.join(ROOT, "slopcc", "astab.c")).read())

R64 = ["%rax", "%rcx", "%rdx", "%rbx", "%rsp", "%rbp", "%rsi", "%rdi"] + \
      ["%%r%d" % i for i in range(8, 16)]
R32 = ["%eax", "%ecx", "%edx", "%ebx", "%esp", "%ebp", "%esi", "%edi"] + \
      ["%%r%dd" % i for i in range(8, 16)]
R16 = ["%ax", "%cx", "%dx", "%bx", "%sp", "%bp", "%si", "%di"] + \
      ["%%r%dw" % i for i in range(8, 16)]
R8 = ["%al", "%cl", "%dl", "%bl", "%spl", "%bpl", "%sil", "%dil"] + \
     ["%%r%db" % i for i in range(8, 16)]
REGS = {"b": R8, "w": R16, "l": R32, "q": R64}
ACC = {"b": "%al", "w": "%ax", "l": "%eax", "q": "%rax"}
XMM = ["%%xmm%d" % i for i in range(16)]
BASES = R64
INDEXES = [r for r in R64 if r != "%rsp"]
CC = ["o", "no", "b", "c", "nae", "nb", "nc", "ae", "e", "z", "ne", "nz", "be", "na", "a",
      "nbe", "s", "ns", "p", "pe", "np", "po", "l", "nge", "ge", "nl", "le", "ng", "g", "nle"]
IMM = {"b": (-128, 255), "w": (-32768, 65535), "l": (-2 ** 31, 2 ** 32 - 1),
       "q": (-2 ** 31, 2 ** 31 - 1)}


TLS = ["tloc", "tglob", "text", "tweak", "talias", ".Lt0", "tloc4", ".Ltg4", ".Ltext8"]
# what `lock` may precede when the destination is memory (SDM, "LOCK")
LOCK = ["adc", "add", "and", "btc", "btr", "bts", "cmpxchg", "dec", "inc", "neg", "not",
        "or", "sbb", "sub", "xadd", "xchg", "xor"]


class Gen:
    def __init__(self, rnd):
        self.r = rnd
        self.forms = set()
        self.rows = set()
        self.lines = []
        self.nlabel = 0
        self.long_names = 0
        self.long_lines = 0
        self.lea = None  # the size of the lea being written (no %fs; @tpoff only with q)

    def edge(self, lo, hi):
        r = self.r
        cands = [lo, hi, 0, 1, -1, 127, 128, -128, -129, 255, 256, 32767, 32768, -32769,
                 65535, 2 ** 31 - 1, -2 ** 31]
        if r.random() < 0.6:
            v = r.choice(cands)
        else:
            v = r.randint(lo, hi)
        return max(lo, min(hi, v))

    def sym(self):
        return self.r.choice(["ext", "ext2", "gfun", "lfun", "gobj", "wk", "lcs1", ".Lext8"])

    def disp_expr(self):
        r = self.r
        k = r.randrange(5)
        if k == 0:
            return self.sym()
        if k == 1:
            return "%s%+d" % (self.sym(), r.randint(-64, 64) or 1)
        if k == 2:
            return ".Ld%d" % r.randrange(3)
        return None

    def tpoff(self):
        self.forms.add("tpoff")
        return "%s@tpoff%s" % (self.r.choice(TLS), self.r.choice(["", "", "+4", "-129"]))

    def fs_mem(self):
        """A thread-local access: %fs: with an absolute address or registers."""
        r = self.r
        self.forms.add("fs")
        d = r.choice(["0", str(r.randint(-200, 200)), self.tpoff()])
        k = r.randrange(4)
        if k == 0:
            return "%%fs:%s(%s)" % (d, r.choice(BASES))
        if k == 1:
            return "%%fs:%s(%s,%s,%d)" % (d, r.choice(BASES), r.choice(INDEXES),
                                          r.choice([1, 2, 4, 8]))
        return "%fs:" + d

    def mem(self):
        r = self.r
        if self.lea is None and r.random() < 0.1:
            return self.fs_mem()
        if self.lea in (None, "q") and r.random() < 0.03:
            return "%s(%s)" % (self.tpoff(), r.choice(BASES))
        k = r.randrange(10)
        if k == 0:
            self.forms.add("rip")
            target = r.choice([self.sym(), ".Ld0", ".Ld1+8", ".LCs", ".LCs+1", "gobj+4",
                               str(r.randint(-100, 100))])
            return "%s(%%rip)" % target
        if k == 1:
            self.forms.add("absolute")
            return r.choice([str(r.randint(0, 2 ** 31 - 1)), self.sym(), "gobj+16"])
        if k == 2:
            self.forms.add("index-no-base")
            d = r.choice(["", str(r.randint(-2 ** 31, 2 ** 31 - 1)), self.sym() + "+8"])
            return "%s(,%s,%d)" % (d, r.choice(INDEXES), r.choice([1, 2, 4, 8]))
        base = r.choice(BASES)
        if base in ("%rsp", "%r12"):
            self.forms.add("base-rsp-r12")
        if base in ("%rbp", "%r13"):
            self.forms.add("base-rbp-r13")
        idx = ""
        if r.random() < 0.4:
            self.forms.add("base-index")
            idx = ",%s" % r.choice(INDEXES)
            if r.random() < 0.7:
                idx += ",%d" % r.choice([1, 2, 4, 8])
        dk = r.randrange(5)
        if dk == 0:
            self.forms.add("base")
            d = ""
        elif dk == 1:
            self.forms.add("disp8")
            d = str(r.choice([-128, 127, -1, 8, r.randint(-128, 127)]))
        elif dk == 2:
            self.forms.add("disp32")
            d = str(r.choice([-129, 128, 2 ** 31 - 1, -2 ** 31, r.randint(-2 ** 31, 2 ** 31 - 1)]))
        else:
            self.forms.add("disp-symbol")
            d = self.disp_expr() or "0"
        return "%s(%s%s)" % (d, base, idx)

    def imm(self, size, kind):
        r = self.r
        if kind == "i8s":
            return "$%d" % self.edge(-128, 127)
        if kind in ("i8", "u8"):
            return "$%d" % self.edge(0, 255)
        if kind == "i64":
            return "$%d" % r.choice([2 ** 31, -2 ** 31 - 1, 2 ** 63 - 1, -2 ** 63,
                                     r.randint(2 ** 32, 2 ** 62)])
        lo, hi = IMM[size]
        if size == "q" and r.random() < 0.03:
            return "$" + self.tpoff()
        if size in "lq" and r.random() < 0.15:
            self.forms.add("imm-symbol")
            return "$" + r.choice([self.sym(), "gobj+4", ".Ld0", ".Lb0-.La0", ".LCs"])
        if r.random() < 0.1:
            self.forms.add("imm-L")
            return "$%dL" % self.edge(lo, hi)
        return "$%d" % self.edge(lo, hi)

    def operand(self, cls, size):
        r = self.r
        if cls in ("r", "rm", "a") and size is None:
            size = "q"
        if cls == "r":
            return r.choice(REGS[size])
        if cls == "a":
            return ACC[size]
        if cls == "rm":
            if r.random() < 0.5:
                self.forms.add("register")
                return r.choice(REGS[size])
            return self.mem()
        if cls == "m":
            return self.mem()
        m = re.match(r"^(rm|r)(8|16|32|64)$", cls)
        if m:
            sz = {"8": "b", "16": "w", "32": "l", "64": "q"}[m.group(2)]
            if m.group(1) == "rm" and r.random() < 0.5:
                return self.mem()
            return r.choice(REGS[sz])
        if cls == "cl":
            return "%cl"
        if cls == "ax":
            return "%ax"
        if cls in ("1", "3"):
            return "$" + cls
        if cls in ("i", "i8s", "i8", "u8", "i64"):
            return self.imm(size or "l", cls)
        if cls == "x":
            return r.choice(XMM)
        if cls == "xm":
            return r.choice(XMM) if r.random() < 0.5 else self.mem()
        if cls == "st0":
            return r.choice(["%st", "%st(0)"])
        if cls == "sti":
            return "%%st(%d)" % r.randrange(8)
        if cls == "*rm64":
            return "*" + (r.choice(R64) if r.random() < 0.5 else self.mem())
        raise ValueError(cls)

    def instruction(self, k):
        r = self.r
        name, sizes, ops, enc = ROWS[k]
        size = None
        mn = name
        letters = [c for c in sizes if c in "bwlq"]
        if "c" in sizes:
            mn += r.choice(CC)
        if letters:
            size = r.choice(letters)
            if "D" in sizes:
                if r.random() < 0.5 or size != "q":
                    mn += size
            else:
                mn += size
        classes = [c for c in ops.split(",") if c]
        if classes == ["rel"]:
            return None  # jumps and calls are made by jumps()
        self.lea = size if name == "lea" else None
        operands = [self.operand(c, size) for c in classes]
        self.lea = None
        if name in LOCK and r.random() < 0.5 and \
                ("%" not in operands[-1][:1] or operands[-1].startswith("%fs:")):
            self.forms.add("lock")
            mn = "lock " + mn
        if name in ("movs", "stos") and r.random() < 0.5:
            mn = "rep " + mn
        self.rows.add(k)
        return "\t%s\t%s" % (mn, ", ".join(operands)) if operands else "\t" + mn

    def label(self):
        self.nlabel += 1
        return ".L%d" % self.nlabel

    def program(self, first_row):
        r = self.r
        out = ["\t.file\t\"fuzz.c\""] if r.random() < 0.5 else []
        out += ["\t.text", "\t.globl\tgfun", "\t.weak\twk", ".La0:", "\tnop", ".Lb0:"]
        nlab = 0
        labels = []
        k = first_row
        n = r.randint(20, 70)
        for i in range(n):
            c = r.randrange(20)
            if c < 11:
                line = None
                while line is None:
                    line = self.instruction(k % len(ROWS))
                    k += 1
                    if line is None:
                        continue
                out.append(line)
            elif c < 13:
                nlab += 1
                out.append(".Lj%d:" % nlab)
                labels.append(nlab)
            elif c == 13:
                target = r.choice(["ext", "gfun", "lfun", "wk", ".Lcold", "1f", "1b"] +
                                  [".Lj%d" % (r.randint(1, nlab + 3))] * 4)
                if target == "1b":
                    out.append("1:")
                if target.startswith(".Lj") and int(target[3:]) > nlab + 3:
                    target = ".Lj%d" % (nlab + 1)
                kind = r.choice(["jmp", "call", "j" + r.choice(CC)])
                if kind == "call" and target in ("1f", "1b") or target.startswith(".Lj"):
                    kind = "jmp" if kind == "call" else kind
                out.append("\t%s\t%s" % (kind, target))
                if target == "1f":
                    out.append("\tnop")
                    out.append("1:")
            elif c == 14:
                out.append("\t.zero\t%d" % r.choice([1, 50, 100, 120, 125, 126, 127, 130, 200]))
            elif c == 15:
                p2 = r.choice([1, 2, 3, 4, 5, 6, 7, 7, 8, 9])
                form = r.randrange(5)
                if form == 0:
                    out.append("\t.p2align %d" % p2)
                elif form == 1:
                    out.append("\t.p2align %d,,%d" % (p2, r.randint(1, 2 ** p2)))
                elif form == 2:
                    out.append("\t.p2align %d,0x90" % p2)
                elif form == 3:
                    out.append("\t.balign %d,0xcc" % (2 ** p2))
                else:
                    out.append("\t.align %d" % (2 ** p2))
            elif c == 16:
                out.append("\t.byte\t%d" % r.randint(-128, 255))
            elif c == 17:
                out.append("\t.long\t.Lb0-.La0")
            else:
                if r.random() < 0.2:
                    self.forms.add("gottpoff")
                    out.append("\t%s\t%s@gottpoff%s(%%rip), %s" % (
                        r.choice(["movq", "addq", "mov"]), r.choice(TLS),
                        r.choice(["", "+8"]), r.choice(R64)))
                    continue
                out.append("\t" + r.choice(["movl\t$.Lb0-.La0, %eax", "addq\t$.Lb0-.La0, %rax",
                                             "leaq\t.Lb0-.La0(%rax), %rcx",
                                             "pushq\t$.Lb0-.La0", "imulq\t$.Lb0-.La0, %rcx, %rdx"]))
        for j in range(nlab + 1, nlab + 4):
            out.append(".Lj%d:" % j)
            out.append("\tnop")
        # lines of any length (D-142 choice 22): a long symbol name, a long data line
        if r.random() < 0.03:
            self.long_names += 1
            ln = "l" + r.choice("nqz_") * r.randint(65530, 300000)
            out += ["\t.globl\t" + ln, "\t.type\t%s, @function" % ln, ln + ":", "\tnop",
                    "\tcall\t" + ln, "\tleaq\t%s+8(%%rip), %%rax" % ln, "\tret",
                    "\t.size\t%s, .-%s" % (ln, ln)]
        if r.random() < 0.03:
            k = r.randrange(4)
            n = r.randint(70000, 200000)
            if k == 0:
                line = "\t.byte\t" + ",".join(str(r.randint(-128, 255)) for _ in range(n // 2))
            elif k == 1:
                line = ("\t.ascii\t\"" + "".join(r.choice("abc\\101 ") for _ in range(n))
                        .replace("\\", "\\\\") + "\"")
            elif k == 2:
                line = "\t.quad\t" + ",".join(r.choice(["gfun", ".Lb0-.La0", "ext+8",
                                                         str(r.randint(0, 2 ** 40))])
                                               for _ in range(n // 4))
            else:
                line = "\tnop" + "; nop" * (n // 10) + " # " + "c" * n
            out.append(line)
            if len(line) > 65535:
                self.long_lines += 1
        out += ["lfun:", "gfun:", "\tret", "wk:", "\tret", "\t.size\tgfun, .-gfun",
                "\t.type\tgfun, @function"]
        # data
        out += ["\t.section\t.rodata.str1.1,\"aMS\",@progbits,1", ".LCs:", "\t.string\t\"%s\"" %
                r.choice(["abc", "x\\ty\\n", "\\101\\0z", ""]),
                "\t.section\t.rodata", ".Ld0:", "\t.quad\t%s" % r.choice(["ext+8", "gfun", ".LCs",
                                                                        ".LCs+1", "gobj", ".Ld1"]),
                ".Ld1:", "\t.long\t%s" % r.choice(["ext", ".Ld1-.Ld0", "7"]),
                ".Ld2:", "\t.uleb128\t%d" % r.randint(0, 2 ** 40),
                "\t.sleb128\t%d" % r.randint(-2 ** 40, 2 ** 40),
                "\t.data", "\t.p2align 3", "\t.globl\tgobj", "\t.type\tgobj, @object",
                "\t.size\tgobj, 24", "gobj:", "\t.quad\t.Ld0, lfun, 1", "\t.value\t%d" %
                r.randint(-32768, 65535), "\t.zero\t6",
                "\t.local\tlcm", "\t.comm\tlcm,%d,%d" % (r.randint(1, 64), 2 ** r.randrange(6)),
                "\t.comm\tgcm,%d,%d" % (r.randint(1, 64), 2 ** r.randrange(6)),
                "\t.set\tal1, gobj", "\t.set\tal2, lfun",
                "\t.section\t.tbss,\"awT\",@nobits", "\t.align\t%d" % 2 ** r.randrange(6),
                "tloc:", "\t.zero\t%d" % r.randint(1, 40), ".Lt0:", "\t.zero\t4",
                "\t.section\t.tdata,\"awT\",@progbits", "\t.globl\ttglob",
                "\t.type\ttglob, @%s" % r.choice(["object", "notype"]), "tglob:",
                "\t.quad\text", "\t.size\ttglob, 8", "\t.weak\ttweak", "tweak:", "\t.byte\t1",
                "\t.set\ttalias, tglob", "\t.set\ttloc4, tloc+4", "\t.set\t.Ltg4, tglob+4",
                "\t.set\t.Ltext8, text+8", "\t.set\tlcs1, .LCs+1", "\t.set\t.Lext8, ext2+8",
                "\t.pushsection\t.rodata", "\t.quad\t%s@dtpoff, 1" % r.choice(TLS),
                "\t.popsection", "\t.byte\t2",
                "\t.section\t.text.unlikely,\"ax\",@progbits", ".Lcold:", "\tud2",
                "\tjmp\t.Lj1", "\t.section\t.note.GNU-stack,\"\",@progbits"]
        if r.random() < 0.3:
            out.insert(3, "\t.hidden\tgfun")
        # undefined .weak names that nothing refers to: not written (GNU as)
        if r.random() < 0.2:
            w = r.randrange(1000)
            out.insert(3, "\t.weak\tuw%d" % w)
            if r.random() < 0.5:
                out.insert(4, "\t.type\tuw%d, @%s" % (w, r.choice(["function", "object"])))
        # a mergeable section that does not end at a multiple of its entry size (GNU as
        # fills it up)
        if r.random() < 0.3:
            out += ["\t.section\t.rodata.cst%d,\"aM\",@progbits,%d" % ((r.choice([4, 8, 16]),) * 2),
                    "\t%s\t1" % r.choice([".byte", ".value", ".long", ".quad"])]
        # the other spelling of .set, and comments after a statement
        for i, line in enumerate(out):
            if line.startswith("\t.set\t") and r.random() < 0.5:
                out[i] = line[6:].replace(",", " =", 1)
            if r.random() < 0.1:
                out[i] += r.choice([" # c", "\t# c, (%rax)", "# \"c"])
        return "\n".join(out) + "\n", k


def main():
    count = int(sys.argv[1]) if len(sys.argv) > 1 else 10000
    os.makedirs(WORK, exist_ok=True)
    gen = Gen(random.Random(SEED))
    failures = 0
    compared = nbytes = 0
    batch = 400
    k = 0
    for start in range(0, count, batch):
        names = []
        cmds = []
        for i in range(start, min(count, start + batch)):
            text, k = gen.program(k)
            src = os.path.join(WORK, "p%d.s" % (i % batch))
            with open(src, "w") as f:
                f.write(text)
            names.append(src)
            cmds.append([AS, "--64", "-o", src[:-2] + ".gas.o", src])
            cmds.append([SLOPAS, "--64", "-o", src[:-2] + ".slop.o", src])
        res = as_run.run_all(cmds, timeout=60)
        for j, src in enumerate(names):
            g, s = res[2 * j], res[2 * j + 1]
            num = start + j
            problem = None
            if g[0] != 0:
                problem = "GNU as failed: %s" % g[2].decode("utf-8", "replace")[:400]
            elif s[0] != 0:
                problem = "slopas failed (status %s): %s" % (s[0], s[2].decode("utf-8", "replace")[:400])
            else:
                d = as_elf.compare_files(src[:-2] + ".gas.o", src[:-2] + ".slop.o", 6)
                if d:
                    problem = "objects differ:\n  " + "\n  ".join(d)
                else:
                    compared += 1
                    with open(src[:-2] + ".gas.o", "rb") as f:
                        o = as_elf.Obj(f.read())
                    nbytes += sum(len(x.data) for x in o.sections if x.name.startswith((".text", ".data", ".rodata")))
            if problem:
                failures += 1
                if failures <= 10:
                    keep = os.path.join(WORK, "fail-%d.s" % num)
                    os.replace(src, keep)
                    print("slopas-fuzz: FAIL: program %d (%s): %s" % (num, keep, problem))
    missing_rows = [i for i in range(len(ROWS)) if i not in gen.rows and ROWS[i][2] != "rel"]
    forms = ["register", "base", "disp8", "disp32", "disp-symbol", "base-index",
             "base-rsp-r12", "base-rbp-r13", "index-no-base", "absolute", "rip", "imm-symbol",
             "imm-L", "fs", "tpoff", "gottpoff", "lock"]
    missing_forms = [f for f in forms if f not in gen.forms]
    nrel = sum(1 for x in ROWS if x[2] == "rel")
    print("slopas-fuzz: %d programs compared with GNU as: %d the same (%d bytes of code and "
          "data); table rows used: %d of %d (+ %d branch rows by the jumps); addressing "
          "forms: %d of %d" % (count, compared, nbytes, len(ROWS) - nrel - len(missing_rows),
                               len(ROWS) - nrel, nrel, len(forms) - len(missing_forms), len(forms)))
    print("slopas-fuzz: programs with a symbol name over 65,535 bytes: %d; with a data or "
          "statement line over 65,535 bytes: %d" % (gen.long_names, gen.long_lines))
    if count >= 1000 and (gen.long_names == 0 or gen.long_lines == 0):
        failures += 1
        print("slopas-fuzz: FAIL: no long names or no long lines generated")
    if missing_rows:
        failures += 1
        print("slopas-fuzz: FAIL: rows never used: %s" % [ROWS[i][:3] for i in missing_rows][:10])
    if missing_forms:
        failures += 1
        print("slopas-fuzz: FAIL: addressing forms never used: %s" % missing_forms)
    if failures:
        print("slopas-fuzz: FAIL (%d)" % failures)
        return 1
    print("slopas-fuzz: GNU as comparison PASS")
    return 0


if __name__ == "__main__":
    sys.exit(main())
