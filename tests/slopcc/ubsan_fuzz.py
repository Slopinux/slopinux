#!/usr/bin/env python3
"""Differential fuzzer of slopcc's trap-on-undefined-behaviour instrumentation (make
slopcc-ubsan-fuzz; 14k, docs/slopcc/README.md §16).

Generates programs of small cases, each one operation on operands that neither compiler
can know (read through volatile objects at run time), drawn mostly from the edges of
their types' ranges. Whether the operation is undefined is computed here, exactly, from
the operand values by C17's rules, so every case's outcome is known by construction:
a trap (SIGILL from ud2) when it is undefined, a normal exit when it is not. Each
program is built by slopcc with UBSAN_FLAGS and by GCC with CFLAGS and UBSAN_FLAGS, both
linked against sloplibc, and every case run in its own process under both; both must
give the expected outcome.

The operations: + - * and unary - on int, long, __int128 and the promoted narrow and
unsigned types (also as compound assignment and ++/--); / and %; << and >> with counts
of int and long type; conversions of float, double and long double values to every
integer type of 8 to 64 bits, signed or unsigned, and to bit-fields; an index of a
declared array (an access or only its address); pointer + and - an offset near the
ends of the address space. Seeded: FUZZ_SEED and FUZZ_PROGRAMS (default 1 and 24),
FUZZ_CASES cases per program (default 48).
"""

import math
import os
import random
import shlex
import struct
import sys

import childrun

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
CC = os.environ.get("CC", "gcc")
CFLAGS = [f for f in shlex.split(os.environ.get("CFLAGS", "")) if f not in ("-MMD", "-MP", "-Werror")]
UBSAN_FLAGS = shlex.split(os.environ.get("UBSAN_FLAGS", "-fsanitize=undefined,float-cast-overflow "
                                         "-fsanitize-trap=all"))
LDFLAGS = shlex.split(os.environ.get("LDFLAGS", "-static -no-pie -nostdlib -nostartfiles "
                                     "-nodefaultlibs"))
START = os.environ.get("SLOPLIBC_START", os.path.join(BUILD, "obj", "sloplibc", "arch",
                                                      "x86_64", "start.o"))
LIBC = os.environ.get("SLOPLIBC_LIB", os.path.join(BUILD, "lib", "libsloplibc.a"))
AS = os.environ.get("AS", "as")
CASES_DIR = os.path.join("tests", "slopcc", "ubsan")
INCLUDES = ["-I", "sloplibc/include", "-I", "sloplibc/arch/x86_64", "-I", CASES_DIR]
SCRATCH = os.path.join(BUILD, "test", "slopcc", "ubsan-fuzz")
SEED = int(os.environ.get("FUZZ_SEED", "1"))
PROGRAMS = int(os.environ.get("FUZZ_PROGRAMS", "24"))
NCASES = int(os.environ.get("FUZZ_CASES", "48"))
CASE_TIMEOUT = 30
timing = childrun.Timing()

# integer types: name, bits, signed, helper that reads a value at run time
INTS = {
    "int": (32, True, "vi"), "unsigned": (32, False, "vu"),
    "long": (64, True, "vl"), "unsigned long": (64, False, "vul"),
    "__int128": (128, True, "vi128"), "unsigned __int128": (128, False, "vu128"),
}
NARROW = {"signed char": (8, True), "unsigned char": (8, False),
          "short": (16, True), "unsigned short": (16, False)}


def lo_hi(bits, signed):
    return (-(1 << (bits - 1)), (1 << (bits - 1)) - 1) if signed else (0, (1 << bits) - 1)


def wrap(v, bits, signed):
    v &= (1 << bits) - 1
    if signed and v >> (bits - 1):
        v -= 1 << bits
    return v


