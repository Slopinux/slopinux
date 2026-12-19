#!/usr/bin/env python3
"""slopcc differential code generation fuzzer (make slopcc-codegen-fuzz; README §10).

Generates random C17 programs that have no undefined, unspecified or
implementation-defined behaviour that GCC and slopcc could resolve differently, builds
each with slopcc (`-S`, GNU as) and with GCC (the project's CFLAGS, -O2), and compares
what they compute. The UBSan build of slopcc compiles every translation unit too and
must give the same assembly (no trap in the compiler, deterministic output).

A program is a set of global objects (integers of every type, arrays, a structure with
bit-fields, pointers; a quarter of them thread-local, a fifth _Atomic, and some _Atomic
local objects: D-200, in the one thread these programs have), up to eight functions and an entry function that calls them and
returns a hash of every global object. Programs are independent: each has its own names
(prefix pN_); PER_UNIT programs share a translation unit and a binary only to save
process start-up time (the main function calls each entry and prints its hash).

How undefined behaviour is avoided (C17 J.2), by construction:
  - signed +, -, *, /, %, unary - and << go through helper functions that return the
    left operand when the result would overflow or is undefined; unsigned / and % through
    helpers that return the left operand for a zero divisor;
  - shift counts are masked to the width of the promoted left operand (and >> of a
    negative value is implementation-defined: arithmetic in both compilers);
  - array indexes are masked to the array size (a power of two);
  - every object is initialized before it is read; pointers point to live objects;
  - expressions have no side effects, so no evaluation order can matter: assignments,
    compound assignments, ++ and -- are statements, and calls of functions that write
    global objects are statements or the whole right operand of an assignment;
  - compound assignments and ++/-- compute in an unsigned type, or are bitwise (a
    bit-field and an _Atomic object are only assigned; an unsigned bit-field narrower than int is read as an
    int, its promoted type);
  - loops run a bounded number of times (counters the body does not assign); the call
    graph is acyclic except one recursive function whose depth argument decreases;
  - conversions to signed types of values out of range are implementation-defined
    (modulo 2^N in both compilers), as are bit-fields of signed type.

What it does not generate (the run tests, tests/slopcc/run/, cover these by hand):
switch statements have at most five cases from the fixed values {0, 1, 2, 3, -1, 7,
100, 255, -128, 65535}, so the binary search of more than four cases is rarely reached
and never with 64-bit or sparse values; there is no goto, no compound literal, no copy
or value of a structure, no string literal, no pointer arithmetic or pointer
difference, and the only static address constants are `&object` without an offset.
Functions have at most nine parameters (so up to three on the stack).

Usage: codegen_fuzz.py [PROGRAMS [SEED]]; environment FUZZ_PROGRAMS, FUZZ_SEED.
"""

import concurrent.futures
import os
import random
import resource
import shlex
import subprocess
import sys
import time

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(os.path.dirname(HERE))
sys.path.insert(0, HERE)
import childrun  # noqa: E402

BUILD = os.environ.get("BUILD", os.path.join(ROOT, "build"))
SLOPCC = os.path.join(BUILD, "bin", "slopcc")
SLOPCC_UBSAN = os.path.join(BUILD, "bin", "slopcc-ubsan")
CC = os.environ.get("CC", "gcc")
CFLAGS = [f for f in shlex.split(os.environ.get("CFLAGS", "-std=c17 -O2 -ffreestanding "
                                                "-fno-builtin -nostdinc -fno-stack-protector "
                                                "-fno-pie -fno-asynchronous-unwind-tables"))
          if f not in ("-MMD", "-MP", "-Werror") and not f.startswith("-W")] + ["-w"]
LDFLAGS = shlex.split(os.environ.get("LDFLAGS", "-static -no-pie -nostdlib -nostartfiles "
                                     "-nodefaultlibs"))
START = os.environ.get("SLOPLIBC_START", os.path.join(BUILD, "obj", "sloplibc", "arch",
                                                      "x86_64", "start.o"))
LIBC = os.environ.get("SLOPLIBC_LIB", os.path.join(BUILD, "lib", "libsloplibc.a"))
AS = os.environ.get("AS", "as")
SCRATCH = os.path.join(BUILD, "test", "slopcc", "codegen-fuzz")
PER_UNIT = 100
TIMEOUT = 300

