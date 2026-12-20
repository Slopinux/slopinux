#!/usr/bin/env python3
"""slopcc floating constants against GCC (make slopcc-float-consts; README §13, 14e).

slopcc computes floating constants and arithmetic constant expressions exactly with
integer arithmetic (slopcc/sfval.c) and must give the same bits as GCC, which computes
them with GNU MPFR. This test generates translation units of static objects whose
initializers are floating constants and constant expressions of the three types and
compares the bytes of every object, slopcc's (`slopcc -S`, GNU as) against GCC's
(`gcc -c`), read from the symbol tables of the two object files. Bit-exact, NaNs
included (slopcc follows GCC's folding: the first NaN operand, or for an invalid
operation the quiet NaN with the sign of the exact result's sign rule).

What is generated (seeded, deterministic):
  - halfway points between two adjacent values of each type, written exactly in
    decimal (up to 11,500 digits for long double subnormals), and the same just above
    and just below (a digit appended), across normal, subnormal and overflow ranges;
    in the first unit also two halfway points of each type followed by 12,000 zeros and
    a 1, past the 12,000 significant digits slopcc keeps (its sticky digit);
  - random decimal and hexadecimal constants with every exponent range, long digit
    strings, the extreme values of each type;
  - random constant expressions: + - * /, unary -, casts between the floating types and
    from integers of every width (to floating), the conditional operator with floating
    conditions, comparisons (to int), && || !, __builtin_inf*/huge_val*/nan*("");
  - floating expressions converted to integer types (int, unsigned, long, unsigned long
    long, signed char, _Bool) whose values are in range by construction (GCC and slopcc
    both refuse a conversion out of range in a static initializer).

slopcc must accept every unit (and slopcc-ubsan must give the same assembly), GCC too.

Usage: float_consts.py [UNITS [SEED]]; environment FLOAT_UNITS, FLOAT_SEED.
"""

import concurrent.futures
import os
import shlex
import random
import struct
import subprocess
import sys
import time

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(os.path.dirname(HERE))
BUILD = os.environ.get("BUILD", os.path.join(ROOT, "build"))
# The slopcc, slopas, slopld and sloparc under test: build/bin's, or stage 2's with
# SLOPCC_TOOLS (14m, make slopcc-stage2-suites); their UBSan builds stay build/bin's.
TOOLS_DIR = os.environ.get("SLOPCC_TOOLS") or os.path.join(BUILD, "bin")
SLOPCC = os.path.join(TOOLS_DIR, "slopcc")
# The optimisation options of every slopcc compile (14l, README §18): `make slopcc-opt-suites`
# runs the suites again with SLOPCC_OPT=-O1.
S_OPT = ["-S"] + shlex.split(os.environ.get("SLOPCC_OPT", ""))
SLOPCC_UBSAN = os.path.join(BUILD, "bin", "slopcc-ubsan")
CC = os.environ.get("CC", "gcc")
AS = os.environ.get("AS", "as")
SCRATCH = os.path.join(BUILD, "test", "slopcc", "float-consts")
GCC_FLAGS = ["-std=c17", "-pedantic-errors", "-O2", "-ffreestanding", "-fno-builtin",
             "-nostdinc",
             "-fno-pie", "-fno-asynchronous-unwind-tables"]
PER_ARRAY = 160
TIMEOUT = 300

if hasattr(sys, "set_int_max_str_digits"):
    sys.set_int_max_str_digits(0)  # exact decimal spellings of long double values

# (C type, suffix, significand bits, emin, emax) of the three formats
TYPES = [("float", "f", 24, -126, 127), ("double", "", 53, -1022, 1023),
         ("long double", "L", 64, -16382, 16383)]


def decimal_of(num, shift):
    """The exact decimal spelling of num * 2^shift (num > 0), as 'DIGITSe-N' or 'DIGITS'."""
    if shift >= 0:
        return str(num << shift) + ".0"
    return "%se-%d" % (num * 5 ** -shift, -shift)