def lit(v, t):
    """A C expression of type t with value v, with no undefined behaviour."""
    bits, signed, _ = INTS[t]
    if bits == 128:
        u = v & ((1 << 128) - 1)
        e = "(((unsigned __int128)0x%xUL << 64) | 0x%xUL)" % (u >> 64, u & ((1 << 64) - 1))
        return "(%s)%s" % (t, e)
    if t == "int":
        return "(-0x7fffffff - 1)" if v == -(1 << 31) else "(%d)" % v
    if t == "long":
        return "(-0x7fffffffffffffffL - 1)" if v == -(1 << 63) else "(%dL)" % v
    return "%dU%s" % (v, "L" if bits == 64 else "")


def rt(v, t):
    """The value v of type t read at run time."""
    return "%s(%s)" % (INTS[t][2], lit(v, t))


def edge(rng, bits, signed):
    lo, hi = lo_hi(bits, signed)
    pick = rng.randrange(9)
    if pick == 0:
        return rng.choice([lo, hi, 0, 1, -1 if signed else 2])
    if pick == 1:
        return max(lo, min(hi, rng.choice([lo, hi]) + rng.randrange(-3, 4)))
    if pick == 2:
        k = rng.randrange(bits)
        return max(lo, min(hi, (1 << k) * rng.choice([1, -1] if signed else [1]) + rng.randrange(-1, 2)))
    if pick == 3:
        return max(lo, min(hi, rng.randrange(-40, 40) if signed else rng.randrange(40)))
    if pick == 4:
        h = 1 << (bits // 2)
        return max(lo, min(hi, rng.randrange(-h, h) if signed else rng.randrange(h)))
    return rng.randrange(lo, hi + 1)


def arith_case(rng):
    t = rng.choice(["int", "long", "__int128", "unsigned", "unsigned long", "int", "long"])
    bits, signed, _ = INTS[t]
    lo, hi = lo_hi(bits, signed)
    op = rng.choice("+-*n")
    a = edge(rng, bits, signed)
    b = edge(rng, bits, signed)
    if op == "*" and rng.randrange(2):
        b = rng.choice([2, -1 if signed else 3, -2 if signed else 4, 3])
    if op == "n":
        r, expr = -a, "-%s" % rt(a, t)
    else:
        r = a + b if op == "+" else a - b if op == "-" else a * b
        form = rng.randrange(4)
        if form == 0:
            expr = "%s %s %s" % (rt(a, t), op, rt(b, t))
        elif form == 1:
            return ("{ %s x = %s; x %s= %s; return (long)x; }" % (t, rt(a, t), op, rt(b, t)),
                    signed and not lo <= r <= hi)
        elif form == 2 and op in "+-" :
            b = 1
            r = a + 1 if op == "+" else a - 1
            return ("{ %s x = %s; x%s%s; return (long)x; }" % (t, rt(a, t), op, op),
                    signed and not lo <= r <= hi)
        else:
            expr = "%s %s %s" % (rt(a, t), op, rt(b, t))
    return "{ return (long)(%s); }" % expr, signed and not lo <= r <= hi


def narrow_case(rng):
    t = rng.choice(list(NARROW))
    bits, signed = NARROW[t]
    a, b = edge(rng, bits, signed), edge(rng, bits, signed)
    op = rng.choice("+-*")
    r = a + b if op == "+" else a - b if op == "-" else a * b
    ub = not -(1 << 31) <= r < (1 << 31)    # computed in int (6.3.1.1p2)
    if rng.randrange(2):    # the conversion back to the narrow type is defined
        return ("{ %s x = (%s)vi(%d); x %s= (%s)vi(%d); return x; }" % (t, t, a, op, t, b), ub)
    return ("{ %s x = (%s)vi(%d), y = (%s)vi(%d); return x %s y; }" % (t, t, a, t, b, op), ub)


def divide_case(rng):
    t = rng.choice(["int", "long", "unsigned", "unsigned long"])
    bits, signed, _ = INTS[t]
    lo, hi = lo_hi(bits, signed)
    a = rng.choice([lo, hi, edge(rng, bits, signed)])
    b = rng.choice([0, -1 if signed else 1, 1, edge(rng, bits, signed)])
    op = rng.choice("/%")
    ub = b == 0 or (signed and a == lo and b == -1)
    if rng.randrange(3) == 0:
        return "{ %s x = %s; x %s= %s; return (long)x; }" % (t, rt(a, t), op, rt(b, t)), ub
    return "{ return (long)(%s %s %s); }" % (rt(a, t), op, rt(b, t)), ub


def shift_case(rng):
    t = rng.choice(["int", "long", "unsigned", "unsigned long", "__int128", "int", "long"])
    bits, signed, _ = INTS[t]
    lo, hi = lo_hi(bits, signed)
    ct = rng.choice(["int", "long", "unsigned"])
    c = rng.choice([0, 1, bits - 1, bits, bits + 1, -1, rng.randrange(bits),
                    rng.randrange(-70, 200)])
    if ct == "unsigned" and c < 0:
        c &= 0xffffffff
    a = rng.choice([1, -1 if signed else 2, 0, edge(rng, bits, signed), edge(rng, bits // 2, signed)])
    a = max(lo, min(hi, a))
    left = rng.randrange(3) != 0
    ub = c < 0 or c >= bits
    if left and not ub and signed:
        ub = a < 0 or (a << c) > hi
    op = "<<" if left else ">>"
    return "{ return (long)(%s %s %s); }" % (rt(a, t), op, rt(c, ct)), ub


FLOATS = {"float": ("vf", "f"), "double": ("vd", ""), "long double": ("vld", "L")}


def float_value(rng, ftype, bits, signed):
    lo, hi = lo_hi(bits, signed)
    pick = rng.randrange(6)
    if pick == 0:
        return rng.choice([float("nan"), float("inf"), -float("inf")])
    if pick in (1, 2):
        base = float(rng.choice([lo, hi + 1, lo - 1, hi, 0]))
        v = base + rng.choice([0.0, 0.5, -0.5, 0.999, -0.999, 1.0, -1.0, 256.0, -256.0, 2048.0])
    elif pick == 3:
        v = rng.uniform(-2.0, 2.0)
    else:
        v = rng.uniform(lo * 1.5 - 2, hi * 1.5 + 2)
    if ftype == "float":
        v = struct.unpack("f", struct.pack("f", v))[0] if math.isfinite(v) and abs(v) < 3e38 else v
    return v


def float_lit(v, ftype):
    helper, suffix = FLOATS[ftype]
    if math.isnan(v):
        return "(%s(0.0%s) / %s(0.0%s))" % (helper, suffix, helper, suffix)
    if math.isinf(v):
        return "(%s(%s1e30%s) * %s(1e30%s) * %s(1e30%s))" % (
            helper, "-" if v < 0 else "", suffix, helper, suffix, helper, suffix) if ftype == "float" \
            else "(%s(%s1e300%s) * %s(1e300%s))" % (helper, "-" if v < 0 else "", suffix, helper, suffix)
    return "%s(%s%s)" % (helper, v.hex(), suffix)


def float_case(rng):
    ftype = rng.choice(list(FLOATS))
    targets = [("signed char", 8, True), ("unsigned char", 8, False), ("short", 16, True),
               ("unsigned short", 16, False), ("int", 32, True), ("unsigned", 32, False),
               ("long", 64, True), ("unsigned long", 64, False)]
    if rng.randrange(5) == 0:
        w = rng.randrange(1, 32)
        sg = rng.randrange(2) == 0
        v = float_value(rng, ftype, w, sg)
        lo, hi = lo_hi(w, sg)
        ub = not math.isfinite(v) or not lo <= math.trunc(v) <= hi
        return ("{ struct { %s b : %d; } s; s.b = %s; return s.b; }" %
                ("int" if sg else "unsigned", w, float_lit(v, ftype)), ub)
    t, bits, signed = rng.choice(targets)
    v = float_value(rng, ftype, bits, signed)
    lo, hi = lo_hi(bits, signed)
    ub = not math.isfinite(v) or not lo <= math.trunc(v) <= hi
    if rng.randrange(3) == 0:
        return "{ %s x; x = %s; return (long)x; }" % (t, float_lit(v, ftype)), ub
    return "{ return (long)(%s)%s; }" % (t, float_lit(v, ftype)), ub


def index_case(rng):
    n = rng.choice([1, 2, 3, 4, 7, 16])
    it = rng.choice(["int", "long", "unsigned", "unsigned long"])
    bits, signed, _ = INTS[it]
    i = rng.choice([0, n - 1, n, n + 1, -1, rng.randrange(-3, n + 4), edge(rng, bits, signed)])
    i = wrap(i, bits, signed)
    addr = rng.randrange(3) == 0
    ub = not 0 <= i <= (n if addr else n - 1)
    if addr:
        return ("{ static int a[%d]; return (long)&a[%s] != 0; }" % (n, rt(i, it)), ub)
    # an access that the check does not stop must stay inside mapped memory
    if not ub:
        return "{ static int a[%d]; return a[%s]; }" % (n, rt(i, it)), False
    return "{ static int a[%d]; return a[%s]; }" % (n, rt(i, it)), True


def pointer_case(rng):
    size = rng.choice([1, 4, 8, 24])
    base = rng.choice([16, 0, 0x1000, (1 << 64) - 16, (1 << 64) - 0x1000, 1 << 63, (1 << 63) - 8])
    n = rng.choice([0, 1, -1, 2, -2, 8, -8, 4096, -4096, edge(rng, 64, True), edge(rng, 32, True)])
    off = wrap(n * size, 64, True)
    r = base + off
    ub = not 0 <= r < (1 << 64)
    op = rng.choice(["+", "-", "[]"])
    if op == "-":
        n = wrap(-n, 64, True)
    tname = {1: "char", 4: "int", 8: "long", 24: "struct p24"}[size]
    p = "((%s *)vaddr(0x%xUL))" % (tname, base)
    if op == "[]":
        return "{ return (long)&%s[%s]; }" % (p, rt(n, "long")), ub
    return "{ return (long)(%s %s %s); }" % (p, op, rt(n, "long")), ub


GENERATORS = [(arith_case, 6), (narrow_case, 1), (divide_case, 2), (shift_case, 3),
              (float_case, 4), (index_case, 2), (pointer_case, 2)]


def program(rng, nc):
    gens = [g for g, w in GENERATORS for _ in range(w)]
    cases = []
    body = ['#include "ubcase.h"', "struct p24 { char c[24]; };"]
    for k in range(nc):
        text, ub = rng.choice(gens)(rng)
        name = "c%d" % k
        body.append("static long c_%s(void) %s" % (name, text))
        cases.append((name, "trap" if ub else "ok", text))
    table = "\n".join('    { "%s", c_%s },' % (n, n) for n, _, _ in cases)
    body.append("struct ubcase_entry { const char *name; long (*fn)(void); };\n"
                "static const struct ubcase_entry ubcase_table[] = {\n" + table + "\n};\n"
                "int main(int argc, char **argv)\n{\n    unsigned long i;\n\n"
                "    if (argc != 2 || ubcase_no_core() != 0)\n        return 2;\n"
                "    for (i = 0; i < sizeof ubcase_table / sizeof ubcase_table[0]; i++)\n"
                "        if (strcmp(ubcase_table[i].name, argv[1]) == 0)\n"
                "            return ubcase_sink(ubcase_table[i].fn());\n"
                "    return 3;\n}\n")
    return "\n".join(body), cases


def run(args, timeout=120):
    """A build command: (status, stdout, stderr); childrun.TIMED_OUT on a timeout."""
    rc, out, err, secs = childrun.run_program(args, timeout, cwd=ROOT)
    if rc is None:
        return childrun.TIMED_OUT, "", "timed out after %.1f s (limit %d s)" % (secs, timeout)
    return rc, out, err


def link(obj, exe):
    rc, out, err = run([CC] + LDFLAGS + ["-o", exe, START, obj, LIBC])
    return None if rc == 0 else "link failed\n" + err


def build_slopcc(src, base):
    rc, out, err = run([SLOPCC, *S_OPT] + INCLUDES + UBSAN_FLAGS + ["-o", base + ".s", src])
    if rc != 0 or err:
        return "slopcc failed (status %d)\n%s" % (rc, err)
    rc, out, err = run([AS, "--64", "-o", base + ".o", base + ".s"])
    if rc != 0:
        return "GNU as rejects slopcc's assembly\n" + err
    return link(base + ".o", base)


def build_gcc(src, base):
    rc, out, err = run([CC] + CFLAGS + UBSAN_FLAGS + ["-I", CASES_DIR, "-c", "-o", base + ".o", src])
    if rc != 0:
        return "gcc failed\n" + err
    return link(base + ".o", base)


def outcome(exe, name):
    """Run one case in its own process (childrun: no core dump); its outcome."""
    rc, out, err, secs = childrun.run_program([exe, name], CASE_TIMEOUT, cwd=ROOT)
    timing.add(secs)
    return childrun.outcome(rc, secs)


def main():
    if not os.access(SLOPCC, os.X_OK):
        print("slopcc-ubsan-fuzz: FAIL: %s is missing; run make slopcc" % SLOPCC)
        return 1
    d = os.path.join(ROOT, SCRATCH)
    os.makedirs(d, exist_ok=True)
    rng = random.Random(SEED)
    failures = 0
    counts = {"trap": 0, "ok": 0}
    total = 0
    for pn in range(PROGRAMS):
        text, cases = program(rng, NCASES)
        src = os.path.join(d, "p%03d.c" % pn)
        with open(src, "w") as f:
            f.write(text)
        base = os.path.join(d, "p%03d" % pn)
        builds = {}
        for kind, why in (("slopcc", build_slopcc(src, base + "-slopcc")),
                          ("gcc", build_gcc(src, base + "-gcc"))):
            if why:
                print("slopcc-ubsan-fuzz: FAIL: p%03d (seed %d): the %s build: %s" % (pn, SEED, kind, why))
                failures += 1
            else:
                builds[kind] = base + "-" + kind
        bad = False
        for name, want, ctext in cases:
            total += 1
            counts[want] += 1
            for kind in sorted(builds):
                got = outcome(builds[kind], name)
                if got != want:
                    print("slopcc-ubsan-fuzz: FAIL: p%03d %s (seed %d): %s gives %s, expected %s:\n    %s" %
                          (pn, name, SEED, kind, got, want, ctext))
                    failures += 1
                    bad = True
        if not bad and len(builds) == 2:
            for suffix in ("-slopcc", "-slopcc.s", "-slopcc.o", "-gcc", "-gcc.o", ".c"):
                if os.path.exists(base + suffix):
                    os.unlink(base + suffix)
    print("slopcc-ubsan-fuzz: case runs: %s; %s" % (timing.summary(), childrun.core_note()))
    if failures:
        print("slopcc-ubsan-fuzz: FAIL (%d failures in %d cases, seed %d)" % (failures, total, SEED))
        return 1
    print("slopcc-ubsan-fuzz: PASS (seed %d: %d programs, %d cases: %d undefined, trapped by both "
          "slopcc and GCC; %d defined, run to completion by both)" %
          (SEED, PROGRAMS, total, counts["trap"], counts["ok"]))
    return 0


if __name__ == "__main__":
    sys.exit(main())