# name, rank, signed, bits
TYPES = [
    ("_Bool", 0, False, 1),
    ("char", 1, True, 8),
    ("signed char", 1, True, 8),
    ("unsigned char", 1, False, 8),
    ("short", 2, True, 16),
    ("unsigned short", 2, False, 16),
    ("int", 3, True, 32),
    ("unsigned", 3, False, 32),
    ("long", 4, True, 64),
    ("unsigned long", 4, False, 64),
    ("long long", 5, True, 64),
    ("unsigned long long", 5, False, 64),
]
T = {t[0]: t for t in TYPES}
VAR_TYPES = [t[0] for t in TYPES if t[0] != "_Bool"]
SAFE = {"int": "si", "long": "sl", "long long": "sll"}
USAFE = {"unsigned": "ui", "unsigned long": "ul", "unsigned long long": "ull"}
UNSIGNED_OF = {"int": "unsigned", "long": "unsigned long", "long long": "unsigned long long"}

HELPERS = r"""
#include "runtest.h"

#define SI_MAX 2147483647
#define SI_MIN (-SI_MAX - 1)
#define SL_MAX 9223372036854775807L
#define SL_MIN (-SL_MAX - 1)
#define SLL_MAX 9223372036854775807LL
#define SLL_MIN (-SLL_MAX - 1)

#define SIGNED_HELPERS(P, TY, LO, HI, BITS) \
static TY P##_add(TY a, TY b) { return (b > 0 ? a > HI - b : a < LO - b) ? a : a + b; } \
static TY P##_sub(TY a, TY b) { return (b > 0 ? a < LO + b : a > HI + b) ? a : a - b; } \
static TY P##_mul(TY a, TY b) \
{ \
    if (a == 0 || b == 0) \
        return 0; \
    if (a > 0 ? (b > 0 ? a > HI / b : b < LO / a) : (b > 0 ? a < LO / b : a < HI / b)) \
        return a; \
    return a * b; \
} \
static TY P##_div(TY a, TY b) { return b == 0 || (a == LO && b == -1) ? a : a / b; } \
static TY P##_mod(TY a, TY b) { return b == 0 || (a == LO && b == -1) ? a : a % b; } \
static TY P##_neg(TY a) { return a == LO ? a : -a; } \
static TY P##_shl(TY a, unsigned b) \
{ \
    b &= BITS - 1; \
    return a < 0 || a > (HI >> b) ? a : a << b; \
}
SIGNED_HELPERS(si, int, SI_MIN, SI_MAX, 32)
SIGNED_HELPERS(sl, long, SL_MIN, SL_MAX, 64)
SIGNED_HELPERS(sll, long long, SLL_MIN, SLL_MAX, 64)

#define UNSIGNED_HELPERS(P, TY) \
static TY P##_div(TY a, TY b) { return b == 0 ? a : a / b; } \
static TY P##_mod(TY a, TY b) { return b == 0 ? a : a % b; }
UNSIGNED_HELPERS(ui, unsigned)
UNSIGNED_HELPERS(ul, unsigned long)
UNSIGNED_HELPERS(ull, unsigned long long)

static unsigned long long hmix(unsigned long long h, unsigned long long v)
{
    return (h ^ v) * 0x100000001b3ull + (h >> 29);
}
"""


def promote(t):
    return "int" if T[t][1] < 3 else t


def uac(a, b):
    a, b = promote(a), promote(b)
    if a == b:
        return a
    ra, sa = T[a][1], T[a][2]
    rb, sb = T[b][1], T[b][2]
    if sa == sb:
        return a if ra > rb else b
    u, s = (a, b) if not sa else (b, a)
    if T[u][1] >= T[s][1]:
        return u
    if T[s][3] > T[u][3]:
        return s
    return UNSIGNED_OF[s]