def midpoint(rnd, p, emin, emax, region):
    """A halfway point (2k+1) * 2^(qe-1) between two adjacent values (or the largest
    value and the overflow threshold), with its quantum exponent qe."""
    if region == "subnormal":
        qe = emin - p + 1
        k = rnd.randrange(0, 1 << (p - 1))
    elif region == "top":
        qe = emax - p + 1
        k = (1 << p) - rnd.choice([1, 1, 2])
    else:
        if region == "small":
            t = rnd.randint(emin, emin + 80)
        elif region == "large":
            t = rnd.randint(emax - 80, emax)
        else:
            t = rnd.randint(max(emin, -400), min(emax, 400))
        qe = t - p + 1
        k = rnd.randrange(1 << (p - 1), 1 << p)
    return 2 * k + 1, qe - 1


def halfway_constant(rnd, p, emin, emax, sfx):
    region = rnd.choice(["normal", "normal", "normal", "small", "large", "subnormal",
                         "top"])
    if p == 64 and region in ("subnormal", "small") and rnd.random() < 0.8:
        region = "normal"  # keep most units small: these have about 11,500 digits
    num, shift = midpoint(rnd, p, emin, emax, region)
    text = decimal_of(num, shift)
    how = rnd.choice(["exact", "above", "below"])
    if how != "exact":
        if "e-" in text:
            digits, exp = text.split("e-")
            exp = int(exp)
        else:
            digits, exp = text[:-2], 0
        if how == "above":
            text = "%s1e-%d" % (digits, exp + 1)
        else:
            text = "%se-%d" % (str(int(digits) * 10 - 1), exp + 1)
    return text + sfx


def random_decimal(rnd, emin, emax, sfx):
    n = rnd.choice([1, 2, 3, 5, 9, 17, 18, 19, 20, 21, 25, 40, rnd.randint(1, 120)])
    digits = "".join(rnd.choice("0123456789") for _ in range(n)).lstrip("0") or "0"
    dec_range = int(emax * 0.30103) + 25
    exp = rnd.randint(-dec_range - 20, dec_range)
    form = rnd.randrange(4)
    if form == 0:
        return "%se%d%s" % (digits, exp, sfx)
    if form == 1 and len(digits) > 1:
        cut = rnd.randrange(1, len(digits))
        return "%s.%se%+d%s" % (digits[:cut], digits[cut:], exp, sfx)
    if form == 2:
        return "0.%s%s" % (digits, sfx)
    return "%s.%s" % (digits, sfx)


def random_hex(rnd, emin, emax, sfx):
    n = rnd.choice([1, 2, 4, 6, 8, 13, 14, 16, 17, 20])
    digits = "".join(rnd.choice("0123456789abcdefABCDEF") for _ in range(n))
    exp = rnd.randint(emin - 80, emax + 10)
    if rnd.random() < 0.5 and n > 1:
        cut = rnd.randrange(1, n)
        return "0x%s.%sp%+d%s" % (digits[:cut], digits[cut:], exp, sfx)
    return "0x%sp%d%s" % (digits, exp, sfx)


def extremes(p, emin, emax, sfx):
    top = ((1 << p) - 1) << 0
    return [decimal_of(top, emax - p + 1) + sfx,                    # the largest value
            decimal_of(1, emin) + sfx,                              # smallest normal
            decimal_of(1, emin - p + 1) + sfx,                      # smallest subnormal
            decimal_of(1, emin - p) + sfx,                          # half of it: 0
            decimal_of(3, emin - p - 1) + sfx,                      # 3/4 of it: rounds up
            "0x1p%d%s" % (emax + 1, sfx), "0x1p%d%s" % (emin - p + 1, sfx),
            # the top in hexadecimal, with leading digits of 1 to 4 significant bits
            "0x1.%sp%d%s" % (format(((1 << (p - 1)) - 1) << (-(p - 1) % 4), "x"), emax, sfx),
            "0x1p%d%s" % (emax, sfx), "0x8p%d%s" % (emax - 3, sfx),
            "0x0.1p%d%s" % (emax + 4, sfx), "0x3p%d%s" % (emax - 1, sfx),
            "0x1.8p%d%s" % (emin - p, sfx), "0x1p%d%s" % (emin - p, sfx),
            "0e0" + sfx, "0x0p0" + sfx, "1e999999" + sfx, "1e-999999" + sfx,
            "0." + "0" * 300 + "1" + sfx, "1" + "0" * 400 + ".0" + sfx]


def padded_halfways(p, sfx):
    """Halfway points 1 + 2^-p and 0.5 + 2^-(p+1) followed by 12,000 zeros and a 1: the 1
    is past the 12,000 significant digits slopcc keeps (FV_DIGITS in slopcc/sfval.c), so
    only its sticky digit tells these from the exact halfway point, which rounds to even
    (down); the value is just above it and rounds up."""
    pad = "0" * 12000 + "1"
    return ["1." + str(5 ** p).rjust(p, "0") + pad + sfx,
            "0." + str(((1 << p) + 1) * 5 ** (p + 1)) + pad + sfx]


INT_LITERALS = ["0", "1", "-1", "7", "2147483647", "-2147483647 - 1", "4294967295u",
                "9007199254740993LL", "9007199254740993ull", "16777217", "-16777217",
                "9223372036854775807LL", "-9223372036854775807LL - 1",
                "18446744073709551615ull", "18446744073709550591ull",
                "18446744073709549568ull", "9223372036854775809ull",
                "(unsigned char)200", "(signed char)-100", "(short)-30000", "(_Bool)5",
                "0x7fffffbfu", "0x7fffff7fffffffffull", "12345678901234567ll"]


class Gen:
    def __init__(self, rnd):
        self.rnd = rnd

    def leaf(self, t):
        rnd = self.rnd
        name, sfx, p, emin, emax = t
        r = rnd.random()
        if r < 0.35:
            return random_decimal(rnd, emin, emax, sfx)
        if r < 0.5:
            return random_hex(rnd, emin, emax, sfx)
        if r < 0.62:
            return halfway_constant(rnd, p, max(emin, -300), min(emax, 300), sfx)
        if r < 0.75:
            return "(%s)%s" % (name, rnd.choice(INT_LITERALS))
        if r < 0.8:
            v = rnd.choice(["__builtin_inf", "__builtin_huge_val", "__builtin_nan"])
            fsfx = {"float": "f", "double": "", "long double": "l"}[name]
            return "%s%s(%s)" % (v, fsfx, '""' if v == "__builtin_nan" else "")
        return "%d.%d%s" % (rnd.randint(0, 99), rnd.randint(0, 99), sfx)

    def expr(self, t, depth):
        rnd = self.rnd
        if depth <= 0 or rnd.random() < 0.3:
            return self.leaf(t)
        r = rnd.random()
        if r < 0.5:
            op = rnd.choice("+-*/")
            return "(%s %s %s)" % (self.expr(t, depth - 1), op, self.expr(t, depth - 1))
        if r < 0.6:
            return "-(%s)" % self.expr(t, depth - 1)
        if r < 0.75:
            other = rnd.choice(TYPES)
            return "(%s)%s" % (t[0], self.expr(other, depth - 1))
        if r < 0.85:
            return "(%s ? %s : %s)" % (self.cond(depth - 1), self.expr(t, depth - 1),
                                       self.expr(t, depth - 1))
        return "(%s)(%s)" % (t[0], self.cond(depth - 1))

    def cond(self, depth):
        rnd = self.rnd
        t = rnd.choice(TYPES)
        r = rnd.random()
        if r < 0.6:
            op = rnd.choice(["<", ">", "<=", ">=", "==", "!="])
            a = self.expr(t, depth)
            b = a if rnd.random() < 0.2 else self.expr(t, depth)
            return "(%s %s %s)" % (a, op, b)
        if r < 0.75:
            return "!(%s)" % self.expr(t, depth)
        if r < 0.9:
            op = rnd.choice(["&&", "||"])
            return "(%s %s %s)" % (self.expr(t, depth), op, self.expr(t, depth))
        return "!!(%s)" % self.expr(t, depth)

    def bounded(self, t, bound, depth):
        """A floating expression of type t whose value is in [-bound, bound] (bound >= 1),
        and never a NaN."""
        rnd = self.rnd
        name, sfx = t[0], t[1]
        if depth <= 0 or rnd.random() < 0.3:
            whole = rnd.randint(0, max(0, min(int(bound) - 1, 10 ** 9)))
            frac = rnd.randint(0, 999)
            text = "%d.%03d%s" % (whole, frac, sfx)
            if rnd.random() < 0.3:
                text = "(%s)%s" % (name, text.rstrip(sfx) if sfx else text)
            return ("-" + text) if rnd.random() < 0.4 else text
        r = rnd.random()
        if r < 0.4:
            op = rnd.choice("+-")
            return "(%s %s %s)" % (self.bounded(t, bound / 2, depth - 1), op,
                                   self.bounded(t, bound / 2, depth - 1))
        if r < 0.6 and bound >= 4:
            return "(%s * %s)" % (self.bounded(t, bound ** 0.5 / 2, depth - 1),
                                  self.bounded(t, bound ** 0.5 / 2, depth - 1))
        if r < 0.75:
            whole = rnd.randint(1, 1000)
            return "(%s / %d.5%s)" % (self.bounded(t, bound, depth - 1), whole, sfx)
        other = rnd.choice(TYPES)
        if other[0] == "float" and bound > 1e30:
            other = t
        return "(%s)%s" % (name, self.bounded(other, bound, depth - 1))