def const(rng, t):
    name, _, signed, bits = T[t]
    k = rng.random()
    if bits == 1:
        return "(_Bool)%d" % rng.randint(0, 1)
    lo, hi = (-(1 << (bits - 1)), (1 << (bits - 1)) - 1) if signed else (0, (1 << bits) - 1)
    if k < 0.3:
        v = rng.choice([lo, hi, 0, 1, -1 if signed else hi - 1, lo + 1, hi // 2])
    elif k < 0.6:
        v = rng.randint(-20 if signed else 0, 20)
    else:
        v = rng.randint(lo, hi)
    if v < 0:
        # -N is unary minus applied to N: write the most negative value as (-MAX - 1)
        text = "(%d - 1)" % (v + 1) if v == lo else "(%d)" % v
    else:
        text = "%d" % v
    if T[t][1] >= 3 or v > 0x7fffffff or v < -0x7fffffff:
        suffix = {"int": "", "unsigned": "u", "long": "l", "unsigned long": "ul",
                  "long long": "ll", "unsigned long long": "ull"}.get(t, "ll")
        if v < 0:
            text = "(%d%s - 1)" % (v + 1, suffix) if v == lo else "(%d%s)" % (v, suffix)
        else:
            text = "%d%s" % (v, suffix if suffix else "")
    return "((%s)%s)" % (t, text)


class Prog:
    def __init__(self, rng, n):
        self.rng = rng
        self.p = "p%d_" % n
        self.globals = []       # (name, type)
        self.arrays = []        # (name, type, size)
        self.ptrs = []          # (name, type, target expression)
        self.members = []       # (name, type, bitfield width or 0)
        self.funcs = []         # (name, return type, [param types], pure)
        self.tls = set()        # names of thread-local objects (D-200)
        self.atomic = set()     # names of _Atomic objects and members
        self.out = []

    def g(self, name):
        return self.p + name

    # ---------------------------------------------------------------- globals
    def make_globals(self):
        rng = self.rng
        for i in range(rng.randint(3, 8)):
            t = rng.choice(VAR_TYPES)
            self.globals.append((self.g("v%d" % i), t))
        for i in range(rng.randint(1, 3)):
            t = rng.choice(VAR_TYPES)
            self.arrays.append((self.g("a%d" % i), t, rng.choice([2, 4, 8, 16])))
        widths = {"int": 32, "unsigned": 32, "_Bool": 1}
        for i in range(rng.randint(2, 6)):
            if rng.random() < 0.4:
                t = rng.choice(["int", "unsigned", "_Bool"])
                w = 1 if t == "_Bool" else rng.randint(1, widths[t])
                self.members.append(("m%d" % i, t, w))
            else:
                self.members.append(("m%d" % i, rng.choice(VAR_TYPES), 0))
        for i in range(rng.randint(0, 2)):
            name, t = rng.choice(self.globals)
            self.ptrs.append((self.g("q%d" % i), t, "&" + name))
        names = [g[0] for g in self.globals] + [a[0] for a in self.arrays] + [self.p + "st"]
        names += [m for m, _, w in self.members if not w]
        for name in names:
            if rng.random() < 0.25 and not name.startswith("m"):
                self.tls.add(name)
            if rng.random() < 0.2 and name != self.p + "st":
                self.atomic.add(name)

    def storage(self, name):
        return "static _Thread_local" if name in self.tls else "static"

    def quals(self, name):
        return "_Atomic " if name in self.atomic else ""

    def emit_globals(self):
        rng = self.rng
        o = self.out
        o.append("struct %ss {" % self.p)
        for m, t, w in self.members:
            o.append("    %s%s %s%s;" % (self.quals(m), t, m, " : %d" % w if w else ""))
        o.append("};")
        for name, t in self.globals:
            init = " = %s" % const(rng, t) if rng.random() < 0.7 else ""
            o.append("%s %s%s %s%s;" % (self.storage(name), self.quals(name), t, name, init))
        for name, t, n in self.arrays:
            k = rng.randint(0, n)
            init = " = { %s }" % ", ".join(const(rng, t) for _ in range(k)) if k else ""
            o.append("%s %s%s %s[%d]%s;" % (self.storage(name), self.quals(name), t, name, n,
                                           init))
        vals = []
        for m, t, w in self.members:
            vals.append(".%s = %s" % (m, const(rng, t if not w else ("_Bool" if t == "_Bool"
                                                                     else "unsigned char"))))
        rng.shuffle(vals)
        o.append("%s struct %ss %sst = { %s };" % (self.storage(self.p + "st"), self.p, self.p,
                                                  ", ".join(vals[:rng.randint(1, len(vals))])))
        # the address of a thread-local object is no constant: the entry function sets it
        o.append("static struct %ss *%ssp%s;" % (
            self.p, self.p, "" if self.p + "st" in self.tls else " = &%sst" % self.p))
        for name, t, target in self.ptrs:
            o.append("%s %s%s *%s%s;" % (self.storage(name), self.quals(target[1:]), t, name,
                                         "" if target[1:] in self.tls else " = " + target))

    # ------------------------------------------------------------ expressions
    def lvalues(self, env):
        """(text, type, only_assign) of objects that may be read or written; only_assign:
        a bit-field or an _Atomic object, written only with `=`."""
        out = [(n, t, n in self.atomic) for n, t in self.globals]
        out += [(n, t, n in env["atomic"]) for n, t in env["locals"]]
        out += [(n, t, False) for n, t in env["params"]]
        for name, t, size in self.arrays + env["arrays"]:
            out.append(("%s[IDX & %d]" % (name, size - 1), t, name in self.atomic))
        for m, t, w in self.members:
            # an unsigned bit-field narrower than int promotes to int (C17 6.3.1.1p2)
            rt = "int" if w and t == "unsigned" and w < 32 else t
            only = bool(w) or m in self.atomic
            out.append(("%sst.%s" % (self.p, m), rt, only))
            out.append(("%ssp->%s" % (self.p, m), rt, only))
        for name, t, target in self.ptrs:
            out.append(("*%s" % name, t, target[1:] in self.atomic))
        return out

    def expr(self, env, depth):
        """A side-effect-free expression: (text, type)."""
        rng = self.rng
        if depth <= 0 or rng.random() < 0.25:
            k = rng.random()
            if k < 0.25:
                t = rng.choice(VAR_TYPES + ["_Bool"])
                return const(rng, t), t
            if k < 0.35 and env["counters"]:
                return rng.choice(env["counters"]), "int"
            text, t, _ = rng.choice(self.lvalues(env))
            if "IDX" in text:
                text = text.replace("IDX", "(%s)" % self.expr(env, 0)[0])
            return text, t
        k = rng.random()
        if k < 0.45:
            return self.binary(env, depth)
        if k < 0.6:
            return self.unary(env, depth)
        if k < 0.7:
            c = self.expr(env, depth - 1)[0]
            a, ta = self.expr(env, depth - 1)
            b, tb = self.expr(env, depth - 1)
            t = uac(ta, tb)
            return "(%s ? (%s)%s : (%s)%s)" % (c, t, a, t, b), t
        if k < 0.8:
            a, ta = self.expr(env, depth - 1)
            t = rng.choice(VAR_TYPES + ["_Bool"])
            return "((%s)%s)" % (t, a), t
        if k < 0.9 and env["pure_funcs"]:
            name, rt, params = rng.choice(env["pure_funcs"])
            args = [self.expr(env, depth - 1)[0] for _ in params]
            return "%s(%s)" % (name, ", ".join(args)), rt
        a, ta = self.expr(env, depth - 1)
        b, tb = self.expr(env, depth - 1)
        op = rng.choice(["<", "<=", ">", ">=", "==", "!=", "&&", "||"])
        return "(%s %s %s)" % (a, op, b), "int"

    def unary(self, env, depth):
        rng = self.rng
        a, ta = self.expr(env, depth - 1)
        pt = promote(ta)
        op = rng.choice(["-", "~", "!", "+"])
        if op == "!":
            return "(!%s)" % a, "int"
        if op == "-":
            if T[pt][2]:
                return "%s_neg(%s)" % (SAFE[pt], a), pt
            return "(-%s)" % a, pt
        return "(%s%s)" % (op, a), pt

    def binary(self, env, depth):
        rng = self.rng
        a, ta = self.expr(env, depth - 1)
        b, tb = self.expr(env, depth - 1)
        op = rng.choice(["+", "-", "*", "/", "%", "&", "|", "^", "<<", ">>"])
        if op in ("<<", ">>"):
            pt = promote(ta)
            mask = T[pt][3] - 1
            if op == "<<" and T[pt][2]:
                return "%s_shl(%s, (unsigned)(%s))" % (SAFE[pt], a, b), pt
            return "(%s %s ((%s) & %d))" % (a, op, b, mask), pt
        t = uac(ta, tb)
        if op in ("&", "|", "^"):
            return "(%s %s %s)" % (a, op, b), t
        if T[t][2]:
            name = {"+": "add", "-": "sub", "*": "mul", "/": "div", "%": "mod"}[op]
            return "%s_%s(%s, %s)" % (SAFE[t], name, a, b), t
        if op in ("/", "%"):
            return "%s_%s(%s, %s)" % (USAFE[t], "div" if op == "/" else "mod", a, b), t
        return "(%s %s %s)" % (a, op, b), t

    # ------------------------------------------------------------- statements
    def target(self, env):
        text, t, bf = self.rng.choice(self.lvalues(env))
        if "IDX" in text:
            text = text.replace("IDX", "(%s)" % self.expr(env, 1)[0])
        return text, t, bf

    def stmt(self, env, depth, out, ind):
        rng = self.rng
        pad = "    " * ind
        k = rng.random()
        if depth <= 0 or k < 0.45:
            self.simple(env, out, pad)
        elif k < 0.6:
            c = self.expr(env, 2)[0]
            out.append("%sif (%s) {" % (pad, c))
            for _ in range(rng.randint(1, 3)):
                self.stmt(env, depth - 1, out, ind + 1)
            if rng.random() < 0.5:
                out.append("%s} else {" % pad)
                for _ in range(rng.randint(1, 3)):
                    self.stmt(env, depth - 1, out, ind + 1)
            out.append("%s}" % pad)
        elif k < 0.75:
            ctr = "i%d" % env["nctr"]
            env["nctr"] += 1
            n = rng.randint(1, 6)
            kind = rng.random()
            if kind < 0.5:
                out.append("%sfor (int %s = 0; %s < %d; %s++) {" % (pad, ctr, ctr, n, ctr))
            else:
                out.append("%s{" % pad)
                out.append("%s    int %s = %d;" % (pad, ctr, n))
                out.append("%s    %s {" % (pad, "while (%s-- > 0)" % ctr if kind < 0.8 else "do"))
            env["counters"].append(ctr)
            for _ in range(rng.randint(1, 3)):
                self.stmt(env, depth - 1, out, ind + 1 if kind < 0.5 else ind + 2)
            if rng.random() < 0.2:
                out.append("%s    %sif (%s) %s;" % (pad, "    " if kind >= 0.5 else "",
                                                    self.expr(env, 1)[0],
                                                    rng.choice(["break", "continue"])))
            env["counters"].pop()
            if kind < 0.5:
                out.append("%s}" % pad)
            elif kind < 0.8:
                out.append("%s    }" % pad)
                out.append("%s}" % pad)
            else:
                out.append("%s    } while (%s-- > 0);" % (pad, ctr))
                out.append("%s}" % pad)
        elif k < 0.87:
            e, t = self.expr(env, 2)
            out.append("%sswitch (%s) {" % (pad, e))
            used = set()
            for _ in range(rng.randint(1, 5)):
                v = rng.choice([0, 1, 2, 3, -1, 7, 100, 255, -128, 65535])
                if v in used:
                    continue
                used.add(v)
                out.append("%scase %d:" % (pad, v))
                self.stmt(env, depth - 1, out, ind + 1)
                if rng.random() < 0.7:
                    out.append("%s    break;" % pad)
            if rng.random() < 0.6:
                out.append("%sdefault:" % pad)
                self.stmt(env, depth - 1, out, ind + 1)
            out.append("%s}" % pad)
        else:
            out.append("%s{" % pad)
            t = rng.choice(VAR_TYPES)
            name = "l%d" % env["nlocal"]
            env["nlocal"] += 1
            atomic = rng.random() < 0.15
            out.append("%s    %s%s %s = %s;" % (pad, "_Atomic " if atomic else "", t, name,
                                               self.expr(env, 2)[0]))
            env["locals"].append((name, t))
            if atomic:
                env["atomic"].add(name)
            for _ in range(rng.randint(1, 3)):
                self.stmt(env, depth - 1, out, ind + 1)
            env["locals"].pop()
            out.append("%s}" % pad)

    def simple(self, env, out, pad):
        rng = self.rng
        k = rng.random()
        if k < 0.12 and env["procs"]:
            name, rt, params = rng.choice(env["procs"])
            args = ", ".join(self.expr(env, 2)[0] for _ in params)
            if rng.random() < 0.5:
                lv, t, bf = self.target(env)
                if "[" in lv:
                    # the index is evaluated unsequenced with the call: use a plain object
                    lv, t = rng.choice(self.globals)
                out.append("%s%s = %s(%s);" % (pad, lv, name, args))
            else:
                out.append("%s%s(%s);" % (pad, name, args))
            return
        lv, t, bf = self.target(env)
        if k < 0.6 or bf:
            out.append("%s%s = %s;" % (pad, lv, self.expr(env, 3)[0]))
            return
        e, te = self.expr(env, 2)
        ct = uac(t, te)
        if k < 0.75:
            op = rng.choice(["&=", "|=", "^="])
            out.append("%s%s %s %s;" % (pad, lv, op, e))
        elif k < 0.9 and not T[ct][2]:
            op = rng.choice(["+=", "-=", "*=", "<<=", ">>="])
            if op in ("<<=", ">>="):
                mask = T[promote(t)][3] - 1
                if op == "<<=" and T[promote(t)][2]:
                    out.append("%s%s = %s;" % (pad, lv, e))
                    return
                e = "((%s) & %d)" % (e, mask)
            out.append("%s%s %s %s;" % (pad, lv, op, e))
        elif not T[promote(t)][2]:
            out.append("%s(%s)%s;" % (pad, lv, rng.choice(["++", "--"])))
        else:
            out.append("%s%s = %s;" % (pad, lv, e))

    # -------------------------------------------------------------- functions
    def function(self, idx, pure_funcs, procs):
        rng = self.rng
        name = self.g("f%d" % idx)
        rt = rng.choice(VAR_TYPES + ["_Bool"])
        params = [rng.choice(VAR_TYPES + ["_Bool"]) for _ in range(rng.randint(0, 9))]
        pure = rng.random() < 0.4
        env = {"locals": [], "params": [("x%d" % i, t) for i, t in enumerate(params)],
               "arrays": [], "counters": [], "nctr": 0, "nlocal": 0,
               "pure_funcs": pure_funcs, "procs": [] if pure else procs, "atomic": set()}
        saved = None
        if pure:
            # a pure function writes no global object, so it may be called in any
            # expression: the globals are hidden while its statements are generated
            # (its initializers and its return value may read them)
            saved = (self.globals, self.arrays, self.members, self.ptrs)
        body = ["    unsigned w = %s;" % const(rng, "unsigned")]
        env["locals"].append(("w", "unsigned"))
        for i in range(rng.randint(0, 3)):
            t = rng.choice(VAR_TYPES)
            body.append("    %s y%d = %s;" % (t, i, self.expr(env, 2)[0]))
            env["locals"].append(("y%d" % i, t))
        if rng.random() < 0.5:
            t = rng.choice(VAR_TYPES)
            n = rng.choice([2, 4, 8])
            body.append("    %s z[%d] = { %s };" % (t, n, ", ".join(
                self.expr(env, 1)[0] for _ in range(rng.randint(1, n)))))
            env["arrays"].append(("z", t, n))
        if pure:
            self.globals, self.arrays, self.members, self.ptrs = [], [], [], []
        stmts = []
        for _ in range(rng.randint(1, 6)):
            self.stmt(env, 3, stmts, 1)
        if pure:
            self.globals, self.arrays, self.members, self.ptrs = saved
        body += stmts
        body.append("    return %s;" % self.expr(env, 3)[0])
        sig = "static %s %s(%s)" % (rt, name, ", ".join(
            "%s x%d" % (t, i) for i, t in enumerate(params)) or "void")
        self.out.append(sig)
        self.out.append("{")
        self.out.extend(body)
        self.out.append("}")
        return name, rt, params, pure

    def recursive(self):
        rng = self.rng
        name = self.g("rec")
        t = rng.choice(["int", "unsigned", "long", "unsigned long long"])
        self.out.append("static %s %s(int depth, %s acc)" % (t, name, t))
        self.out.append("{")
        self.out.append("    if (depth <= 0)")
        self.out.append("        return acc;")
        step = rng.choice(["acc ^ (%s)depth" % t, "acc | 1", "acc & ~(%s)depth" % t])
        self.out.append("    return %s(depth - 1, %s);" % (name, step))
        self.out.append("}")
        return name, t

    def entry(self, procs, rec):
        rng = self.rng
        o = self.out
        o.append("unsigned long long %srun(void)" % self.p)
        o.append("{")
        o.append("    unsigned long long h = 0xcbf29ce484222325ull;")
        o.append("    struct %ss copy;" % self.p)
        if self.p + "st" in self.tls:
            o.append("    %ssp = &%sst;" % (self.p, self.p))
        for name, t, target in self.ptrs:
            if target[1:] in self.tls:
                o.append("    %s = %s;" % (name, target))
        for name, rt, params, _ in procs[-3:]:
            args = ", ".join(const(rng, t) for t in params)
            o.append("    h = hmix(h, (unsigned long long)%s(%s));" % (name, args))
        rname, rt = rec
        o.append("    h = hmix(h, (unsigned long long)%s(%d, %s));" % (rname, rng.randint(0, 300),
                                                                    const(rng, rt)))
        o.append("    copy = %sst;" % self.p)
        o.append("    %sst = copy;" % self.p)
        for name, t in self.globals:
            o.append("    h = hmix(h, (unsigned long long)%s);" % name)
        for name, t, n in self.arrays:
            for i in range(n):
                o.append("    h = hmix(h, (unsigned long long)%s[%d]);" % (name, i))
        for m, t, w in self.members:
            o.append("    h = hmix(h, (unsigned long long)copy.%s);" % m)
        o.append("    return h;")
        o.append("}")

    def generate(self):
        rng = self.rng
        self.make_globals()
        self.emit_globals()
        rec = self.recursive()
        pure_funcs, procs, allf = [], [], []
        for i in range(rng.randint(1, 8)):
            f = self.function(i, list(pure_funcs), [(n, r, p) for n, r, p, _ in allf if not _])
            allf.append(f)
            if f[3]:
                pure_funcs.append(f[:3])
            else:
                procs.append(f[:3])
        self.entry(allf, rec)
        return "\n".join(self.out) + "\n"


def run(argv, cwd=ROOT, timeout=TIMEOUT):
    """(status, stdout, stderr) of a child; childrun.TIMED_OUT, which is no status, on a
    time-out. main() limits core dumps for every child at once: the units run in
    threads, where the preexec_fn of childrun.run_program() is not safe."""
    try:
        p = subprocess.run(argv, cwd=cwd, stdout=subprocess.PIPE, stderr=subprocess.PIPE,
                           timeout=timeout)
    except subprocess.TimeoutExpired:
        return childrun.TIMED_OUT, b"", b"timed out (limit %d s)" % timeout
    return p.returncode, p.stdout, p.stderr


def unit(seed, first, count):
    parts = [HELPERS]
    for n in range(first, first + count):
        rng = random.Random(seed * 1000003 + n)
        parts.append(Prog(rng, n).generate())
    parts.append("int main(void)\n{")
    for n in range(first, first + count):
        parts.append("    p_x(\"p%d\", p%d_run());" % (n, n))
    parts.append("    return 0;\n}\n")
    return "\n".join(parts)


def build_unit(seed, first, count):
    """Builds and runs one translation unit; (error text or None, lines)."""
    src = os.path.join(SCRATCH, "u%d.c" % first)
    with open(src, "w") as f:
        f.write(unit(seed, first, count))
    lines = sum(1 for _ in open(src))
    base = os.path.join(SCRATCH, "u%d" % first)
    inc = ["-I", "sloplibc/include", "-I", "sloplibc/arch/x86_64", "-I", "tests/slopcc/run"]
    rc, so, se = run([SLOPCC, "-S"] + inc + ["-o", base + ".s", src])
    if rc != 0:
        return "slopcc -S: status %d\n%s" % (rc, se.decode("utf-8", "replace")), lines
    rc, so, se = run([SLOPCC_UBSAN, "-S"] + inc + ["-o", base + ".u.s", src])
    if rc != 0:
        return "slopcc-ubsan -S: status %d\n%s" % (rc, se.decode("utf-8", "replace")), lines
    if open(base + ".s", "rb").read() != open(base + ".u.s", "rb").read():
        return "slopcc and slopcc-ubsan give different assembly", lines
    rc, so, se = run([AS, "--64", "-o", base + ".o", base + ".s"])
    if rc != 0:
        return "as: status %d\n%s" % (rc, se.decode("utf-8", "replace")), lines
    rc, so, se = run([CC] + CFLAGS + inc + ["-x", "c", "-c", "-o", base + ".g.o", src])
    if rc != 0:
        return "%s: status %d\n%s" % (CC, rc, se.decode("utf-8", "replace")), lines
    outs = []
    for obj, exe in ((base + ".o", base + "-slopcc"), (base + ".g.o", base + "-gcc")):
        rc, so, se = run([CC] + LDFLAGS + ["-o", exe, START, obj, LIBC])
        if rc != 0:
            return "link %s: status %d\n%s" % (exe, rc, se.decode("utf-8", "replace")), lines
        rc, so, se = run([exe], timeout=60)
        if rc == childrun.TIMED_OUT:
            return "%s: %s" % (os.path.basename(exe), se.decode("utf-8")), lines
        outs.append((rc, so))
    if outs[1][0] != 0:
        return "the GCC build exits with status %d" % outs[1][0], lines
    if outs[0] != outs[1]:
        a = outs[0][1].decode().splitlines()
        g = outs[1][1].decode().splitlines()
        return ("slopcc build: status %d, GCC build: status %d, %d and %d lines\n" %
                (outs[0][0], outs[1][0], len(a), len(g)) +
                "".join("  slopcc %s / gcc %s\n" % (x, y) for x, y in zip(a, g) if x != y)), lines
    for p in (src, base + ".s", base + ".u.s", base + ".o", base + ".g.o", base + "-slopcc",
              base + "-gcc"):
        os.unlink(p)
    return None, lines


def main():
    total = int(sys.argv[1]) if len(sys.argv) > 1 else int(os.environ.get("FUZZ_PROGRAMS", "10000"))
    seed = int(sys.argv[2]) if len(sys.argv) > 2 else int(os.environ.get("FUZZ_SEED", "14"))
    jobs = int(os.environ.get("FUZZ_JOBS", str(os.cpu_count() or 1)))
    for b in (SLOPCC, SLOPCC_UBSAN):
        if not os.access(b, os.X_OK):
            print("slopcc-codegen-fuzz: FAIL: %s is missing; run make slopcc" % b)
            return 1
    os.makedirs(SCRATCH, exist_ok=True)
    resource.setrlimit(resource.RLIMIT_CORE, (0, 0))
    start = time.time()
    units = [(f, min(PER_UNIT, total - f)) for f in range(0, total, PER_UNIT)]
    failures = 0
    lines = 0
    with concurrent.futures.ThreadPoolExecutor(max_workers=jobs) as pool:
        results = pool.map(lambda u: build_unit(seed, u[0], u[1]), units)
        for (first, count), (err, n) in zip(units, results):
            lines += n
            if err is not None:
                failures += 1
                print("slopcc-codegen-fuzz: FAIL: programs %d-%d (seed %d, %s)" %
                      (first, first + count - 1, seed, os.path.join(SCRATCH, "u%d.c" % first)))
                print("    " + err[:3000].replace("\n", "\n    "))
    took = time.time() - start
    if failures:
        print("slopcc-codegen-fuzz: FAIL (%d of %d translation units; seed %d)" %
              (failures, len(units), seed))
        return 1
    print("slopcc-codegen-fuzz: PASS (%d programs, seed %d, in %d translation units of %d lines "
          "in all; slopcc, slopcc-ubsan and GCC agree; %d jobs, %.0f s)" %
          (total, seed, len(units), lines, jobs, took))
    return 0


if __name__ == "__main__":
    sys.exit(main())