def unit(rnd, index):
    g = Gen(rnd)
    out = ["/* generated by tests/slopcc/float_consts.py, unit %d */" % index]
    for t in TYPES:
        name, sfx, p, emin, emax = t
        tag = {"float": "f32", "double": "f64", "long double": "f80"}[name]
        items = list(extremes(p, emin, emax, sfx))
        if index == 0:
            items += padded_halfways(p, sfx)
        while len(items) < PER_ARRAY // 2:
            items.append(halfway_constant(rnd, p, emin, emax, sfx) if rnd.random() < 0.5
                         else g.leaf(t))
        out.append("const %s %s_const_%d[] = {\n    %s\n};" % (name, tag, index,
                                                              ",\n    ".join(items)))
        exprs = [g.expr(t, 3) for _ in range(PER_ARRAY)]
        out.append("const %s %s_expr_%d[] = {\n    %s\n};" % (name, tag, index,
                                                             ",\n    ".join(exprs)))
    conds = [g.cond(2) for _ in range(PER_ARRAY)]
    out.append("const int cond_%d[] = {\n    %s\n};" % (index, ",\n    ".join(conds)))
    # bounds with a margin, as a float operand may round a value up a little
    targets = [("int", 2.0 ** 30), ("unsigned", 2.0 ** 31), ("long", 2.0 ** 61),
               ("unsigned long long", 2.0 ** 62), ("signed char", 100.0), ("_Bool", 1e300)]
    for ctype, bound in targets:
        vals = []
        for _ in range(PER_ARRAY // 4):
            t = rnd.choice(TYPES)
            e = g.bounded(t, bound if t[0] != "float" else min(bound, 1e30), 3)
            if ctype.startswith("unsigned"):
                e = "(%s < 0 ? -(%s) : %s)" % (e, e, e)
            vals.append(e)
        out.append("const %s conv_%s_%d[] = {\n    %s\n};" % (
            ctype, ctype.replace(" ", "_"), index, ",\n    ".join(vals)))
    return "\n".join(out) + "\n"


def run(args, timeout=TIMEOUT):
    try:
        p = subprocess.run(args, cwd=ROOT, stdout=subprocess.PIPE, stderr=subprocess.PIPE,
                           timeout=timeout)
    except subprocess.TimeoutExpired:
        return -1, b"", b"timeout"
    return p.returncode, p.stdout, p.stderr


def elf_objects(path):
    """{symbol: bytes} of the defined data objects of an ELF64 relocatable file."""
    with open(path, "rb") as f:
        data = f.read()
    shoff = struct.unpack_from("<Q", data, 0x28)[0]
    shentsize, shnum = struct.unpack_from("<HH", data, 0x3A)
    sections = []
    for i in range(shnum):
        (name, typ, flags, addr, off, size, link, info, align,
         entsize) = struct.unpack_from("<IIQQQQIIQQ", data, shoff + i * shentsize)
        sections.append((typ, off, size, link))
    result = {}
    for typ, off, size, link in sections:
        if typ != 2:  # SHT_SYMTAB
            continue
        strtab = sections[link]
        for k in range(size // 24):
            name, info, other, shndx, value, ssize = struct.unpack_from(
                "<IBBHQQ", data, off + k * 24)
            if info & 15 != 1 or shndx == 0 or shndx >= len(sections):
                continue
            end = data.index(b"\0", strtab[1] + name)
            sym = data[strtab[1] + name:end].decode()
            styp, soff, _, _ = sections[shndx]
            if styp == 8:  # SHT_NOBITS
                result[sym] = bytes(ssize)
            else:
                result[sym] = data[soff + value:soff + value + ssize]
    return result


def element_size(sym):
    if sym.startswith("f32"):
        return 4
    if sym.startswith("f80"):
        return 16
    if sym.startswith("f64") or "long" in sym:
        return 8
    if "char" in sym or "_Bool" in sym:
        return 1
    if "unsigned" in sym or "int" in sym or sym.startswith("cond"):
        return 4
    return 8


def check_unit(index, seed):
    rnd = random.Random("%s:%d" % (seed, index))
    src = unit(rnd, index)
    base = os.path.join(SCRATCH, "u%d" % index)
    with open(base + ".c", "w") as f:
        f.write(src)
    problems = []
    rc, out, err = run([SLOPCC, *S_OPT, "-o", base + ".s", base + ".c"])
    if rc != 0:
        return ["unit %d: slopcc failed (%d): %s" % (index, rc, err.decode(errors="replace")[:2000])]
    rc, out, err = run([SLOPCC_UBSAN, *S_OPT, "-o", base + ".ubsan.s", base + ".c"])
    if rc != 0:
        return ["unit %d: slopcc-ubsan failed (%d): %s" % (index, rc, err.decode(errors="replace")[:2000])]
    with open(base + ".s", "rb") as a, open(base + ".ubsan.s", "rb") as b:
        if a.read() != b.read():
            problems.append("unit %d: slopcc and slopcc-ubsan give different assembly" % index)
    rc, out, err = run([AS, "-o", base + ".slopcc.o", base + ".s"])
    if rc != 0:
        return ["unit %d: GNU as refused slopcc's assembly: %s" % (index, err.decode(errors="replace")[:2000])]
    rc, out, err = run([CC] + GCC_FLAGS + ["-c", "-o", base + ".gcc.o", base + ".c"])
    if rc != 0:
        return ["unit %d: GCC failed: %s" % (index, err.decode(errors="replace")[:2000])]
    mine = elf_objects(base + ".slopcc.o")
    theirs = elf_objects(base + ".gcc.o")
    if sorted(mine) != sorted(theirs):
        problems.append("unit %d: different objects: %s / %s" % (index, sorted(mine),
                                                                 sorted(theirs)))
        return problems
    lines = src.split("\n")
    for sym in sorted(mine):
        a, b = mine[sym], theirs[sym]
        if a == b:
            continue
        size = element_size(sym)
        start = next(i for i, l in enumerate(lines) if (" %s[]" % sym) in l)
        for k in range(0, max(len(a), len(b)), size):
            if a[k:k + size] != b[k:k + size]:
                problems.append("unit %d: %s[%d] = %s: slopcc %s, GCC %s" % (
                    index, sym, k // size, lines[start + 1 + k // size].strip()[:300],
                    a[k:k + size].hex(), b[k:k + size].hex()))
                if len(problems) > 20:
                    return problems
    return problems


def main():
    units = int(sys.argv[1]) if len(sys.argv) > 1 else int(os.environ.get("FLOAT_UNITS", "100"))
    seed = sys.argv[2] if len(sys.argv) > 2 else os.environ.get("FLOAT_SEED", "14")
    os.makedirs(SCRATCH, exist_ok=True)
    start = time.time()
    problems = []
    workers = min(8, os.cpu_count() or 1)
    with concurrent.futures.ThreadPoolExecutor(workers) as pool:
        for result in pool.map(lambda i: check_unit(i, seed), range(units)):
            problems.extend(result)
    values = units * (3 * (PER_ARRAY // 2 + PER_ARRAY) + PER_ARRAY + 6 * (PER_ARRAY // 4))
    if problems:
        for p in problems[:60]:
            print("slopcc-float-consts: FAIL: " + p)
        print("slopcc-float-consts: FAIL: %d problems in %d units" % (len(problems), units))
        return 1
    print("slopcc-float-consts: PASS (%d units, about %d values bit-identical to GCC's; "
          "%.0f s)" % (units, values, time.time() - start))
    return 0


if __name__ == "__main__":
    sys.exit(main())
